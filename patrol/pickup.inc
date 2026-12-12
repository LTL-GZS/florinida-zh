// Created and advanced on the script fiber. The player keeps custody until seat readback.
struct PickupUnit {
    Intake intake{};
    ULONGLONG nextIntakeTry=0;
    Vehicle car{};
    Ped driver{};
    Marker marker;
    Vector3 curb{},jailRoad{};
    unsigned shiftId=0;
    int passengerSeat=-2;
    ULONGLONG expires=0;
    enum class Handoff { Arriving, Collecting, Escorting, Returning, Driving };
    Handoff handoff=Handoff::Arriving;
    ULONGLONG nextWalk=0;
    ULONGLONG nextBrake=0,stillSince=0;
    float initialRange=0;
    bool stopped=false,passengerFlag=false,brakeHeld=false;
    static constexpr uint64_t handbrake=0x3B1668EF6E41AE51ull;
    static bool locateApproach(Ped me,Vector3& curb,Vector3& start,float& heading);
    static bool clearApproach(Vector3 point);
    static bool roadAt(Vector3 from,Vector3& road,float& heading,float radius) {
        alignas(16) Vector3 result{};
        alignas(16) float direction=0;
        if(!GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(from,reinterpret_cast<Any>(&result),
           reinterpret_cast<Any>(&direction),1,3.f,FALSE) || !gps::validDestination({result.x,result.y,result.z}) ||
           !std::isfinite(direction) || distance(from,result)>radius) return false;
        road=result; heading=direction; return true;
    }
    void drive(Vector3 destination) const {
        TASK_VEHICLE_DRIVE_TO_COORD(driver,car,destination,13.f,0,GET_ENTITY_MODEL(car),786603,4.f,0.f);
    }
    void finish() {
        marker.update("",{},"blip_style_mission");
        if(exists(pickupSubject) && exists(driver) && IS_ENTITY_ATTACHED_TO_ENTITY(pickupSubject,driver))
            DETACH_ENTITY(pickupSubject,TRUE,TRUE);
        handoff=Handoff::Arriving;nextWalk=0;
        if(brakeHeld && exists(car))vh::invoke<void>(handbrake,car,FALSE);
        if(exists(pickupPassenger)) {
            passengerEvents(pickupPassenger,false);
            CLEAR_PED_TASKS(pickupPassenger,TRUE,FALSE);
            if(IS_PED_CUFFED(pickupPassenger)) UNCUFF_PED(pickupPassenger);
            if(passengerFlag) vh::invoke<void>(0x2A9ABD0520E5074Aull,pickupPassenger,FALSE,FALSE);
            vh::invoke<void>(0xE9D4698BB68E2D07ull,&pickupPassenger);
        }
        if(exists(driver)){
            if(vh::runtime.exists(blockAmbientEvents))vh::invoke<void>(blockAmbientEvents,driver,FALSE);
            vh::invoke<void>(0xE9D4698BB68E2D07ull,&driver);
        }
        if(exists(car)) SET_VEHICLE_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&car));
        pickupSubject={}; pickupPassenger={}; car={}; driver={}; stopped=false; passengerFlag=false; passengerSeat=-2;
        intake={}; nextIntakeTry=0;nextBrake=stillSince=0;initialRange=0;brakeHeld=false;
    }
    std::wstring request(Ped me,unsigned generation,bool (*appearanceReady)(Vehicle)) {
        if(car.valid()) return pickupPassenger.valid()?ZW(L"Transport is taking a prisoner to intake."):ZW(L"Transport already assigned. Meet the car at the curb.");
        if(!(stage==Custody::Cuffed || stage==Custody::Dragging) || !exists(suspect) ||
           !hasCustodyRestraint(suspect) || !(closeTo(me,suspect,5.f) || (stage==Custody::Dragging && IS_ENTITY_ATTACHED_TO_ENTITY(suspect,me)))) return ZW(L"Bring a cuffed subject to the curb on foot.");
        if(!sites[Jail].set || !vh::runtime.spawn || !vh::runtime.spawnPed)
            return ZW(L"Transport needs a configured jail and the vehicle and officer spawners.");
        if(GET_INTERIOR_FROM_ENTITY(me) || !IS_PED_ON_FOOT(me)) return ZW(L"Request transport outside beside a road.");
        const auto jail=sites[Jail].p;
        float heading=0;
        Vector3 start{};
        if(!locateApproach(me,curb,start,heading))return ZW(L"No clear approach for a transport unit. Try the next curb.");
        jailRoad={jail.x,jail.y,jail.z,0};
        float jailHeading=0;
        if(vh::runtime.exists(0x34DBCCABDC3002B3ull))roadAt(jailRoad,jailRoad,jailHeading,25.f);
        // Use the catalog's Key Lento officer and marked Lowline.
        const auto prisoner=suspect;
        const auto& trim=::fleet::marked[0];
        constexpr auto crew=::fleet::keyLentoOfficer;
        FleetModel model(trim.model),crewModel(crew);
        if(!model.wait(generation) || !crewModel.wait(generation))return ZW(L"Transport vehicle or officer model could not be loaded. You retain custody.");
        if(!sameShift(generation) || PLAYER_PED_ID()!=me || !clearApproach(start) ||
           !vh::runtime.spawn(trim.model,start,heading,&car) || !exists(car)) {finish();return ZW(L"Transport vehicle unavailable. Retry pickup.");}
        if(vh::invoke<uint64_t>(modelOf,car)!=trim.model){finish();return ZW(L"Transport vehicle model could not be confirmed. You retain custody.");}
        auto side=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(car,{-2.f,0,0,0});
        if(!fitMarkedTrim(car,trim,appearanceReady) && !(vh::runtime.exists(getPart) &&
           vh::invoke<unsigned>(getPart,car,liverySlot)==trim.livery && vh::invoke<unsigned>(getPart,car,roofSlot)==trim.bar)){
            finish();return ZW(L"Transport vehicle markings unavailable. You retain custody.");}
        if(!IS_VEHICLE_SEAT_FREE(car,-1)){finish();return ZW(L"Transport driver seat occupied. You retain custody.");}
        if(!vh::runtime.spawnPed(crew,side,heading,&driver) || !exists(driver) || vh::invoke<uint64_t>(modelOf,driver)!=crew){
            finish();return ZW(L"Transport officer could not be placed. You retain custody.");}
        if(vh::runtime.exists(blockAmbientEvents))vh::invoke<void>(blockAmbientEvents,driver,TRUE);
        SET_PED_INTO_VEHICLE(driver,car,-1);
        for(int i=0;i<30 && exists(car) && GET_PED_IN_VEHICLE_SEAT(car,-1)!=driver;++i) vh::runtime.wait(0);
        if(!exists(car) || GET_PED_IN_VEHICLE_SEAT(car,-1)!=driver || !sameShift(generation) || !exists(prisoner) ||
           PLAYER_PED_ID()!=me || IS_PED_DEAD_OR_DYING(me,FALSE)) {finish();return ZW(L"Transport dispatch cancelled.");}
        vh::invoke<void>(0x37B27ED0E86B4B03ull,car,TRUE);
        vh::invoke<void>(0x37B27ED0E86B4B03ull,driver,TRUE);
        shiftId=generation; pickupSubject=prisoner; intake=currentIntake; expires=GetTickCount64()+120000;
        initialRange=distance(position(car),curb);drive(curb);
        return ZW(L"Transport dispatched. Stay with the prisoner for handoff.");
    }
    void update(Ped me,bool duty,unsigned generation) {
        if(!car.valid()) return;
        const bool carrying=pickupPassenger.valid();
        if(!duty || shiftId!=generation || !exists(me) || IS_PED_DEAD_OR_DYING(me,FALSE) ||
           !exists(driver) || IS_PED_DEAD_OR_DYING(driver,FALSE) || !exists(car) ||
           ((handoff==Handoff::Arriving || handoff==Handoff::Driving) && GET_PED_IN_VEHICLE_SEAT(car,-1)!=driver) || GetTickCount64()>expires ||
           (!carrying && (suspect!=pickupSubject || stage==Custody::Seated || !hasCustodyRestraint(suspect)))) {
            finish(); report(carrying?ZW(L"Transport tracking ended. Intake unconfirmed."):ZW(L"Pickup cancelled. No prisoner transferred.")); return;
        }
        marker.update("Prisoner transport",position(car),"blip_style_mission",false,"blip_car",true);
        if(carrying) {
            if(!exists(pickupPassenger) || GET_PED_IN_VEHICLE_SEAT(car,passengerSeat)!=pickupPassenger) {
                finish(); report(ZW(L"Prisoner left transport. Intake unconfirmed.")); return;
            }
            if(handoff==Handoff::Returning){
                if(GET_PED_IN_VEHICLE_SEAT(car,-1)!=driver){
                    if(nextWalk && GetTickCount64()>=nextWalk && closeTo(driver,car,3.8f) && IS_VEHICLE_SEAT_FREE(car,-1))
                        SET_PED_INTO_VEHICLE(driver,car,-1);
                    else if(GetTickCount64()>=nextWalk && IS_VEHICLE_SEAT_FREE(car,-1)){
                        vh::invoke<void>(0xB92F63573DF1AF55ull,driver,car,16000,-1,1.7f,1);
                        nextWalk=GetTickCount64()+16000;
                    }
                    return;
                }
                handoff=Handoff::Driving;
                if(brakeHeld){vh::invoke<void>(handbrake,car,FALSE);brakeHeld=false;}
                drive(jailRoad);
            }
            if(distance(position(car),jailRoad)>9.f || GET_ENTITY_SPEED(car)>1.5f) return;
            if(GetTickCount64()<nextIntakeTry) return;
            nextIntakeTry=GetTickCount64()+5000;
            auto detail=bookAtIntake(pickupPassenger,intake,shiftId);
            if(!exists(pickupPassenger) || IS_ENTITY_DEAD(pickupPassenger)) finish();
            report(std::move(detail)); return;
        }
        const auto now=GetTickCount64();
        const float range=distance(position(car),curb),speed=GET_ENTITY_SPEED(car);
        if(speed>=.7f)stillSince=0;else if(!stillSince)stillSince=now;
        const bool reachable=range<=21.f && initialRange-range>=6.f && stillSince && now-stillSince>=2500;
        if(!stopped && (range<11.f || reachable)) {
            if(speed>.7f && now>=nextBrake){BRING_VEHICLE_TO_HALT(car,3.f,5000,FALSE,FALSE);nextBrake=now+1000;}
            if(speed<=.7f){
                stopped=true;
                if(vh::runtime.exists(handbrake)){vh::invoke<void>(handbrake,car,TRUE);brakeHeld=true;}
                handoff=Handoff::Collecting;nextWalk=now+7000;
                TASK_LEAVE_VEHICLE(driver,car,0,{},0,0);
                report(ZW(L"Transport parked. Officer collecting the prisoner."));
            }
        }
        if(!stopped || GET_ENTITY_SPEED(car)>1.f)return;
        if(GET_PED_IN_VEHICLE_SEAT(car,-1)==driver){
            if(now>=nextWalk){
                TASK_LEAVE_VEHICLE(driver,car,0,{},0,0);
                nextWalk=now+7000;
            }
            return;
        }
        if(!IS_PED_ON_FOOT(driver))return;
        if(handoff==Handoff::Collecting){
            if(!closeTo(driver,suspect,2.4f)){
                if(now>=nextWalk){vh::invoke<void>(0x14F2E77D95F8EDBAull,driver,suspect,12000,1.2f,1.8f);nextWalk=now+12000;}
                return;
            }
            if(stage==Custody::Dragging){DETACH_ENTITY(suspect,TRUE,TRUE);stage=Custody::Cuffed;}
            ATTACH_ENTITY_TO_ENTITY(suspect,driver,-1,{-.44f,.22f,0,0},{},FALSE,FALSE,FALSE,TRUE,2);
            if(!IS_ENTITY_ATTACHED_TO_ENTITY(suspect,driver))return;
            handoff=Handoff::Escorting;nextWalk=0;
        }
        if(!IS_ENTITY_ATTACHED_TO_ENTITY(suspect,driver)){finish();report(ZW(L"Transport escort interrupted. You retain custody."));return;}
        if(!closeTo(driver,car,3.8f)){
            if(now>=nextWalk){vh::invoke<void>(0x14F2E77D95F8EDBAull,driver,car,12000,2.2f,1.3f);nextWalk=now+12000;}
            return;
        }
        int seat=transportSeat(GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(car),[&](int i){return IS_VEHICLE_SEAT_FREE(car,i)!=FALSE;});
        if(seat<1) return;
        DETACH_ENTITY(suspect,TRUE,TRUE);
        auto failedHandoff=[&] {
            finish();report(ZW(L"Pickup seat unavailable. You retain custody."));
        };
        if(stage!=Custody::Cuffed || !sameShift(generation) || !exists(car) || !exists(suspect) ||
           GET_ENTITY_SPEED(car)>1.f || !IS_VEHICLE_SEAT_FREE(car,seat)) {failedHandoff();return;}
        SET_PED_INTO_VEHICLE(suspect,car,seat);
        for(int i=0;i<24 && exists(car) && GET_PED_IN_VEHICLE_SEAT(car,seat)!=suspect;++i) vh::runtime.wait(0);
        if(!exists(car) || GET_PED_IN_VEHICLE_SEAT(car,seat)!=suspect) {failedHandoff();return;}
        passengerFlag=cuffFlagSet; pickupPassenger=suspect; pickupSubject={};
        if(currentIntake.filed) intake=currentIntake;
        passengerSeat=seat;
        passengerEvents(pickupPassenger,true);
        TASK_PAUSE(pickupPassenger,INT_MAX);
        if(releasedWithCustody==suspect) releasedWithCustody={};
        reset(); expires=GetTickCount64()+240000;
        handoff=Handoff::Returning;nextWalk=0;
        report(ZW(L"Prisoner aboard. Transport has custody. You can detain another subject."));
    }
};
PickupUnit transportUnit;
Vehicle reservedTransportCar() { return transportUnit.car; }
