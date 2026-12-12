// Dispatch our own crews. The title's law-dispatch response is tied to a crime
// and a law target. It does not provide four independently dismissible units.
struct Responders {
    struct Spec { Action action; const wchar_t* name; const char* marker; uint64_t model,crew; };
    // Kerosene data/vehicles.txt and data/peds.txt, MurmurHash3 x64 model keys.
    inline static const Spec types[]{
        {Action::RequestGround,ZW(L"Patrol backup"),"Patrol backup",0xe72c86983fef4c16ull,::fleet::keyLentoOfficer},
        {Action::RequestAir,ZW(L"Air support"),"Police Maverick",0x58fc7079f9a30abaull,0xe101f0c412d99452ull},
        {Action::RequestEMS,ZW(L"EMS"),"Ambulance",0x3b0670bea7102573ull,0x903978ed51a7b94aull},
        {Action::RequestFire,ZW(L"Fire crew"),"Fire engine",0x9f174535f0776a5bull,0xa2102bf0222cbd53ull}
    };
    static constexpr uint64_t chase=0xC72F525F537C4E24ull,engine=0x3465D18749B305EBull,
        approach=0x14F2E77D95F8EDBAull,health=0x158C3F087DC97878ull,maxHealth=0x92E8F3C3EA28A89Full,
        heal=0x742054EA53D89812ull,revive=0x773266317275327Cull,
        fires=0x0519E1F7069E8439ull,extinguish=0x42BDE8F724C70DB8ull,
        occupiedAt=0xBC7CEFEA7DA35C12ull,headingFromVector=0x06D8E39DC72ADFD0ull,onRoad=0x03AC94F6EDA40B54ull;
    enum class Phase { EnRoute, Parking, Working, Boarding, Departing };
    struct Unit {
        Vehicle car{};
        Ped crew{},partner{},focus{};
        Marker marker,contactMarker;
        Vector3 scene{},curb{};
        unsigned shiftId=0,medicalAssignment=0;
        ULONGLONG expires=0,nextTask=0,nextBrake=0,lastFootProgress=0;
        float bestWalk=10000.f,nearestScene=10000.f,startDistance=0;
        Phase phase=Phase::EnRoute;
        int beforeAid=-1; bool treatedDown=false; ULONGLONG nextRevive=0;
        bool aided=false,markings=false;unsigned trimRetries=0;ULONGLONG nextTrim=0,nextPartnerExit=0;
        bool driverIsPartner=false,reportedContact=false,visual=false,forecourtRoute=false;
        Vector3 departPoint{};
        ULONGLONG lastSighting=0;
        ULONGLONG nextDrive=0,lastProgress=0,boardSince=0,arrivalToneUntil=0;
        float routeBest=10000.f;
    };
    std::array<Unit,std::size(types)> units{};
    StoreAlarm ambulanceSiren{true};
    ULONGLONG nextTick=0;
    bool crewMember(Ped p) const {
        if(!p.valid()) return false;
        for(const auto& u:units) if(u.crew==p || u.partner==p)return true;
        return false;
    }

    static void finish(Unit& u) {
        u.marker.update("",{},"blip_style_mission");
        u.contactMarker.update("",{},"blip_style_objective");
        if(exists(u.partner) && u.partner!=u.crew)vh::invoke<void>(removePed,&u.partner);
        if(exists(u.crew)) vh::invoke<void>(removePed,&u.crew);
        if(exists(u.car)) {
            const int seats=GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(u.car);
            bool occupied=seats<0 || seats>64;
            for(int seat=-1;!occupied && seat<seats;++seat) occupied=!IS_VEHICLE_SEAT_FREE(u.car,seat);
            if(occupied) SET_VEHICLE_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&u.car));
            else vh::invoke<void>(0x73B58F071DF56F62ull,&u.car);
        }
        u={};
    }
    static bool clearSpawn(Vector3 point,float radius) {
        return !vh::invoke<BOOL>(occupiedAt,point,radius,FALSE,TRUE,TRUE,FALSE,FALSE,Entity{},FALSE);
    }
    static bool roadPoint(Vector3 probe,Vector3& road,float& heading,float radius,bool* laneHeading=nullptr) {
        if(laneHeading) *laneHeading=false;
        // A validated vehicle node already identifies a road. The independent point-on-road
        // query can reject the same position at a forecourt entrance or lane boundary.
        if(vh::runtime.exists(0x34DBCCABDC3002B3ull) && PickupUnit::roadAt(probe,road,heading,radius) &&
           std::abs(road.z-probe.z)<=5.f) {
            if(laneHeading) *laneHeading=true;
            return true;
        }
        // The street shoulder query returns an actual world position even on streaming
        // sectors where the closest-node or ground query yields no result.
        alignas(16) Vector3 edge{};
        if(vh::runtime.exists(TrafficStop::roadSide) && vh::invoke<bool>(TrafficStop::roadSide,probe,0,&edge) &&
           gps::validDestination({edge.x,edge.y,edge.z}) && distance(probe,edge)<=radius && std::abs(edge.z-probe.z)<=4.f) {
            road=edge;return true;
        }
        alignas(16) float height[4]{},normal[4]{};
        auto above=probe;above.z+=3.f;
        if(!vh::runtime.exists(onRoad))return false;
        if(vh::runtime.exists(0x9CE61954D5D63565ull) && vh::invoke<BOOL>(0x9CE61954D5D63565ull,above,height,normal)) {
            if(!(normal[2]>.80f))return false;
        } else if(!gps::collisionFloor({above.x,above.y,above.z},height[0])) return false;
        if(!std::isfinite(height[0]) || std::abs(height[0]-probe.z)>4.f)return false;
        probe.z=height[0];
        if(!vh::invoke<bool>(onRoad,probe,Entity{}))return false;
        road=probe;return true;
    }
    static constexpr Vector3 directions[]{{0,1},{0,-1},{1,0},{-1,0},{.7071f,.7071f},{-.7071f,.7071f},{.7071f,-.7071f},{-.7071f,-.7071f}};
    static Vector3 roadOffset(Vector3 p,Vector3 dir,float metres){p.x+=dir.x*metres;p.y+=dir.y*metres;return p;}
    static bool roadApproach(Ped me,Vector3& curb,Vector3& start,float& heading) {
        const auto here=position(me);
        if(!roadPoint(here,curb,heading,42.f)) {
            float nearest=45.f;
            for(float metres:{14.f,28.f,40.f}) for(auto dir:directions) {
                Vector3 candidate{};float course=0.f;
                if(!roadPoint(roadOffset(here,dir,metres),candidate,course,15.f)) continue;
                const auto r=distance(here,candidate);
                if(r<nearest){nearest=r;curb=candidate;}
            }
            if(nearest==45.f) return false;
        }
        return roadStart(here,curb,start,heading);
    }
    static bool roadStart(Vector3 here,Vector3 curb,Vector3& start,float& heading,bool outOfView=false) {
        float bestScore=1000.f;
        for(float metres:{45.f,70.f}) for(auto dir:directions) {
            Vector3 candidate{};float lane=0;bool directional=false;
            if(!roadPoint(roadOffset(curb,dir,metres),candidate,lane,26.f,&directional))continue;
            const float dx=curb.x-candidate.x,dy=curb.y-candidate.y,r=std::hypot(dx,dy);
            const float separation=outOfView?40.f:20.f;
            if(outOfView && vh::invoke<BOOL>(0x05D67639D16BE4A0ull,candidate,6.f))continue;
            if(r<separation || std::abs(candidate.z-curb.z)>3.f+.12f*r || distance(here,candidate)<separation ||
               !clearSpawn(candidate,6.f)) continue;
            const float toward=vh::invoke<float>(headingFromVector,dx,dy);
            if(!std::isfinite(toward))continue;
            const float laneError=directional?std::abs(std::remainder(lane-toward,6.283185307f))*57.2957795f:85.f;
            const float score=laneError+.05f*r;
            if(score<bestScore){bestScore=score;start=candidate;heading=directional?lane:toward;}
        }
        return bestScore<1000.f;
    }
    static bool ambulanceParking(Ped me,Vector3 patient,Vector3& result,float& heading) {
        // The forecourt patient and the spot five metres east were surveyed on foot.
        // Their elevation seeds ground probes; they are never ambulance spawn points.
        const auto officerPoint=position(me);
        constexpr Vector3 surveyed{-2138.640f,-5226.410f,4.10f};
        auto surface=[&](Vector3& p){
            auto above=p;above.z+=3.f;alignas(16) float height[4]{},normal[4]{};
            if(vh::runtime.exists(0x9CE61954D5D63565ull) && vh::invoke<bool>(0x9CE61954D5D63565ull,above,height,normal)){
                if(!(normal[2]>.82f))return false;
            }else if(!gps::collisionFloor({above.x,above.y,above.z},height[0]))return false;
            if(!std::isfinite(height[0]) || std::abs(height[0]-surveyed.z)>3.2f)return false;
            p.z=height[0];return true;
        };
        auto clear=[&](Vector3 p,Vector3 axis,bool shoulder){
            const float d=distance(patient,p);
            if(d<12.f || d>45.f || distance(officerPoint,p)<9.f || !gps::validDestination({p.x,p.y,p.z}) ||
               std::abs(p.z-surveyed.z)>3.2f || GET_INTERIOR_AT_COORDS(p))return false;
            if(!shoulder && vh::runtime.exists(onRoad) && vh::invoke<bool>(onRoad,p,Entity{}))return false;
            // Three overlapping body volumes check the full length without including the pavement
            // and canopy in a single 9 m sphere. Vehicle/ped clearance is checked independently.
            if(!clearSpawn(p,5.f))return false;
            for(float longitudinal:{-2.f,0.f,2.f}){
                auto body=roadOffset(p,axis,longitudinal);body.z+=1.65f;
                if(vh::invoke<bool>(occupiedAt,body,1.25f,FALSE,TRUE,TRUE,TRUE,FALSE,Entity{},FALSE))return false;
            }
            heading=vh::invoke<float>(headingFromVector,axis.x,axis.y);
            if(!std::isfinite(heading))return false;
            p.z+=.35f;result=p;return true;
        };
        constexpr Vector3 axis{.352f,-.936f,0};  // Surveyed direction of Route 1 traffic.
        for(float r:{13.f,18.f,25.f,32.f,40.f})for(auto dir:directions){
            auto p=roadOffset(surveyed,dir,r);
            if(surface(p) && clear(p,axis,false))return true;
        }
        // A road edge can still resolve when the collision probe fails. Never use a traffic lane
        // as the parking position. Validate the edge and the complete body clearance separately.
        if(vh::runtime.exists(TrafficStop::roadSide)){
            for(float r:{18.f,30.f,42.f})for(auto dir:directions){
                auto probe=roadOffset(surveyed,dir,r);alignas(16) Vector3 edge{};
                if(!vh::invoke<bool>(TrafficStop::roadSide,probe,0,&edge) || distance(edge,probe)>18.f)continue;
                if(clear(edge,axis,true))return true;
            }
        }
        return false;
    }
    static bool routeToForecourt(Ped me,Vector3 patient,Vector3& curb,Vector3& start,float& heading){
        // Two actual Route 1 traffic observations establish the road offset and axis.
        // Re-resolve a drop-off and an upstream spawn against the currently streamed road.
        constexpr Vector3 observed{-2109.913f,-5191.787f,5.726f},axis{.352f,-.936f,0.f};
        const float project=(patient.x-observed.x)*axis.x+(patient.y-observed.y)*axis.y;
        const auto nearest=roadOffset(observed,axis,project);
        auto lanePoint=[&](Vector3 probe,Vector3& lane,float& course,bool& directional){
            if(!roadPoint(probe,lane,course,15.f,&directional))return false;
            // A shoulder may be suitable parking but doesn't establish a driveable lane.
            return directional || (vh::runtime.exists(onRoad) && vh::invoke<bool>(onRoad,lane,Entity{}));
        };
        for(float lateral:{0.f,-3.6f,3.6f})for(float side:{1.f,-1.f}){
            const Vector3 axisIn{side*axis.x,side*axis.y,0.f};
            const auto drop=roadOffset(nearest,{-axis.y,axis.x,0.f},lateral);
            Vector3 dest{};float dropCourse=0;bool dropDirectional=false;
            if(!lanePoint(drop,dest,dropCourse,dropDirectional) || distance(patient,dest)>63.f ||
               std::abs(dest.z-patient.z)>5.f || !clearSpawn(dest,3.f))continue;
            for(float upstream:{60.f,85.f,45.f}){
                auto probe=roadOffset(drop,axisIn,-upstream);
                Vector3 from{};float lane=0;bool directional=false;
                if(!lanePoint(probe,from,lane,directional) || !clearSpawn(from,6.f) ||
                   distance(from,position(me))<30.f || distance(patient,from)<distance(patient,dest)+12.f ||
                   distance(from,dest)<35.f || std::abs(from.z-dest.z)>5.f)continue;
                if((!directional || !dropDirectional) && (lateral!=0.f || side<0.f))continue;
                const float toward=vh::invoke<float>(headingFromVector,dest.x-from.x,dest.y-from.y);
                if(!std::isfinite(toward) || (directional && std::abs(std::remainder(lane-toward,6.283185307f))>1.08f) ||
                   (dropDirectional && std::abs(std::remainder(dropCourse-toward,6.283185307f))>1.25f))continue;
                start=from;curb=dest;heading=directional?lane:toward;return true;
            }
        }
        return false;
    }
    static bool hasInterfaces(Action action) {
        for(auto id:{0x066C9A3A33F10EBFull,0x73B58F071DF56F62ull,0xEA19D1F9563AA0E3ull,0x355B131B1FAD3E4Eull,
                     0xBE729DC69D64058Bull,0xD1F0E9882BD42914ull,0x61E3F9C208A4F29Dull,0x8F49AC9944BF22DDull})
            if(!vh::runtime.exists(id)) return false;
        if(!vh::runtime.exists(occupiedAt)) return false;
        if(action==Action::RequestAir) return vh::runtime.exists(chase) && vh::runtime.exists(engine);
        if(!vh::runtime.exists(approach) || !vh::runtime.exists(headingFromVector) ||
           !vh::runtime.exists(0x9A6288581D5D55D0ull)) return false;
        if(action==Action::RequestEMS)
            return vh::runtime.exists(health) && vh::runtime.exists(maxHealth) && vh::runtime.exists(heal);
        if(action==Action::RequestFire) return vh::runtime.exists(fires) && vh::runtime.exists(extinguish);
        return true;
    }
    static bool twoPerson(Action a){return a==Action::RequestEMS || a==Action::RequestFire;}
    static bool showCrew(Ped p){
        if(!exists(p) || IS_ENTITY_DEAD(p))return false;
        if(vh::runtime.exists(0x37B27ED0E86B4B03ull))vh::invoke<void>(0x37B27ED0E86B4B03ull,p,TRUE);
        if(vh::runtime.exists(0xB88626548BB4610Bull))vh::invoke<void>(0xB88626548BB4610Bull,p);
        if(!vh::runtime.exists(0x805BFB3500369134ull))return true;
        for(int frame=0;frame<20 && exists(p);++frame){if(vh::invoke<bool>(0x805BFB3500369134ull,p))return true;vh::runtime.wait(0);}
        return false;
    }
    static bool serviceTrim(Vehicle car,Action a){
        if(!vh::runtime.exists(getPart) || !vh::runtime.exists(installPart))return false;
        // vehicle variations + livery sticker catalog: texture-bearing items for the actual
        // Ambulance (11 stickers) and Pumper (27 stickers, factory configuration 0).
        const unsigned part=a==Action::RequestEMS?0xf2ab3402u:a==Action::RequestFire?0xcdd37f04u:
            a==Action::RequestAir?0xc93c64b8u: ::fleet::marked[0].livery;
        auto fit=[&](unsigned slot,unsigned id){
            if(vh::invoke<unsigned>(getPart,car,slot)!=id)vh::invoke<void>(installPart,car,id,FALSE);
            return vh::invoke<unsigned>(getPart,car,slot)==id;
        };
        return fit(liverySlot,part) && (a!=Action::RequestGround || fit(roofSlot,::fleet::marked[0].bar));
    }
    static bool companion(Unit& u,const Spec& spec,int seat,float heading){
        if(!IS_VEHICLE_SEAT_FREE(u.car,seat))return false;
        const auto spot=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(u.car,{2.8f,0.f,0.f,0});
        if(!vh::runtime.spawnPed(spec.crew,spot,heading,&u.partner) || !exists(u.partner) || u.partner==u.crew ||
           vh::invoke<uint64_t>(modelOf,u.partner)!=spec.crew)return false;
        if(vh::runtime.exists(blockAmbientEvents))vh::invoke<void>(blockAmbientEvents,u.partner,TRUE);
        SET_PED_INTO_VEHICLE(u.partner,u.car,seat);
        for(int tick=0;tick<20 && exists(u.partner) && GET_PED_IN_VEHICLE_SEAT(u.car,seat)!=u.partner;++tick)vh::runtime.wait(0);
        return GET_PED_IN_VEHICLE_SEAT(u.car,seat)==u.partner && showCrew(u.partner);
    }
    static Ped airTarget(Ped me) {
        if(trafficStop.pursuit && exists(trafficStop.driver) && !hasCustodyRestraint(trafficStop.driver)) return trafficStop.driver;
        for(auto p:incidentPeds) if(exists(p) && !IS_PED_DEAD_OR_DYING(p,FALSE) && !hasCustodyRestraint(p)) return p;
        return me;
    }
    static void signal(Vehicle car,bool on){
        if(vh::runtime.exists(muteVehicleSirens))vh::invoke<void>(muteVehicleSirens,car,!on);
        if(vh::runtime.exists(0x313396396BBC68B5ull))vh::invoke<void>(0x313396396BBC68B5ull,car,on);
    }
    void drawSearchlight(bool duty,unsigned generation) const {
        const auto& air=units[1];
        if(!duty || air.shiftId!=generation || !air.visual || GetTickCount64()-air.lastSighting>800 ||
           !exists(air.focus) || !vh::runtime.exists(0xF206D80B2D261FB3ull))return;
        auto lit=position(air.focus);lit.z+=1.f;
        vh::invoke<void>(0xF206D80B2D261FB3ull,lit,245,246,255,9.f,7.f);
    }
    std::wstring request(Action action,Ped me,unsigned generation,bool (*appearanceReady)(Vehicle),Ped pinned={}) {
        if(action==Action::DismissResponders) {
            bool any=false;
            for(auto& unit:units) if(unit.car.valid() || unit.crew.valid()) {finish(unit);any=true;}
            return any?ZW(L"Responding units stood down."):ZW(L"No responding units assigned.");
        }
        size_t index=0; while(index<std::size(types) && types[index].action!=action) ++index;
        if(index==std::size(types)) return ZW(L"Unknown service.");
        auto& u=units[index]; const auto& s=types[index];
        if(u.car.valid()) return std::wstring(s.name)+ZW(L" already assigned.");
        // A previous dispatch can fail before spawning, after selecting its patient or approach.
        u={};
        if(!sameShift(generation) || !exists(me)) return ZW(L"Go on duty to request a unit.");
        if(!vh::runtime.spawn || !vh::runtime.spawnPed || !hasInterfaces(action))
            return std::wstring(s.name)+ZW(L" response interfaces unavailable on this build.");
        Vector3 start{};float heading=GET_ENTITY_HEADING(me);bool parkedMedical=false;u.scene=position(me);
        if(action==Action::RequestEMS) {
            u.medicalAssignment=medicalScene.assignmentFor(generation);
            if(u.medicalAssignment) {
                u.focus=medicalScene.targetFor(u.medicalAssignment,generation);
                if(!u.focus.valid() || !closeTo(me,u.focus,15.f)) return ZW(L"Reach the marked patient before requesting EMS.");
            } else {
                u.focus=pinned.valid()?pinned:selectPatient(me);
                if(!u.focus.valid()) return ZW(L"Aim at an injured person or stand beside them before requesting EMS.");
            }
            if(pinned.valid()){
                if((u.medicalAssignment && u.focus!=pinned) || !patientAllowed(pinned,me) || !injured(pinned) || crewMember(pinned) || !closeTo(me,pinned,15.f))return ZW(L"Selected patient changed or is outside treatment range.");
                u.focus=pinned;
            }
            u.scene=position(u.focus);
        }
        if(action==Action::RequestAir) {
            start=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(me,{-65.f,-85.f,70.f,0});
            if(!gps::validDestination({start.x,start.y,start.z}) || !clearSpawn(start,12.f))
                return ZW(L"No clear air approach at this location.");
        } else if(action==Action::RequestEMS && distance(u.scene,PriorityScene::arrowForecourt)<=35.f) {
            u.forecourtRoute=routeToForecourt(me,u.scene,u.curb,start,heading);
            if(!u.forecourtRoute){
                if(!ambulanceParking(me,u.scene,start,heading))return ZW(L"EMS staging blocked. Clear a parking space near the Arrow Gas forecourt and retry.");
                u.curb=start;parkedMedical=true;
            }
        } else if(!roadApproach(me,u.curb,start,heading)) return ZW(L"No clear service road nearby. Request the unit from a curb.");
        try {
            FleetModel vehicleModel(s.model),crewModel(s.crew);
            if(!vehicleModel.wait(generation) || !crewModel.wait(generation))
                return std::wstring(s.name)+ZW(L" vehicle or crew model could not be loaded.");
            if(!sameShift(generation) || PLAYER_PED_ID()!=me) return ZW(L"Service request cancelled.");
            if(!clearSpawn(start,action==Action::RequestAir?12.f:parkedMedical?5.f:6.f))
                return ZW(L"Responder approach became occupied. Request the unit again.");
            if(!vh::runtime.spawn(s.model,start,heading,&u.car) || !exists(u.car)) {
                finish(u); return std::wstring(s.name)+ZW(L" vehicle could not be created.");
            }
            if(vh::invoke<uint64_t>(modelOf,u.car)!=s.model) { finish(u); return ZW(L"Service vehicle model did not match the request."); }
            if(action==Action::RequestGround){
                // Supplied wheels are irrelevant to a backup request. Keep this officer responding if the full fleet
                // configuration is still streaming. Retry the two emergency parts when the car gets closer.
                try{u.markings=fitMarkedTrim(u.car,::fleet::marked[0],appearanceReady);}catch(const vh::Missing&){}
                if(!u.markings && appearanceReady(u.car))u.markings=serviceTrim(u.car,action);
            }else if(appearanceReady(u.car))u.markings=serviceTrim(u.car,action);
            if(parkedMedical){
                u.arrivalToneUntil=GetTickCount64()+1800;
                if(distance(position(u.car),start)>8.f || !IS_VEHICLE_SEAT_FREE(u.car,-1)){
                    finish(u);return ZW(L"EMS could not park safely near the forecourt. Request EMS again.");
                }
                // Start the paramedic on foot, on the patient-facing side. No drive or seat task is ever issued.
                const auto center=position(u.car);const float span=std::hypot(u.scene.x-center.x,u.scene.y-center.y);
                if(span<8.f){finish(u);return ZW(L"EMS parking too close to the patient. Request EMS again.");}
                const Vector3 toward{(u.scene.x-center.x)/span,(u.scene.y-center.y)/span,0};
                bool staged=false;
                for(float lateral:{0.f,2.f,-2.f}){
                    auto foot=roadOffset(roadOffset(center,toward,5.f),{-toward.y,toward.x,0},lateral);
                    if(distance(foot,position(me))<3.f || distance(foot,u.scene)<3.f || !clearSpawn(foot,1.f))continue;
                    auto above=foot;above.z+=2.f;float floor=0;
                    if(gps::collisionFloor({above.x,above.y,above.z},floor) && std::abs(floor-foot.z)<2.f)foot.z=floor+.10f;
                    if(vh::runtime.spawnPed(s.crew,foot,heading,&u.crew) && exists(u.crew) &&
                       vh::invoke<uint64_t>(modelOf,u.crew)==s.crew && IS_PED_ON_FOOT(u.crew) &&
                       distance(position(u.crew),center)<=10.f){staged=true;break;}
                    if(exists(u.crew))vh::invoke<void>(removePed,&u.crew);
                    u.crew={};
                }
                if(!sameShift(generation) || !exists(u.focus)){finish(u);return ZW(L"EMS request cancelled. Patient unavailable.");}
                if(staged){
                    if(!showCrew(u.crew) || !companion(u,s,-1,heading)){
                        finish(u);return ZW(L"EMS could not confirm both paramedics at the ambulance. Request EMS again.");
                    }
                    if(vh::runtime.exists(blockAmbientEvents))vh::invoke<void>(blockAmbientEvents,u.crew,TRUE);
                    u.shiftId=generation;u.phase=Phase::Working;u.driverIsPartner=true;u.expires=GetTickCount64()+120000;
                    u.marker.update(s.marker,center,"blip_style_mission",false,nullptr,true);
                    work(u,action,me);
                    return ZW(L"EMS dispatched. Route 1 approach unavailable. Ambulance parked near Arrow Gas. Paramedic approaching on foot.");
                }
                // Some streamed forecourts reject free-standing ped placement. Use the verified
                // seat path below and unload both medics here instead of driving past the patient.
            }
            auto seatPoint=action==Action::RequestAir?position(u.car):
                GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(u.car,{-2.4f,0,0,0});
            if(!IS_VEHICLE_SEAT_FREE(u.car,-1) || !vh::runtime.spawnPed(s.crew,seatPoint,heading,&u.crew) || !exists(u.crew)) {
                finish(u); return std::wstring(s.name)+ZW(L" could not assign a driver.");
            }
            SET_PED_INTO_VEHICLE(u.crew,u.car,-1);
            for(int tick=0;tick<24 && sameShift(generation) && exists(u.car) && GET_PED_IN_VEHICLE_SEAT(u.car,-1)!=u.crew;++tick)
                vh::runtime.wait(0);
            if(!exists(u.car) || !exists(u.crew) || !sameShift(generation) || GET_PED_IN_VEHICLE_SEAT(u.car,-1)!=u.crew ||
               vh::invoke<uint64_t>(modelOf,u.crew)!=s.crew) {
                finish(u); return ZW(L"Responder seat assignment failed.");
            }
            if(!showCrew(u.crew) || (twoPerson(action) && !companion(u,s,0,heading))){
                finish(u);return std::wstring(s.name)+ZW(L" crew visibility or passenger seat could not be confirmed. Request again.");
            }
            u.shiftId=generation; u.expires=GetTickCount64()+120000;
            u.startDistance=u.nearestScene=distance(start,u.scene);
            if(action!=Action::RequestAir && vh::runtime.exists(blockAmbientEvents))vh::invoke<void>(blockAmbientEvents,u.crew,TRUE);
            if(action==Action::RequestAir) {
                u.focus=me;
                vh::invoke<void>(engine,u.car,TRUE,TRUE,FALSE);
                vh::invoke<void>(chase,u.crew,u.focus,Vector3{0,-22.f,48.f,0});
            } else if(parkedMedical){
                u.phase=Phase::Parking;
                return ZW(L"EMS dispatched. Route 1 approach unavailable. Ambulance parked near Arrow Gas. Crew unloading.");
            } else {
                signal(u.car,true);
                TASK_VEHICLE_DRIVE_TO_COORD(u.crew,u.car,u.curb,16.f,0,GET_ENTITY_MODEL(u.car),786468,5.f,0.f);
                u.nextDrive=GetTickCount64()+8000;
            }
            if(u.forecourtRoute)return ZW(L"EMS dispatched. Ambulance approaching Arrow Gas on Route 1.");
            return std::wstring(s.name)+ZW(L" dispatched. Follow the unit marker.");
        } catch(const vh::Missing&) { finish(u); return std::wstring(s.name)+ZW(L" response interface unavailable."); }
    }
    static bool downOnGround(Ped p){
        return IS_PED_DEAD_OR_DYING(p,FALSE) ||
            (vh::runtime.exists(0xA912A57F27C6BAF8ull) && vh::invoke<bool>(0xA912A57F27C6BAF8ull,p)) ||
            (vh::runtime.exists(0xA7E3A4AAB81B1688ull) && vh::invoke<bool>(0xA7E3A4AAB81B1688ull,p));
    }
    static bool lyingDown(Ped patient){
        if(!vh::runtime.exists(0x3893EDB145357016ull) || !vh::runtime.exists(0xCB97E35A7D305AF1ull))return false;
        const auto head=GET_ENTITY_BONE_INDEX_BY_NAME(patient,static_cast<int>(style("skel_head")));
        const auto foot=GET_ENTITY_BONE_INDEX_BY_NAME(patient,static_cast<int>(style("skel_l_foot")));
        if(head<=0 || foot<=0 || head==foot)return false;
        const auto h=GET_WORLD_POSITION_OF_ENTITY_BONE(patient,head),f=GET_WORLD_POSITION_OF_ENTITY_BONE(patient,foot);
        return std::hypot(h.x-f.x,h.y-f.y)>.85f && std::abs(h.z-f.z)<.48f;
    }
    static bool injured(Ped patient) {
        if(!exists(patient) || IS_ENTITY_DEAD(patient) || !IS_PED_HUMAN(patient)) return false;
        const int current=vh::invoke<int>(health,patient),maximum=vh::invoke<int>(maxHealth,patient,FALSE);
        const bool down=downOnGround(patient);
        return maximum>0 && ((current>0 && current<maximum) || (down && vh::runtime.exists(revive)));
    }
    static bool patientAllowed(Ped p,Ped me) {
        if(!exists(p) || !IS_ENTITY_A_PED(p) || serviceCrew(p) || p==pickupPassenger) return false;
        if(p==me) return true;
        if(p==storyPed || IS_PED_A_PLAYER(p)) return false;
        if(!IS_ENTITY_A_MISSION_ENTITY(p)) return true;
        return p==medicalScene.patient || p==incidentPeds[0] || p==incidentPeds[1] || p==suspect || p==trafficStop.driver || p==trafficStop.contact;
    }
    Ped selectPatient(Ped me) const {
        auto candidate=[&](Ped p,float range){return patientAllowed(p,me) && !crewMember(p) &&
            injured(p) && closeTo(me,p,range);};
        constexpr uint64_t playerIndex=0x26A8372BB81C7A4Full;
        if(vh::runtime.exists(playerIndex)) {
            const int player=vh::invoke<int>(playerIndex);
            for(auto native:{0x6637598F5199C222ull,0xF47CF152597E83EEull}) {
                alignas(16) Ped aimed{};
                if(vh::runtime.exists(native) && vh::invoke<bool>(native,player,&aimed) && exists(aimed) && IS_ENTITY_A_PED(aimed))
                    return candidate(aimed,12.f)?aimed:Ped{};
            }
        }
        const auto here=position(me);
        Ped best{}; float nearest=4.5f;
        auto consider=[&](Ped p) {
            if(candidate(p,nearest)) {best=p; nearest=distance(here,position(p));}
        };
        for(auto p:{suspect,incidentPeds[0],incidentPeds[1]}) consider(p);
        constexpr float offsets[]{0.f,2.f,-2.f};
        for(auto dx:offsets) for(auto dy:offsets) {
            alignas(16) Ped nearby{};
            Vector3 probe{here.x+dx,here.y+dy,here.z,0};
            if(GET_CLOSEST_PED(probe,4.5f,TRUE,TRUE,reinterpret_cast<Any>(&nearby),FALSE,FALSE,FALSE,FALSE) && nearby!=me)
                consider(nearby);
        }
        casualty_query::scan(me,here,[&](Entity hit){if(hit!=me && candidate(hit,10.f) &&
                (!best.valid() || distance(here,position(hit))<distance(here,position(best))))best=hit;
            return best.valid();});
        return best;
    }
    static bool footRouteBlocked(Unit& u,float remaining,ULONGLONG now) {
        if(remaining+1.f<u.bestWalk){u.bestWalk=remaining;u.lastFootProgress=now;}
        return now-u.lastFootProgress>=40000;
    }
    static void work(Unit& u,Action action,Ped me) {
        if(action==Action::RequestGround) {
            Ped watch{};
            for(auto p:{incidentPeds[0],incidentPeds[1],trafficStop.driver,suspect}){
                if(!exists(p) || !closeTo(u.crew,p,65.f) || hasCustodyRestraint(p) || IS_PED_DEAD_OR_DYING(p,FALSE) ||
                   !HAS_ENTITY_CLEAR_LOS_TO_ENTITY(u.crew,p,TRUE,FALSE))continue;
                const bool hostile=(vh::runtime.exists(0x32F80E5ECB9E97D7ull) && vh::invoke<bool>(0x32F80E5ECB9E97D7ull,p)) ||
                    (vh::runtime.exists(0x9959D871B7A60E03ull) && (vh::invoke<bool>(0x9959D871B7A60E03ull,p,me) || vh::invoke<bool>(0x9959D871B7A60E03ull,p,u.crew)));
                if(hostile){
                    u.expires=GetTickCount64()+120000;
                    if(!vh::runtime.exists(0x9959D871B7A60E03ull) || !vh::invoke<bool>(0x9959D871B7A60E03ull,u.crew,p))
                        TASK_COMBAT_PED(u.crew,p,0,0,0,0);
                    return;
                }
                if(!watch.valid())watch=p;
            }
            if(closeTo(u.crew,me,6.f)){
                u.expires=GetTickCount64()+120000;
                if(!u.reportedContact){reportUnit(ZW(L"Patrol backup with you."));u.reportedContact=true;}
                if(watch.valid())TASK_TURN_PED_TO_FACE_ENTITY(u.crew,watch,3000,0.f,0.f,0.f);
                else TASK_PAUSE(u.crew,3000);
            }else{
                const auto now=GetTickCount64();const auto d=distance(position(u.crew),position(me));
                if(footRouteBlocked(u,d,now)){
                    reportUnit(ZW(L"Backup officer's foot route is blocked. Move into sight near the patrol vehicle."));
                    u.lastFootProgress=now;
                }
                if(vh::runtime.exists(0xCA847381CFB51BD1ull))
                    vh::invoke<void>(0xCA847381CFB51BD1ull,u.crew,me,Vector3{-2.f,-1.f,0.f,0},2.2f,12000,2.5f,TRUE,FALSE,FALSE,FALSE,FALSE);
                else vh::invoke<void>(approach,u.crew,me,12000,3.f,2.2f);
                u.nextTask=now+8500;
            }
            return;
        }
        if(u.aided) return;
        if(action==Action::RequestFire) {
            if(vh::invoke<int>(fires,u.scene,28.f)<=0) {u.bestWalk=10000.f;u.lastFootProgress=0;return;}
            constexpr uint64_t closestFire=0x80BB7D9E49B9049Aull,walkRelative=0x1FBF2ED19E1C9F48ull;
            alignas(16) Vector3 actual{};
            const bool located=vh::runtime.exists(closestFire) && vh::invoke<bool>(closestFire,&actual,u.scene) &&
                gps::validDestination({actual.x,actual.y,actual.z}) && distance(u.scene,actual)<=28.f;
            const auto target=located?actual:u.scene,crew=position(u.crew);
            const float remaining=distance(crew,target);
            if(remaining>16.f || vh::invoke<int>(fires,crew,18.f)<=0){
                const auto now=GetTickCount64();
                if(footRouteBlocked(u,remaining,now)){
                    finish(u);reportUnit(ZW(L"Fire crew could not reach the active fire on foot. Clear the approach and request Fire again."));return;
                }
                // A fixed point short of the fire lets the officer move during the response.
                auto stop=target;
                const float span=std::hypot(crew.x-target.x,crew.y-target.y);
                if(span>1.f){stop.x+=8.f*(crew.x-target.x)/span;stop.y+=8.f*(crew.y-target.y)/span;}
                auto probe=stop;probe.z+=3.f;
                alignas(16) float height[4]{},normal[4]{};
                const bool grounded=vh::runtime.exists(0x9CE61954D5D63565ull) &&
                    vh::invoke<bool>(0x9CE61954D5D63565ull,probe,height,normal) && normal[2]>.75f &&
                    std::isfinite(height[0]) && std::abs(height[0]-target.z)<3.f;
                if(grounded && vh::runtime.exists(walkRelative)){
                    stop.z=height[0];
                    vh::invoke<void>(walkRelative,u.crew,u.car,GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(u.car,stop),1.8f,16000,0);
                } else if(distance(position(me),target)<=12.f)
                    vh::invoke<void>(approach,u.crew,me,16000,4.f,1.8f);
                u.nextTask=now+10000;return;
            }
            vh::invoke<void>(extinguish,crew,18.f);
            if(vh::invoke<int>(fires,u.scene,28.f)==0){u.aided=true;reportUnit(ZW(L"Fire crew confirms the scene fire is out."));}
            return;
        }
        const auto patient=u.focus;
        if(!patientAllowed(patient,me) || (u.beforeAid<0 && !injured(patient)) || distance(position(patient),u.scene)>25.f) return;
        if(u.medicalAssignment && medicalScene.targetFor(u.medicalAssignment,u.shiftId)!=patient) return;
        if(!closeTo(patient,u.crew,2.1f)) {
            const auto now=GetTickCount64();
            const float range=distance(position(u.crew),position(patient));
            if(footRouteBlocked(u,range,now)){
                finish(u);reportUnit(ZW(L"EMS could not reach the patient on foot. Clear the path and request EMS again."));return;
            }
            vh::invoke<void>(approach,u.crew,patient,16000,1.5f,2.1f);
            u.nextTask=now+10000;return;
        }
        const int previous=vh::invoke<int>(health,patient);
        const bool down=downOnGround(patient) || lyingDown(patient);
        if(u.beforeAid<0){
            u.beforeAid=previous;u.treatedDown=down;
            TASK_TURN_PED_TO_FACE_ENTITY(u.crew,patient,2400,0.f,0.f,0.f);
            u.nextTask=GetTickCount64()+2500;
            reportUnit(ZW(L"Paramedic at the patient. Assessing injuries."));
            return;
        }
        u.treatedDown|=down;
        if(down && GetTickCount64()>=u.nextRevive && vh::runtime.exists(revive)){
            u.nextRevive=GetTickCount64()+12000;
            vh::invoke<void>(revive,patient);
            if(patient!=me && !IS_ENTITY_DEAD(patient) && (patient!=suspect || stage!=Custody::Dragging))
                CLEAR_PED_TASKS(patient,TRUE,FALSE);
        }
        if(!IS_ENTITY_DEAD(patient)) vh::invoke<void>(heal,patient,vh::invoke<int>(maxHealth,patient,FALSE),Entity{},FALSE,FALSE);
        if((vh::invoke<int>(health,patient)>u.beforeAid || (u.treatedDown && previous>0)) && !IS_ENTITY_DEAD(patient) && !downOnGround(patient) && (!u.treatedDown || (IS_PED_ON_FOOT(patient) && !lyingDown(patient)))) {
            u.aided=true;
            if(u.medicalAssignment) medicalScene.confirmTreatment(patient,u.medicalAssignment,u.shiftId,u.beforeAid);
            reportUnit(u.treatedDown?ZW(L"EMS revived the patient. Vital signs confirmed."):ZW(L"EMS treated the patient. Health improvement confirmed."));
        }
    }
    static void departure(Unit& u,Ped me,ULONGLONG now){
        const auto driver=u.driverIsPartner?u.partner:u.crew,other=u.driverIsPartner?u.crew:u.partner;
        if(u.phase==Phase::Departing){
            if(vh::runtime.exists(0xAADF1C2C629B28BFull) && distance(position(u.car),u.departPoint)>=14.f){
                vh::invoke<void>(0xAADF1C2C629B28BFull,u.crew,FALSE);
                vh::invoke<void>(0xAADF1C2C629B28BFull,u.partner,FALSE);
            }
            // Release the actual moving crew to traffic instead of visibly deleting a parked ambulance.
            if(distance(position(u.car),u.departPoint)<14.f)return;
            if(!vh::runtime.exists(0xC9AB631CDA6A22BDull))return;
            u.marker.update("",{},"blip_style_mission");
            for(Ped member:{driver,other}){
                if(vh::runtime.exists(blockAmbientEvents))vh::invoke<void>(blockAmbientEvents,member,FALSE);
                vh::invoke<void>(0xC9AB631CDA6A22BDull,&member);
            }
            SET_VEHICLE_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&u.car));
            u={};reportUnit(ZW(L"EMS departed with both paramedics aboard."));return;
        }
        if(GET_PED_IN_VEHICLE_SEAT(u.car,-1)==driver && GET_PED_IN_VEHICLE_SEAT(u.car,0)==other){
            if(!vh::runtime.exists(0x62CC82FFB7FEBD6Aull))return;
            signal(u.car,false);
            TASK_VEHICLE_DRIVE_WANDER(driver,u.car,13.f,786603,FALSE);
            u.phase=Phase::Departing;u.expires=now+45000;u.departPoint=position(u.car);return;
        }
        if(now<u.nextTask || GET_ENTITY_SPEED(u.car)>1.f || !vh::runtime.exists(0xB92F63573DF1AF55ull))return;
        u.nextTask=now+9000;
        auto board=[&](Ped p,int seat){
            if(!exists(p) || GET_PED_IN_VEHICLE_SEAT(u.car,seat)==p || !IS_VEHICLE_SEAT_FREE(u.car,seat) || p==me)return;
            if(now-u.boardSince>=30000 && closeTo(p,u.car,3.5f))SET_PED_INTO_VEHICLE(p,u.car,seat);
            else vh::invoke<void>(0xB92F63573DF1AF55ull,p,u.car,20000,seat,1.8f,1);
        };
        board(driver,-1);board(other,0);
    }
    void tick(Unit& u,const Spec& s,Ped me,ULONGLONG now) {
        if(s.action==Action::RequestEMS && !u.aided && (u.medicalAssignment!=medicalScene.assignmentFor(u.shiftId) ||
           !exists(u.focus) || IS_ENTITY_DEAD(u.focus))) {
            finish(u); reportUnit(ZW(L"EMS request cleared. The original patient is no longer available.")); return;
        }
        if(!u.markings && u.trimRetries<5 && now>=u.nextTrim && closeTo(me,u.car,180.f)){
            u.nextTrim=now+2500;++u.trimRetries;
            if(::fleet::hasAppearance(u.car))u.markings=serviceTrim(u.car,s.action);
            if(!u.markings && u.trimRetries==5)reportUnit(std::wstring(s.name)+ZW(L" is responding. Vehicle livery could not be confirmed."));
        }
        if(twoPerson(s.action) && (!exists(u.partner) || IS_ENTITY_DEAD(u.partner))){
            finish(u);reportUnit(std::wstring(s.name)+ZW(L" lost part of its crew. Request a replacement."));return;
        }
        if(s.action==Action::RequestEMS && !u.reportedContact && vh::runtime.exists(0xAADF1C2C629B28BFull)){
            vh::invoke<void>(0xAADF1C2C629B28BFull,u.crew,TRUE);
            vh::invoke<void>(0xAADF1C2C629B28BFull,u.partner,TRUE);
            u.reportedContact=true;
        }
        if(twoPerson(s.action) && u.phase==Phase::Working){
            u.contactMarker.update(s.action==Action::RequestEMS?"Paramedic":"Firefighter",position(u.crew),"blip_style_objective",false,nullptr,true);
            // The driver/engineer waits at the parked unit while the marked responder goes to work.
            if(!IS_PED_ON_FOOT(u.partner) && GET_ENTITY_SPEED(u.car)<1.f && now>=u.nextPartnerExit){
                TASK_LEAVE_VEHICLE(u.partner,u.car,0,{},0,0);u.nextPartnerExit=now+4000;
            }
        }
        auto point=position(u.car);
        u.marker.update(s.marker,point,"blip_style_mission",false,nullptr,true);
        if(s.action==Action::RequestAir) {
            if(GET_PED_IN_VEHICLE_SEAT(u.car,-1)!=u.crew) {finish(u);reportUnit(ZW(L"Air support lost the pilot."));return;}
            const auto subject=airTarget(me);
            bool sight=false;
            if(subject!=me && closeTo(u.car,subject,200.f) && point.z-position(subject).z>8.f){
                sight=HAS_ENTITY_CLEAR_LOS_TO_ENTITY(u.crew,subject,TRUE,FALSE);
                if(!sight && !IS_PED_ON_FOOT(subject)){
                    const auto vehicle=GET_VEHICLE_PED_IS_USING(subject,FALSE);
                    sight=exists(vehicle) && GET_PED_IN_VEHICLE_SEAT(vehicle,-1)==subject &&
                        HAS_ENTITY_CLEAR_LOS_TO_ENTITY(u.car,vehicle,TRUE,FALSE);
                }
            }
            const auto target=sight?subject:me;
            if(target!=u.focus || now>=u.nextTask) {
                u.focus=target; u.nextTask=now+8000;
                vh::invoke<void>(chase,u.crew,target,Vector3{0,-22.f,48.f,0});
            }
            const bool overhead=std::hypot(point.x-position(target).x,point.y-position(target).y)<85.f && point.z-position(target).z>10.f;
            if(overhead && u.phase==Phase::EnRoute) {u.phase=Phase::Working;u.expires=now+240000; reportUnit(ZW(L"Air support overhead."));}
            if(sight!=u.visual)reportUnit(sight?ZW(L"Air unit has the suspect in sight."):ZW(L"Air unit lost visual. Returning to the requesting officer."));
            u.visual=sight;
            if(sight){u.lastSighting=now;u.expires=now+240000;}
            const bool blip=sight && !chaseMarkerExpired(target);
            u.contactMarker.update(blip?"Air unit sighting":"",blip?position(target):Vector3{},"blip_style_objective",false,nullptr,true);
            return;
        }
        if(s.action==Action::RequestEMS && u.aided && u.phase==Phase::Working){
            u.phase=Phase::Boarding;u.boardSince=now;u.expires=now+75000;u.nextTask=0;
            u.contactMarker.update("",{},"blip_style_objective");
            reportUnit(ZW(L"EMS clearing. Crew returning to the ambulance."));
        }
        if(u.phase==Phase::Boarding || u.phase==Phase::Departing){departure(u,me,now);return;}
        if(u.phase==Phase::EnRoute) {
            if(GET_PED_IN_VEHICLE_SEAT(u.car,-1)!=u.crew) {finish(u);reportUnit(ZW(L"Ground response lost its driver."));return;}
            if(s.action==Action::RequestGround && !IS_PED_ON_FOOT(me) && vh::runtime.exists(0xA0CFDBFFF0591B48ull)){
                const auto squad=GET_VEHICLE_PED_IS_USING(me,FALSE);
                if(exists(squad) && squad!=u.car && GET_ENTITY_SPEED(squad)>2.f){
                    if(!u.focus.valid() || now>=u.nextDrive){
                        vh::invoke<void>(0xA0CFDBFFF0591B48ull,u.crew,u.car,squad,-1,23.f,786468,12.f);u.nextDrive=now+9000;u.focus=me;
                    }
                    u.scene=position(me);u.expires=now+120000;return;
                }
            }
            if(s.action==Action::RequestGround && u.focus==me){
                float heading=0;u.scene=position(me);u.focus={};
                if(roadPoint(u.scene,u.curb,heading,42.f))TASK_VEHICLE_DRIVE_TO_COORD(u.crew,u.car,u.curb,14.f,0,GET_ENTITY_MODEL(u.car),786468,6.f,0.f);
                u.startDistance=u.nearestScene=distance(point,u.scene);u.lastProgress=0;
            }
            const float sceneRange=distance(point,u.scene);
            u.nearestScene=(std::min)(sceneRange,u.nearestScene);
            // A vehicle following the traffic network can pass parallel to the target curb on a divided road.
            const bool passed=sceneRange<=68.f && std::abs(point.z-u.scene.z)<6.f && u.nearestScene<=60.f &&
                u.startDistance-u.nearestScene>=6.f && sceneRange-u.nearestScene>=.65f;
            const float curbRange=distance(point,u.curb);
            if(curbRange+2.f<u.routeBest || !u.lastProgress){u.routeBest=curbRange;u.lastProgress=now;}
            const bool stalled=now-u.lastProgress>=10000 && GET_ENTITY_SPEED(u.car)<1.f;
            const bool walkable=sceneRange<=55.f && std::abs(point.z-u.scene.z)<5.f;
            const bool enteringDropoff=u.forecourtRoute && curbRange<=26.f && sceneRange<=65.f && std::abs(point.z-u.scene.z)<5.f;
            if(curbRange>14.f && !enteringDropoff && !passed && !(stalled && walkable)){
                if(now>=u.nextDrive && (stalled || sceneRange>u.nearestScene+14.f)){
                    TASK_VEHICLE_DRIVE_TO_COORD(u.crew,u.car,u.curb,14.f,0,GET_ENTITY_MODEL(u.car),786468,6.f,0.f);
                    u.nextDrive=now+8000;
                }
                return;
            }
            u.phase=Phase::Parking;u.nextBrake=0;
            signal(u.car,false);
        }
        if(u.phase==Phase::Parking) {
            const float speed=GET_ENTITY_SPEED(u.car);
            if(speed>1.f) {
                // Decelerate over stopping distance. Never task a crew member to exit a moving vehicle.
                if(now>=u.nextBrake){BRING_VEHICLE_TO_HALT(u.car,std::clamp(speed*1.4f,4.f,28.f),4500,FALSE,FALSE);u.nextBrake=now+2500;}
                return;
            }
            if(!IS_PED_ON_FOOT(u.crew)) {
                if(now>=u.nextTask) {TASK_LEAVE_VEHICLE(u.crew,u.car,0,{},0,0);u.nextTask=now+3500;}
                return;
            }
            u.phase=Phase::Working;u.nextTask=0;u.expires=now+120000;
            reportUnit(s.action==Action::RequestGround?ZW(L"Patrol backup parked. Officer approaching on foot."):std::wstring(s.name)+ZW(L" on scene."));
        }
        if(now>=u.nextTask) {u.nextTask=now+3500;work(u,s.action,me);}
    }
    void update(Ped me,bool duty,unsigned generation) {
        const auto now=GetTickCount64();
        if(duty && now<nextTick) return;
        nextTick=now+500;
        const auto& ambulance=units[2];
        if(duty && exists(me) && ambulance.car.valid() && ambulance.shiftId==generation &&
           (ambulance.phase==Phase::EnRoute || now<ambulance.arrivalToneUntil) && exists(ambulance.car)){
            const bool nativeAudio=vh::runtime.exists(0xC32047AEEAF9E21Bull) && vh::invoke<bool>(0xC32047AEEAF9E21Bull,ambulance.car);
            ambulanceSiren.update(distance(position(ambulance.car),position(me)),!nativeAudio);
        }else ambulanceSiren.stop();
        for(size_t i=0;i<units.size();++i) {
            auto& u=units[i];
            if(!u.car.valid()) continue;
            try {
                if(!duty || generation!=u.shiftId || !exists(me) || !exists(u.car) || IS_ENTITY_DEAD(u.car) ||
                   !exists(u.crew) || IS_PED_DEAD_OR_DYING(u.crew,FALSE) || now>=u.expires) {
                    if(duty && generation==u.shiftId){
                        if(u.phase==Phase::Boarding || u.phase==Phase::Departing)reportUnit(ZW(L"EMS departure blocked. Unit stood down."));
                        else if(types[i].action==Action::RequestGround && u.phase==Phase::Working && !u.reportedContact)
                            reportUnit(ZW(L"Backup officer could not reach you on foot. Unit stood down."));
                        else if(types[i].action==Action::RequestEMS && !u.aided)
                            reportUnit(ZW(L"EMS could not confirm patient recovery."));
                        else reportUnit(std::wstring(types[i].name)+(u.phase==Phase::Working?ZW(L" cleared the scene."):ZW(L" could not reach the scene. Unit stood down.")));
                    }
                    finish(u); continue;
                }
                tick(u,types[i],me,now);
            } catch(const vh::Missing&) {finish(u);reportUnit(std::wstring(types[i].name)+ZW(L" tracking interface unavailable."));}
        }
    }
};
Responders responders;
