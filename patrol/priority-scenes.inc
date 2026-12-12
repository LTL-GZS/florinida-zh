// Runs on the ViceHook script fiber. Only entities created here belong to this call.
#include "medical-scene.inc"
#include "vehicle-pursuit.inc"
#include "shop-bag.inc"
struct PriorityScene {
    const TownCall* call=nullptr;
    unsigned generation=0;
    unsigned assignment=0;
    std::array<Marker,2> markers;
    enum class Result { Pending, Cuffed, Down, Escaped };
    std::array<Result,2> results{};
    Vehicle vehicle{};
    Ped clerk{};
    bool clerkPlaced=false;
    ULONGLONG nextClerkSearch=0;
    StoreAlarm shopAlarm;
    static constexpr uint64_t handbrake=0x3B1668EF6E41AE51ull;
    bool driverWaiting=false,shopContact=false,checkStoreEnclosure=false;
    std::array<ULONGLONG,2> retryFlight{};
    bool started=false,driveIssued=false,combatIssued=false,weaponRequested=false,pistolRequested=false;
    ULONGLONG retry=0,weaponTimeout=0,nextStream=0;
    int pinnedRoom=0;
    // Two suspects followed by the optional store clerk.
    static constexpr uint64_t models[]{0x7a6604249727b63full,0xfd8be3600d59cc8bull,0x70831d2253db2ca9ull};
    std::array<size_t,2> nextModel{{0,1}};
    bool modelsRequested=false;
    static constexpr uint64_t pinRoom=0x4097FE9742C2CC15ull,unpinRoom=0x7EB09FAAF802E5F4ull;
    int storeInterior=0;
    std::array<float,2> storeFloorZ{};
    std::array<bool,2> coveredStoreFloor{};
    std::array<ULONGLONG,2> storeRoomDeadline{};
    bool shopTracked=false,shopStreamReached=false,shopPlacementReached=false;
    std::wstring_view lastShopWait{};
    FlightDrive flight;
    unsigned documentedCombat=0,storePlan=0,runnerMask=0,surrenderMask=0,armedMask=0,shopSightings=0;
    ULONGLONG shopContactSince=0;
    ShopBag loot;
    size_t runnerSlot() const {return storePlan==1?1:0;}
    unsigned talkableShopMask() const {
        if(!started || !call || call->incident!=Incident::StoreAlarm || !shopContact) return 0;
        unsigned mask=0;
        for(unsigned i=0;i<results.size();++i) {
            if(results[i]==Result::Pending && (surrenderMask&(1u<<i)))
                mask|=1u<<i;
        }
        return mask;
    }
    void establishShopContact(Ped me,Vector3 here,Vector3 anchor,ULONGLONG now=GetTickCount64()) {
        if(shopContact)return;
        if(!IS_PED_ON_FOOT(me) || std::hypot(here.x-anchor.x,here.y-anchor.y)>14.f ||
           std::abs(here.z-storeFloorZ[0])>2.5f) {shopSightings=0;shopContactSince=0;return;}
        unsigned available=0,visibleSubjects=0;
        for(unsigned i=0;i<2;++i) {
            const auto ped=incidentPeds[i];
            if(results[i]!=Result::Pending || !exists(ped) || IS_PED_DEAD_OR_DYING(ped,FALSE) || hasCustodyRestraint(ped))continue;
            available|=1u<<i;
            if(closeTo(me,ped,17.f) && IS_ENTITY_ON_SCREEN(ped) && HAS_ENTITY_CLEAR_LOS_TO_ENTITY(me,ped,TRUE,FALSE))
                visibleSubjects|=1u<<i;
        }
        if(!visibleSubjects){shopContactSince=0;return;}
        shopSightings|=visibleSubjects;
        if(!shopContactSince)shopContactSince=now;
        if((available&shopSightings)==available || now-shopContactSince>=1500) {
            shopContact=true;
            reportShop(ZW(L"Officer has visual contact at the 24/7."));
        }
    }
    void reactAtShop(size_t i,Ped me,Ped ped) {
        const unsigned bit=1u<<i;
        if(i==runnerSlot()) {
            constexpr uint64_t fleeing=0xC7E07B7D44331FF4ull;
            const auto now=GetTickCount64();
            const bool sent=(runnerMask&bit)!=0;
            if(sent && (now<retryFlight[i] || !vh::runtime.exists(fleeing) || vh::invoke<bool>(fleeing,ped)))return;
            CLEAR_PED_TASKS(ped,TRUE,FALSE);
            TASK_FLEE_PED(ped,me,0,-1);
            runnerMask|=bit;retryFlight[i]=now+3500;
            if(!sent)reportShop(ZW(L"One robber is running. Track the fleeing suspect."));
            return;
        }
        if((surrenderMask|armedMask)&bit)return;
        CLEAR_PED_TASKS(ped,TRUE,FALSE);
        if(storePlan==2 && !IS_PED_ARMED(ped,4) && HAS_PED_GOT_WEAPON(ped,0x5875b5dcu,0,FALSE) &&
           vh::runtime.exists(0xAB6883F352096D4Dull))vh::invoke<void>(0xAB6883F352096D4Dull,ped,0x5875b5dcu,TRUE,0,FALSE,FALSE,0);
        if(storePlan==2 && IS_PED_ARMED(ped,4)){
            TASK_COMBAT_PED(ped,me,0,0,0,0);armedMask|=bit;
            instruction=ZW(L"One robber running. Armed accomplice at the counter.");
        } else {
            TASK_HANDS_UP(ped,-1,me,-1,0);surrenderMask|=bit;
            instruction=ZW(L"One robber running. The accomplice has surrendered.");
        }
        reportShop(instruction);
    }
    bool driverSurrenders=false,hadVisual=true;
    Vector3 lastSeen{};
    ULONGLONG sightTime=0,streetUpdate=0;
    Hash street=0;
    static unsigned nextPlan(unsigned& previous,unsigned count) {
        static std::mt19937 rng(std::random_device{}());
        if(previous>=count) previous=std::uniform_int_distribution<unsigned>(0,count-1)(rng);
        else previous=(previous+std::uniform_int_distribution<unsigned>(1,count-1)(rng))%count;
        return previous;
    }
    bool visual(Ped me,Ped driver) const {
        return closeTo(me,driver,145.f) && IS_ENTITY_ON_SCREEN(driver) && HAS_ENTITY_CLEAR_LOS_TO_ENTITY(me,driver,TRUE,FALSE);
    }
    void trackDriver(Ped me,Ped driver,ULONGLONG now) {
        bool inSight=IS_ENTITY_ON_SCREEN(driver) && HAS_ENTITY_CLEAR_LOS_TO_ENTITY(me,driver,TRUE,FALSE);
        if(inSight) {
            lastSeen=position(driver); sightTime=now;
            if(!hadVisual) {instruction=ZW(L"Dispatch: visual regained."); report(instruction);}
            alignas(16) uint64_t road=0,crossing=0;
            GET_STREET_NAME_AT_COORD(lastSeen,reinterpret_cast<Any>(&road),reinterpret_cast<Any>(&crossing));
            if(road && street && road!=street && now>=streetUpdate) {
                report(ZW(L"Pursuit update: suspect turned onto another street.")); streetUpdate=now+6000;
            }
            if(road) street=static_cast<Hash>(road);
        } else if(hadVisual) {instruction=ZW(L"Visual lost. Search the last known street."); report(instruction);}
        hadVisual=inSight;
    }
    int nearestMetres=-1,spawnMetres=-1;
    std::optional<Vector3> walked;
    const wchar_t* instruction=ZW(L"Approach the assigned location.");

    void publish(const wchar_t* text,bool finished=false) const {
        std::lock_guard<std::mutex> lock(gate);
        statusId=call->id; statusShift=generation; statusAssignment=assignment; activeStatus={text,started,finished};
        if(started) {
            activeStatus.spawnMetres=spawnMetres;
            activeStatus.nearestMetres=finished?-1:nearestMetres;
            if(call->incident==Incident::Medical) return;
            const int count=call->incident==Incident::StoreAlarm?2:1;
            for(int i=0;i<count;++i) {
                activeStatus.detained+=results[i]==Result::Cuffed;
                activeStatus.outstanding+=results[i]==Result::Pending;
            }
        }
    }
    void finish() {
        medicalScene.finish();
        loot.clear();
        if(driverWaiting && exists(vehicle) && vh::runtime.exists(handbrake)) vh::invoke<void>(handbrake,vehicle,FALSE);
        shopAlarm.stop(); driverWaiting=false; shopContact=false; checkStoreEnclosure=false; retryFlight={};
        releaseModels();documentedCombat=0;
        for(size_t i=0;i<incidentPeds.size();++i) {
            markers[i].update("",{},"blip_style_objective");
            auto& ped=incidentPeds[i];
            if(exists(ped)) {
                if(ped!=suspect && ped!=pickupPassenger && vh::runtime.exists(blockAmbientEvents))
                    vh::invoke<void>(blockAmbientEvents,ped,FALSE);
                if(ped==pickupPassenger) { /* Transport owns the passenger until delivery. */ }
                else if(ped==suspect) releasedWithCustody=ped;
                else {
                    if(!IS_PED_DEAD_OR_DYING(ped,FALSE)) CLEAR_PED_TASKS(ped,TRUE,FALSE);
                    vh::invoke<void>(0xE9D4698BB68E2D07ull,&ped);
                }
            }
            ped={};
        }
        if(exists(clerk)) {
            if(vh::runtime.exists(blockAmbientEvents)) vh::invoke<void>(blockAmbientEvents,clerk,FALSE);
            vh::invoke<void>(0xE9D4698BB68E2D07ull,&clerk);
        }
        clerk={}; clerkPlaced=false; nextClerkSearch=0; releasedFromStop={};
        if(exists(vehicle)) SET_VEHICLE_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&vehicle));
        vehicle={}; started=false; driveIssued=false; combatIssued=false; weaponRequested=false; pistolRequested=false;
        runnerMask=surrenderMask=armedMask=shopSightings=0; shopContactSince=0; flight={}; buffaloLocator={}; hadVisual=true; sightTime=0; street=0; streetUpdate=0;
        if(pinnedRoom) vh::invoke<void>(unpinRoom,pinnedRoom);
        pinnedRoom=0; nextStream=0; retry=0; spawnMetres=-1; walked.reset(); storeInterior=0; results={}; nextModel={0,1};
        shopTracked=shopStreamReached=shopPlacementReached=false; lastShopWait={};
        instruction=ZW(L"Approach the assigned location.");
        std::lock_guard<std::mutex> lock(gate);
        statusId.clear(); activeStatus={};
    }
    bool current() const {
        std::lock_guard<std::mutex> lock(gate);
        return desired.accepted && desired.duty && shift==generation && desired.assignment==assignment && desired.incident==call->id;
    }
    bool spawn(size_t slot,Vector3 spot,float heading) {
        Ped made{};
        // Each slot advances independently if the runtime rejects its preferred model.
        const size_t first=nextModel[slot];
        for(size_t i=0;i<std::size(models);++i) {
            const size_t index=(first+i)%std::size(models);
            if(!vh::invoke<bool>(0x292E82253C0F6216ull,models[index])) continue;
            if(vh::runtime.spawnPed(models[index],spot,heading,&made) && exists(made)) break;
            nextModel[slot]=(index+1)%std::size(models);
            instruction=ZW(L"Suspect model still loading. Dispatch will retry."); return false;
        }
        if(!made.valid()) { instruction=ZW(L"No dispatch suspect model available on this build. Request relief."); return false; }
        // The spawner can return a handle before the actor reaches its requested floor.
        auto landed=[&] {
            auto p=position(made);
            return gps::validDestination({p.x,p.y,p.z}) && distance(p,spot)<=4.f && std::abs(p.z-spot.z)<=1.8f;
        };
        for(unsigned frame=0;frame<12 && current() && exists(made) && !landed();++frame) vh::runtime.wait(0);
        if(!current() || !exists(made) || !landed()) {
            if(exists(made)) vh::invoke<void>(0x066C9A3A33F10EBFull,&made);
            instruction=ZW(L"Suspect placement failed. Dispatch will retry."); return false;
        }
        incidentPeds[slot]=made;
        vh::invoke<void>(0x37B27ED0E86B4B03ull,made,TRUE);
        return current();
    }
    bool safeFloor(Vector3 sample,Vector3& out,int interior) const {
        alignas(16) Vector3 p{};
        if(!vh::invoke<bool>(0x75BE663549E37178ull,sample,TRUE,&p,0) ||
           !gps::validDestination({p.x,p.y,p.z}) || distance(sample,p)>8.f ||
           std::abs(sample.z-p.z)>2.f || GET_INTERIOR_AT_COORDS(p)!=interior) return false;
        out=p; return true;
    }
    // Sample an actual traffic lane beside the shop for its street-level datum.
    // The map height at the store itself can be the roof.
    bool shopStreetLevel(Vector3& anchor) const {
        alignas(16) Vector3 lane{};
        alignas(16) float heading=0;
        constexpr Vector3 probes[]{{},{18,0,0,0},{-18,0,0,0},{0,18,0,0},{0,-18,0,0}};
        for(auto p:probes) {
            if(GET_CLOSEST_VEHICLE_NODE_WITH_HEADING({anchor.x+p.x,anchor.y+p.y,anchor.z,0},reinterpret_cast<Any>(&lane),
               reinterpret_cast<Any>(&heading),1,3.f,FALSE) && gps::validDestination({lane.x,lane.y,lane.z}) &&
               std::hypot(lane.x-anchor.x,lane.y-anchor.y)<=65.f) { anchor.z=lane.z; return true; }
        }
        return false;
    }
    bool shopFloor(Vector3 p,Vector3 anchor,int room) const {
        if(!room || std::abs(p.z-anchor.z)>1.8f) return false;
        p.z+=.6f;
        return GET_INTERIOR_AT_COORDS(p)==room &&
            vh::invoke<int>(0xDE705969AFAB2E5Aull,p)==room &&
            !vh::invoke<bool>(0xAE81DA4D0D6EC694ull,p);
    }
    // Some ground-floor shops stream collision before they publish room IDs.
    // Probe the actual world collision from inside a standing person's space.
    // A ray cast down from above the building would return the roof.
    static bool shopRay(Vector3 from,Vector3 to,Vector3& end,Vector3& normal) {
        constexpr uint64_t cast=0x5CE1AA79C886F927ull,read=0xAEF704E212175383ull;
        if(!vh::runtime.exists(cast) || !vh::runtime.exists(read)) return false;
        const auto handle=vh::invoke<int>(cast,from,to,1,Entity{},7);
        alignas(16) uint64_t hit=0;
        alignas(16) Entity entity{};
        alignas(16) Vector3 at{},surface{};
        if(!handle || vh::invoke<unsigned>(read,handle,&hit,&at,&surface,&entity,FALSE)!=2 ||
           !hit || !gps::validDestination({at.x,at.y,at.z})) return false;
        const float dx=to.x-from.x,dy=to.y-from.y,dz=to.z-from.z;
        const float t=((at.x-from.x)*dx+(at.y-from.y)*dy+(at.z-from.z)*dz)/(dx*dx+dy*dy+dz*dz);
        if(!(t>=0.f && t<=1.f) || distance(at,{from.x+t*dx,from.y+t*dy,from.z+t*dz,0})>.2f) return false;
        end=at;normal=surface;return true;
    }
    enum class ShopProbe { NoFloor, NoCeiling, OpenSides, Enclosed };
    static ShopProbe coveredAisle(Vector3 sample,Vector3& floor) {
        const Vector3 from{sample.x,sample.y,sample.z+1.65f,0};
        Vector3 ceiling{},normal{};
        if(!shopRay(from,{sample.x,sample.y,sample.z-1.7f,0},floor,normal) ||
           normal.z<.65f || std::abs(floor.z-sample.z)>1.5f) return ShopProbe::NoFloor;
        if(!shopRay(from,{sample.x,sample.y,sample.z+10.f,0},ceiling,normal)) return ShopProbe::NoCeiling;
        const float height=ceiling.z-floor.z;
        if(normal.z>=-.5f || height<2.f || height>9.f) return ShopProbe::NoCeiling;
        // A roof over the pavement also passes the vertical rays. Require side walls
        // around the standing space, allowing one side to face an open shop door.
        constexpr Vector3 sides[]{{1,0,0,0},{-1,0,0,0},{0,1,0,0},{0,-1,0,0}};
        int walls=0;
        for(auto side:sides) {
            Vector3 wall{};
            if(shopRay(from,{from.x+side.x*14.f,from.y+side.y*14.f,from.z,0},wall,normal) &&
               distance(from,wall)>.65f && std::abs(normal.z)<.35f && normal.x*side.x+normal.y*side.y<-.4f)
                ++walls;
        }
        return walls>=3?ShopProbe::Enclosed:ShopProbe::OpenSides;
    }
    static constexpr Vector3 arrowForecourt{-2143.64f,-5226.41f,3.51f,0};
    bool clearRoad(Vector3 anchor,Vector3 here,Vector3& road,float& heading,bool requireRoad=false) const {
        constexpr Vector3 probes[]{{},{12.f,0,0,0},{-12.f,0,0,0},{0,12.f,0,0},{0,-12.f,0,0},
                                   {24.f,0,0,0},{-24.f,0,0,0},{0,24.f,0,0},{0,-24.f,0,0}};
        for(auto offset:probes) {
            Vector3 sample{anchor.x+offset.x,anchor.y+offset.y,anchor.z,0};
            if(GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(sample,reinterpret_cast<Any>(&road),reinterpret_cast<Any>(&heading),1,3.f,FALSE) &&
               gps::validDestination({road.x,road.y,road.z}) && std::hypot(anchor.x-road.x,anchor.y-road.y)<=45.f &&
               distance(here,road)>=4.f && !exists(GET_CLOSEST_VEHICLE(road,3.5f,0,70)) &&
               (!requireRoad || vh::invoke<bool>(0x03AC94F6EDA40B54ull,road,Vehicle{}))) return true;
        }
        return false;
    }
    void streamModels(uint64_t operation) const {
        auto apply=[operation](uint64_t key) {
            if(operation==FleetModel::request) vh::invoke<void>(operation,key,FALSE);
            else vh::invoke<void>(operation,key);
        };
        for(auto model:models) {
            if(vh::invoke<bool>(0x292E82253C0F6216ull,model)) apply(model);
        }
        if(call->incident==Incident::Pursuit) apply(::fleet::marked[2].model);
    }
    void releaseModels() {
        if(!modelsRequested) return;
        streamModels(FleetModel::release);
        modelsRequested=false;
    }
    void streamScene(Vector3 anchor) {
        if(!modelsRequested && vh::runtime.exists(FleetModel::request) && vh::runtime.exists(FleetModel::release)) {
            streamModels(FleetModel::request);
            modelsRequested=true;
        }
        requestSceneCollision(anchor);
        if(call->incident!=Incident::StoreAlarm || pinnedRoom || !vh::runtime.exists(pinRoom) || !vh::runtime.exists(unpinRoom)) return;
        for(float x:storeOffsets) for(float y:storeOffsets) {
            auto room=GET_INTERIOR_AT_COORDS({anchor.x+x,anchor.y+y,anchor.z+1.f,0});
            if(!room) room=GET_INTERIOR_AT_COORDS({anchor.x+x,anchor.y+y,anchor.z,0});
            if(room) { vh::invoke<void>(pinRoom,room); pinnedRoom=room; return; }
        }
    }
    // Search the store's loaded floor from the dispatch point, even with the officer outside.
    static constexpr float storeOffsets[]{0.f,3.f,-3.f,6.f,-6.f,9.f,-9.f};
    bool storeFloor(Vector3 anchor,Vector3 here,size_t slot,Vector3& spot,
                    bool (*floorAt)(gps::Position,float&)=gps::collisionFloor) {
        for(float dx:storeOffsets) for(float dy:storeOffsets) {
            Vector3 sample{anchor.x+dx,anchor.y+dy,anchor.z,0};
            // A point at floor level can resolve to the exterior. Query inside the room volume.
            Vector3 upper=sample; upper.z+=1.f;
            auto room=GET_INTERIOR_AT_COORDS(upper);
            if(!room) room=GET_INTERIOR_AT_COORDS(sample);
            if(!room || (storeInterior && room!=storeInterior)) continue;
            if(!safeFloor(sample,spot,room)) {
                // An interior may have collision before its pedestrian navigation returns a point.
                // Reject terrain-only guesses, roofs, and surfaces outside the actual room.
                float floorZ=0;
                if(!floorAt({sample.x,sample.y,sample.z+1.8f},floorZ) || std::abs(sample.z-floorZ)>1.8f) continue;
                upper.z=floorZ+.8f;
                if(GET_INTERIOR_AT_COORDS(upper)!=room) continue;
                spot={sample.x,sample.y,floorZ,0};
            }
            if(!shopFloor(spot,anchor,room) || distance(here,spot)<1.6f ||
               (slot && distance(position(incidentPeds[0]),spot)<2.f)) continue;
            Vector3 physical{};
            if(checkStoreEnclosure && coveredAisle(spot,physical)!=ShopProbe::Enclosed) continue;
            storeInterior=room; coveredStoreFloor[slot]=false; return true;
        }
        // Limit the enclosed-space fallback to the measured 24/7 shop pin.
        constexpr float nearPin[]{0.f,2.6f,-2.6f};
        ShopProbe best=ShopProbe::NoFloor;
        for(float dx:nearPin) for(float dy:nearPin) {
            const auto probe=coveredAisle({anchor.x+dx,anchor.y+dy,anchor.z,0},spot);
            if(probe>best) best=probe;
            if(probe!=ShopProbe::Enclosed || distance(here,spot)<1.6f ||
               (slot && distance(position(incidentPeds[0]),spot)<2.f)) continue;
            coveredStoreFloor[slot]=true;
            return true;
        }
        switch(best) {
            case ShopProbe::NoFloor: instruction=ZW(L"Waiting for a confirmed shop floor or street-level floor collision."); break;
            case ShopProbe::NoCeiling: instruction=ZW(L"Ground found. Waiting for a confirmed shop interior or ceiling."); break;
            case ShopProbe::OpenSides: instruction=ZW(L"Covered outdoor space found. Waiting for shop walls or an interior."); break;
            case ShopProbe::Enclosed: instruction=ZW(L"Shop floor located. Waiting for room to place both suspects."); break;
        }
        return false;
    }
    bool tryStoreClerk(Ped me,Vector3 here,Vector3 anchor) {
        const auto now=GetTickCount64();
        if(clerkPlaced || now<nextClerkSearch || std::hypot(here.x-anchor.x,here.y-anchor.y)>16.f ||
           !IS_PED_ON_FOOT(me) || !vh::runtime.spawnPed) return false;
        nextClerkSearch=now+1500;
        // Use the suspects' confirmed ground level, including after streaming has finished.
        anchor.z=storeFloorZ[0];
        const int room=GET_INTERIOR_FROM_ENTITY(me);
        Vector3 floor{};
        if(room) {
            if((storeInterior && storeInterior!=room) || !shopFloor(here,anchor,room)) return false;
        } else if(storeInterior || !coveredStoreFloor[0] || !coveredStoreFloor[1] ||
                  std::abs(here.z-anchor.z)>1.8f || coveredAisle(here,floor)!=ShopProbe::Enclosed) return false;
        constexpr Vector3 offsets[]{{0,2.f,0,0},{2.f,1.f,0,0},{-2.f,1.f,0,0}};
        for(auto offset:offsets) {
            auto sample=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(me,offset);
            Vector3 spot{};
            if(room) {
                if(!safeFloor(sample,spot,room) || !shopFloor(spot,anchor,room)) continue;
            } else if(coveredAisle(sample,spot)!=ShopProbe::Enclosed || std::abs(spot.z-anchor.z)>1.8f) continue;
            if(distance(spot,here)<1.5f || std::any_of(incidentPeds.begin(),incidentPeds.end(),
                [&](Ped ped){return exists(ped) && distance(spot,position(ped))<1.5f;})) continue;
            Ped made{};
            if(!vh::runtime.spawnPed(models[2],spot,GET_ENTITY_HEADING(me),&made) || !exists(made)) return false;
            if(!current() || (room && GET_INTERIOR_FROM_ENTITY(made)!=room)) {
                vh::invoke<void>(0x066C9A3A33F10EBFull,&made); return false;
            }
            clerk=made; clerkPlaced=true;
            vh::invoke<void>(0x37B27ED0E86B4B03ull,clerk,TRUE);
            if(vh::runtime.exists(blockAmbientEvents)) vh::invoke<void>(blockAmbientEvents,clerk,TRUE);
            if(exists(incidentPeds[0])) TASK_HANDS_UP(clerk,10000,incidentPeds[0],-1,0);
            return true;
        }
        return false;
    }
    void setup(Ped me,Vector3 here,Vector3 anchor) {
        if(!vh::runtime.spawnPed) { instruction=ZW(L"Ped spawning unavailable on this build. Request relief."); return; }
        if(call->incident==Incident::Medical) {
            for(auto id:{MedicalScene::readHealth,MedicalScene::readMaximum,MedicalScene::setHealth})
                if(!vh::runtime.exists(id)) {instruction=ZW(L"Patient health interface unavailable on this build. Request relief."); return;}
            if(!exists(medicalScene.patient)) {
                Vector3 spot=arrowForecourt;
                auto clear=[&](Vector3 p){return distance(here,p)>1.6f && !exists(GET_CLOSEST_VEHICLE(p,2.5f,0,70));};
                if(!clear(spot)) {
                    bool found=false;
                    constexpr Vector3 offsets[]{{4,0,0,0},{-4,0,0,0},{0,4,0,0},{0,-4,0,0}};
                    for(auto offset:offsets) {
                        Vector3 sample{arrowForecourt.x+offset.x,arrowForecourt.y+offset.y,arrowForecourt.z,0};
                        if(safeFloor(sample,spot,0) && std::abs(spot.z-arrowForecourt.z)<1.5f && clear(spot)) {found=true;break;}
                    }
                    if(!found) {instruction=ZW(L"Forecourt blocked. Waiting for clear space for the patient.");return;}
                }
                if(!spawn(0,spot,0.f)) {instruction=ZW(L"Patient placement unconfirmed. Dispatch will retry.");return;}
                // Move the verified handle out of the suspect list before any other patrol work.
                medicalScene.patient=std::exchange(incidentPeds[0],Ped{});
            }
            if(!medicalScene.prepare(assignment,generation)) {
                instruction=ZW(L"Could not confirm a living injured patient. Request relief or retry.");return;
            }
            started=true;instruction=ZW(L"Patient located on the forecourt. Approach and request EMS.");
            report(instruction);return;
        }
        if(call->incident==Incident::StoreAlarm) {
            const int inside=GET_INTERIOR_FROM_ENTITY(me);
            const bool officerInStore=inside && IS_PED_ON_FOOT(me) && std::hypot(here.x-anchor.x,here.y-anchor.y)<=20.f &&
                shopFloor(here,anchor,inside) && (!storeInterior || storeInterior==inside);
            if(officerInStore) { storeInterior=inside; checkStoreEnclosure=false; }
            for(size_t i=0;i<2;++i) {
                auto& ped=incidentPeds[i];
                if(!exists(ped)) {
                    auto sample=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(me,{i?2.f:-2.f,4.f,0,0});
                    Vector3 spot{};
                    const bool nearOfficer=officerInStore && safeFloor(sample,spot,inside) &&
                        shopFloor(spot,anchor,inside) && distance(here,spot)>=1.5f &&
                        (!i || distance(position(incidentPeds[0]),spot)>=1.6f);
                    if(nearOfficer) coveredStoreFloor[i]=false;
                    if(!nearOfficer && !storeFloor(anchor,here,i,spot)) return;
                    if(!spawn(i,spot,GET_ENTITY_HEADING(me))) return;
                    storeFloorZ[i]=spot.z;
                    storeRoomDeadline[i]=GetTickCount64()+3000;
                }
                const bool onFloor=std::abs(position(ped).z-storeFloorZ[i])<=1.5f;
                const auto room=GET_INTERIOR_FROM_ENTITY(ped);
                if(onFloor && !coveredStoreFloor[i] && !room && GetTickCount64()<storeRoomDeadline[i]) {
                    instruction=ZW(L"Waiting for the 24/7 interior to finish loading."); return;
                }
                if(!onFloor || (!coveredStoreFloor[i] && room!=storeInterior)) {
                    vh::invoke<void>(0x066C9A3A33F10EBFull,&ped);
                    ped={};
                    instruction=ZW(L"Store interior still loading. Dispatch will retry."); return;
                }
                constexpr uint64_t isVisible=0x805BFB3500369134ull;
                if(vh::runtime.exists(isVisible) && !vh::invoke<bool>(isVisible,ped)) {
                    vh::invoke<void>(0x37B27ED0E86B4B03ull,ped,TRUE);
                    instruction=ZW(L"Waiting for a store suspect to become visible."); return;
                }
                if(storeRoomDeadline[i]) {
                    if(vh::runtime.exists(blockAmbientEvents)) vh::invoke<void>(blockAmbientEvents,ped,TRUE);
                    vh::invoke<void>(0x126CE6A66E641EC1ull,ped,INT_MAX);
                    storeRoomDeadline[i]=0;
                }
            }
            started=true;
            static unsigned previousStore=3;
            storePlan=nextPlan(previousStore,3);
            const auto runner=incidentPeds[runnerSlot()];
            const auto accomplice=incidentPeds[1-runnerSlot()];
            TASK_TURN_PED_TO_FACE_ENTITY(accomplice,runner,2500,0.f,0.f,0.f);
            if(storePlan==2 && !IS_PED_ARMED(accomplice,4))gps::queueWeapon(accomplice,0x5875b5dcu,24);
            loot.give(runner);
            if(!current()){loot.clear();return;}
            const bool witness=tryStoreClerk(me,here,anchor);
            instruction=witness?ZW(L"The clerk is at the counter. Locate both robbers."):ZW(L"Two robbers inside. Approach the shop entrance on foot.");
            reportShop(instruction);
            return;
        }
        if(call->incident==Incident::Pursuit) {
            if(!vh::runtime.spawn) { instruction=ZW(L"Vehicle spawner unavailable. Request relief."); return; }
            alignas(16) Vector3 road{};
            alignas(16) float heading=0;
            if(!exists(vehicle)) {
                if(std::hypot(anchor.x-arrowForecourt.x,anchor.y-arrowForecourt.y)<25.f) anchor.z=arrowForecourt.z;
                if(!clearRoad(anchor,here,road,heading,true)) {
                    if(std::hypot(anchor.x-arrowForecourt.x,anchor.y-arrowForecourt.y)>=25.f ||
                       distance(here,arrowForecourt)<5.f || exists(GET_CLOSEST_VEHICLE(arrowForecourt,4.5f,0,70))) {
                        instruction=ZW(L"Waiting for space on Route 1 or the Arrow Gas forecourt."); return;
                    }
                    road=arrowForecourt; heading=GET_ENTITY_HEADING(me);
                }
                if(!vh::runtime.spawn(::fleet::marked[2].model,road,heading,&vehicle) || !exists(vehicle)) {
                    instruction=ZW(L"Suspect vehicle still loading. Dispatch will retry."); return;
                }
                if(!current()) return;
                auto onRoad=[&] {
                    const auto point=position(vehicle);
                    return gps::validDestination({point.x,point.y,point.z}) &&
                           distance(point,road)<=7.f && std::abs(point.z-road.z)<=2.5f;
                };
                for(int frame=0;frame<12 && exists(vehicle) && current() && !onRoad();++frame) vh::runtime.wait(0);
                if(!current()) return;
                if(!exists(vehicle) || !onRoad()) {
                    if(exists(vehicle)) vh::invoke<void>(0x73B58F071DF56F62ull,&vehicle);
                    vehicle={};
                    instruction=ZW(L"Suspect vehicle missed the road. Dispatch will retry."); return;
                }
                vh::invoke<void>(0x37B27ED0E86B4B03ull,vehicle,TRUE);
            }
            if(!exists(incidentPeds[0])) {
                const auto side=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(vehicle,{-2.f,0,0,0});
                if(!spawn(0,side,GET_ENTITY_HEADING(vehicle))) return;
            }
            auto driver=incidentPeds[0];
            if(GET_PED_IN_VEHICLE_SEAT(vehicle,-1)!=driver) {
                if(!IS_VEHICLE_SEAT_FREE(vehicle,-1)) { instruction=ZW(L"Suspect vehicle occupied. Request relief."); return; }
                SET_PED_INTO_VEHICLE(driver,vehicle,-1);
                if(GET_PED_IN_VEHICLE_SEAT(vehicle,-1)!=driver) {
                    instruction=ZW(L"Waiting for the suspect to take the driver's seat."); return;
                }
            }
            if(vh::runtime.exists(blockAmbientEvents)) vh::invoke<void>(blockAmbientEvents,driver,TRUE);
            if(vh::runtime.exists(handbrake)) vh::invoke<void>(handbrake,vehicle,TRUE);
            static unsigned previousDriver=2;
            driverSurrenders=nextPlan(previousDriver,2)==0;
            sightTime=GetTickCount64(); lastSeen=position(driver);
            driverWaiting=true; started=true;
            instruction=ZW(L"Occupied stolen Buffalo located. Approach the vehicle marker.");
            report(instruction);
            return;
        }
        Vector3 spot{};
        auto clearSpot=[&](Vector3 p) {
            return distance(here,p)>=3.f && !exists(GET_CLOSEST_VEHICLE(p,2.5f,0,70));
        };
        bool found=false;
        constexpr Vector3 offsets[]{{},{7,0,0,0},{-7,0,0,0},{0,7,0,0},{0,-7,0,0}};
        {
            // Sampled at ground level during the Arrow Gas playtest, independent of the canopy waypoint height.
            constexpr auto forecourt=arrowForecourt;
            if(std::hypot(anchor.x-forecourt.x,anchor.y-forecourt.y)<25.f) {
                if(clearSpot(forecourt)) { spot=forecourt; found=true; }
                else for(auto offset:offsets) {
                    Vector3 nearby{forecourt.x+offset.x,forecourt.y+offset.y,0,0};
                    if(gps::destinationHeight({nearby.x,nearby.y},nearby.z)==gps::Result::Set &&
                       std::abs(nearby.z-forecourt.z)<1.5f && clearSpot(nearby) && !GET_INTERIOR_AT_COORDS(nearby)) {
                        spot=nearby; found=true; break;
                    }
                }
            }
        }
        if(!found) for(auto offset:offsets) {
            Vector3 sample{anchor.x+offset.x,anchor.y+offset.y,anchor.z,0};
            if(safeFloor(sample,spot,0) && clearSpot(spot)) {found=true;break;}
        }
        if(!found) {
            alignas(16) Vector3 road{};
            alignas(16) float heading=0;
            if(clearRoad(anchor,here,road,heading) && !GET_INTERIOR_AT_COORDS(road)) {
                spot=road;
                found=true;
            }
        }
        if(!found) {
            if(distance(here,anchor)>20.f || !IS_PED_ON_FOOT(me) || GET_INTERIOR_FROM_ENTITY(me) ||
               !gps::validDestination({here.x,here.y,here.z})) {
                walked.reset();
                instruction=ZW(L"Walk onto the forecourt near the call marker."); return;
            }
            if(!walked || distance(*walked,here)>16.f || std::abs(walked->z-here.z)>2.f) walked=here;
            spot=*walked;
            if(!clearSpot(spot)) {
                if(distance(here,spot)>=3.f) walked=here;
                instruction=ZW(L"Walk a few metres across the forecourt, clear of parked cars."); return;
            }
        }
        if(!exists(incidentPeds[0]) && !spawn(0,spot,GET_ENTITY_HEADING(me))) return;
        started=true;
        instruction=ZW(L"Gunman located on the forecourt.");
        report(instruction);
    }
    void shopWait() {
        if(lastShopWait!=instruction) { reportShop(instruction); lastShopWait=instruction; }
    }
    void update(const Dispatch& job,unsigned shiftId,Ped me) {
        const auto* next=job.duty && job.accepted?townStopById(job.incident):nullptr;
        if(next && next->incident==Incident::Report) next=nullptr;
        if(next!=call || generation!=shiftId || assignment!=job.assignment) {
            finish(); call=next; generation=shiftId; assignment=job.assignment;
            if(call && call->incident==Incident::StoreAlarm) {
                wchar_t where[120];
                swprintf_s(where,ZW(L"Assignment %u, tracking shop at X %.1f, Y %.1f."),assignment,job.point.x,job.point.y);
                reportShop(where);
            }
        }
        if(!call || !exists(me) || IS_PED_DEAD_OR_DYING(me,FALSE)) {shopAlarm.stop(); return;}
        const auto here=position(me);
        Vector3 origin{job.point.x,job.point.y,here.z,0};
        if(call->incident==Incident::StoreAlarm)
            shopAlarm.update(std::hypot(origin.x-here.x,origin.y-here.y),
                             results[0]==Result::Pending || results[1]==Result::Pending);
        if(!started) {
            const auto range=std::hypot(here.x-origin.x,here.y-origin.y);
            const auto now=GetTickCount64();
            if(call->incident==Incident::StoreAlarm && std::isfinite(range)) {
                const auto metres=std::to_wstring(std::lround(range))+ZW(L" m from shop.");
                if(!shopTracked) { reportShop(ZW(L"First officer position: ")+metres); shopTracked=true; }
                if(range<=sceneStreamingRadius && !shopStreamReached) {
                    reportShop(ZW(L"Entered 175 m streaming radius at ")+metres); shopStreamReached=true;
                }
                if(range<=suspectSpawnRadius && !shopPlacementReached) {
                    reportShop(ZW(L"Entered 100 m suspect placement radius at ")+metres); shopPlacementReached=true;
                }
            }
            const bool stream=range<=sceneStreamingRadius && now>=nextStream;
            const bool place=range<=suspectSpawnRadius && now>=retry;
            if(stream || place) {
                origin=sceneAnchor(job.point,here.z);
                checkStoreEnclosure=false;
                if(call->incident==Incident::StoreAlarm && !shopStreetLevel(origin)) {
                    // A map pin may report the roof while local roads are still streaming.
                    // Use the officer's elevation only as the seed for actual floor/room collision tests.
                    if(place && std::isfinite(here.z)) { origin.z=here.z; checkStoreEnclosure=true; }
                    else {
                        requestSceneCollision(origin); nextStream=now+1000; retry=now+500;
                        const auto waiting=ZW(L"Waiting for street-level collision at the 24/7.");
                        instruction=waiting; shopWait(); publish(instruction); return;
                    }
                }
            }
            if(stream) { streamScene(origin); nextStream=now+1000; }
            if(place) {
                retry=now+500;
                const std::wstring_view before=instruction;
                setup(me,here,origin);
                if(started) {
                    if(call->incident!=Incident::StoreAlarm || clerkPlaced) releaseModels();
                    const auto officerPos=position(me);
                    spawnMetres=static_cast<int>(std::lround(std::hypot(officerPos.x-origin.x,officerPos.y-origin.y)));
                }
                if(!started) {
                    if(call->incident==Incident::StoreAlarm) shopWait();
                    else if(before!=instruction) report(instruction);
                }
            }
        }
        if(!started) { publish(instruction); return; }
        if(!current()) return;
        if(call->incident==Incident::StoreAlarm && tryStoreClerk(me,here,origin)) {
            releaseModels();
            reportShop(ZW(L"The clerk is inside the store. Approach to ask about the alarm."));
        }
        if(call->incident==Incident::StoreAlarm)establishShopContact(me,here,origin);
        if(call->incident==Incident::Medical) {
            instruction=medicalScene.assess();
            const bool complete=medicalScene.outcome!=MedicalScene::Outcome::Waiting;
            nearestMetres=-1;
            if(!complete) {
                const auto p=position(medicalScene.patient);
                const auto metres=distance(here,p);
                if(std::isfinite(metres) && metres<100000.f) nearestMetres=static_cast<int>(std::lround(metres));
                markers[0].update("Medical patient",p,"blip_style_objective",false,nullptr,true);
            } else markers[0].update("",{},"blip_style_objective");
            publish(instruction,complete);return;
        }
        const size_t count=call->incident==Incident::StoreAlarm?2:1;
        bool finished=true;
        nearestMetres=-1;
        for(size_t i=0;i<count;++i) {
            const auto ped=incidentPeds[i];
            auto& result=results[i];
            if(releasedFromStop[i]) {
                releasedFromStop[i]=false; result=Result::Pending; runnerMask&=~(1u<<i);surrenderMask&=~(1u<<i);armedMask&=~(1u<<i);
            }
            // A wounded actor may recover, be cuffed and enter transport after first being reported down.
            if(result==Result::Down && hasCustodyRestraint(ped)) result=Result::Cuffed;
            if(result==Result::Pending) {
                if(!exists(ped)) result=Result::Escaped;
                else if(hasCustodyRestraint(ped)) result=Result::Cuffed;
                else if(IS_PED_DEAD_OR_DYING(ped,FALSE)) result=Result::Down;
                else if(call->incident==Incident::Pursuit) {
                    if(driverWaiting) { lastSeen=position(ped); sightTime=GetTickCount64(); }
                    else {
                        trackDriver(me,ped,GetTickCount64());
                        if(!hadVisual && GetTickCount64()-sightTime>=30000) result=Result::Escaped;
                    }
                } else if(!closeTo(me,ped,165.f)) result=Result::Escaped;
            }
            if(result!=Result::Pending) {
                if(call->incident==Incident::StoreAlarm && i==runnerSlot())loot.clear();
                markers[i].update("",{},"blip_style_objective");continue;
            }
            finished=false;
            const auto trackedPoint=call->incident==Incident::Pursuit?lastSeen:position(ped);
            auto range=distance(here,trackedPoint);
            if(std::isfinite(range) && range<100000.f) {
                const int metres=static_cast<int>(std::lround(range));
                if(nearestMetres<0 || metres<nearestMetres) nearestMetres=metres;
            }
            if(call->incident==Incident::Pursuit && buffaloLocator.expired(ped,GetTickCount64()))
                markers[i].update("",{},"blip_style_objective");
            else markers[i].update(call->incident==Incident::Shooting?"Gunman":call->incident==Incident::Pursuit?(driverWaiting?"Stolen Buffalo":hadVisual?"Fleeing driver":"Driver last seen"):i?"Store suspect 2":"Store suspect 1",
                              trackedPoint,"blip_style_objective",false,nullptr,true);
            if(ped==suspect) continue;
            if(!(documentedCombat&(1u<<i)) && (call->incident==Incident::StoreAlarm || call->incident==Incident::Shooting) &&
               IS_PED_ARMED(ped,4) && vh::runtime.exists(0x9959D871B7A60E03ull) && vh::invoke<bool>(0x9959D871B7A60E03ull,ped,me) &&
               visual(me,ped)){
                witnessed(ped,(1u<<6)|(call->incident==Incident::StoreAlarm?(1u<<5):0u));
                documentedCombat|=1u<<i;
            }
            if(call->incident==Incident::StoreAlarm && shopContact)reactAtShop(i,me,ped);
            if(call->incident==Incident::Pursuit && driverWaiting && range<=45.f) {
                driverWaiting=false; driveIssued=true; buffaloLocator.start(ped,GetTickCount64());
                if(exists(vehicle) && GET_PED_IN_VEHICLE_SEAT(vehicle,-1)==ped) {
                    flight.start(ped,vehicle,me,GetTickCount64(),(1u<<3)|(1u<<4));
                    instruction=ZW(L"Buffalo fleeing! Keep the driver in sight.");
                    report(instruction);
                } else if(exists(vehicle) && vh::runtime.exists(handbrake)) vh::invoke<void>(handbrake,vehicle,FALSE);
            }
            if(call->incident==Incident::Pursuit && driveIssued && exists(vehicle) && GET_PED_IN_VEHICLE_SEAT(vehicle,-1)==ped)
                flight.update(ped,vehicle,GetTickCount64());
            if(call->incident==Incident::Pursuit && driveIssued &&
               (!exists(vehicle) || GET_PED_IN_VEHICLE_SEAT(vehicle,-1)!=ped) && IS_PED_ON_FOOT(ped)) {
                driveIssued=false;
                if(driverSurrenders) {TASK_HANDS_UP(ped,-1,me,-1,0); instruction=ZW(L"Driver is surrendering. Approach to cuff.");}
                else {TASK_FLEE_PED(ped,me,0,-1); instruction=ZW(L"Driver is running. Follow on foot.");}
                if(hadVisual) report(instruction);
                else instruction=ZW(L"Visual lost. Search the last known street.");
            }
            if(call->incident==Incident::Shooting && !combatIssued) {
                if(!weaponRequested) {
                    weaponRequested=true; weaponTimeout=GetTickCount64()+4000;
                    _GIVE_WEAPON_COLLECTION_TO_PED(ped,style("LOADOUT_CHEAT_BASIC_WEAPONS"),style("loadout"));
                }
                if(!IS_PED_ARMED(ped,4)) {
                    bool hasFirearm=false;
                    for(unsigned item:{0x5875b5dcu,0xf238661cu,0x298d4e30u}) {
                        if(HAS_PED_GOT_WEAPON(ped,item,0,FALSE)) {
                            hasFirearm=true;
                            vh::invoke<void>(0xAB6883F352096D4Dull,ped,item,TRUE,0,FALSE,FALSE,0); break;
                        }
                    }
                    // Some civilian inventories receive no firearm from the generic loadout.
                    // Submit the same guarded inventory transaction used by the armory once.
                    if(!hasFirearm && !pistolRequested && GetTickCount64()>=weaponTimeout) {
                        pistolRequested=true;
                        if(gps::queueWeapon(ped,0x5875b5dcu,24)) weaponTimeout=GetTickCount64()+3000;
                    }
                }
                if(IS_PED_ARMED(ped,4)) {
                    TASK_COMBAT_PED(ped,me,0,0,0,0); combatIssued=true;
                    instruction=ZW(L"Armed suspect engaging. Resolve the encounter.");
                    report(instruction);
                } else if(GetTickCount64()>=weaponTimeout) {
                    TASK_HANDS_UP(ped,-1,me,-1,0); combatIssued=true;
                    instruction=ZW(L"Weapon issue unconfirmed. Suspect is surrendering.");
                }
            }
        }
        if(!finished) {
            if(count==2 && (results[0]==Result::Cuffed || results[1]==Result::Cuffed))
                instruction=ZW(L"One detained. Account for the remaining suspect.");
            publish(instruction); return;
        }
        bool down=false,escaped=false;
        for(size_t i=0;i<count;++i) { down|=results[i]==Result::Down; escaped|=results[i]==Result::Escaped; }
        if(count==1) publish(escaped?ZW(L"Suspect escaped. Dispatch issued a lookout."):down?ZW(L"Suspect down. Dispatch notified."):ZW(L"Suspect in custody."),true);
        else if(results[0]==results[1]) publish(escaped?ZW(L"Both robbers escaped. Lookout issued."):down?ZW(L"Both robbers down. Dispatch notified."):ZW(L"Both robbers in custody."),true);
        else publish(down && escaped?ZW(L"One robber down. One escaped."):down?ZW(L"One robber in custody. One down."):ZW(L"One robber in custody. One escaped."),true);
    }
};
