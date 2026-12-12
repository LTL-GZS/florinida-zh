#include "patrol.hpp"
#include "callouts.hpp"
#include "patrol/natives.hpp"
#include "patrol/casualty-query.hpp"
#include "patrol/fleet.hpp"
#include "mdt.hpp"
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <deque>
#include <mutex>
#include <optional>
#include <random>
#include <utility>
#include "patrol/store-alarm.hpp"
#include "patrol/prompt-label.hpp"
#include "i18n/zh.hpp"

namespace patrol {
using namespace api;
namespace {
struct Dispatch { bool duty=false; std::string incident; gps::Point point{}; bool accepted=false; unsigned assignment=0; bool onScene=false; };
struct Request { Action action; uint64_t key; unsigned shift; Ped target{}; bool aimed=false; Vehicle doorCar{}; BookingForm form{}; bool fromField=false; bool fromWorld=false; };
HMODULE owner;
std::wstring path;
std::wstring recordsPath;
mdt::Database bookingDb;
struct Intake {
    BookingForm form{};
    bool filed=false;
    unsigned assignment=0;
};
Intake currentIntake;
Ped intakeSubject{};
struct IntakeNotice { unsigned shift,assignment; };
std::deque<IntakeNotice> intakes;
std::mutex gate;
std::optional<std::string> pursuitSample;
Dispatch desired;
unsigned shift=0;
std::vector<std::pair<Ped,unsigned>> observations;
void witnessed(Ped who,unsigned mask){
    std::lock_guard<std::mutex> lock(gate);
    if(!desired.duty || !who.valid())return;
    for(auto& entry:observations)if(entry.first==who){entry.second|=mask;return;}
    observations.emplace_back(who,mask);
}
std::array<Location,SiteCount> sites;
std::optional<Request> pending;
std::optional<Request> processing;
std::deque<Request> assistanceQueue;
Vehicle confirmedTowMark{};
bool busy=false,registered=false,online=false;
bool fieldInteractionsAllowed=false;
std::wstring message;
bool isAssistance(Action action){
    switch(action){
        case Action::RequestGround: case Action::RequestAir: case Action::RequestEMS: case Action::RequestFire:
        case Action::Tow: case Action::Flatbed: case Action::Coroner: case Action::MarkTowVehicle:
        case Action::DismissResponders: case Action::CancelRecovery:return true;
        default:return false;
    }
}
void completeRequestLocked(){
    processing.reset();
    if(!assistanceQueue.empty()){
        pending=assistanceQueue.front();
        assistanceQueue.pop_front();
    }
    busy=pending.has_value();
}
void enqueueLocked(Request r){
    if((r.action==Action::Tow || r.action==Action::Flatbed) && !r.doorCar.valid()){
        r.doorCar=confirmedTowMark;
        auto applyMark=[&](const Request& earlier){
            if(earlier.shift==r.shift && earlier.action==Action::MarkTowVehicle)r.doorCar=earlier.doorCar;
        };
        if(processing)applyMark(*processing);
        if(pending)applyMark(*pending);
        for(const auto& earlier:assistanceQueue)applyMark(earlier);
    }
    if(!busy){pending=r;busy=true;return;}
    if(!isAssistance(r.action)){message=ZW(L"Finish the current patrol action first.");return;}
    auto same=[&](const Request& other){
        return other.shift==r.shift && other.action==r.action && other.target==r.target && other.doorCar==r.doorCar;
    };
    if((processing && same(*processing)) || (pending && same(*pending)) || std::any_of(assistanceQueue.begin(),assistanceQueue.end(),same)){
        message=ZW(L"This request is already pending.");return;
    }
    if(assistanceQueue.size()>=8){message=ZW(L"Dispatch queue full. Wait for a unit acknowledgment.");return;}
    assistanceQueue.push_back(r);
    message=ZW(L"Request queued for dispatch.");
}
std::deque<std::wstring> sceneNotices;
std::vector<Entry> fleet,policeModels;
constexpr const wchar_t* siteNames[]{L"Jail",L"MotorPool",L"Armory",L"Locker",L"MotorPoolSpawn",L"Workshop"};
static_assert(std::size(siteNames)==SiteCount);
const std::vector<Entry> kit{{ZW(L"Service pistol - Klose K17"),0x5875b5dc},{ZW(L"Shocker stun gun"),0xf591e1d5},
    {ZW(L"Baton"),0x304358ed},{ZW(L"Pump action shotgun"),0xf238661c},{ZW(L"Flashlight"),0xeba4bbde},{ZW(L"Carbine rifle"),0x298d4e30}};
enum class Custody { None,Stopped,Fled,Arresting,Cuffed,Dragging,Seated };
Custody stage=Custody::None;
Ped suspect{},officer{};
Ped contact{},releasedWithCustody{};
// Written by the script fiber. The UI sees a reading only for its current stop.
std::string witnessIncident;
unsigned witnessShift=0;
std::optional<float> witnessMetres;
std::optional<TowInspection> towReading;
unsigned towShift=0;
Vehicle transport{}, lastFleetCar{}, lastDrivenCar{};
int prisonerSeat=-2;
ULONGLONG seatRetryDeadline=0;
ULONGLONG nextSeatAttempt=0;
constexpr uint64_t blockAmbientEvents=0x9268240B607556B2ull;
std::array<Ped,2> incidentPeds{};
std::array<bool,2> releasedFromStop{};
ULONGLONG deadline=0;
bool cuffApplied=false,cuffFlagSet=false;
ULONGLONG cuffAfter=0;
Ped highlighted{};
Ped idSubject{};
unsigned idShift=0;
unsigned aimOptions=0;
Vehicle highlightedCar{};
Ped pickupSubject{},pickupPassenger{};

void report(std::wstring msg) { std::lock_guard<std::mutex> lock(gate); message=std::move(msg); }
void reportUnit(std::wstring msg) {
    std::lock_guard<std::mutex> lock(gate);
    if(!desired.duty) return;
    if(sceneNotices.size()>=48) sceneNotices.pop_front();
    sceneNotices.push_back(std::move(msg));
}
void reportShop(std::wstring msg) {
    std::lock_guard<std::mutex> lock(gate);
    sceneNotices.push_back(ZW(L"24/7 dispatch / ")+msg);
}
bool exists(Entity e) { return e.valid() && DOES_ENTITY_EXIST(e); }
#include "patrol/staged-siren.inc"
struct DutyWanted {
    static constexpr uint64_t getLimit=0x1D4867B52FB3052Eull,setLimit=0x11DC91E6D75B42D3ull;
    static constexpr uint64_t clear=0x6D738559B1B46693ull,level=0xF6740262543ACD06ull;
    static constexpr uint64_t disabled=0x607BEC74A4846816ull,ignoreActions=0xC6E004E4798B2EC7ull;
    std::optional<int> previousLimit;
    Ped protectedPed{};
    Ped lastPlayer{};
    void update(bool duty) {
        // Off duty, even the player lookup is unnecessary after restoration.
        if(!duty && !previousLimit && !protectedPed.valid() && !lastPlayer.valid()) return;
        Ped me=duty?PLAYER_PED_ID():Ped{};
        if(protectedPed.valid() && protectedPed!=me) {
            if(exists(protectedPed)) vh::invoke<void>(ignoreActions,protectedPed,FALSE);
            protectedPed={};
        }
        if(!duty) {
            if(previousLimit && vh::invoke<int>(getLimit)==0) vh::invoke<void>(setLimit,*previousLimit);
            previousLimit.reset();
            lastPlayer={};
            return;
        }
        if(!exists(me)) {lastPlayer={};return;}
        if(me!=lastPlayer || !vh::runtime.exists(level) || vh::invoke<int>(level,me)>0)
            vh::invoke<void>(clear,me);
        lastPlayer=me;
        const int limit=vh::invoke<int>(getLimit);
        if(limit!=0) {
            // Remember the latest nonzero cap requested by the game during this shift.
            previousLimit=limit;
            vh::invoke<void>(setLimit,0);
        }
        if(vh::runtime.exists(disabled) && vh::runtime.exists(ignoreActions) && !vh::invoke<bool>(disabled,me)) {
            vh::invoke<void>(ignoreActions,me,TRUE);
            protectedPed=me;
        }
    }
};
void runDutyWanted() {
    DutyWanted wanted;
    PatrolSiren siren;
    const bool stagedSiren=siren.supported();
    uint64_t lastMissing=0;
    for(;;) {
        bool duty;
        { std::lock_guard<std::mutex> lock(gate); duty=desired.duty; }
        try {
            wanted.update(duty);
            lastMissing=0;
        } catch(const vh::Missing& missing) {
            if(lastMissing!=missing.id) report(ZW(L"Wanted-level control unavailable on this build."));
            lastMissing=missing.id;
        }
        if(stagedSiren) siren.update(duty,GetTickCount64());
        vh::runtime.wait(0);
    }
}
Vector3 position(Entity e) { return GET_ENTITY_COORDS(e,FALSE); }
float distance(Vector3 a,Vector3 b) {
    float x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;
    return std::sqrt(x*x+y*y+z*z);
}
bool closeTo(Entity a,Entity b,float radius) { return exists(a) && exists(b) && distance(position(a),position(b))<=radius; }
void reachForWrist(Ped me,Ped subject) {
    if(!vh::runtime.exists(0x3893EDB145357016ull) || !vh::runtime.exists(0xCB97E35A7D305AF1ull) ||
       !vh::runtime.exists(0x903113263CD8863Eull)) return;
    // Take the near wrist with the left hand, leaving the weapon hand free.
    const int bone=GET_ENTITY_BONE_INDEX_BY_NAME(subject,static_cast<int>(0xB35ABA83u));
    if(bone<=0) return;
    const auto wrist=GET_WORLD_POSITION_OF_ENTITY_BONE(subject,bone);
    if(distance(wrist,position(subject))<2.f) SET_IK_TARGET(me,3,{},-1,wrist,0,180,220);
}
void passengerEvents(Ped passenger,bool block) {
    if(exists(passenger) && vh::runtime.exists(blockAmbientEvents))
        vh::invoke<void>(blockAmbientEvents,passenger,block?TRUE:FALSE);
}
void forgetPrisonerSeat() { transport={}; prisonerSeat=-2; seatRetryDeadline=0; nextSeatAttempt=0; }
void reset() { cuffFlagSet=false; suspect={}; officer={}; currentIntake={}; forgetPrisonerSeat(); stage=Custody::None; }
bool hasCustodyRestraint(Ped ped) {
    if(!exists(ped) || IS_ENTITY_DEAD(ped)) return false;
    // Once handcuffs were confirmed, a ped changing to a wounded/ragdoll task can lose the native cuff readback.
    return (ped==suspect && (stage==Custody::Cuffed || stage==Custody::Dragging || stage==Custody::Seated)) ||
        IS_PED_CUFFED(ped);
}
bool subjectOnGround(Ped ped) {
    // Injured peds may report neither standing on foot nor occupying a vehicle.
    return exists(ped) && !IS_ENTITY_DEAD(ped) &&
        (IS_PED_ON_FOOT(ped) || !GET_VEHICLE_PED_IS_USING(ped,FALSE).valid());
}
void release() {
    if(stage==Custody::Seated) passengerEvents(suspect,false);
    if(exists(suspect)) {
        const bool dead=IS_ENTITY_DEAD(suspect);
        const bool wounded=!dead && IS_PED_DEAD_OR_DYING(suspect,FALSE);
        if(stage==Custody::Dragging && exists(officer) && IS_ENTITY_ATTACHED_TO_ENTITY(suspect,officer))
            DETACH_ENTITY(suspect,TRUE,TRUE);
        if(stage==Custody::Arresting && exists(officer)) CLEAR_PED_TASKS(officer,TRUE,FALSE);
        if(!dead && hasCustodyRestraint(suspect)) UNCUFF_PED(suspect);
        if(cuffFlagSet) vh::invoke<void>(0x2A9ABD0520E5074Aull,suspect,FALSE,FALSE);
        if(!dead && !wounded && stage!=Custody::Fled) {
            CLEAR_PED_TASKS(suspect,TRUE,FALSE);
            if(IS_PED_ON_FOOT(suspect)) TASK_WANDER_STANDARD(suspect,1.f,0);
            else if(stage==Custody::Seated && exists(transport) &&
                    GET_PED_IN_VEHICLE_SEAT(transport,prisonerSeat)==suspect && GET_ENTITY_SPEED(transport)<1.f)
                TASK_LEAVE_VEHICLE(suspect,transport,0,{},0,0);
        }
    }
    if(releasedWithCustody.valid() && releasedWithCustody==suspect) {
        if(exists(releasedWithCustody)) vh::invoke<void>(0xE9D4698BB68E2D07ull,&releasedWithCustody);
        releasedWithCustody={};
    }
    reset();
}
enum class TargetUse { Freeze, Cuff, Escort };
bool canStandForArrest(Ped p) { return IS_PED_ON_FOOT(p) && !IS_PED_DEAD_OR_DYING(p,FALSE); }
bool serviceCrew(Ped p);
bool eligible(Ped me,Ped p,float range,TargetUse use=TargetUse::Freeze) {
    return p!=me && !serviceCrew(p) && exists(p) && IS_ENTITY_A_PED(p) && !IS_PED_A_PLAYER(p) && IS_PED_HUMAN(p) &&
        (p==contact || p==incidentPeds[0] || p==incidentPeds[1] || !IS_ENTITY_A_MISSION_ENTITY(p)) &&
        subjectOnGround(p) && (use==TargetUse::Cuff || canStandForArrest(p)) && !IS_PED_CUFFED(p) && closeTo(me,p,range);
}
Ped aimTarget(Ped me,float range,TargetUse use=TargetUse::Freeze) {
    constexpr uint64_t playerIndex=0x26A8372BB81C7A4Full, lockOn=0x6637598F5199C222ull, freeAim=0xF47CF152597E83EEull;
    if(!vh::runtime.exists(playerIndex)) return {};
    int player=vh::invoke<int>(playerIndex);
    for(auto query:{lockOn,freeAim}) {
        alignas(16) Ped target{};
        if(vh::runtime.exists(query) && vh::invoke<bool>(query,player,&target) && (eligible(me,target,range,use) ||
           (use==TargetUse::Escort && target==suspect && closeTo(me,target,range)))) return target;
    }
    return {};
}
Ped nearby(Ped me,float range,TargetUse use=TargetUse::Freeze) {
    Ped aimed=aimTarget(me,range,use);
    if(aimed.valid()) return aimed;
    if(eligible(me,contact,range,use)) return contact;
    Ped best{};
    float closest=range;
    const Vector3 offsets[]={{0,3,0,0},{-2,1,0,0},{2,1,0,0},{0,-2,0,0}};
    for(auto offset:offsets) {
        auto center=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(me,offset);
        Ped candidate{};
        if(GET_CLOSEST_PED(center,range,TRUE,TRUE,reinterpret_cast<Any>(&candidate),FALSE,FALSE,FALSE,FALSE) &&
           eligible(me,candidate,closest,use)) {
            best=candidate;
            closest=distance(position(me),position(candidate));
        }
    }
    return best;
}
Vehicle reservedTransportCar();
unsigned style(const char* text);
bool nearSite(Site site,Vector3 player);
struct Door { Vehicle car{}; int seat=-2; };
void rememberDriver(Ped me) {
    const auto car=GET_VEHICLE_PED_IS_USING(me,FALSE);
    if(exists(car) && GET_PED_IN_VEHICLE_SEAT(car,-1)==me) lastDrivenCar=car;
}
bool readNearbyVehicles(Ped me,std::vector<Vehicle>& cars) {
    // ViceHook 0.3.2 GET_PED_NEARBY_VEHICLES. Kerosene 0.8.1 src/game.cpp documents the
    // title-managed list: 5 header cells, count in cell 2, then two-cell entity references.
    constexpr uint64_t nearVehicles=0x05DEF27D30079634ull,isVehicle=0xA03313B33C26950Bull;
    if(vh::runtime.exists(nearVehicles) && vh::runtime.exists(isVehicle)) {
        alignas(16) uintptr_t out[8]{};
        vh::invoke<void>(nearVehicles,me,reinterpret_cast<Any>(out));
        std::array<uint64_t,5> header{};
        SIZE_T copied=0;
        if(out[0] && out[0]<=UINTPTR_MAX-sizeof(header) &&
           ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(out[0]),header.data(),sizeof(header),&copied) &&
           copied==sizeof(header) && header[2]<=512) {
            std::vector<Vehicle> nearby(static_cast<size_t>(header[2]));
            const size_t bytes=nearby.size()*sizeof(Vehicle);
            if(!bytes) return true;
            if(ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(out[0]+sizeof(header)),nearby.data(),bytes,&copied) && copied==bytes) {
                for(auto car:nearby) if(exists(car) && vh::invoke<bool>(isVehicle,car)) cars.push_back(car);
                return true;
            }
        }
    }
    return false;
}
std::vector<Vehicle> transportCandidates(Ped me,Vector3 here,bool refresh=false) {
    // Only script references are retained. The title owns the returned array and may replace it on the next native call.
    static Ped scannedPlayer{};
    static Vector3 scannedAt{};
    static ULONGLONG nextScan=0;
    static std::vector<Vehicle> scanned;
    const auto now=GetTickCount64();
    if(refresh || now>=nextScan || scannedPlayer!=me || distance(here,scannedAt)>2.f) {
        scanned.clear();
        // The generic closest query can fault while the world loads. A valid empty managed list is definitive.
        constexpr uint64_t loadedAround=0xAD4630A3414E9FF6ull,waitingCollision=0x23CEEE22A1E33D17ull;
        if(!readNearbyVehicles(me,scanned) && exists(me) && IS_PED_ON_FOOT(me) && !IS_PED_DEAD_OR_DYING(me,FALSE) &&
           vh::runtime.exists(loadedAround) && vh::runtime.exists(waitingCollision) && vh::runtime.exists(0xC9BAE7E4AD0BA2FCull) &&
           vh::invoke<BOOL>(loadedAround,me) && !vh::invoke<BOOL>(waitingCollision,me)) {
            scanned.push_back(GET_CLOSEST_VEHICLE(here,7.f,0,70));
        }
        nextScan=now+250; scannedPlayer=me; scannedAt=here;
    }
    std::vector<Vehicle> cars;
    auto add=[&](Vehicle car) {
        if(car.valid() && std::find(cars.begin(),cars.end(),car)==cars.end()) cars.push_back(car);
    };
    add(lastDrivenCar); add(lastFleetCar); add(GET_VEHICLE_PED_IS_USING(me,TRUE));
    for(auto car:scanned) add(car);
    return cars;
}
Door nearestDoor(Ped me,const std::vector<Vehicle>& candidates) {
    Door best;
    float nearest=2.f;
    auto here=position(me);
    for(auto car:candidates) {
        if(car==reservedTransportCar() || !closeTo(me,car,6.f)) continue;
        if(IS_ENTITY_DEAD(car) || GET_ENTITY_SPEED(car)>1.f) continue;
        const int passengers=GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(car);
        if(passengers<1 || passengers>64) continue;
        const auto local=GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(car,here);
        for(int seat=passengers==1?0:1;seat<=(std::min)(passengers-1,2);++seat) {
            if((seat==1?local.x>=0:local.x<=0) || !IS_VEHICLE_SEAT_FREE(car,seat)) continue;
            const char* bone=seat==0?"door_pside_f":seat==1?"door_dside_r":"door_pside_r";
            int index=GET_ENTITY_BONE_INDEX_BY_NAME(car,static_cast<int>(style(bone)));
            Vector3 point=index>0?GET_WORLD_POSITION_OF_ENTITY_BONE(car,index):
                GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(car,{seat==1?-1.1f:1.1f,seat==0?0.8f:-0.8f,0,0});
            const auto range=distance(here,point);
            if(range<=nearest) {nearest=range; best={car,seat};}
        }
    }
    return best;
}
struct Context { Ped target{}; unsigned mask=0; Door door{}; };
Context contextFor(Ped me) {
    Context c;
    if(!exists(me) || IS_PED_DEAD_OR_DYING(me,FALSE)) return c;
    if(stage==Custody::Seated || stage==Custody::Dragging || stage==Custody::Cuffed) {
        if(!hasCustodyRestraint(suspect)) return c;
        c.target=suspect;
        if(nearSite(Jail,position(me)) && closeTo(me,suspect,10.f)) c.mask|=BookPrompt;
        if(stage==Custody::Seated || !IS_PED_ON_FOOT(me)) return c;
        if(stage==Custody::Dragging && IS_ENTITY_ATTACHED_TO_ENTITY(suspect,me)) {
            c.mask|=StopEscortPrompt;
            c.door=nearestDoor(me,transportCandidates(me,position(me)));
            if(c.door.car.valid()) c.mask|=c.door.seat==0?FrontPrompt:c.door.seat==1?RearLeftPrompt:RearRightPrompt;
        } else if(aimTarget(me,2.5f,TargetUse::Escort)==suspect ||
                  (subjectOnGround(suspect) && !IS_PED_ON_FOOT(suspect) && closeTo(me,suspect,2.5f))) {
            c.mask|=EscortPrompt|SearchPrompt;
        }
        return c;
    }
    if(!IS_PED_ON_FOOT(me)) return c;
    c.target=aimTarget(me,7.f,TargetUse::Cuff);
    if(!c.target.valid()) return c;
    if(stage==Custody::None && canStandForArrest(c.target)) c.mask|=FreezePrompt;
    if((stage==Custody::None || (c.target==suspect && (stage==Custody::Stopped || stage==Custody::Fled))) &&
       closeTo(me,c.target,2.5f)) c.mask|=CuffPrompt;
    if(stage==Custody::Stopped && c.target==suspect && closeTo(me,suspect,2.5f)) c.mask|=SearchPrompt;
    return c;
}
unsigned flagsFor(Action a) {
    switch(a) {
        case Action::Freeze:return FreezePrompt;
        case Action::Cuff:return CuffPrompt;
        case Action::Drag:return EscortPrompt|StopEscortPrompt;
        case Action::Search:return SearchPrompt;
        case Action::Seat:return RearLeftPrompt|RearRightPrompt|FrontPrompt;
        case Action::Book:return BookPrompt;
        default:return 0;
    }
}
bool attachEscort(Ped me) {
    if(!IS_PED_ON_FOOT(me) || !subjectOnGround(suspect) || !closeTo(me,suspect,3.f)) return false;
    ATTACH_ENTITY_TO_ENTITY(suspect,me,-1,{-0.44f,0.22f,0,0},{},FALSE,FALSE,FALSE,TRUE,2);
    if(!IS_ENTITY_ATTACHED_TO_ENTITY(suspect,me)) return false;
    stage=Custody::Dragging;
    return true;
}
bool sameShift(unsigned generation);
std::wstring bookAtIntake(Ped prisoner,Intake& intake,unsigned generation) {
    constexpr uint64_t claim=0xF7D1A79123E63D77ull,remove=0x066C9A3A33F10EBFull;
    if(!exists(prisoner) || IS_ENTITY_DEAD(prisoner)) return ZW(L"Intake cancelled. Subject unavailable.");
    if(IS_ENTITY_A_MISSION_ENTITY(prisoner) && !vh::invoke<bool>(0x341ECCCD9DD4E67Full,prisoner))
        return ZW(L"This subject is required by another script.");
    if(!vh::runtime.exists(claim) || !vh::runtime.exists(remove)) return ZW(L"Prisoner transfer unavailable on this build.");
    const auto& form=intake.form;
    if(!form.person || !form.charges) return ZW(L"Choose charges in the booking screen first.");
    // Persist every authorized charge before the subject can leave the game world.
    if(!intake.filed) {
        try {
            bookingDb.open(recordsPath);
            bookingDb.fileBooking(std::to_wstring(form.person),form.charges,form.proof,time(nullptr),form.hearingMinutes,form.individual);
            intake.filed=true;
        } catch(const std::exception&) { return ZW(L"MDT could not file charges. Intake paused; subject retained."); }
    }
    vh::invoke<void>(claim,prisoner,TRUE,FALSE);
    auto handle=prisoner;
    vh::invoke<void>(remove,&handle);
    if(exists(prisoner)) return ZW(L"Charges filed. Intake transfer unconfirmed; retry with the same charges.");
    { std::lock_guard<std::mutex> lock(gate); intakes.push_back({generation,intake.assignment}); }
    return ZW(L"Prisoner booked. Charges and hearing dates are in the MDT.");
}
std::wstring custody(Action action,Ped me,Ped target={},bool aimed=false,Door selectedDoor={},std::optional<unsigned> generation={}) {
    if(aimed) {
        auto current=contextFor(me);
        if(!target.valid() || current.target!=target || !(current.mask&flagsFor(action))) return ZW(L"Target changed or out of reach.");
        if(action==Action::Seat && (current.door.car!=selectedDoor.car || current.door.seat!=selectedDoor.seat)) return ZW(L"Passenger door changed. Try again.");
    }

    if(action==Action::Freeze) {
        if(stage!=Custody::None) return ZW(L"A subject is already selected. Release them to start a new stop.");
        Ped p=aimed?target:nearby(me,7.f);
        if(!p.valid()) return ZW(L"No civilian within 7 m. Face or aim at a person on foot.");
        static std::mt19937 rng(std::random_device{}());
        bool flee=std::uniform_int_distribution<int>(0,99)(rng)<30;
        if(flee) TASK_FLEE_PED(p,me,0,-1);
        else TASK_HANDS_UP(p,-1,me,-1,0);
        suspect=p; officer=me; stage=flee?Custody::Fled:Custody::Stopped;
        return flee?ZW(L"Subject fleeing. Catch up to cuff."):ZW(L"Freeze order issued.");
    }
    if(action==Action::Cuff && stage==Custody::None) {
        auto p=aimed?target:nearby(me,2.5f,TargetUse::Cuff);
        if(!closeTo(me,p,2.5f) || !IS_PED_ON_FOOT(me)) return ZW(L"Stand beside a living subject outside a vehicle to cuff.");
        suspect=p; officer=me; stage=Custody::Stopped;
    }
    if(!exists(suspect)) { reset(); return ZW(L"No subject. Issue a freeze order first."); }
    if(action==Action::Release) {
        for(size_t i=0;i<incidentPeds.size();++i) if(incidentPeds[i]==suspect) releasedFromStop[i]=true;
        release(); return ZW(L"Subject released.");
    }
    if(action==Action::Cuff) {
        if(stage!=Custody::Fled && stage!=Custody::Stopped) return ZW(L"Subject already in custody or arrest in progress.");
        if(!closeTo(me,suspect,2.5f) || !IS_PED_ON_FOOT(me) || !subjectOnGround(suspect)) return ZW(L"Stand beside a living subject outside a vehicle to cuff.");
        if(std::find(incidentPeds.begin(),incidentPeds.end(),suspect)!=incidentPeds.end()) {
            std::lock_guard<std::mutex> lock(gate);
            if(desired.accepted) currentIntake.assignment=desired.assignment;
        }
        if(!canStandForArrest(suspect)) {
            stage=Custody::Arresting; cuffAfter=GetTickCount64(); deadline=cuffAfter+9000;
            cuffApplied=true;
            vh::invoke<void>(0x69182E8B867EFC85ull,suspect);
            return ZW(L"Cuffing downed subject. Waiting for confirmation.");
        }
        CLEAR_PED_TASKS(suspect,TRUE,FALSE);
        TASK_HANDS_UP(suspect,4500,me,-1,0);
        TASK_ARREST_PED(me,suspect);
        stage=Custody::Arresting; cuffApplied=false; cuffAfter=GetTickCount64()+4200; deadline=cuffAfter+9000;
        return ZW(L"Arrest task started. Waiting for cuffs.");
    }
    if(action==Action::Search) {
        if((stage!=Custody::Stopped && !hasCustodyRestraint(suspect)) || IS_ENTITY_DEAD(suspect))
            return ZW(L"Stop the subject or confirm handcuffs before searching.");
        if(!IS_PED_ON_FOOT(me) || !closeTo(me,suspect,2.5f)) return ZW(L"Stand beside the subject on foot to search.");
        std::wstring found;
        for(const auto& item:kit) if(HAS_PED_GOT_WEAPON(suspect,static_cast<unsigned>(item.key),0,FALSE)) {
            if(!found.empty()) found+=ZW(L", ");
            found+=item.label;
        }
        return found.empty()?ZW(L"Search complete. No armory-listed equipment found."):ZW(L"Search found: ")+found;
    }
    if(!hasCustodyRestraint(suspect)) return ZW(L"Wait for the game to confirm handcuffs.");
    if(action==Action::Drag) {
        if(stage==Custody::Seated) return ZW(L"Subject assigned to a passenger seat.");
        if(stage==Custody::Dragging) { DETACH_ENTITY(suspect,TRUE,TRUE); stage=Custody::Cuffed; return ZW(L"Drag ended."); }
        if(!IS_PED_ON_FOOT(me) || !subjectOnGround(suspect) || !closeTo(me,suspect,3.f)) return ZW(L"Stand beside the cuffed subject outside the vehicle.");
        return attachEscort(me)?ZW(L"Dragging cuffed subject."):ZW(L"The game declined the drag.");
    }
    if(action==Action::Seat) {
        if(stage==Custody::Seated) return seatRetryDeadline?ZW(L"Securing the passenger seat."):ZW(L"Subject is already seated.");
        const bool escorted=stage==Custody::Dragging && IS_ENTITY_ATTACHED_TO_ENTITY(suspect,me);
        if(!escorted && !closeTo(me,suspect,4.f)) return ZW(L"Bring the subject within reach of the passenger door.");
        const auto anchor=escorted?me:suspect;
        std::vector<Vehicle> candidates;
        Door choice=selectedDoor;
        if(!aimed) {
            candidates=transportCandidates(me,position(anchor),true);
            choice=nearestDoor(me,candidates);
        }
        if(!choice.car.valid()) {
            float nearest=7.f;
            bool nearbyCar=false;
            for(auto candidate:candidates) {
                if(candidate==reservedTransportCar() || !closeTo(anchor,candidate,nearest) ||
                   IS_ENTITY_DEAD(candidate) || GET_ENTITY_SPEED(candidate)>1.f) continue;
                nearbyCar=true;
                const int seat=transportSeat(GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(candidate),[&](int i){return IS_VEHICLE_SEAT_FREE(candidate,i)!=0;});
                if(seat<0) continue;
                nearest=distance(position(anchor),position(candidate));
                choice={candidate,seat};
            }
            if(!choice.car.valid()) return nearbyCar?ZW(L"No eligible passenger seat is free."):ZW(L"No stopped vehicle within 7 m of the escort.");
        }
        const auto car=choice.car;
        const int seat=choice.seat;
        if(!closeTo(anchor,car,7.f)) return ZW(L"No vehicle within 7 m of the escort.");
        auto canContinue=[&]{return (!generation || sameShift(*generation)) && PLAYER_PED_ID()==me &&
            exists(me) && !IS_PED_DEAD_OR_DYING(me,FALSE) && hasCustodyRestraint(suspect);};
        auto failedPlacement=[&]() -> std::wstring {
            if(escorted && canContinue() && attachEscort(me)) return ZW(L"Passenger seat unavailable. Escort resumed.");
            return ZW(L"Passenger placement unconfirmed. Check the subject.");
        };
        if(stage==Custody::Dragging) { DETACH_ENTITY(suspect,TRUE,TRUE); stage=Custody::Cuffed; }
        if(escorted) {
            vh::runtime.wait(0);
            if(!canContinue() || !closeTo(me,car,7.f) || IS_ENTITY_DEAD(car) ||
               GET_ENTITY_SPEED(car)>1.f || !IS_VEHICLE_SEAT_FREE(car,seat)) return failedPlacement();
        }
        SET_PED_INTO_VEHICLE(suspect,car,seat);
        for(int frame=0;frame<30 && exists(car) && exists(suspect);++frame) {
            if(GET_PED_IN_VEHICLE_SEAT(car,seat)==suspect) break;
            vh::runtime.wait(0);
        }
        if(!exists(car) || GET_PED_IN_VEHICLE_SEAT(car,seat)!=suspect) return failedPlacement();
        stage=Custody::Seated; transport=car; prisonerSeat=seat; seatRetryDeadline=0; nextSeatAttempt=0;
        passengerEvents(suspect,true);
        TASK_PAUSE(suspect,INT_MAX);
        return seat==0?ZW(L"Subject seated in front passenger seat."):ZW(L"Subject seated in rear passenger seat.");
    }
    const auto intake=sites[Jail].p;
    if(!closeTo(me,suspect,10.f) || distance(position(suspect),{intake.x,intake.y,intake.z,0})>12.f)
        return ZW(L"Bring the subject to the jail intake.");
    if(stage==Custody::Dragging) { DETACH_ENTITY(suspect,TRUE,TRUE); stage=Custody::Cuffed; }
    auto receipt=bookAtIntake(suspect,currentIntake,generation.value_or(0));
    if(exists(suspect)) return receipt;
    if(releasedWithCustody==suspect) releasedWithCustody={};
    reset();
    return receipt;
}
void monitorPrisonerSeat() {
    const bool usable=exists(transport) && !IS_ENTITY_DEAD(transport);
    const Ped occupant=usable?GET_PED_IN_VEHICLE_SEAT(transport,prisonerSeat):Ped{};
    if(occupant==suspect) {
        if(seatRetryDeadline) {
            seatRetryDeadline=0;
            nextSeatAttempt=0;
            TASK_PAUSE(suspect,INT_MAX);
        }
        return;
    }
    // Driver entry can interrupt a passenger's idle task. Reclaim only their own free seat.
    if(usable && !occupant.valid() && closeTo(suspect,transport,6.f) && hasCustodyRestraint(suspect)) {
        const auto now=GetTickCount64();
        if(!seatRetryDeadline) seatRetryDeadline=now+3000;
        auto currentCar=GET_VEHICLE_PED_IS_USING(suspect,FALSE);
        if(now<seatRetryDeadline && (!currentCar.valid() || currentCar==transport)) {
            if(now>=nextSeatAttempt && IS_VEHICLE_SEAT_FREE(transport,prisonerSeat)) {
                nextSeatAttempt=now+500;
                SET_PED_INTO_VEHICLE(suspect,transport,prisonerSeat);
            }
            return;
        }
    }
    passengerEvents(suspect,false);
    forgetPrisonerSeat();
    CLEAR_PED_TASKS(suspect,TRUE,FALSE);
    stage=Custody::Cuffed;
    report(ZW(L"Passenger seat lost. Check the subject before continuing transport."));
}
void monitor(Ped me) {
    if(stage==Custody::None) return;
    if(me!=officer || !exists(me) || IS_PED_DEAD_OR_DYING(me,FALSE) || !exists(suspect) || IS_ENTITY_DEAD(suspect)) { release(); return; }
    if(stage==Custody::Seated) { monitorPrisonerSeat(); return; }
    if(stage==Custody::Arresting) {
        if(IS_PED_CUFFED(suspect)) { stage=Custody::Cuffed; report(ZW(L"Handcuffs confirmed.")); }
        else if(GetTickCount64()>=deadline) {
            release(); report(ZW(L"Game did not confirm cuffs. Target the subject again to retry."));
        }
        else if(vh::runtime.exists(0xBA0129776F5F60C5ull) && IS_PED_BEING_ARRESTED(suspect)) return;
        else if(!cuffApplied && GetTickCount64()>=cuffAfter && closeTo(me,suspect,2.5f) &&
                IS_PED_ON_FOOT(me) && subjectOnGround(suspect)) {
            cuffApplied=true;
            vh::invoke<void>(0x69182E8B867EFC85ull,suspect);
        } else if(cuffApplied && !cuffFlagSet && GetTickCount64()>cuffAfter+500 && closeTo(me,suspect,2.5f)) {
            vh::invoke<void>(0x2A9ABD0520E5074Aull,suspect,TRUE,FALSE);
            cuffFlagSet=true;
        }
        if(stage==Custody::Arresting && closeTo(me,suspect,1.4f)) reachForWrist(me,suspect);
    } else if(stage==Custody::Fled && !closeTo(me,suspect,120.f)) { reset(); report(ZW(L"Subject escaped.")); }
    else if(stage==Custody::Dragging && !IS_ENTITY_ATTACHED_TO_ENTITY(suspect,me)) stage=Custody::Cuffed;
    else if(stage==Custody::Dragging) reachForWrist(me,suspect);
}
std::wstring issue(Ped me,unsigned item) {
    if(!IS_WEAPON_VALID(item)) return ZW(L"Equipment unavailable for this game build.");
    bool needsAmmo=item!=0x304358ed && item!=0xeba4bbde;
    uint64_t capacity=0;
    if(needsAmmo) GET_MAX_AMMO(me,reinterpret_cast<Any>(&capacity),item);
    unsigned initial=capacity<=INT_MAX?static_cast<unsigned>(capacity):0;
    auto owns=[&]{return HAS_PED_GOT_WEAPON(me,item,0,FALSE)!=0;};
    if(!owns()) {
        if(!gps::queueWeapon(me,item,initial)) return ZW(L"Inventory refused this item. Check carry capacity.");
        auto until=GetTickCount64()+3000;
        while(GetTickCount64()<until && PLAYER_PED_ID()==me && !owns()) vh::runtime.wait(0);
        if(PLAYER_PED_ID()!=me || !owns()) return ZW(L"Inventory did not confirm issue.");
    }
    vh::invoke<void>(0xAB6883F352096D4Dull,me,item,TRUE,0,FALSE,FALSE,0);
    if(needsAmmo) {
        auto ammo=GET_PED_AMMO_TYPE_FROM_WEAPON(me,item);
        capacity=0;
        GET_MAX_AMMO(me,reinterpret_cast<Any>(&capacity),item);
        if(!ammo || capacity==0 || capacity>INT_MAX) return ZW(L"Item issued. Ammo capacity unavailable.");
        int maxAmmo=static_cast<int>(capacity);
        SET_PED_AMMO_BY_TYPE(me,ammo,maxAmmo,0);
        if(GET_PED_AMMO_BY_TYPE(me,ammo)<maxAmmo) return ZW(L"Item issued. Ammo refill unconfirmed.");
    }
    return needsAmmo?ZW(L"Item issued. Reserve ammo full."):ZW(L"Item issued.");
}
// Locker models are separate, mod-owned peds. Keep the story ped available for return.
Ped storyPed{},uniformPed{};
unsigned storyRecord=0;
constexpr uint64_t readVisible=0x805BFB3500369134ull, collisionOff=0xF0BA562555D0522Cull,
    frozen=0xA848BFF0F7C2B682ull, setCollision=0xF6BAC47309907DF6ull, freezePosition=0x294E68AB82610485ull;
struct StoryState { bool visible,collision,frozen; };
std::optional<StoryState> parkedStory;
constexpr uint64_t changePed=0x0AB768C90340657Cull, visible=0x37B27ED0E86B4B03ull,
    removePed=0x066C9A3A33F10EBFull, modelOf=0x6DEF2C9A2589560Cull;
bool controlPed(Ped ped) {
    vh::invoke<void>(changePed,vh::invoke<int>(0x26A8372BB81C7A4Full),ped,TRUE,FALSE,FALSE);
    for(int i=0;i<30 && PLAYER_PED_ID()!=ped;++i) vh::runtime.wait(50);
    return PLAYER_PED_ID()==ped;
}
void applyStoryState(Ped ped,StoryState state) {
    vh::invoke<void>(visible,ped,state.visible);
    vh::invoke<void>(setCollision,ped,state.collision,state.collision,FALSE);
    vh::invoke<void>(freezePosition,ped,state.frozen);
}
void discardUniform(Ped ped) {
    if(exists(ped) && ped!=PLAYER_PED_ID() && ped!=storyPed) vh::invoke<void>(removePed,&ped);
}
Ped persistentPed(unsigned record) {
    auto handle=vh::invoke<Entity>(0x9A7C26AEB0891C98ull,record);
    return handle.valid()?vh::invoke<Ped>(0x9351E011CE38F58Eull,handle):Ped{};
}
std::wstring restoreStory() {
    if(!uniformPed.valid()) return ZW(L"Already in your story character.");
    auto player=PLAYER_PED_ID();
    if(!exists(player)) return ZW(L"Waiting for the player to restore the uniform.");
    if(player==uniformPed) {
        if(!exists(storyPed) && storyRecord) storyPed=persistentPed(storyRecord);
        if(!exists(storyPed)) return ZW(L"Story character unavailable. Retry restoration.");
        Vector3 pos=position(player);
        auto car=GET_VEHICLE_PED_IS_USING(player,FALSE);
        int seat=-2;
        if(exists(car)) {
            int count=GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(car);
            for(int i=-1;i<count && i<32;++i) if(GET_PED_IN_VEHICLE_SEAT(car,i)==player){seat=i;break;}
        }
        if(!controlPed(storyPed)) return ZW(L"Story character switch unconfirmed. Retry.");
        discardUniform(uniformPed);
        if(seat>=-1 && exists(car) && IS_VEHICLE_SEAT_FREE(car,seat)) SET_PED_INTO_VEHICLE(storyPed,car,seat);
        else vh::invoke<void>(0x53E25C7ADC65CCAEull,storyPed,pos,TRUE,TRUE,FALSE,0.f);
    } else discardUniform(uniformPed);
    if(parkedStory && exists(storyPed)) applyStoryState(storyPed,*parkedStory);
    parkedStory.reset();
    uniformPed={}; storyPed={}; storyRecord=0;
    return ZW(L"Story character restored.");
}
std::wstring wear(Ped me,uint64_t model) {
    if(!model) return restoreStory();
    if(!IS_PED_ON_FOOT(me) || stage!=Custody::None) return ZW(L"Finish the stop and stand at the locker on foot.");
    for(auto id:{changePed,visible,removePed,modelOf,readVisible,collisionOff,frozen,setCollision,freezePosition,0x26A8372BB81C7A4Full,0x292E82253C0F6216ull,
                 0x9A7C26AEB0891C98ull,0x9351E011CE38F58Eull,0x53E25C7ADC65CCAEull})
        if(!vh::runtime.exists(id)) return ZW(L"Police model switching unavailable in this build.");
    if(!vh::runtime.spawnPed || !vh::invoke<bool>(0x292E82253C0F6216ull,model)) return ZW(L"Police model unavailable in this build.");
    if(vh::invoke<uint64_t>(modelOf,me)==model) return ZW(L"Already wearing this police model.");
    unsigned record=storyRecord;
    if(!uniformPed.valid()) {
        for(unsigned id:{0x072b3ff4u,0xd058819fu}) if(persistentPed(id)==me){record=id;break;}
        if(!record) return ZW(L"Wait for Jason or Lucia in free roam before changing uniform.");
    }
    Ped next{};
    auto pos=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(me,{0,1.f,0,0});
    if(!vh::runtime.spawnPed(model,pos,GET_ENTITY_HEADING(me),&next) || !exists(next)) return ZW(L"Police model could not load.");
    vh::invoke<void>(visible,next,TRUE);
    const bool first=!uniformPed.valid();
    StoryState before{};
    if(first) before={vh::invoke<BOOL>(readVisible,me)!=FALSE,vh::invoke<BOOL>(collisionOff,me)==FALSE,vh::invoke<BOOL>(frozen,me)!=FALSE};
    if(PLAYER_PED_ID()!=me || !controlPed(next)) {discardUniform(next);return ZW(L"Game declined the police model switch.");}
    if(first) {
        storyPed=me; storyRecord=record; parkedStory=before;
        if(exists(storyPed)) applyStoryState(storyPed,{false,false,true});
    }
    else discardUniform(uniformPed);
    uniformPed=next;
    return ZW(L"Police model equipped.");
}
unsigned style(const char* text) {
    unsigned hash=0;
    for(;*text;++text) { hash+=static_cast<unsigned char>(tolower(*text)); hash+=hash<<10; hash^=hash>>6; }
    hash+=hash<<3; hash^=hash>>11; return hash+(hash<<15);
}
struct Marker {
    int id=0;
    std::string label;
    bool named=false;
    Vector3 markedAt{};
    void update(const std::string& wanted,Vector3 p,const char* kind,bool ground=false,const char* sprite=nullptr,bool follow=false) {
        if(id && (!DOES_BLIP_EXIST(id) || wanted!=label || (follow && distance(markedAt,p)>4.f))) {
            if(DOES_BLIP_EXIST(id)) {
                uint64_t handle=static_cast<unsigned>(id);
                REMOVE_BLIP(reinterpret_cast<Any>(&handle));
                if(DOES_BLIP_EXIST(id)) return;
            }
            id=0;
        }
        if(!wanted.empty() && !id) {
            if(ground && gps::destinationHeight({p.x,p.y},p.z)!=gps::Result::Set) return;
            int made=BLIP_ADD_FOR_COORDS(style(kind),p);
            if(made && made!=-1 && DOES_BLIP_EXIST(made)) {
                id=made; label=wanted; named=false; markedAt=p;
                if(sprite) SET_BLIP_SPRITE(id,style(sprite),TRUE);
            }
        }
        if(id && !named && DOES_BLIP_EXIST(id)) named=gps::nameBlip(id,label.c_str());
    }
};
void updateStationMarker(Marker& marker,Site site,const char* label,const char* sprite=nullptr) {
    const auto& location=sites[site];
    marker.update(location.set?label:"",{location.p.x,location.p.y,location.p.z,0},
        sprite?"blip_style_mission":"blip_style_location",false,sprite);
}
// The breakdown can use a parked ambient vehicle. Only its map marker belongs to the mod.
struct RoadsideSurvey {
    Marker blip;
    Vehicle tracked{};
    Vector3 previous{};
    bool eligibleCar(Vehicle car,Vehicle officerCar,Vector3 point) const {
        if(!exists(car) || car==officerCar || IS_ENTITY_A_MISSION_ENTITY(car)) return false;
        auto p=position(car);
        if(std::abs(p.z-point.z)>3.5f || distance(p,point)>22.f) return false;
        const int seats=GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(car);
        if(seats<0 || seats>64) return false;
        for(int seat=-1;seat<seats;++seat)
            if(!IS_VEHICLE_SEAT_FREE(car,seat)) return false;
        return true;
    }
    void update(const Dispatch& job,unsigned generation,Ped me) {
        const bool wanted=job.duty && job.accepted && job.incident=="KL-TOW";
        if(!wanted && !tracked.valid() && !blip.id) return;
        Vehicle candidate{};
        Vector3 here{},spot{};
        if(wanted && exists(me)) {
            here=position(me);
            const Vector3 forecourt{job.point.x,job.point.y,here.z,0};
            if(distance(here,forecourt)<=45.f) {
                const auto own=GET_VEHICLE_PED_IS_USING(me,TRUE);
                if(eligibleCar(tracked,own,forecourt)) candidate=tracked;
                else {
                    const auto nearest=GET_CLOSEST_VEHICLE(forecourt,22.f,0,70);
                    if(eligibleCar(nearest,own,forecourt)) candidate=nearest;
                }
                if(candidate.valid()) spot=position(candidate);
            }
        }
        std::optional<TowInspection> reading;
        if(candidate.valid() && candidate==tracked && distance(spot,previous)<0.3f)
            reading=TowInspection{distance(here,spot),IS_PED_ON_FOOT(me)!=FALSE};
        tracked=candidate; previous=spot;
        blip.update(reading?"Possible breakdown":"",spot,"blip_style_objective",false,"blip_car",true);
        std::lock_guard<std::mutex> lock(gate);
        towShift=generation; towReading=reading;
    }
};
IncidentStatus activeStatus;
std::string statusId;
unsigned statusShift=0,statusAssignment=0;
constexpr float suspectSpawnRadius=100.f, sceneStreamingRadius=175.f;
Vector3 sceneAnchor(gps::Point xy,float fallbackZ) {
    float ground=0;
    return {xy.x,xy.y,gps::destinationHeight(xy,ground)==gps::Result::Set?ground:fallbackZ,0};
}
void requestSceneCollision(Vector3 at) {
    constexpr uint64_t request=0x9D5FCC36F5C8DF0Eull;
    if(vh::runtime.exists(request)) vh::invoke<void>(request,at);
}
void serviceTeleportGround() {
    auto requested=gps::landingStreamRequest();
    if(!requested) return;
    Vector3 probe{requested->x,requested->y,requested->z,0};
    requestSceneCollision(probe);
    constexpr uint64_t lookup=0x9CE61954D5D63565ull;
    if(!vh::runtime.exists(lookup)) return;
    // The title returns its ground and surface normal into aligned vector cells.
    alignas(16) float height[4]{},normal[4]{};
    probe.z=gps::landingProbeHeight(*requested);
    if(vh::invoke<BOOL>(lookup,probe,reinterpret_cast<Any>(height),reinterpret_cast<Any>(normal)))
        gps::confirmStreamFloor(*requested,height[0]);
}
struct CallScene {
    std::string incident;
    unsigned generation=0;
    bool placed=false;
    ULONGLONG nextAttempt=0,nextStream=0;
    std::wstring lastNotice;
    std::optional<Vector3> walked;
    Marker marker;
    void notice(const wchar_t* text) {
        if(lastNotice!=text) {lastNotice=text; report(text);}
    }
    void finish() {
        marker.update("",{},"blip_style_objective");
        if(contact.valid() && exists(contact)) {
            if(contact==pickupPassenger) { /* Transport owns the passenger. */ }
            else if(contact==suspect) releasedWithCustody=contact;
            else {
                Ped departing=contact;
                vh::invoke<void>(0x066C9A3A33F10EBFull,&departing);
                if(exists(contact)) {
                    TASK_WANDER_STANDARD(contact,1.f,0);
                    vh::invoke<void>(0xE9D4698BB68E2D07ull,&contact);
                }
            }
        }
        { std::lock_guard<std::mutex> lock(gate); witnessMetres.reset(); witnessIncident.clear(); }
        contact={}; placed=false; walked.reset(); nextAttempt=0; nextStream=0; lastNotice.clear();
    }
    void update(const Dispatch& now,unsigned current,Ped me) {
        const auto* stop=townStopById(now.incident);
        const std::string wanted=now.duty && now.accepted && stop && stop->incident==Incident::Report ? now.incident : "";
        if(incident!=wanted || generation!=current) {
            finish(); incident=wanted; generation=current;
        }
        if(incident.empty() || !exists(me) || IS_PED_DEAD_OR_DYING(me,FALSE)) return;
        if(placed) {
            const bool present=exists(contact) && !IS_PED_DEAD_OR_DYING(contact,FALSE);
            std::optional<float> range;
            if(present) {
                const auto p=position(contact);
                range=distance(position(me),p);
                marker.update(incident=="KL-ATM"?"ATM subject":"Reporting party",p,"blip_style_objective",false,nullptr,true);
            } else marker.update("",{},"blip_style_objective");
            std::lock_guard<std::mutex> lock(gate);
            witnessIncident=incident; witnessShift=current; witnessMetres=range;
            return;
        }
        Vector3 here=position(me), anchor{now.point.x,now.point.y,here.z,0};
        const bool atm=incident=="KL-ATM";
        const auto range=distance(here,anchor);
        if(atm && range<=sceneStreamingRadius && GetTickCount64()>=nextStream) {
            requestSceneCollision(sceneAnchor(now.point,here.z));
            nextStream=GetTickCount64()+1000;
        }
        if(range>(atm?suspectSpawnRadius:40.f)) return;
        if(!vh::runtime.spawnPed) {notice(ZW(L"Scene contact unavailable: ViceHook has no ped spawner."));return;}
        if(GetTickCount64()<nextAttempt) return;
        nextAttempt=GetTickCount64()+1500;
        if(atm) anchor=sceneAnchor(now.point,here.z);
        alignas(16) Vector3 spot{};
        constexpr uint64_t safeCoord=0x75BE663549E37178ull;
        bool safe=vh::runtime.exists(safeCoord) && vh::invoke<bool>(safeCoord,anchor,TRUE,&spot,0) &&
            gps::validDestination({spot.x,spot.y,spot.z}) && distance(spot,anchor)<=16.f &&
            std::abs(spot.z-anchor.z)<=4.f && distance(spot,here)>=1.6f;
        if(!safe) {
            if(!IS_PED_ON_FOOT(me) || distance(here,anchor)>16.f) {
                notice(ZW(L"Approach the call marker on foot to meet the contact."));return;
            }
            if(!walked || distance(here,*walked)>10.f) walked=here;
            if(distance(here,*walked)<2.f) {notice(ZW(L"Walk a few steps near the marker to give the contact room."));return;}
            spot=*walked; // A position the officer just occupied on foot on this floor.
        }
        // Full model keys of three ambient tourist models in the Kerosene ped catalog.
        constexpr uint64_t models[]{0x7a6604249727b63full,0xfd8be3600d59cc8bull,0x70831d2253db2ca9ull};
        constexpr uint64_t show=0x37B27ED0E86B4B03ull, stand=0x126CE6A66E641EC1ull;
        for(auto required:{show,stand,0x066C9A3A33F10EBFull,0xE9D4698BB68E2D07ull})
            if(!vh::runtime.exists(required)) throw vh::Missing{required};
        for(auto model:models) {
            if(!vh::invoke<bool>(0x292E82253C0F6216ull,model)) continue;
            Ped created{};
            if(!vh::runtime.spawnPed(model,spot,GET_ENTITY_HEADING(me),&created) || !exists(created)) continue;
            contact=created;
            {
                std::lock_guard<std::mutex> lock(gate);
                if(!desired.accepted || desired.incident!=incident || shift!=generation) return;
            }
            vh::invoke<void>(show,contact,TRUE);
            vh::invoke<void>(stand,contact,-1);
            placed=true;
            {
                const float metres=distance(position(me),position(contact));
                std::lock_guard<std::mutex> lock(gate);
                witnessIncident=incident; witnessShift=current; witnessMetres=metres;
            }
            marker.update(atm?"ATM subject":"Reporting party",position(contact),"blip_style_objective");
            notice(atm?ZW(L"Possible ATM suspect on scene. Approach the subject marker."):ZW(L"Reporting party on scene. Approach the contact marker."));
            return;
        }
        nextAttempt=GetTickCount64()+10000;
        notice(ZW(L"Scene contact could not spawn. Dispatch will retry."));
    }
};
bool sameShift(unsigned generation) { std::lock_guard<std::mutex> lock(gate); return desired.duty && shift==generation; }
bool nearSite(Site site,Vector3 player) {
    const auto& s=sites[site];
    return s.set && distance(player,{s.p.x,s.p.y,s.p.z,0})<=(site==Jail?12.f:8.f);
}
struct FleetModel {
    uint64_t key;
    static constexpr uint64_t request=0x9DB903CF05D701C5ull,loaded=0x622A2E49ED7C4747ull,release=0xD742B065B5269106ull;
    explicit FleetModel(uint64_t model):key(model) {
        for(auto id:{request,loaded,release}) if(!vh::runtime.exists(id)) throw vh::Missing{id};
        vh::invoke<void>(request,key,FALSE);
    }
    ~FleetModel() { vh::invoke<void>(release,key); }
    bool wait(unsigned generation) const {
        for(int i=0;i<100;++i) {
            if(vh::invoke<bool>(loaded,key)) return true;
            if(!sameShift(generation)) return false;
            vh::runtime.wait(50);
        }
        return vh::invoke<bool>(loaded,key);
    }
};
#include "patrol/priority-scenes.inc"
constexpr uint64_t getPart=0x5F92584040AFFA8Bull, installPart=0xF8D9720AB9633C40ull;
constexpr unsigned liverySlot=0x805d8f10, roofSlot=0x3b15e7e2;
constexpr uint64_t applyFactoryPreset=0x6641A3E95C5A9BCFull,possiblePresets=0xC16C62D9131B10A7ull;
constexpr uint64_t muteVehicleSirens=0xA8F21F3C1960BF50ull;
#include "patrol/fleet-service.inc"
bool currentKitIncludes(Vehicle car,unsigned preset) {
    // The title returns the managed list of preset IDs for the *current* kit. Copy it before another native call.
    alignas(16) uintptr_t out[8]{};
    vh::invoke<void>(possiblePresets,car,reinterpret_cast<Any>(out));
    std::array<uint64_t,5> header{};
    SIZE_T copied=0;
    if(!out[0] || out[0]>UINTPTR_MAX-sizeof(header) ||
       !ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(out[0]),header.data(),sizeof(header),&copied) ||
       copied!=sizeof(header) || !header[2] || header[2]>1024) return false;
    std::vector<unsigned> presets(static_cast<size_t>(header[2]));
    const size_t bytes=sizeof(unsigned)*presets.size();
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(out[0]+sizeof(header)),presets.data(),bytes,&copied) &&
        copied==bytes && std::find(presets.begin(),presets.end(),preset)!=presets.end();
}
bool fitMarkedTrim(Vehicle car,const ::fleet::Trim& trim,bool (*appearanceReady)(Vehicle)) {
    if(!vh::runtime.exists(applyFactoryPreset) || !vh::runtime.exists(possiblePresets) || !vh::runtime.exists(muteVehicleSirens))
        return false;
    for(int frame=0;frame<30 && exists(car);++frame) {
        if(appearanceReady(car)) {
            vh::invoke<void>(applyFactoryPreset,car,uint64_t(trim.preset));
            bool policeKit=false;
            for(int attempt=0;attempt<30 && exists(car);++attempt) {
                if(currentKitIncludes(car,trim.preset) && appearanceReady(car)) {policeKit=true;break;}
                vh::runtime.wait(0);
            }
            if(!policeKit) return false;
            const auto observed=observedFleetRim(trim);
            const auto catalogRim=::fleet::stockRim(trim);
            const auto expectedRim=observed?observed:catalogRim;
            for(auto part:trim.parts) if(part!=catalogRim) vh::invoke<void>(installPart,car,part,FALSE);
            const auto fitted=fittedSlot(car,rimSlot);
            if(fitted!=expectedRim) {
                if(fitted && fitted!=rimSlot && vh::runtime.exists(removePart)) vh::invoke<void>(removePart,car,fitted);
                vh::invoke<void>(installPart,car,expectedRim,FALSE);
            }
            for(int attempt=0;attempt<40 && exists(car);++attempt) {
                if(vh::invoke<unsigned>(getPart,car,liverySlot)==trim.livery &&
                   vh::invoke<unsigned>(getPart,car,roofSlot)==trim.bar &&
                   fittedSlot(car,rimSlot)==expectedRim) {
                    vh::invoke<void>(muteVehicleSirens,car,FALSE);
                    return true;
                }
                vh::runtime.wait(50);
            }
            return false;
        }
        vh::runtime.wait(0);
    }
    return false;
}
#include "patrol/pickup.inc"
Vehicle scannerCar{}, lastScannedCar{};
std::optional<LidarReading> currentLidar;
ULONGLONG lidarUpdated=0;
std::wstring workshop(Action action,Ped me,uint64_t choice) {
    auto car=GET_VEHICLE_PED_IS_USING(me,FALSE);
    if(!exists(car) || GET_PED_IN_VEHICLE_SEAT(car,-1)!=me) return ZW(L"Drive a patrol car onto the workshop point.");
    auto trim=::fleet::trim(vh::invoke<uint64_t>(modelOf,car));
    if(!trim || !::fleet::hasAppearance(car)) return ZW(L"No compatible patrol equipment for this vehicle.");
    if(action==Action::SaveWheels) return saveWheels(car,*trim);
    if(action==Action::CycleWheels) return cycleWheels(car,*trim);
    if(action==Action::Paint) return fitFleetPaint(car,choice)?ZW(L"Primary paint fitted and confirmed."):paintFailure;
    const bool scanner=action==Action::Equipment;
    if(scanner && (choice || std::find(trim->parts.begin(),trim->parts.end(),0xbae6a806)==trim->parts.end()))
        return ZW(L"No verified police scanner for this preset.");
    unsigned slot=scanner?0x8a28644c:action==Action::LightBar?roofSlot:liverySlot;
    unsigned part=scanner?0xbae6a806:action==Action::LightBar?trim->bar:trim->livery;
    unsigned current=fittedSlot(car,slot);
    if(scanner && scannerCar!=car && current==part) {
        scannerCar=car; lastScannedCar={};
        return ZW(L"ALPR and lidar on. Face a vehicle within 35 m.");
    }
    if(action==Action::NextLivery){
        const auto& options=::fleet::liveries(*trim);
        auto at=std::find(options.begin(),options.end(),current);
        part=at==options.end() || ++at==options.end()?options.front():*at;
    }
    if(action==Action::Livery && current==part) return ZW(L"Patrol livery already fitted.");
    bool removing=(scanner || action==Action::LightBar) && current==part;
    if(current==slot) return ZW(L"This vehicle equipment slot is unavailable.");
    if(removing) vh::invoke<void>(removePart,car,part);
    else vh::invoke<void>(installPart,car,part,FALSE);
    for(int i=0;i<40 && exists(car);++i){
        const auto fitted=fittedSlot(car,slot);
        if(fitted!=slot && ((fitted==part)!=removing)) {
            if(scanner) {
                scannerCar=removing?Vehicle{}:car; lastScannedCar={};
                return removing?ZW(L"ALPR and lidar off."):ZW(L"ALPR and lidar on. Face a vehicle within 35 m.");
            }
            return removing?ZW(L"Equipment removed."):ZW(L"Equipment fitted.");
        }
        vh::runtime.wait(50);
    }
    return ZW(L"The game did not confirm the equipment change.");
}
bool activeTrafficPursuit=false;
bool activeTrafficStop=false;
std::optional<std::wstring> trafficOutcome;
std::optional<PlateScan> scannedPlate;
#include "patrol/plate.hpp"
#include "patrol/vehicle-report.inc"
#include "patrol/traffic-stop.inc"
TrafficStop trafficStop;
#include "patrol/responders.inc"
bool PickupUnit::locateApproach(Ped me,Vector3& curbPoint,Vector3& start,float& heading){
    return vh::runtime.exists(Responders::occupiedAt) && vh::runtime.exists(Responders::headingFromVector) &&
        Responders::roadApproach(me,curbPoint,start,heading);
}
bool PickupUnit::clearApproach(Vector3 point){return Responders::clearSpawn(point,6.f);}
#include "patrol/recovery.inc"
RecoveryUnit recoveryUnit;
Vehicle towHintCar{};unsigned towHintShift=0;
bool serviceCrew(Ped p) {return p.valid() && (responders.crewMember(p) || p==recoveryUnit.driver || p==transportUnit.driver);}
std::optional<PresentedSubject> presentedSubject;
uint64_t nextLicenseRequest=0;
PortraitCapture capturePortrait=nullptr;
bool atStopWindow(Ped ped,Ped me) {
    if(!trafficStop.canInspectVehicle(me,5.f))return false;
    const int seats=GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(trafficStop.vehicle);
    if(seats<0 || seats>64) return false;
    for(int i=-1;i<seats;++i) if(GET_PED_IN_VEHICLE_SEAT(trafficStop.vehicle,i)==ped) return true;
    return false;
}
bool idEligible(Ped me,Ped who) {
    if(!who.valid() || who==me || serviceCrew(who) || !exists(who) || !IS_ENTITY_A_PED(who) ||
       !IS_PED_HUMAN(who) || IS_PED_A_PLAYER(who) || !closeTo(me,who,3.5f)) return false;
    // The conscious patient can answer while the game classifies them as injured and off foot.
    if(who==medicalScene.patient)
        return medicalScene.targetFor(medicalScene.assignment,medicalScene.generation)==who &&
            HAS_ENTITY_CLEAR_LOS_TO_ENTITY(me,who,TRUE,FALSE);
    return !IS_PED_DEAD_OR_DYING(who,FALSE) &&
        (IS_PED_ON_FOOT(who) || atStopWindow(who,me) || (who==suspect && stage==Custody::Seated));
}
std::optional<Vector3> subjectHead(Ped who) {
    const auto index=GET_ENTITY_BONE_INDEX_BY_NAME(who,static_cast<int>(style("SKEL_Head")));
    if(index<=0) return {};
    const auto point=GET_WORLD_POSITION_OF_ENTITY_BONE(who,index);
    const float separation=distance(point,position(who));
    if(!std::isfinite(separation) || separation<.12f || separation>2.2f) return {};
    return point;
}
Ped currentIDClerk();
Ped selectIDSubject(Ped me,Ped pinned) {
    if(pinned.valid()) return idEligible(me,pinned)?pinned:Ped{};
    const int player=vh::invoke<int>(0x26A8372BB81C7A4Full);
    for(auto id:{0x6637598F5199C222ull,0xF47CF152597E83EEull}) {
        alignas(16) Entity aimedAt{};
        if(vh::runtime.exists(id) && vh::invoke<bool>(id,player,&aimedAt) && exists(aimedAt) && IS_ENTITY_A_PED(aimedAt))
            return idEligible(me,aimedAt)?aimedAt:Ped{};
    }
    if(trafficStop.parked && exists(trafficStop.vehicle) && closeTo(me,trafficStop.vehicle,5.f)) {
        const int seats=GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(trafficStop.vehicle);
        if(seats<0 || seats>64) return {};
        Ped best{};
        float nearest=2.9f,second=100.f;
        const auto officerAt=position(me);
        for(int i=-1;i<seats;++i) {
            const auto who=GET_PED_IN_VEHICLE_SEAT(trafficStop.vehicle,i);
            if(!idEligible(me,who)) continue;
            auto head=subjectHead(who);
            const auto seatPoint=head?*head:position(who);
            const float range=std::hypot(seatPoint.x-officerAt.x,seatPoint.y-officerAt.y);
            if(range<nearest) {second=best.valid()?nearest:second;best=who;nearest=range;}
            else second=(std::min)(second,range);
        }
        if(best.valid()) return second-nearest>.15f?best:Ped{};
    }
    if(idEligible(me,suspect)) return suspect;
    if(idEligible(me,medicalScene.patient)) return medicalScene.patient;
    const auto clerk=currentIDClerk();
    if(idEligible(me,clerk) && HAS_ENTITY_CLEAR_LOS_TO_ENTITY(me,clerk,TRUE,FALSE)) return clerk;
    auto candidate=nearby(me,3.5f);
    return idEligible(me,candidate)?candidate:Ped{};
}
#include "patrol/field-actions.inc"
#include "patrol/world-interaction.inc"
// The portrait is acquired from a short face camera. The render queue copies a
// cropped GPU texture and acknowledges its token without a CPU screenshot/readback.
bool photograph(Ped who,Ped me,unsigned generation,uint64_t token,PortraitCapture capture){
    if(!capture || !vh::runtime.exists(0xB7CB1BED799F158Eull) ||
       !vh::invoke<bool>(0xB7CB1BED799F158Eull))return false;
    for(auto id:{0xD81D29F467466460ull,0x2802AEBAB1981F49ull,0xE3C5BF3D6B74C6CBull,
        0x1B6BD1B0CCD7EE98ull,0x3AC92C60BBEA0759ull,0x8D59EC9B56DBFD7Dull,0xA44F6468DBED263Full,
        0x13D4BE90ACAD1FDAull,0xF206D80B2D261FB3ull})if(!vh::runtime.exists(id))return false;
    auto head=subjectHead(who);
    if(!head)return false;
    const auto front=vh::invoke<Vector3>(0xA44F6468DBED263Full,who);
    if(!std::isfinite(front.x) || !std::isfinite(front.y) || std::hypot(front.x,front.y)<.5f)return false;
    Vector3 lens{head->x+.39f*front.x,head->y+.39f*front.y,head->z+.04f,0};
    const int cam=vh::invoke<int>(0xD81D29F467466460ull,style("DEFAULT_SCRIPTED_CAMERA"),lens,Vector3{},64.f,TRUE,2);
    if(cam<=0)return false;
    struct Restore {
        int cam; PortraitCapture capture;
        ~Restore(){
            capture(0);
            if(vh::invoke<bool>(0x3AC92C60BBEA0759ull,cam))
                vh::invoke<void>(0x1B6BD1B0CCD7EE98ull,FALSE,FALSE,0,TRUE,FALSE,0);
            vh::invoke<void>(0x2802AEBAB1981F49ull,cam,FALSE);
        }
    } restore{cam,capture};
    vh::invoke<void>(0x8D59EC9B56DBFD7Dull,cam,.025f);
    auto center=*head;center.z-=.055f;
    vh::invoke<void>(0xE3C5BF3D6B74C6CBull,cam,center);
    vh::invoke<void>(0x1B6BD1B0CCD7EE98ull,TRUE,FALSE,0,TRUE,FALSE,0);
    const auto photoUntil=GetTickCount64()+700;
    unsigned steady=0;
    while(GetTickCount64()<photoUntil && sameShift(generation) && PLAYER_PED_ID()==me && exists(who)){
        vh::runtime.wait(0);
        if(!vh::invoke<bool>(0x3AC92C60BBEA0759ull,cam))continue;
        if(distance(lens,vh::invoke<Vector3>(0x13D4BE90ACAD1FDAull))>.08f)continue;
        auto current=subjectHead(who);
        if(!current || distance(*current,*head)>.10f)break;
        vh::invoke<void>(0xF206D80B2D261FB3ull,lens,232,220,207,1.5f,1.f);
        if(++steady>=3 && capture(token)==token)return true;
    }
    return false;
}
std::wstring askID(Ped me,Ped pinned,unsigned generation,bool fromWorld=false) {
    if(!IS_PED_ON_FOOT(me)) return ZW(L"Step outside and approach the person or their window.");
    const auto who=selectIDSubject(me,pinned);
    if(!who.valid()) return ZW(L"Stand beside the person or their window and face them. Aim to choose between people.");
    PresentedSubject card; card.ped=who; card.fromWorld=fromWorld;
    card.male=vh::invoke<bool>(0x8B7745B99260A055ull,who);
    PortraitCapture capture;
    {std::lock_guard<std::mutex> lock(gate);card.token=++nextLicenseRequest;capture=capturePortrait;}
    card.portrait=photograph(who,me,generation,card.token,capture);
    std::lock_guard<std::mutex> lock(gate);
    if(!desired.duty || generation!=shift) return ZW(L"ID request cancelled. Shift ended.");
    presentedSubject=card;
    return ZW(L"Subject presented identification.");
}
void scanTraffic(Ped me,bool duty,unsigned generation,bool (*plateReader)(Vehicle,std::wstring&)=readPlate) {
    if(!duty || !exists(scannerCar)) scannerCar={};
    std::optional<LidarReading> sample;
    Vehicle target{};
    if(scannerCar.valid() && exists(me) && GET_VEHICLE_PED_IS_USING(me,FALSE)==scannerCar &&
       GET_PED_IN_VEHICLE_SEAT(scannerCar,-1)==me) {
        sample.emplace();
        target=TrafficStop::aheadOf(me,false).car;
        if(target.valid() && HAS_ENTITY_CLEAR_LOS_TO_ENTITY(scannerCar,target,TRUE,FALSE)) {
            sample->hasTarget=true;
            plateReader(target,sample->plate);
            const double mph=GET_ENTITY_SPEED(target)*2.2369362920544;
            if(std::isfinite(mph) && mph>=0 && mph<=INT_MAX)
                sample->mph=static_cast<int>(std::lround(mph));
        }
    }
    std::lock_guard<std::mutex> lock(gate);
    if(generation!=shift || !desired.duty) {currentLidar.reset();lastScannedCar={};return;}
    if(sample && !sample->plate.empty() && lastScannedCar!=target) {
        sceneNotices.push_back(ZW(L"Plate scanner / ")+sample->plate);
        lastScannedCar=target;
    } else if(!sample || !sample->hasTarget || lastScannedCar!=target) lastScannedCar={};
    currentLidar=std::move(sample);
    lidarUpdated=GetTickCount64();
}
#include "patrol/dialogue.inc"
std::wstring act(Request r,Ped me,bool (*appearanceReady)(Vehicle)=::fleet::hasAppearance) {
    if(!sameShift(r.shift)) return ZW(L"Go on duty first.");
    if(!exists(me) || IS_PED_DEAD_OR_DYING(me,FALSE)) return ZW(L"Player unavailable. Retry in free roam.");
    if(r.fromWorld || (r.fromField && !isAssistance(r.action))){
        if(r.fromWorld) {
            std::lock_guard<std::mutex> lock(gate);
            if(!fieldInteractionsAllowed)return {};
        }
        const bool needsCar=r.action==Action::SearchVehicle || r.action==Action::MarkTowVehicle;
        auto fresh=resolveField(me,r.shift,needsCar?recoveryUnit.markCandidate(me):Vehicle{});
        if(!fresh.label || fresh.action!=r.action || fresh.ped!=r.target || fresh.car!=r.doorCar ||
           (r.fromWorld && !fresh.native))
            return ZW(L"Field target changed. Face the person or vehicle and try again.");
    }
    switch(r.action) {
        case Action::RequestGround: case Action::RequestAir: case Action::RequestEMS: case Action::RequestFire:
        case Action::DismissResponders: return responders.request(r.action,me,r.shift,appearanceReady,r.target);
        case Action::Tow: case Action::Flatbed: case Action::Coroner: return recoveryUnit.request(r.action,me,r.shift,r.target,r.doorCar);
        case Action::CancelRecovery: return recoveryUnit.cancel();
        case Action::MarkTowVehicle: {
            auto response=recoveryUnit.mark(me,r.shift,r.doorCar,r.aimed);
            std::lock_guard<std::mutex> lock(gate);
            if(shift==r.shift && recoveryUnit.markedShift==shift)confirmedTowMark=recoveryUnit.marked;
            return response;
        }
        case Action::Talk: case Action::TalkChoice: return talkAction(r,me);
        default: break;
    }
    if(r.action==Action::AskID) return askID(me,r.target,r.shift,r.fromWorld);
    if(r.action==Action::TrafficStop)return trafficStop.start(me,r.shift,TrafficStop::fleeRoll,r.doorCar,r.target);
    if(r.action==Action::EndTrafficStop) return trafficStop.end();
    if(r.action==Action::ReadPlate) {
        auto target=TrafficStop::aheadOf(me,false).car;
        if(!target.valid() && trafficStop.parked && exists(trafficStop.vehicle) && closeTo(me,trafficStop.vehicle,6.f))
            target=trafficStop.vehicle;
        if(!target.valid()) return ZW(L"No vehicle directly ahead or stopped alongside.");
        std::wstring plate;
        if(!readPlate(target,plate) || plate.empty()) return ZW(L"Plate unreadable. Enter the visible plate in the MDT.");
        auto reading=describePlate(target,plate);
        {std::lock_guard<std::mutex> lock(gate); scannedPlate=std::move(reading);}
        return ZW(L"Plate read: ")+plate;
    }
    if(r.action==Action::SearchVehicle || r.action==Action::SearchOccupants ||
       r.action==Action::DriverOut || r.action==Action::PassengersOut) return trafficStop.inspect(r.action,me);
    Site site=SiteCount;
    switch(r.action) {
        case Action::Book: site=Jail; break;
        case Action::Spawn: site=MotorPool; break;
        case Action::Issue: site=Armory; break;
        case Action::Wear: site=Locker; break;
        case Action::NextLivery: case Action::Livery: case Action::LightBar:
        case Action::Paint: case Action::Equipment: case Action::SaveWheels: case Action::CycleWheels: site=Workshop; break;
        default: break;
    }
    if(site!=SiteCount) {
        if(!sites[site].set) return std::wstring(siteNames[site])+L" location is unset in Florinida FR-station.ini.";
        if(!nearSite(site,position(me))) return std::wstring(L"Go to the ")+siteNames[site]+L" point.";
    }
    if(r.action==Action::Pickup || r.action==Action::Book) {
        if(r.action==Action::Pickup && transportUnit.car.valid())
            return pickupPassenger.valid()?ZW(L"Transport is taking a prisoner to intake."):ZW(L"Transport already assigned. Meet the car at the curb.");
        if(!r.target.valid() || r.target!=suspect || !hasCustodyRestraint(suspect)) return ZW(L"Booking subject changed. Select the prisoner again.");
        if(r.form.person<=0 || !r.form.charges || (r.form.charges&~mdt::criminalCharges()) ||
           (!r.form.individual && r.form.proof>=std::size(mdt::evidence)) || !r.form.hearingMinutes || r.form.hearingMinutes>10080)
            return ZW(L"Select at least one criminal charge and evidence.");
        if(r.form.individual){
            const auto witnessedMask=observedCharges(r.target);
            for(unsigned i=0;i<std::size(mdt::offenses);++i)
                if((r.form.charges&(1u<<i)) && ((r.form.proof>>(2*i))&3u)==3u && !(witnessedMask&(1u<<i)))
                    return ZW(L"The selected observation is unavailable for this prisoner.");
        }
        if(currentIntake.filed && (currentIntake.form.person!=r.form.person || currentIntake.form.charges!=r.form.charges ||
           currentIntake.form.individual!=r.form.individual || currentIntake.form.proof!=r.form.proof)) return ZW(L"Charges already filed. Retry the original booking.");
        if(!currentIntake.filed) currentIntake.form=r.form;
        if(r.action==Action::Pickup) return transportUnit.request(me,r.shift,appearanceReady);
    }
    if(site==Workshop) return workshop(r.action,me,r.key);
    if(r.action==Action::Issue) return issue(me,static_cast<unsigned>(r.key));
    if(r.action==Action::Wear) return wear(me,r.key);
    if(r.action==Action::Spawn) {
        if(!vh::runtime.spawn) return ZW(L"Vehicle spawning unavailable in this runtime.");
        if(!canIssueKeys()) return ZW(L"Fleet ignition or ownership interface unavailable on this build.");
        if(!sites[MotorPoolSpawn].set) return ZW(L"Set MotorPoolSpawn in Florinida FR-station.ini.");
        auto p=sites[MotorPoolSpawn].p;
        Vector3 pad{p.x,p.y,p.z,0};
        if(distance(position(me),pad)<2.f) return ZW(L"Step clear of the vehicle pad.");
        if(exists(GET_CLOSEST_VEHICLE(pad,3.5f,0,70))) return ZW(L"Vehicle pad occupied.");
        auto trim=::fleet::trim(r.key);
        FleetModel model(r.key);
        const bool loaded=model.wait(r.shift);
        if(!sameShift(r.shift) || PLAYER_PED_ID()!=me || !exists(me) || IS_PED_DEAD_OR_DYING(me,FALSE))
            return ZW(L"Vehicle request cancelled. Officer unavailable.");
        if(!loaded) return ZW(L"Fleet model did not load. Select another vehicle or retry.");
        if(!nearSite(MotorPool,position(me))) return ZW(L"Vehicle request cancelled. Return to the pickup.");
        if(distance(position(me),pad)<2.f || exists(GET_CLOSEST_VEHICLE(pad,3.5f,0,70))) return ZW(L"Vehicle pad occupied.");
        Vehicle car{};
        if(trim) {
            for(auto native:{installPart,getPart,applyFactoryPreset,possiblePresets,muteVehicleSirens,0x73B58F071DF56F62ull,0xF7D1A79123E63D77ull})
                if(!vh::runtime.exists(native)) return ZW(L"Marked vehicle equipment unavailable in this build.");
        }
        if(!vh::runtime.spawn(r.key,pad,GET_ENTITY_HEADING(me),&car) || !exists(car))
            return ZW(L"The game declined this vehicle model.");
        if(trim && !fitMarkedTrim(car,*trim,appearanceReady)) {
            if(exists(car)) {
                vh::invoke<void>(0xF7D1A79123E63D77ull,car,TRUE,TRUE);
                auto ownedCar=car;
                vh::invoke<void>(0x73B58F071DF56F62ull,&ownedCar);
            }
            return ZW(L"Game did not confirm the factory police kit, wheels, livery and light bar.");
        }
        vh::invoke<void>(0x37B27ED0E86B4B03ull,car,TRUE);
        const bool stockPaint=!trim || fitFleetPaint(car,0);
        if(!sameShift(r.shift) || PLAYER_PED_ID()!=me || !exists(me) || IS_PED_DEAD_OR_DYING(me,FALSE) || !exists(car))
            return ZW(L"Vehicle on pad. Officer unavailable for pickup.");
        constexpr int driver=-1;
        if(!IS_VEHICLE_SEAT_FREE(car,driver)) return ZW(L"Vehicle on pad. Driver seat occupied.");
        lastFleetCar=car;
        if(trim && fittedSlot(car,0x8a28644c)==0xbae6a806) {
            scannerCar=car;
            lastScannedCar={};
        }
        applyFleetKeys(car);
        keyDeliveries.push_back({car,GetTickCount64(),false});
        SET_PED_INTO_VEHICLE(me,car,driver);
        for(int frame=0;frame<30 && exists(car);++frame) {
            if(GET_PED_IN_VEHICLE_SEAT(car,driver)==me) return stockPaint?ZW(L"Vehicle ready. You are in the driver seat."):ZW(L"Vehicle and keys issued. Stock white paint unconfirmed.");
            vh::runtime.wait(0);
        }
        return ZW(L"Driver seat unconfirmed. Check the vehicle pad.");
    }
    return custody(r.action,me,r.target,r.aimed,{r.doorCar,static_cast<int>(r.key)},r.shift);
}
void run() {
    { std::lock_guard<std::mutex> lock(gate); online=true; }
    Marker callMarker,jailMarker,motorPoolMarker,lockerMarker,armoryMarker,workshopMarker;
    CallScene scene;
    PriorityScene priority;
    RoadsideSurvey roadside;
    WorldInteraction interaction;
    unsigned lastShift=0;
    ULONGLONG refresh=0,nextAim=0,nextPriority=0;
    uint64_t lastMissing=0;
    for(;;) {
        Dispatch now;
        std::optional<Request> job;
        unsigned generation;
        { std::lock_guard<std::mutex> lock(gate); now=desired; generation=shift; processing=job=std::exchange(pending,{}); }
        try {
            bool shiftChanged=lastShift!=generation;
            if(shiftChanged) { if(stage!=Custody::None) release(); lastDrivenCar={}; lastShift=generation; }
            auto me=PLAYER_PED_ID();
            trafficStop.update(me,now.duty,generation);
            if(uniformPed.valid() && (!now.duty || (me.valid() && (me!=uniformPed || IS_PED_DEAD_OR_DYING(me,FALSE)))) &&
               GetTickCount64()>=refresh) {report(restoreStory());me=PLAYER_PED_ID();}
            monitor(me);
            responders.drawSearchlight(now.duty,generation);
            static ULONGLONG nextTowHint=0;
            if(GetTickCount64()>=nextTowHint){
                nextTowHint=GetTickCount64()+180;
                Vehicle found{};
                try{if(now.duty)found=recoveryUnit.markCandidate(me);}catch(const vh::Missing&){}
                FieldHint hint{};
                try{if(now.duty)hint=resolveField(me,generation,found);}catch(const vh::Missing&){}
                if(hint.action==Action::MarkTowVehicle && hint.car.valid()) {
                    auto anchor=GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(hint.car,{0,0,.85f,0});
                    alignas(8) float x=0,y=0;
                    if(vh::invoke<bool>(0x3374F13934AF2850ull,anchor,&x,&y) && x>=0 && x<=1 && y>=0 && y<=1) {
                        hint.screenX=x;hint.screenY=y;
                    }
                }
                std::lock_guard<std::mutex> lock(gate);towHintCar=found;towHintShift=generation;currentFieldHint=hint;
            }
            FieldHint worldTarget{};
            {
                std::lock_guard<std::mutex> lock(gate);
                if(fieldInteractionsAllowed && !busy && desired.duty && currentFieldHint.generation==shift)
                    worldTarget=currentFieldHint;
            }
            if(auto pressed=interaction.poll(worldTarget,GetTickCount64())) {
                std::lock_guard<std::mutex> lock(gate);
                if(fieldInteractionsAllowed && !busy && desired.duty && pressed->generation==shift)
                    enqueueLocked({pressed->action,0,shift,pressed->ped,true,pressed->car,{},true,true});
            }
            if(GetTickCount64()>=nextAim) {
                nextAim=GetTickCount64()+60;
                auto context=now.duty?contextFor(me):Context{};
                std::lock_guard<std::mutex> lock(gate);
                idSubject=(stage==Custody::Stopped || stage==Custody::Cuffed || stage==Custody::Dragging || stage==Custody::Seated)?suspect:trafficStop.contact;
                intakeSubject=(stage==Custody::Cuffed || stage==Custody::Dragging || stage==Custody::Seated)?suspect:Ped{};
                idShift=generation;
                highlighted=context.target; highlightedCar=context.door.car;
                aimOptions=desired.duty?context.mask:0;
            }
            const bool sameCall=now.accepted && priority.assignment==now.assignment && priority.generation==generation;
            monitorTalk(me,now,generation,sameCall?priority.clerk:Ped{},sameCall?priority.talkableShopMask():0);
            if(job) {auto answer=act(*job,me);if(!answer.empty()){
                if(isAssistance(job->action))reportUnit(std::move(answer));else report(std::move(answer));
            }}
            if(GetTickCount64()>=refresh) {
                serviceTeleportGround();
                finishFleetKeys(GetTickCount64());
                scanTraffic(me,now.duty,generation);
                refresh=GetTickCount64()+500;
                if(now.duty && exists(me)) rememberDriver(me);
                updateStationMarker(motorPoolMarker,MotorPool,"Police Motor Pool","blip_car");
                updateStationMarker(workshopMarker,Workshop,"Police Vehicle Workshop","blip_car");
                updateStationMarker(lockerMarker,Locker,"Police Locker");
                updateStationMarker(armoryMarker,Armory,"Police Armory");
                scene.update(now,generation,me);
                transportUnit.update(me,now.duty,generation);
                roadside.update(now,generation,me);
                const auto* location=now.duty?townStopById(now.incident):nullptr;
                callMarker.update(location && !now.onScene?location->mapLabel:"",{now.point.x,now.point.y,0,0},"blip_style_objective",true);
                auto jail=sites[Jail];
                jailMarker.update(now.duty && jail.set?"Jail":"",{jail.p.x,jail.p.y,jail.p.z,0},"blip_style_location");
            }
        } catch(const vh::Missing& missing) {
            wchar_t detail[120];
            swprintf_s(detail,ZW(L"Patrol interface %016llX unavailable."),missing.id);
            if(job || lastMissing!=missing.id) report(detail);
            lastMissing=missing.id;
        }
        if(job) { std::lock_guard<std::mutex> lock(gate);completeRequestLocked(); }
        // A station blip, custody action, or optional service can lack a native
        // without preventing the dispatch actors from loading on approach.
        if(GetTickCount64()>=nextPriority) {
            nextPriority=GetTickCount64()+500;
            for(bool recovery:{false,true}) {
                try {
                    if(recovery) {
                        recoveryUnit.update(PLAYER_PED_ID(),now.duty,generation);
                        std::lock_guard<std::mutex> lock(gate);
                        if(shift==generation)confirmedTowMark=recoveryUnit.markedShift==shift?recoveryUnit.marked:Vehicle{};
                    }
                    else responders.update(PLAYER_PED_ID(),now.duty,generation);
                } catch(const vh::Missing& missing) {
                    if(lastMissing!=missing.id) {report(ZW(L"A service interface is unavailable on this build."));lastMissing=missing.id;}
                }
            }
            try {
                { std::lock_guard<std::mutex> lock(gate); now=desired; generation=shift; }
                if(priority.call || (now.accepted && now.duty))
                    priority.update(now,generation,PLAYER_PED_ID());
            } catch(const vh::Missing& missing) {
                if(priority.call && priority.current())
                    priority.publish(ZW(L"Scene interface unavailable on this build. Request relief."));
                if(lastMissing!=missing.id) {
                    wchar_t detail[120];
                    swprintf_s(detail,ZW(L"Dispatch interface %016llX unavailable."),missing.id);
                    report(detail);
                    lastMissing=missing.id;
                }
            }
        }
        vh::runtime.wait(0);
    }
}
void connect() {
    auto h=GetModuleHandleW(ZW(L"ViceHook.dll"));
    if(!h || registered) return;
    auto& rt=vh::runtime;
    // Export signatures follow the ViceHook 0.3.2 SDK.
    auto bind=[&](auto& field,const char* name) {
        auto address=GetProcAddress(h,name);
        static_assert(sizeof(address)==sizeof(field));
        memcpy(&field,&address,sizeof(field));
    };
    bind(rt.registerScript,"scriptRegister"); bind(rt.wait,"scriptWait"); bind(rt.version,"getGameVersion");
    bind(rt.begin,"nativeInit"); bind(rt.push,"nativePush64"); bind(rt.call,"nativeCall");
    bind(rt.exists,"nativeExists"); bind(rt.spawn,"spawnVehicle"); bind(rt.spawnPed,"spawnPed"); bind(rt.spawnObject,"spawnObject");
    if(!rt.registerScript || !rt.wait || !rt.version || !rt.begin || !rt.push || !rt.call || !rt.exists) return;
    if(rt.version()!=0x6af783d4) return;
    registered=true;
    rt.registerScript(owner,runDutyWanted);
    rt.registerScript(owner,run);
}
void readCatalog(const wchar_t* section,std::vector<Entry>& out) {
    wchar_t keys[16384]{};
    GetPrivateProfileStringW(section,nullptr,ZW(L""),keys,static_cast<DWORD>(std::size(keys)),path.c_str());
    for(auto label=keys;*label;label+=wcslen(label)+1) {
        wchar_t value[64]{},*end=nullptr;
        GetPrivateProfileStringW(section,label,ZW(L""),value,64,path.c_str());
        auto key=wcstoull(value,&end,16);
        if(key && !*end) out.push_back({label,key});
    }
}
}
void init(HMODULE module,const std::wstring& directory) {
    owner=module;
    path=directory+ZW(L"Florinida FR-station.ini");
    recordsPath=directory+ZW(L"Florinida FR-records.sqlite3");
    const auto config=directory+ZW(L"Florinida FR.ini");
    StoreAlarm::volume=(std::min)(100u,GetPrivateProfileIntW(ZW(L"Audio"),ZW(L"StoreAlarmVolume"),70,config.c_str()));
    if(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES) path=directory+ZW(L"TKFR-station.ini");
    for(unsigned i=0;i<SiteCount;++i) {
        wchar_t value[160]{},extra=0;
        // Older configs used the pickup itself as the spawn pad. An explicitly
        // empty or invalid new entry still disables vehicle spawning.
        GetPrivateProfileStringW(L"Locations",siteNames[i],L"(missing)",value,160,path.c_str());
        auto& s=sites[i];
        if(i==MotorPoolSpawn && wcscmp(value,ZW(L"(missing)"))==0) {s=sites[MotorPool];continue;}
        s.set=swscanf_s(value,ZW(L" %f , %f , %f %lc"),&s.p.x,&s.p.y,&s.p.z,&extra,1u)==3 && gps::validDestination(s.p);
    }
    readCatalog(ZW(L"Fleet"),fleet);
    // Marked presets still apply to vehicles restored from the reserve list.
    for(auto& item:fleet) if(auto trim=::fleet::trim(item.key)) item.label=trim->label;
    readCatalog(ZW(L"PoliceModels"),policeModels);
    policeModels.push_back({ZW(L"Restore story character"),0});
}
void sync(bool duty,const char* incident,gps::Point scene,bool accepted,bool onScene) {
    static ULONGLONG next=0;
    if(!registered && GetTickCount64()>=next) { next=GetTickCount64()+1000; connect(); }
    std::lock_guard<std::mutex> lock(gate);
    if(duty!=desired.duty) {++shift; observations.clear();currentLidar.reset();scannedPlate.reset();presentedSubject.reset();resetTalkLocked();sceneNotices.clear();
        assistanceQueue.clear();pending.reset();busy=processing.has_value();confirmedTowMark={};
    }
    const char* id=incident?incident:"";
    const unsigned assignment=desired.assignment+(accepted && (!desired.accepted || desired.incident!=id));
    desired={duty,id,scene,accepted,assignment,onScene};
}
bool trafficPursuit() { std::lock_guard<std::mutex> lock(gate); return activeTrafficPursuit; }
Conversation conversation() { std::lock_guard<std::mutex> lock(gate);return talkView; }
std::optional<std::string> takeInterviewStatement() {std::lock_guard<std::mutex> lock(gate);return takeTalkStatementLocked();}
void endConversation() { std::lock_guard<std::mutex> lock(gate);resetTalkLocked(); }
std::optional<std::wstring> takeDialogueSpeech() { std::lock_guard<std::mutex> lock(gate);return std::exchange(talkSpeech,{}); }
bool trafficStopActive() { std::lock_guard<std::mutex> lock(gate); return desired.duty && activeTrafficStop; }
std::optional<std::string> takePursuitSample(){std::lock_guard<std::mutex> lock(gate);return std::exchange(pursuitSample,{});}
std::optional<std::wstring> takeTrafficOutcome() { std::lock_guard<std::mutex> lock(gate); return std::exchange(trafficOutcome,{}); }
std::optional<PlateScan> takePlate() { std::lock_guard<std::mutex> lock(gate); return std::exchange(scannedPlate,{}); }
std::optional<LidarReading> lidarReading() {
    std::lock_guard<std::mutex> lock(gate);
    return desired.duty && GetTickCount64()-lidarUpdated<1500 ? currentLidar : std::nullopt;
}
void configurePortrait(PortraitCapture capture){std::lock_guard<std::mutex> lock(gate);capturePortrait=capture;}
unsigned observedCharges(Ped who){
    std::lock_guard<std::mutex> lock(gate);
    for(const auto& entry:observations)if(entry.first==who)return entry.second;
    return 0;
}
std::optional<PresentedSubject> takePresentedSubject() {
    std::lock_guard<std::mutex> lock(gate);
    return std::exchange(presentedSubject,{});
}
IncidentStatus incidentStatus(const char* id) {
    std::lock_guard<std::mutex> lock(gate);
    if(desired.accepted && desired.incident==id && statusId==id && statusShift==shift && statusAssignment==desired.assignment)
        return activeStatus;
    if(!online) return {ZW(L"Waiting for the compatible patrol runtime and story gameplay.")};
    return {};
}
void send(Action action,uint64_t key,Ped expected) {
    std::lock_guard<std::mutex> lock(gate);
    if(!desired.duty) message=ZW(L"Go on duty first.");
    else if(!online) message=ZW(L"Patrol waiting for ViceHook and story gameplay.");
    else {
        Request r{action,key,shift,expected};
        if(action==Action::MarkTowVehicle && towHintShift==shift){r.doorCar=towHintCar;r.aimed=r.doorCar.valid();}
        if((action==Action::RequestEMS || action==Action::Coroner) && !r.target.valid() &&
           currentFieldHint.generation==shift && currentFieldHint.action==action)r.target=currentFieldHint.ped;
        enqueueLocked(r);
    }
}
std::optional<TowInspection> roadsideVehicle() {
    std::lock_guard<std::mutex> lock(gate);
    if(!desired.duty || !desired.accepted || desired.incident!="KL-TOW" || shift!=towShift) return {};
    return towReading;
}
std::optional<float> witnessDistance(const char* incident) {
    std::lock_guard<std::mutex> lock(gate);
    if(!desired.accepted || desired.incident!=incident || witnessIncident!=incident || witnessShift!=shift) return {};
    return witnessMetres;
}
Ped recordsSubject() {
    std::lock_guard<std::mutex> lock(gate);
    return desired.duty && shift==idShift?idSubject:Ped{};
}
Ped bookingSubject() {
    std::lock_guard<std::mutex> lock(gate);
    return desired.duty && idShift==shift?intakeSubject:Ped{};
}
std::wstring submitBooking(Action action,Ped subject,BookingForm form) {
    std::lock_guard<std::mutex> lock(gate);
    if(action!=Action::Book && action!=Action::Pickup) return ZW(L"Invalid intake action.");
    if(!desired.duty || !online || idShift!=shift || !subject.valid() || subject!=intakeSubject) return ZW(L"Booking subject changed. Select the prisoner again.");
    if(busy) return ZW(L"Finish the current patrol action first.");
    pending=Request{action,0,shift,subject,false,{},form}; busy=true;
    return {};
}
std::optional<bool> takeBooking() {
    std::lock_guard<std::mutex> lock(gate);
    while(!intakes.empty()) {
        const auto done=intakes.front(); intakes.pop_front();
        if(desired.duty && done.shift==shift) return done.assignment!=0 && done.assignment==desired.assignment;
    }
    return {};
}
TargetPrompt targetOptions() {
    std::lock_guard<std::mutex> lock(gate);
    return desired.duty?TargetPrompt{aimOptions,highlighted,highlightedCar}:TargetPrompt{};
}
FieldHint fieldHint(){
    std::lock_guard<std::mutex> lock(gate);
    if(!online || !desired.duty || currentFieldHint.generation!=shift)return {};
    if(currentFieldHint.action==Action::MarkTowVehicle)
        return fieldInteractionsAllowed && !busy && currentFieldHint.screenX>=0?currentFieldHint:FieldHint{};
    return currentFieldHint.native?FieldHint{}:currentFieldHint;
}
void allowFieldInteractions(bool allowed) {
    std::lock_guard<std::mutex> lock(gate);
    fieldInteractionsAllowed=allowed;
}
void sendField(FieldHint shown){
    std::lock_guard<std::mutex> lock(gate);
    if(!online || !desired.duty || !shown.label)return;
    if(!currentFieldHint.label || shown.generation!=shift || currentFieldHint.generation!=shift ||
       shown.action!=currentFieldHint.action || shown.ped!=currentFieldHint.ped || shown.car!=currentFieldHint.car){
        message=ZW(L"Field target changed. Face the person or vehicle and try again.");return;
    }
    const bool tow=shown.action==Action::MarkTowVehicle;
    if(tow && (!fieldInteractionsAllowed || busy || currentFieldHint.screenX<0))return;
    enqueueLocked(Request{shown.action,0,shift,shown.ped,true,shown.car,{},true,tow});
}
TargetPrompt towMarkOption(){
    std::lock_guard<std::mutex> lock(gate);
    return online && desired.duty && towHintShift==shift && towHintCar.valid()?TargetPrompt{MarkTowPrompt,{},towHintCar}:TargetPrompt{};
}
void sendTarget(Action action,TargetPrompt displayed) {
    std::lock_guard<std::mutex> lock(gate);
    if(action==Action::MarkTowVehicle){
        if(desired.duty && online && displayed.mask==MarkTowPrompt && towHintShift==shift && displayed.car.valid() && displayed.car==towHintCar){
            enqueueLocked(Request{action,0,shift,{},true,displayed.car});
        }
        return;
    }
    if(highlighted!=displayed.ped || highlightedCar!=displayed.car || aimOptions!=displayed.mask) return;
    if(desired.duty && online && !busy && (aimOptions&flagsFor(action))) {
        int seat=(aimOptions&FrontPrompt)?0:(aimOptions&RearLeftPrompt)?1:2;
        pending=Request{action,static_cast<uint64_t>(seat),shift,highlighted,true,highlightedCar}; busy=true;
    }
}
std::wstring result() {
    std::lock_guard<std::mutex> lock(gate);
    if(!message.empty() || sceneNotices.empty()) return std::exchange(message,{});
    auto next=std::move(sceneNotices.front());
    sceneNotices.pop_front();
    return next;
}
bool atMotorPool(gps::Position p) { return nearSite(MotorPool,{p.x,p.y,p.z,0}); }
Location motorPoolLocation() { return sites[MotorPool]; }
const std::vector<Entry>& vehicles(){return fleet;}
const std::vector<Entry>& weapons(){return kit;}
const std::vector<Entry>& uniforms(){return policeModels;}
}
