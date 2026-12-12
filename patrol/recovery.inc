// Single-player recovery dispatch for marked vehicles and confirmed casualties at one scene.
struct RecoveryUnit {
    enum class Phase { Idle, Approach, Winching, VerifyLoad, WalkToBody, CarryToVan, BoardVan, Depart };
    Phase phase=Phase::Idle;
    Action service=Action::Tow;
    Entity target{};
    Vehicle marked{};unsigned markedShift=0;
    Vehicle unit{};
    Ped driver{},officer{};
    std::vector<Ped> collected;
    Marker marker;
    Vector3 origin{},start{},approach{};
    unsigned generation=0;
    ULONGLONG deadline=0,nextCheck=0;
    bool mapAvailable=false,walkIssued=false,carryPaused=false;
    bool slowed=false,parking=false,repositioned=false;
    ULONGLONG nextBrake=0,nextExit=0;
    float nearestApproach=100000.f;
    bool atLoadingSpot=false,redirected=false;
    float lastProgressRange=100000.f,initialYaw=0;
    ULONGLONG lastProgress=0,winchTime=0,winchLength=0;
    Vector3 initialOffset{},loadOffset{};
    int deckRay=0,deckProbe=0;
    ULONGLONG deckDeadline=0;
    // The Yankee has three interchangeable bodies, including a box. Use the fixed-body HVY carrier.
    static constexpr uint64_t vehicleCarrier=0x37bbc46694970469ull, ambulance=0x3b0670bea7102573ull, operatorModel=0x70831d2253db2ca9ull;
    static constexpr uint64_t isVehicle=0xA03313B33C26950Bull,bounds=0x2FAB58182347222Aull,
        attached=0x40A63F48119529C5ull,walkTo=0x14F2E77D95F8EDBAull,releaseEntity=0xE9D4698BB68E2D07ull;
    bool medical() const {return service==Action::Coroner;}
    bool assignedPatient(Entity item) const {
        return item.valid() && item==medicalScene.patient && medicalScene.assignment &&
            medicalScene.assignmentFor(medicalScene.generation)==medicalScene.assignment;
    }
    const wchar_t* name() const {return medical()?ZW(L"Coroner"):service==Action::Tow?ZW(L"Tow carrier"):ZW(L"Flatbed");}
    static bool emptyVehicle(Vehicle v) {
        if(!exists(v) || !vh::invoke<bool>(isVehicle,v)) return false;
        const int count=GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(v);
        if(count<0 || count>64) return false;
        for(int seat=-1;seat<count;++seat) if(GET_PED_IN_VEHICLE_SEAT(v,seat).valid()) return false;
        return true;
    }
    static bool modelDimensions(uint64_t key,Vector3& low,Vector3& high) {
        // The SDK exposes these outputs as pointers. Reserve room for either packed XYZ or three VM cells.
        alignas(16) std::array<float,8> mn{},mx{};
        vh::invoke<void>(bounds,key,mn.data(),mx.data());
        for(int stride:{1,2}) {
            Vector3 lo{mn[0],mn[stride],mn[2*stride],0},hi{mx[0],mx[stride],mx[2*stride],0};
            if(hi.x>lo.x+.4f && hi.y>lo.y+.5f && hi.z>lo.z+.2f && distance(lo,hi)<30.f &&
               lo.x<0.f && hi.x>0.f && lo.y<0.f && hi.y>0.f && lo.z<0.f && lo.z> -6.f) {
                low=lo; high=hi; return true;
            }
        }
        return false;
    }
    static bool dimensions(Vehicle car,Vector3& low,Vector3& high) {
        return modelDimensions(vh::invoke<uint64_t>(modelOf,car),low,high);
    }
    bool towable(Vehicle item,Ped me,bool occupiedOK=false) const {
        if(!exists(item) || !vh::invoke<bool>(isVehicle,item) || item==unit || item==lastFleetCar || item==reservedTransportCar() ||
           item==GET_VEHICLE_PED_IS_USING(me,TRUE) || GET_INTERIOR_FROM_ENTITY(item) || IS_ENTITY_A_MISSION_ENTITY(item) ||
           (!occupiedOK && !emptyVehicle(item)) || (phase!=Phase::Winching && phase!=Phase::VerifyLoad && GET_ENTITY_SPEED(item)>1.f))return false;
        Vector3 lo{},hi{};
        return dimensions(item,lo,hi) && hi.y-lo.y<=6.5f && hi.x-lo.x<=3.f && hi.z-lo.z<=3.2f;
    }
    Vehicle markCandidate(Ped me) const {
        if(phase!=Phase::Idle || !exists(me) || !IS_PED_ON_FOOT(me) || GET_INTERIOR_FROM_ENTITY(me) ||
           !vh::runtime.exists(bounds) || !vh::runtime.exists(isVehicle))return {};
        const auto player=vh::invoke<int>(0x26A8372BB81C7A4Full);
        for(auto id:{0x6637598F5199C222ull,0xF47CF152597E83EEull}){
            alignas(16) Entity p{};
            if(vh::runtime.exists(id) && vh::invoke<bool>(id,player,&p) && exists(p) && vh::invoke<bool>(isVehicle,p))
                return closeTo(me,p,15.f) && towable(p,me,true)?p:Entity{};
        }
        if(exists(trafficStop.vehicle) && closeTo(me,trafficStop.vehicle,8.f) && towable(trafficStop.vehicle,me,true))return trafficStop.vehicle;
        Vehicle best{};float limit=7.f;
        for(auto car:transportCandidates(me,position(me))){
            if(!exists(car))continue;
            const float d=distance(position(me),position(car));
            if(d<limit && towable(car,me,true)){best=car;limit=d;}
        }
        return best;
    }
    std::wstring mark(Ped me,unsigned shiftId,Vehicle pinned={},bool contextual=false){
        if(!sameShift(shiftId) || phase!=Phase::Idle)return ZW(L"Finish the current recovery first.");
        const auto pick=contextual?pinned:markCandidate(me);
        if(!exists(pick) || !closeTo(me,pick,15.f) || !towable(pick,me,true))return ZW(L"Stand beside or aim at a stationary civilian car or light truck.");
        marked=pick;markedShift=shiftId;
        return emptyVehicle(marked)?ZW(L"Vehicle marked. Request Tow or Flatbed for this vehicle."):ZW(L"Vehicle marked. Have all occupants exit before requesting recovery.");
    }
    bool bodyAllowed(Entity item,Ped me) const {
        if(!exists(item) || item==unit || item==me || item==storyPed || item==pickupPassenger || GET_INTERIOR_FROM_ENTITY(item) ||
           !IS_ENTITY_A_PED(item) || !IS_PED_HUMAN(item) || IS_PED_A_PLAYER(item) || !IS_ENTITY_DEAD(item))return false;
        if(IS_ENTITY_A_MISSION_ENTITY(item) && ((!assignedPatient(item) && item!=suspect &&
           std::find(incidentPeds.begin(),incidentPeds.end(),item)==incidentPeds.end()) ||
           !vh::invoke<bool>(0x341ECCCD9DD4E67Full,item)))return false;
        if(vh::runtime.exists(0xE2DA35F466854298ull) && vh::invoke<BOOL>(0xE2DA35F466854298ull,item,FALSE,FALSE,FALSE))return false;
        return !exists(GET_VEHICLE_PED_IS_USING(item,FALSE));
    }
    bool authorizedTarget(Entity item,Ped me) const {return medical()?bodyAllowed(item,me):towable(item,me);}
    Ped nextBody(Ped me) const {
        Ped next{};
        float nearest=15.f;
        auto consider=[&](Entity item) {
            if(!bodyAllowed(item,me) || vh::invoke<bool>(attached,item) ||
               std::find(collected.begin(),collected.end(),item)!=collected.end()) return false;
            const auto at=position(item);
            const float range=distance(at,origin);
            if(range>=nearest || std::abs(at.z-origin.z)>2.f) return false;
            nearest=range;next=item;return true;
        };
        consider(suspect);
        consider(medicalScene.patient);
        for(auto ped:incidentPeds) consider(ped);
        // The engine's ambient-ped list can omit ragdolls. Probe the original
        // scene, even if the officer has walked away while the van was loading.
        auto center=origin;
        center.z+=.55f;
        casualty_query::scan(me,center,consider);
        return next;
    }
    Entity selectTarget(Ped me) const {
        const auto player=vh::invoke<int>(0x26A8372BB81C7A4Full);
        for(auto native:{0x6637598F5199C222ull,0xF47CF152597E83EEull}) {
            alignas(16) Entity aimed{};
            if(!vh::runtime.exists(native) || !vh::invoke<bool>(native,player,&aimed) || !exists(aimed))continue;
            if(medical() && !IS_ENTITY_A_PED(aimed))continue;
            return authorizedTarget(aimed,me) && closeTo(me,aimed,15.f)?aimed:Entity{};
        }
        Entity nearest{}; float range=15.f;
        auto consider=[&](Entity item) {
            if(!exists(item)) return;
            const float d=distance(position(me),position(item));
            if(d<range && authorizedTarget(item,me)) {nearest=item;range=d;}
        };
        if(!medical()) {
            for(auto item:transportCandidates(me,position(me),true)) consider(item);
        } else {
            consider(suspect);
            if(assignedPatient(medicalScene.patient))consider(medicalScene.patient);
            for(auto item:incidentPeds) consider(item);
            // Nearby peds and vehicles use the same title-owned two-cell handle array in this runtime.
            constexpr uint64_t nearbyPeds=0x8173B594DC070A03ull;
            if(vh::runtime.exists(nearbyPeds)) {
                alignas(16) uintptr_t out[8]{};
                vh::invoke<void>(nearbyPeds,me,out,-1);
                std::array<uint64_t,5> h{}; SIZE_T copied=0;
                if(out[0] && out[0]<=UINTPTR_MAX-sizeof(h) && ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(out[0]),h.data(),sizeof(h),&copied) &&
                   copied==sizeof(h) && h[2]>0 && h[2]<=512) {
                    std::vector<Ped> peds(static_cast<size_t>(h[2]));
                    const auto bytes=peds.size()*sizeof(Ped);
                    if(ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(out[0]+sizeof(h)),peds.data(),bytes,&copied) && copied==bytes)
                        for(auto ped:peds) consider(ped);
                }
            }
            if(!nearest.valid() && vh::runtime.exists(0x58807E9B3CC54789ull)){
                const auto here=position(me);
                for(auto offset:Responders::directions){
                    alignas(16) Ped candidate{};
                    if(GET_CLOSEST_PED(Responders::roadOffset(here,offset,5.f),5.5f,FALSE,TRUE,reinterpret_cast<Any>(&candidate),FALSE,FALSE,FALSE,FALSE))
                        consider(candidate);
                }
            }
            if(!nearest.valid())casualty_query::scan(me,position(me),[&](Entity candidate){
                consider(candidate);return nearest.valid();
            });
        }
        return nearest;
    }
    bool clearStart(Ped me,Vector3 point) const {
        return distance(point,origin)>=20.f && distance(point,position(me))>=20.f && Responders::clearSpawn(point,6.f);
    }
    bool findApproach(Entity item) {
        constexpr Vector3 offsets[]{{0,6},{0,-6},{6,0},{-6,0},{4,4},{-4,4},{4,-4},{-4,-4}};
        for(auto offset:offsets) {
            const auto nearEnd=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(item,offset);
            float heading=0;
            if(!Responders::roadPoint(nearEnd,approach,heading,10.f)) continue;
            const auto range=distance(origin,approach);
            if(range>=3.f && range<=(medical()?13.f:8.f) && std::abs(origin.z-approach.z)<3.f) return true;
        }
        return false;
    }
    static bool ground(Vector3 probe,float& z) {
        auto above=probe;above.z+=2.5f;
        alignas(16) float height[8]{},normal[8]{};
        if(vh::runtime.exists(0x9CE61954D5D63565ull) && vh::invoke<BOOL>(0x9CE61954D5D63565ull,above,height,normal) &&
           normal[2]>.82f && std::abs(height[0]-probe.z)<2.1f){z=height[0];return true;}
        auto below=probe;below.z-=2.3f;Vector3 at{},surface{};
        if(!PriorityScene::shopRay(above,below,at,surface) || surface.z<=.82f || std::abs(at.z-probe.z)>2.1f)return false;
        z=at.z;return true;
    }
    bool loadingSpot(Ped me,uint64_t model,Vector3& p,float& heading) const {
        Vector3 lo{},hi{};
        if(!vh::runtime.exists(bounds) || !modelDimensions(model,lo,hi))return false;
        const auto officerPos=position(me);
        const float width=(hi.x-lo.x)*.5f;
        // Space the chassis from the target with its rear facing the load.
        for(float gap:{4.0f,5.5f})for(auto axis:Responders::directions){
            auto center=Responders::roadOffset(origin,axis,-lo.y+gap);
            if(distance(center,officerPos)<3.5f || !ground(center,center.z) || GET_INTERIOR_AT_COORDS(center))continue;
            bool clear=true;
            const Vector3 side{axis.y,-axis.x,0};
            for(float along=lo.y+.5f;along<hi.y && clear;along+=2.f){
                auto cross=Responders::roadOffset(center,axis,along);
                for(float edge:{-.75f,.75f}){
                    const auto tyre=Responders::roadOffset(cross,side,width*edge);float floor=0;
                    if(!ground(tyre,floor) || std::abs(floor-center.z)>.55f){clear=false;break;}
                }
                cross.z+=1.3f;
                if(distance(cross,officerPos)<2.1f || vh::invoke<BOOL>(Responders::occupiedAt,cross,width+.35f,FALSE,TRUE,TRUE,TRUE,FALSE,Entity{},FALSE))clear=false;
            }
            if(!clear)continue;
            heading=vh::invoke<float>(Responders::headingFromVector,axis.x,axis.y);
            if(!std::isfinite(heading))continue;
            center.z+=.35f;p=center;return true;
        }
        return false;
    }
    void finish(bool delivered=false) {
        if(marker.id) marker.update("",{},"blip_style_mission");
        if(!delivered && exists(target) && ((exists(unit) && IS_ENTITY_ATTACHED_TO_ENTITY(target,unit)) ||
           (exists(driver) && IS_ENTITY_ATTACHED_TO_ENTITY(target,driver)))) DETACH_ENTITY(target,TRUE,TRUE);
        if(!delivered && exists(unit)) for(auto body:collected) {
            if(exists(body) && IS_ENTITY_ATTACHED_TO_ENTITY(body,unit)) DETACH_ENTITY(body,TRUE,TRUE);
        }
        if(medical() && exists(unit) && parking && vh::runtime.exists(PriorityScene::handbrake))
            vh::invoke<void>(PriorityScene::handbrake,unit,FALSE);
        if(exists(driver)){
            if(medical() && vh::runtime.exists(blockAmbientEvents))vh::invoke<void>(blockAmbientEvents,driver,FALSE);
            vh::invoke<void>(releaseEntity,&driver);
        }
        if(exists(unit)) SET_VEHICLE_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&unit));
        *this={};
    }
    std::wstring cancel() {
        if(phase==Phase::Idle) return ZW(L"No recovery unit assigned.");
        if(phase==Phase::Depart) return ZW(L"The unit has the load and is already departing.");
        finish();return ZW(L"Recovery cancelled. Unit released.");
    }
    std::wstring request(Action action,Ped me,unsigned shiftId,Ped pinnedBody={},Vehicle pinnedVehicle={}) {
        if(phase!=Phase::Idle) return std::wstring(name())+ZW(L" already assigned. Cancel recovery to recall the unit.");
        if(!sameShift(shiftId) || !exists(me) || GET_INTERIOR_FROM_ENTITY(me)) return ZW(L"Request a recovery unit outside on duty.");
        service=action;
        if(!vh::runtime.spawn || !vh::runtime.spawnPed) return ZW(L"Recovery requires vehicle and crew spawning on this build.");
        for(auto id:{isVehicle,attached,releaseEntity,0x54F86920946442C7ull,0x6B68FAC1EAB5C3ADull,
            0xBE729DC69D64058Bull,0xBC7CEFEA7DA35C12ull,0x4071352C9B321629ull,0x61E3F9C208A4F29Dull,
            0x355B131B1FAD3E4Eull,0x8F49AC9944BF22DDull,0x62CC82FFB7FEBD6Aull,0x9A6288581D5D55D0ull,
            0x61CD95DFD9F4170Full,Responders::headingFromVector,0x5ACC207E04945AEFull,0x18AFB44582A4E077ull,
            0x7736AFC7CCE82124ull,0x6DEF2C9A2589560Cull})
            if(!vh::runtime.exists(id)) return ZW(L"Recovery crew or attachment interface unavailable on this build.");
        if(medical() && (!vh::runtime.exists(walkTo) || !vh::runtime.exists(0x5B6F41FD2C24319Eull) ||
           !vh::runtime.exists(0x05D67639D16BE4A0ull) || !vh::runtime.exists(0xB92F63573DF1AF55ull)))
            return ZW(L"Coroner crew movement unavailable on this build.");
        if(!medical() && (!vh::runtime.exists(bounds) || !vh::runtime.exists(0x4F1ED7B7E7660CD7ull) ||
           !vh::runtime.exists(0xD3651963B68394E5ull) || !vh::runtime.exists(0x5CE1AA79C886F927ull) ||
           !vh::runtime.exists(0xAEF704E212175383ull))) return ZW(L"Carrier deck measurement unavailable on this build.");
        const bool pinned=!medical() && (pinnedVehicle.valid() || (marked.valid() && markedShift==shiftId));
        if(medical() && pinnedBody.valid() && (!bodyAllowed(pinnedBody,me) || !closeTo(me,pinnedBody,15.f)))return ZW(L"Selected body changed or is out of reach.");
        Entity item=medical() && pinnedBody.valid()?pinnedBody:pinned?(pinnedVehicle.valid()?pinnedVehicle:marked):selectTarget(me);
        if(pinned){
            if(!exists(item) || !towable(item,me,true)){if(marked==item)marked={};return ZW(L"Marked vehicle unavailable. Mark a stationary vehicle again.");}
            if(!emptyVehicle(item))return ZW(L"Marked vehicle still occupied. Have everyone exit before recovery.");
            if(!closeTo(me,item,60.f))return ZW(L"Move within 60 m of the marked vehicle before requesting recovery.");
        }
        if(!item.valid())return medical()?ZW(L"Stand beside or aim at a deceased civilian outdoors."):ZW(L"Stand beside or aim at an empty, stationary civilian car or light truck.");
        if(vh::invoke<bool>(attached,item))return ZW(L"The recovery target is already attached to another entity.");
        origin=position(item);
        float heading=0;
        const auto model=medical()?ambulance:vehicleCarrier;
        const auto workerKey=medical()?Responders::types[2].crew:operatorModel;
        if(!vh::invoke<bool>(0xD21824F5CAB09D98ull,model) || !vh::invoke<bool>(0x292E82253C0F6216ull,workerKey)) return ZW(L"The service vehicle or crew model is unavailable in this build.");
        FleetModel truck(model),worker(workerKey);
        if(!truck.wait(shiftId) || !worker.wait(shiftId) || !sameShift(shiftId) || PLAYER_PED_ID()!=me ||
           !authorizedTarget(item,me) || !closeTo(me,item,pinned?60.f:16.f) || distance(origin,position(item))>1.f)
            return ZW(L"Recovery dispatch cancelled. Check the scene and try again.");
        const auto workshop=sites[Workshop];
        const bool inLot=workshop.set && distance(origin,{workshop.p.x,workshop.p.y,workshop.p.z,0})<35.f;
        if(medical()){
            atLoadingSpot=false;
            if(!findApproach(item) && !loadingSpot(me,model,approach,heading))return ZW(L"No clear place to park near the casualty.");
            if(!Responders::roadStart(position(me),approach,start,heading,true) || !clearStart(me,start))
                return ZW(L"No clear approach road out of view for the coroner.");
        }else{
            atLoadingSpot=(pinned || inLot) && loadingSpot(me,model,start,heading);
            if(!atLoadingSpot && (!findApproach(item) || !Responders::roadStart(position(me),approach,start,heading) || !clearStart(me,start))){
                atLoadingSpot=loadingSpot(me,model,start,heading);
                if(!atLoadingSpot)return ZW(L"No clear road or level loading space beside the target.");
            }
            if(atLoadingSpot)approach=start;
        }
        if(!vh::runtime.spawn(model,start,heading,&unit) || !exists(unit) || distance(position(unit),start)>(atLoadingSpot?3.f:9.f) ||
           !IS_VEHICLE_SEAT_FREE(unit,-1)) {finish();return ZW(L"Service vehicle could not reach the approach road.");}
        if(vh::invoke<uint64_t>(modelOf,unit)!=model) {finish();return ZW(L"Recovery vehicle model did not match the request.");}
        if(!vh::runtime.spawnPed(workerKey,GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(unit,{-2,0,0,0}),heading,&driver) || !exists(driver)) {
            finish();return ZW(L"Recovery operator unavailable.");
        }
        if(vh::invoke<uint64_t>(modelOf,driver)!=workerKey) {finish();return ZW(L"Recovery operator model did not match the request.");}
        if(medical() && vh::runtime.exists(blockAmbientEvents))vh::invoke<void>(blockAmbientEvents,driver,TRUE);
        SET_PED_INTO_VEHICLE(driver,unit,-1);
        for(int f=0;f<18 && exists(unit) && GET_PED_IN_VEHICLE_SEAT(unit,-1)!=driver;++f) vh::runtime.wait(0);
        if(!sameShift(shiftId) || !exists(unit) || GET_PED_IN_VEHICLE_SEAT(unit,-1)!=driver || !authorizedTarget(item,me)) {
            finish();return ZW(L"Recovery dispatch unconfirmed.");
        }
        target=item;officer=me;generation=shiftId;phase=Phase::Approach;deadline=GetTickCount64()+120000;
        mapAvailable=vh::runtime.exists(0x09692FFDAAB262ACull) && vh::runtime.exists(0xBF7F4C4E327D05E8ull) &&
            vh::runtime.exists(0xB8555AB50D3C3625ull) && vh::runtime.exists(0xF812ADA38B08B2CDull);
        if(atLoadingSpot)return std::wstring(name())+ZW(L" positioned beside the scene for collection.");
        TASK_VEHICLE_DRIVE_TO_COORD(driver,unit,approach,10.f,0,GET_ENTITY_MODEL(unit),786603,3.f,0.f);
        return std::wstring(name())+(mapAvailable?ZW(L" dispatched. Follow the service-unit blip."):ZW(L" dispatched. Watch the approach road."));
    }
    bool attachTo(Entity parent,Vector3 offset,Vector3 rotation={}) const {
        ATTACH_ENTITY_TO_ENTITY(target,parent,-1,offset,rotation,FALSE,FALSE,FALSE,TRUE,2);
        return IS_ENTITY_ATTACHED_TO_ENTITY(target,parent)!=FALSE;
    }
    bool clearWinchPath(Vector3 destination,float halfWidth) const {
        auto from=position(target);
        float dx=destination.x-from.x,dy=destination.y-from.y,r=std::hypot(dx,dy);
        if(!(r<=18.f && std::abs(destination.z-from.z)<3.f))return false;
        if(r<.75f)return true;
        constexpr uint64_t cast=0x5CE1AA79C886F927ull,read=0xAEF704E212175383ull;
        if(!vh::runtime.exists(cast) || !vh::runtime.exists(read))return false;
        const Vector3 side{-dy/r,dx/r,0};
        from.z+=.4f;destination.z+=.4f;
        std::array<int,3> rays{};
        size_t index=0;
        for(float across:{0.f,-halfWidth,halfWidth}){
            auto startRay=Responders::roadOffset(from,side,across),endRay=Responders::roadOffset(destination,side,across);
            rays[index]=vh::invoke<int>(cast,startRay,endRay,31,target,7);
            if(!rays[index++])return false;
        }
        for(int frame=0;frame<4;++frame){
            bool waitingForRay=false;
            for(auto& ray:rays){
                if(!ray)continue;
                alignas(16) uint64_t hit=0;alignas(16) Entity object{};alignas(16) std::array<float,8> at{},normal{};
                auto state=vh::invoke<unsigned>(read,ray,&hit,at.data(),normal.data(),&object,FALSE);
                if(state==1){waitingForRay=true;continue;}
                if(state!=2 || (hit && object!=unit))return false;
                ray=0;
            }
            if(!waitingForRay)return true;
            if(frame<3)vh::runtime.wait(0);
        }
        return false;
    }
    bool measureDeck(Vector3 carLow,Vector3 truckLow,Vector3 truckHigh,ULONGLONG now) {
        if(!deckDeadline)deckDeadline=now+3000;
        if(now>=deckDeadline){finish();reportUnit(ZW(L"Carrier deck could not be confirmed. Vehicle left at the scene."));return false;}
        const float y=truckLow.y*.45f;
        if(!deckRay){
            // An open carrier can have two runners with air between them.
            constexpr float lanes[]{0.f,-.65f,.65f};
            const float x=lanes[deckProbe++%3];
            auto top=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(unit,{x,y,truckHigh.z+.5f,0});
            auto bottom=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(unit,{x,y,truckLow.z,0});
            deckRay=vh::invoke<int>(0x5CE1AA79C886F927ull,top,bottom,2,target,7);
        }
        if(!deckRay)return false;
        alignas(16) uint64_t hit=0;alignas(16) Entity object{};alignas(16) std::array<float,8> at{},normal{};
        const auto result=vh::invoke<unsigned>(0xAEF704E212175383ull,deckRay,&hit,at.data(),normal.data(),&object,FALSE);
        if(result==1)return false;
        deckRay=0;
        if(result!=2 || !hit || object!=unit)return false;
        for(int stride:{1,2}){
            if(!(normal[2*stride]>.85f && normal[2*stride]<=1.01f))continue;
            const auto deck=GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(unit,{at[0],at[stride],at[2*stride],0});
            if(!(std::abs(deck.y-y)<.5f && std::abs(deck.x)<1.f && deck.z>truckLow.z && deck.z<=truckHigh.z+.1f))continue;
            loadOffset={0,y,deck.z-carLow.z+.03f,0};
            return true;
        }
        return false;
    }
    bool levelOnCarrier() const {
        if(!IS_ENTITY_ATTACHED_TO_ENTITY(target,unit) || GET_PED_IN_VEHICLE_SEAT(unit,-1)!=driver || GET_ENTITY_SPEED(unit)>1.f)return false;
        auto center=position(target);
        if(!(distance(center,GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(unit,loadOffset))<.55f))return false;
        const auto localCenter=GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(unit,center);
        for(Vector3 axis:{Vector3{0,1,0,0},Vector3{0,0,1,0}}){
            const auto tip=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(target,axis);
            const auto localTip=GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(unit,tip);
            const Vector3 expected{localCenter.x+axis.x,localCenter.y+axis.y,localCenter.z+axis.z,0};
            if(!(distance(localTip,expected)<.18f) || (axis.z>0 && !(tip.z-center.z>.85f)))return false;
        }
        return true;
    }
    void verifyLoad(ULONGLONG now) {
        if(phase!=Phase::VerifyLoad){phase=Phase::VerifyLoad;deadline=now+2500;}
        if(levelOnCarrier())depart(now);
    }
    void winch(ULONGLONG now) {
        if(GET_ENTITY_SPEED(unit)>1.f || GET_PED_IN_VEHICLE_SEAT(unit,-1)!=driver || !IS_ENTITY_ATTACHED_TO_ENTITY(target,unit) ||
           !clearWinchPath(GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(unit,loadOffset),1.f)){
            finish();reportUnit(ZW(L"Winch stopped. Check the load and the space behind the truck."));return;
        }
        const float t=std::clamp(float(now-winchTime)/float(winchLength),0.f,1.f);
        const auto blend=[&](float a,float b){return a+t*(b-a);};
        Vector3 offset{blend(initialOffset.x,loadOffset.x),blend(initialOffset.y,loadOffset.y),blend(initialOffset.z,loadOffset.z),0};
        if(!attachTo(unit,offset,{0,0,initialYaw*(1.f-t),0})){
            finish();reportUnit(ZW(L"Winch lost the vehicle."));return;
        }
        if(t>=1.f)verifyLoad(now);
    }
    void depart(ULONGLONG now) {
        phase=Phase::Depart;deadline=now+120000;
        if(vh::runtime.exists(0x0225E7D183F9CCF4ull)) vh::invoke<void>(0x0225E7D183F9CCF4ull,unit);
        if(vh::runtime.exists(PriorityScene::handbrake)) vh::invoke<void>(PriorityScene::handbrake,unit,FALSE);
        lastProgress=now;
        TASK_VEHICLE_DRIVE_WANDER(driver,unit,12.f,786603,FALSE);
        reportUnit(std::wstring(name())+ZW(L" loaded. Unit departing."));
    }
    void update(Ped me,bool duty,unsigned shiftId) {
        if(!duty || markedShift!=shiftId)marked={};
        if(phase==Phase::Idle) return;
        const auto now=GetTickCount64();
        if(!duty || shiftId!=generation || me!=officer) {finish(phase==Phase::Depart);return;}
        if(now<nextCheck) return;
        nextCheck=now+350;
        if(phase==Phase::VerifyLoad && now>=deadline){
            finish();reportUnit(ZW(L"Vehicle did not settle level on the carrier. Recovery cancelled."));return;
        }
        if(!exists(me) || !exists(unit) || !exists(driver) || !exists(target) || IS_PED_DEAD_OR_DYING(driver,FALSE) ||
           IS_ENTITY_DEAD(unit) || now>=deadline) {finish(phase==Phase::Depart && exists(unit) && GET_ENTITY_SPEED(unit)>1.f);reportUnit(ZW(L"Recovery ended without a confirmed removal."));return;}
        if(mapAvailable) marker.update(medical()?"Coroner":service==Action::Tow?"Tow carrier":"Flatbed",position(unit),"blip_style_mission",false,"blip_car",true);
        if(phase==Phase::Depart) {
            if(medical() && std::any_of(collected.begin(),collected.end(),[&](Ped body){
                return !exists(body) || !IS_ENTITY_DEAD(body) || !IS_ENTITY_ATTACHED_TO_ENTITY(body,unit);
            })){
                finish();reportUnit(ZW(L"Coroner transfer interrupted. Check the remaining patients."));return;
            }
            if(medical()?!IS_ENTITY_DEAD(target):!emptyVehicle(target)) {
                if(GET_ENTITY_SPEED(unit)>1.f) {BRING_VEHICLE_TO_HALT(unit,4.f,2500,FALSE,FALSE);return;}
                finish();reportUnit(ZW(L"Recovery stopped. Target released at the vehicle."));return;
            }
            if(GET_PED_IN_VEHICLE_SEAT(unit,-1)!=driver || !IS_ENTITY_ATTACHED_TO_ENTITY(target,unit)) {finish();reportUnit(ZW(L"Recovery load lost. Check the scene."));return;}
            if(distance(position(unit),origin)>45.f && distance(position(target),position(unit))<12.f) {
                auto done=std::wstring(name())+ZW(L" cleared the scene with the load.");
                finish(true);reportUnit(std::move(done));
            } else if(now-lastProgress>=8000 && GET_ENTITY_SPEED(unit)<1.f) {
                TASK_VEHICLE_DRIVE_WANDER(driver,unit,12.f,786603,FALSE);
                lastProgress=now;
            }
            return;
        }
        if(phase==Phase::BoardVan){
            if(collected.empty() || std::any_of(collected.begin(),collected.end(),[&](Ped body){
                return !exists(body) || !IS_ENTITY_DEAD(body) || !IS_ENTITY_ATTACHED_TO_ENTITY(body,unit);
            })){finish();reportUnit(ZW(L"Coroner load changed before departure."));return;}
            if(GET_PED_IN_VEHICLE_SEAT(unit,-1)==driver){depart(now);return;}
            if(now-lastProgress>=12000 && IS_VEHICLE_SEAT_FREE(unit,-1) && closeTo(driver,unit,5.f)){
                SET_PED_INTO_VEHICLE(driver,unit,-1);lastProgress=now;
            }
            return;
        }
        if(!authorizedTarget(target,me) || (phase==Phase::Approach && (vh::invoke<bool>(attached,target) || distance(position(target),origin)>5.f))) {
            finish();reportUnit(ZW(L"Recovery cancelled. The selected target changed."));return;
        }
        if(phase==Phase::Winching){winch(now);return;}
        if(phase==Phase::VerifyLoad){verifyLoad(now);return;}
        if(phase==Phase::Approach) {
            if(GET_PED_IN_VEHICLE_SEAT(unit,-1)!=driver) {finish();reportUnit(ZW(L"Recovery driver lost the vehicle."));return;}
            const float range=distance(position(unit),position(target)),loadRange=medical()?16.f:10.f;
            if(range<lastProgressRange-1.f){lastProgressRange=range;lastProgress=now;}
            const bool stalled=range<=32.f && now-lastProgress>=5500 && distance(position(unit),start)>=5.f;
            if(stalled && !medical() && !redirected && !parking){
                Vector3 bay{};float heading=0;
                if(loadingSpot(me,vh::invoke<uint64_t>(modelOf,unit),bay,heading)){
                    approach=bay;redirected=true;lastProgress=now;
                    TASK_VEHICLE_DRIVE_TO_COORD(driver,unit,approach,3.f,0,GET_ENTITY_MODEL(unit),786603,1.5f,0.f);
                    reportUnit(ZW(L"Recovery driver is aligning beside the lot."));return;
                }
            }
            if(!slowed && range<=30.f && vh::runtime.exists(TrafficStop::cruiseSpeed)){
                vh::invoke<void>(TrafficStop::cruiseSpeed,driver,4.f);slowed=true;
            }
            nearestApproach=(std::min)(nearestApproach,range);
            const bool passed=nearestApproach<loadRange+4.f && range>nearestApproach+1.f && range<loadRange+10.f;
            const bool curbTransfer=((atLoadingSpot && range<=16.f) || (stalled && (medical() || range<=22.f))) &&
                std::abs(position(unit).z-origin.z)<2.8f;
            if(range<=loadRange || passed || curbTransfer)parking=true;
            if(!parking)return;
            const float speed=GET_ENTITY_SPEED(unit);
            if(speed>1.f) {
                // Keep braking even if the truck crosses the loading radius between two samples.
                if(now>=nextBrake){
                    BRING_VEHICLE_TO_HALT(unit,std::clamp(speed*.7f,2.f,9.f),2400,FALSE,FALSE);
                    nextBrake=now+1600;
                }
                return;
            }
            if(range>loadRange && !curbTransfer){
                if(repositioned){finish();reportUnit(ZW(L"Recovery could not park beside the target."));return;}
                repositioned=true;parking=false;nextBrake=0;nearestApproach=100000.f;
                TASK_VEHICLE_DRIVE_TO_COORD(driver,unit,approach,3.f,0,GET_ENTITY_MODEL(unit),786603,1.5f,0.f);
                return;
            }
            if(medical()) {
                if(vh::runtime.exists(PriorityScene::handbrake))vh::invoke<void>(PriorityScene::handbrake,unit,TRUE);
                TASK_LEAVE_VEHICLE(driver,unit,0,{},0,0);nextExit=now+6000;
                phase=Phase::WalkToBody;deadline=now+45000;return;
            }
            Vector3 low{},high{},truckLow{},truckHigh{};
            if(!dimensions(target,low,high) || !dimensions(unit,truckLow,truckHigh)) {finish();reportUnit(ZW(L"Recovery cannot verify this vehicle's size."));return;}
            if(!measureDeck(low,truckLow,truckHigh,now))return;
            if(atLoadingSpot || curbTransfer || redirected) {
                initialOffset=GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(unit,position(target));
                const auto projected=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(unit,initialOffset);
                if(!(distance(projected,position(target))<=1.f && initialOffset.y<=0.f) ||
                   !clearWinchPath(GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(unit,loadOffset),.5f*(high.x-low.x))){
                    finish();reportUnit(ZW(L"Winch path blocked. Park the target with a clear path to the rear of the recovery truck."));return;
                }
                initialYaw=std::remainder(GET_ENTITY_HEADING(target)-GET_ENTITY_HEADING(unit),6.283185307f);
                if(!attachTo(unit,initialOffset,{0,0,initialYaw,0})){finish();reportUnit(ZW(L"Winch could not secure the target."));return;}
                phase=Phase::Winching;winchTime=now;winchLength=ULONGLONG(std::clamp(distance(initialOffset,loadOffset)*550.f,1100.f,7000.f));
                deadline=now+winchLength+4000;
                reportUnit(ZW(L"Recovery operator winching the vehicle aboard."));return;
            }
            if(!attachTo(unit,loadOffset)) {finish();reportUnit(ZW(L"Recovery attachment failed. Vehicle remains at the scene."));return;}
            verifyLoad(now);return;
        }
        // Seat release, feet on the ground and the streamed outfit can become ready on different frames.
        if(GET_PED_IN_VEHICLE_SEAT(unit,-1)==driver){
            if(now>=nextExit){TASK_LEAVE_VEHICLE(driver,unit,0,{},0,0);nextExit=now+6000;}
            return;
        }
        if(GET_VEHICLE_PED_IS_USING(driver,FALSE).valid() || !IS_PED_ON_FOOT(driver))return;
        const bool carrierVisible=(!vh::runtime.exists(0x805BFB3500369134ull) || vh::invoke<bool>(0x805BFB3500369134ull,driver)) &&
            (!vh::runtime.exists(0xB050D415E44AFE9Dull) || vh::invoke<int>(0xB050D415E44AFE9Dull,driver)>0);
        if(!carrierVisible){
            if(vh::runtime.exists(0x37B27ED0E86B4B03ull))vh::invoke<void>(0x37B27ED0E86B4B03ull,driver,TRUE);
            if(vh::runtime.exists(0xB88626548BB4610Bull))vh::invoke<void>(0xB88626548BB4610Bull,driver);
        }
        if(!carrierVisible || (vh::runtime.exists(0x273014C35F437051ull) && !vh::invoke<bool>(0x273014C35F437051ull,driver))){
            if(phase==Phase::CarryToVan && !carryPaused){
                vh::invoke<void>(0x126CE6A66E641EC1ull,driver,45000);carryPaused=true;
            }
            return;
        }
        if(carryPaused){carryPaused=false;lastProgress=0;}
        const auto feet=position(driver);
        float floor=0;
        if(ground(feet,floor) && feet.z<floor-.2f && vh::runtime.exists(0x6188D2D66A786EC4ull)){
            vh::invoke<BOOL>(0x6188D2D66A786EC4ull,driver,TRUE);
            walkIssued=false;lastProgress=0;return;
        }
        if(phase==Phase::WalkToBody) {
            if(!closeTo(driver,target,2.1f)) {
                if(!walkIssued || now-lastProgress>=6500) {
                    vh::invoke<void>(walkTo,driver,target,35000,1.35f,1.2f);
                    walkIssued=true;lastProgress=now;
                }
                return;
            }
            if(!attachTo(driver,{0,.45f,.32f,0},{0,0,0,0})) {finish();reportUnit(ZW(L"Coroner could not collect the body."));return;}
            phase=Phase::CarryToVan;deadline=now+45000;lastProgress=now;
            vh::invoke<void>(walkTo,driver,unit,35000,2.f,1.f);return;
        }
        if(!IS_ENTITY_ATTACHED_TO_ENTITY(target,driver)) {finish();reportUnit(ZW(L"Coroner lost the body during transfer."));return;}
        if(!closeTo(driver,unit,4.f)) {
            if(now-lastProgress>=6500) {
                vh::invoke<void>(walkTo,driver,unit,35000,2.f,1.f);lastProgress=now;
            }
            return;
        }
        if(!IS_VEHICLE_SEAT_FREE(unit,-1)) {finish();reportUnit(ZW(L"Coroner van is occupied. Transfer cancelled."));return;}
        DETACH_ENTITY(target,TRUE,TRUE);
        if(!attachTo(unit,{collected.size()%2?.38f:-.38f,-1.4f,.35f,0},{0,0,0,0})) {finish();reportUnit(ZW(L"Coroner could not secure the body in the van."));return;}
        collected.push_back(target);
        const Ped remaining=nextBody(me);
        if(remaining.valid()){
            target=remaining;phase=Phase::WalkToBody;walkIssued=false;deadline=now+45000;
            reportUnit(ZW(L"Coroner returning for another casualty."));return;
        }
        phase=Phase::BoardVan;deadline=now+30000;lastProgress=now;
        vh::invoke<void>(0xB92F63573DF1AF55ull,driver,unit,12000,-1,1.4f,1);
    }
};
