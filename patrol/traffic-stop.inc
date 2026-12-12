// Operates on the patrol script fiber. Only a civilian driving in front of the officer is eligible.
struct TrafficStop {
    Vehicle vehicle{};
    Ped driver{},owner{},contact{};
    Vector3 curb{};
    unsigned generation=0;
    ULONGLONG deadline=0,nextCheck=0;
    bool parked=false,pursuit=false,leftVehicle=false,driverOrderedOut=false;
    bool haltIssued=false;
    bool brakeHeld=false;
    ULONGLONG nextBrake=0;
    bool hasShoulder=false;
    ULONGLONG nextShoulderCheck=0;
    ULONGLONG lastProgress=0;
    float nearestShoulder=10000.f;
    Vector3 stationaryAt{};
    ULONGLONG lastSpeedSample=0;
    static constexpr float stoppedSpeed=.12f;
    static constexpr ULONGLONG settleTime=750;
    ULONGLONG lastSeen=0,stationarySince=0,nextExitCheck=0;
    FlightDrive flight;
    float cruise=0;
    Marker pursuitMarker;
    Vector3 lastPoint{};
    std::vector<Ped> orderedOut;
    std::vector<Ped> waitingOutside;
    std::vector<ULONGLONG> exitRetry;
    std::vector<bool> retriedExit;
    int originalLock=-1;
    static constexpr uint64_t readLock=0xB0DB962C379802EBull,writeLock=0xF8A2AA2669087595ull;
    static constexpr uint64_t handbrake=0x3B1668EF6E41AE51ull;
    static constexpr uint64_t roadSide=0x737FF61BE90B904Eull,driveTo=0x9A6288581D5D55D0ull,
        cruiseSpeed=0x82CE26F7A3647B42ull,
        enteringCar=0x27C85A0306D96E51ull,standStill=0x126CE6A66E641EC1ull;

    static bool ahead(Vector3 local) {
        return local.y>1.f && local.y<=35.f && std::abs(local.x)<=3.5f && std::abs(local.z)<3.f;
    }
    bool sameDriver() const {
        return exists(vehicle) && exists(driver) && GET_PED_IN_VEHICLE_SEAT(vehicle,-1)==driver;
    }
    struct Front { Vehicle car{}; Ped driver{}; };
    static Front aheadOf(Ped me,bool forStop,bool refresh=true) {
        auto cruiser=GET_VEHICLE_PED_IS_USING(me,FALSE);
        if(!exists(cruiser) || GET_PED_IN_VEHICLE_SEAT(cruiser,-1)!=me) return {};
        Front target;
        float best=36.f;
        for(auto car:transportCandidates(me,position(me),refresh)) {
            if(car==cruiser || !exists(car) || IS_ENTITY_DEAD(car) ||
               (forStop && (car==reservedTransportCar() || IS_ENTITY_A_MISSION_ENTITY(car)))) continue;
            const auto local=GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(cruiser,position(car));
            if(!ahead(local) || local.y>=best) continue;
            if(forStop) {
                const auto nose=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(car,{0,1.f,0,0});
                if(!(GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(cruiser,nose).y-local.y>.5f)) continue;
            }
            auto ped=GET_PED_IN_VEHICLE_SEAT(car,-1);
            if(forStop && (!exists(ped) || IS_PED_A_PLAYER(ped) || !IS_PED_HUMAN(ped) || IS_PED_DEAD_OR_DYING(ped,FALSE) ||
               IS_ENTITY_A_MISSION_ENTITY(ped) || ped==suspect || ped==incidentPeds[0] || ped==incidentPeds[1])) continue;
            target={car,ped}; best=local.y;
        }
        return target;
    }
    static bool fleeRoll() {
        static std::mt19937 rng(std::random_device{}());
        return std::bernoulli_distribution(.30)(rng);
    }
    static bool shoulder(Vehicle target,float lead,Vector3& point) {
        for(float extra:{0.f,14.f,28.f}) {
            const auto sample=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(target,{3.f,lead+extra,0,0});
            alignas(16) Vector3 found{};
            if(!vh::invoke<bool>(roadSide,sample,0,&found) || !gps::validDestination({found.x,found.y,found.z}) ||
               distance(found,sample)>22.f || std::abs(found.z-sample.z)>3.f) continue;
            const auto local=GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(target,found);
            if(local.x<.5f || local.x>14.f || local.y<lead*.6f) continue;
            point=found;
            return true;
        }
        return false;
    }
    std::wstring start(Ped me,unsigned shiftId,bool (*roll)()=fleeRoll,Vehicle expected={},Ped occupant={}) {
        if(driver.valid()) return pursuit?ZW(L"Traffic pursuit already active."):ZW(L"A traffic stop is already active.");
        if(!vh::runtime.exists(roadSide) || !vh::runtime.exists(driveTo) || !vh::runtime.exists(cruiseSpeed) ||
           !vh::runtime.exists(blockAmbientEvents)) return ZW(L"Roadside driving unavailable on this build.");
        const auto front=aheadOf(me,true);
        if(expected.valid() && (front.car!=expected || front.driver!=occupant))return ZW(L"The vehicle ahead changed. Select the new target to stop it.");
        auto target=front.car; auto closest=front.driver;
        if(!target.valid()) return ZW(L"Follow a civilian vehicle in the same lane within 35 m.");
        const float speed=GET_ENTITY_SPEED(target);
        const bool flee=roll();
        vh::invoke<void>(blockAmbientEvents,closest,TRUE);
        if(flee) flight.start(closest,target,me,GetTickCount64(),(1u<<1)|(1u<<4));
        else {
            cruise=std::clamp(speed,5.f,30.f);
            hasShoulder=shoulder(target,std::clamp(16.f+speed*speed/4.f,18.f,130.f),curb);
            if(hasShoulder) TASK_VEHICLE_DRIVE_TO_COORD(closest,target,curb,cruise,0,GET_ENTITY_MODEL(target),786603,3.f,0.f);
            else {
                // Keep following the road until a usable shoulder streams in.
                TASK_VEHICLE_DRIVE_WANDER(closest,target,cruise,786603,FALSE);
                nextShoulderCheck=GetTickCount64()+1250;
            }
        }
        vehicle=target; driver=closest; owner=me; generation=shiftId; pursuit=flee;
        {std::lock_guard<std::mutex> lock(gate); activeTrafficStop=true;}
        lastProgress=GetTickCount64();deadline=lastProgress+45000;nextCheck=0;parked=false;
        if(pursuit) {
            lastPoint=position(vehicle); lastSeen=GetTickCount64();
            trafficLocator.start(driver,lastSeen);
            {std::lock_guard<std::mutex> lock(gate); activeTrafficPursuit=true;}
            return ZW(L"Driver failed to yield. Traffic pursuit active.");
        }
        return hasShoulder?ZW(L"Pull-over signal sent. Follow the vehicle to the roadside."):ZW(L"Driver signaled. Follow to the next clear shoulder.");
    }
    void unlockAfterExit() {
        if(originalLock>=0 && exists(vehicle) && vh::invoke<int>(readLock,vehicle)==2)
            vh::invoke<void>(writeLock,vehicle,originalLock);
        originalLock=-1;
    }
    void lockAfterExit() {
        if(originalLock>=0 || !vh::runtime.exists(readLock) || !vh::runtime.exists(writeLock)) return;
        const int value=vh::invoke<int>(readLock,vehicle);
        if(value==0 || value==1) {
            vh::invoke<void>(writeLock,vehicle,2);
            originalLock=value;
        }
    }
    std::wstring end(const wchar_t* outcome=ZW(L"Traffic pursuit stood down.")) {
        if(!driver.valid()) return ZW(L"No active traffic stop.");
        unlockAfterExit();
        if(brakeHeld && exists(vehicle))vh::invoke<void>(handbrake,vehicle,FALSE);
        auto unblock=[](Ped ped){
            if(exists(ped) && !(ped==suspect && stage==Custody::Seated) && ped!=pickupPassenger)
                vh::invoke<void>(blockAmbientEvents,ped,FALSE);
        };
        if(pursuit && exists(driver)) FlightDrive::keep(driver,false);
        unblock(driver);
        for(auto ped:orderedOut) if(exists(ped) && ped!=suspect && ped!=pickupPassenger) {
            FlightDrive::keep(ped,false);
            if(ped!=driver) unblock(ped);
        }
        if(sameDriver() && driver!=suspect && !IS_PED_CUFFED(driver) &&
           !IS_ENTITY_A_MISSION_ENTITY(driver) && !IS_ENTITY_A_MISSION_ENTITY(vehicle) && !IS_PED_DEAD_OR_DYING(driver,FALSE))
            TASK_VEHICLE_DRIVE_WANDER(driver,vehicle,12.f,786603,FALSE);
        if(pursuit) {
            trafficLocator={};
            pursuitMarker.update("",{},"blip_style_objective");
            std::lock_guard<std::mutex> lock(gate); activeTrafficPursuit=false; trafficOutcome=outcome;
        }
        for(auto ped:orderedOut) if(exists(ped) && ped!=suspect && !IS_PED_CUFFED(ped) && IS_PED_ON_FOOT(ped) &&
            !IS_ENTITY_A_MISSION_ENTITY(ped) && !IS_ENTITY_DEAD(ped)) TASK_WANDER_STANDARD(ped,1.f,0);
        const std::wstring messageText=pursuit?outcome:ZW(L"Traffic stop ended.");
        {std::lock_guard<std::mutex> lock(gate); activeTrafficStop=false;}
        *this={};
        return messageText;
    }
    void update(Ped me,bool duty,unsigned shiftId,ULONGLONG now=GetTickCount64()) {
        if(!driver.valid()) return;
        if(!duty || shiftId!=generation || owner!=me) { end(); return; }
        if(now<nextCheck) return;
        nextCheck=now+250;
        if(pursuit) {
            if(!exists(driver)) {report(end(ZW(L"Traffic pursuit ended. Driver escaped.")));return;}
            if(hasCustodyRestraint(driver)) {report(end(ZW(L"Traffic pursuit ended. Driver in custody.")));return;}
            if(IS_PED_DEAD_OR_DYING(driver,FALSE)) {report(end(ZW(L"Traffic pursuit ended. Driver down.")));return;}
            if(IS_PED_DEAD_OR_DYING(me,FALSE)) {report(end());return;}
            if(sameDriver() && driver!=suspect) flight.update(driver,vehicle,now);
            if(!sameDriver() && !leftVehicle && driver!=suspect && IS_PED_ON_FOOT(driver)) {
                TASK_FLEE_PED(driver,me,0,-1); leftVehicle=true;
            }
            const bool seen=HAS_ENTITY_CLEAR_LOS_TO_ENTITY(me,driver,TRUE,FALSE);
            if(seen){lastPoint=position(driver); lastSeen=now;}
            else if(now-lastSeen>=30000){report(end(ZW(L"Traffic pursuit ended. Driver escaped.")));return;}
            if(trafficLocator.expired(driver,now)) pursuitMarker.update("",{},"blip_style_objective");
            else pursuitMarker.update(seen?"Traffic stop runner":"Driver last seen",lastPoint,"blip_style_objective",false,nullptr,true);
            return;
        }
        if(!exists(vehicle) || !exists(driver) || (!sameDriver() && !driverOrderedOut) || IS_PED_DEAD_OR_DYING(driver,FALSE) ||
           !closeTo(me,vehicle,160.f) || IS_PED_DEAD_OR_DYING(me,FALSE)) {report(end());return;}
        if(!parked) {
            const float speed=GET_ENTITY_SPEED(vehicle);
            if(!std::isfinite(speed) || speed<0.f){
                stationarySince=0;
                if(now>=deadline)report(end());
                return;
            }
            const auto at=position(vehicle);
            if(!hasShoulder && now>=nextShoulderCheck) {
                nextShoulderCheck=now+1500;
                hasShoulder=shoulder(vehicle,std::clamp(16.f+speed*speed/4.f,18.f,130.f),curb);
                if(hasShoulder){lastProgress=now;TASK_VEHICLE_DRIVE_TO_COORD(driver,vehicle,curb,cruise,0,GET_ENTITY_MODEL(vehicle),786603,3.f,0.f);}
            }
            bool atShoulder=false;
            if(hasShoulder) {
                const float remaining=distance(at,curb);
                if(remaining+1.f<nearestShoulder){nearestShoulder=remaining;lastProgress=now;}
                const float goal=std::clamp(std::sqrt(3.f*(std::max)(0.f,remaining-3.f)),2.f,cruise);
                if(goal<cruise-.4f) {cruise=goal; vh::invoke<void>(cruiseSpeed,driver,cruise);}
                atShoulder=remaining<=9.f;
            }
            // A driver that reaches the curb or misses a shoulder node should not circle back through the stop.
            const bool missedShoulder=now-lastProgress>=7000 && (!hasShoulder || nearestShoulder<24.f);
            const bool officerAtWindow=speed<1.f && IS_PED_ON_FOOT(me) && closeTo(me,vehicle,6.f);
            if(!haltIssued && (atShoulder || officerAtWindow || missedShoulder || now>=deadline)){
                haltIssued=true;deadline=now+15000;
            }
            if(haltIssued && now>=nextBrake){
                nextBrake=now+1250;
                if(speed>stoppedSpeed)BRING_VEHICLE_TO_HALT(vehicle,std::clamp(speed*1.8f,2.f,35.f),4000,FALSE,FALSE);
                if(speed<1.25f && vh::runtime.exists(handbrake)){vh::invoke<void>(handbrake,vehicle,TRUE);brakeHeld=true;}
            }
            if(!haltIssued || speed>stoppedSpeed)stationarySince=0;
            else if(!stationarySince || now-lastSpeedSample>900 || distance(at,stationaryAt)>.18f){
                stationarySince=now;stationaryAt=at;
            }
            lastSpeedSample=now;
            if(stationarySince && now-stationarySince>=settleTime){
                TASK_PAUSE(driver,INT_MAX);
                parked=true; report(ZW(L"Vehicle stopped. Approach the driver to run their ID in the MDT."));
            } else if(now>=deadline) {end();report(ZW(L"The driver did not pull over. Traffic stop ended."));return;}
        }
        if(parked && now>=nextBrake) {
            nextBrake=now+1500;
            if(vh::runtime.exists(handbrake)){vh::invoke<void>(handbrake,vehicle,TRUE);brakeHeld=true;}
            if(GET_ENTITY_SPEED(vehicle)>stoppedSpeed)BRING_VEHICLE_TO_HALT(vehicle,2.f,4000,FALSE,FALSE);
        }
        if(!orderedOut.empty() && now>=nextExitCheck) {
            nextExitCheck=now+250;
            const int seats=GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(vehicle);
            bool allOutside=seats>=0 && seats<=64;
            for(size_t i=0;i<orderedOut.size();++i) {
                const auto ped=orderedOut[i];
                if(!exists(ped) || ped==suspect || IS_PED_CUFFED(ped) || IS_PED_DEAD_OR_DYING(ped,FALSE)) continue;
                if(seats<0 || seats>64) continue;
                auto waiting=std::find(waitingOutside.begin(),waitingOutside.end(),ped);
                bool seated=false;
                for(int seat=-1;seat<seats;++seat) if(GET_PED_IN_VEHICLE_SEAT(vehicle,seat)==ped) {seated=true;break;}
                if(seated || !IS_PED_ON_FOOT(ped)) {
                    allOutside=false;
                    // The seat/enter flags overlap while a ped opens the door. Clearing
                    // tasks in this phase interrupts the exit and restores ambient driving.
                    if(seated && now>=exitRetry[i] && (!retriedExit[i] || waiting!=waitingOutside.end())) {
                        if(waiting!=waitingOutside.end())waitingOutside.erase(waiting);
                        if(vh::runtime.exists(0x44C88ED01F49E127ull)) vh::invoke<void>(0x44C88ED01F49E127ull,ped);
                        else TASK_LEAVE_VEHICLE(ped,vehicle,0,{},0,0);
                        retriedExit[i]=true;
                        exitRetry[i]=now+6000;
                    }
                    continue;
                }
                const bool attemptingEntry=now>=exitRetry[i] && vh::runtime.exists(enteringCar) &&
                    vh::invoke<Vehicle>(enteringCar,ped,FALSE)==vehicle;
                if(waiting==waitingOutside.end() || attemptingEntry) {
                    if(vh::runtime.exists(0x834CDF67555CB075ull))vh::invoke<void>(0x834CDF67555CB075ull,ped,FALSE,FALSE);
                    else CLEAR_PED_TASKS(ped,TRUE,FALSE);
                    vh::invoke<void>(standStill,ped,INT_MAX);
                    FlightDrive::keep(ped,true);
                    if(waiting==waitingOutside.end()) waitingOutside.push_back(ped);
                    exitRetry[i]=now+2000;
                }
            }
            if(allOutside && !waitingOutside.empty())lockAfterExit();
        }
        contact=parked && GET_ENTITY_SPEED(vehicle)<=stoppedSpeed && closeTo(me,driver,6.f)?driver:Ped{};
    }
    bool canInspectVehicle(Ped me,float range=6.f) const {
        return parked && !pursuit && exists(vehicle) && IS_PED_ON_FOOT(me) && closeTo(me,vehicle,range) &&
            GET_ENTITY_SPEED(vehicle)<=stoppedSpeed;
    }
    std::wstring inspect(Action action,Ped me) {
        if(!parked || pursuit || !exists(vehicle)) return ZW(L"Wait for an active traffic stop to park.");
        if(!canInspectVehicle(me))
            return ZW(L"Stand beside the stopped vehicle.");
        if(action==Action::SearchVehicle) {
            // Stable roleplay contents for this vehicle, independent of an occupant's actual equipment.
            static const wchar_t* contents[]{ZW(L"Registration and insurance papers."),ZW(L"Groceries and a receipt."),
                ZW(L"Empty cabin and trunk."),ZW(L"A sealed parcel with a torn shipping label."),ZW(L"Loose cash and a counterfeit parking permit.")};
            const size_t entry=static_cast<size_t>((vehicle.a^(vehicle.b>>17))%std::size(contents));
            std::wstring finding=std::wstring(ZW(L"Vehicle search: "))+contents[entry];
            constexpr uint64_t isStolen=0x14E9193CDDCCA2CFull;
            if(vh::runtime.exists(isStolen) && vh::invoke<bool>(isStolen,vehicle)) finding+=ZW(L" Vehicle is flagged stolen.");
            return finding;
        }
        const int count=GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(vehicle);
        if(count<0 || count>64) return ZW(L"Seat layout unavailable.");
        std::vector<Ped> people;
        for(int seat=-1;seat<count;++seat) {
            const auto ped=GET_PED_IN_VEHICLE_SEAT(vehicle,seat);
            if(!exists(ped) || IS_PED_A_PLAYER(ped) || !IS_PED_HUMAN(ped) || IS_ENTITY_DEAD(ped)) continue;
            if(action==Action::DriverOut && (seat!=-1 || ped!=driver)) continue;
            if(action==Action::PassengersOut && seat<0) continue;
            people.push_back(ped);
        }
        if(action==Action::SearchOccupants) {
            for(auto ped:orderedOut) if(exists(ped) && !IS_ENTITY_DEAD(ped) && closeTo(me,ped,6.f) &&
                std::find(people.begin(),people.end(),ped)==people.end()) people.push_back(ped);
            if(people.empty()) return ZW(L"No occupants in reach.");
            std::wstring found;
            for(const auto& item:kit) for(auto ped:people) if(HAS_PED_GOT_WEAPON(ped,static_cast<unsigned>(item.key),0,FALSE)) {
                if(!found.empty()) found+=ZW(L", ");
                found+=item.label; break;
            }
            return ZW(L"Searched ")+std::to_wstring(people.size())+ZW(L" occupant(s). ")+(found.empty()?ZW(L"No listed weapons."):found);
        }
        unsigned issued=0;
        for(auto ped:people) {
            if(IS_ENTITY_A_MISSION_ENTITY(ped) || ped==suspect || IS_PED_CUFFED(ped)) continue;
            const auto previous=std::find(orderedOut.begin(),orderedOut.end(),ped);
            if(previous!=orderedOut.end()){
                const auto i=static_cast<size_t>(previous-orderedOut.begin());
                if(!retriedExit[i] || GetTickCount64()<exitRetry[i])continue;
                retriedExit[i]=false; exitRetry[i]=GetTickCount64()+6000;
            } else {
                orderedOut.push_back(ped); exitRetry.push_back(GetTickCount64()+6000);retriedExit.push_back(false);
            }
            unlockAfterExit();
            vh::invoke<void>(blockAmbientEvents,ped,TRUE);
            FlightDrive::keep(ped,false);
            CLEAR_PED_TASKS(ped,TRUE,FALSE);
            TASK_LEAVE_VEHICLE(ped,vehicle,0,{},0,0);
            ++issued;
            if(ped==driver) driverOrderedOut=true;
        }
        return issued?ZW(L"Exit order issued."):ZW(L"No eligible occupant awaiting this order.");
    }
};
