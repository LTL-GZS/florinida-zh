#include "gps.hpp"
#include "patrol/fleet.hpp"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string_view>
#include "i18n/zh.hpp"

namespace gps {
bool validDestination(Position p) {
    // World XY uses signed 16-bit sectors of 32 units. Keep all input within
    // the representable world span, including user-supplied altitude.
    constexpr float limit=32767.f*32.f;
    return std::abs(p.x)<=limit && std::abs(p.y)<=limit && std::abs(p.z)<=limit;
}
namespace {
// VIper waypoint ABI for Scarlett 1.0.2.1. LARP names this mapped image after the
// original title hash. Check both relevant code sites as well as the image identity.
constexpr wchar_t imageName[]=L"larp-image-b99f876b74d4a77f.dll";
constexpr DWORD setterRva=0x022e06e0, managerRva=0x074fc268, getterRva=0x00d8a760;
constexpr BYTE setterBytes[]={0x48,0x83,0xec,0x38,0xc5,0xfb,0x10,0x02,0x48,0x8d,0x54,0x24,
    0x28,0x4d,0x89,0xc8,0xc5,0xfb,0x11,0x02,0xc5,0xfa,0x11,0x52,0x08,0xe8,0x52,0xfc,0xff,0xff};
constexpr BYTE getterBytes[]={0x48,0x8b,0x05,0x01,0x1b,0x77,0x06,0xc3};

bool accessible(const void* ptr,size_t n,const void* image=nullptr,bool code=false) {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(ptr,&region,sizeof(region)) || region.State!=MEM_COMMIT ||
        (region.Protect&PAGE_GUARD) || (image && region.AllocationBase!=image)) return false;
    DWORD access=region.Protect&0xff;
    bool readable=access==PAGE_READONLY || access==PAGE_READWRITE || access==PAGE_WRITECOPY;
    bool executable=access==PAGE_EXECUTE_READ || access==PAGE_EXECUTE_READWRITE || access==PAGE_EXECUTE_WRITECOPY;
    if (!(executable || (readable && !code))) return false;
    auto offset=reinterpret_cast<uintptr_t>(ptr)-reinterpret_cast<uintptr_t>(region.BaseAddress);
    return offset<=region.RegionSize && n<=region.RegionSize-offset;
}
BYTE* retailImage() {
    auto base=reinterpret_cast<BYTE*>(GetModuleHandleW(imageName));
    if(!base || !accessible(base,sizeof(IMAGE_DOS_HEADER),base)) return nullptr;
    auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE || dos->e_lfanew<=0 || dos->e_lfanew>0x10000) return nullptr;
    auto nt=reinterpret_cast<const IMAGE_NT_HEADERS64*>(base+dos->e_lfanew);
    if(!accessible(nt,sizeof(*nt),base) || nt->Signature!=IMAGE_NT_SIGNATURE ||
        nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64 || nt->FileHeader.TimeDateStamp!=0x6af783d4 ||
        nt->OptionalHeader.SizeOfImage!=0x0b06d000) return nullptr;
    return base;
}
template<class T> T load(const BYTE* at) {
    T value;
    std::memcpy(&value,at,sizeof(value));
    return value;
}
constexpr DWORD clearRva=0x022adaa0, terrainRva=0x04e78810, groundRva=0x019afe80;
constexpr BYTE clearBytes[]{0x41,0x89,0xd1,0x31,0xd2,0x45,0x31,0xc0,0xe9,0x43,0,0,0};
constexpr BYTE terrainBytes[]{0x56,0x57,0x53,0x48,0x81,0xec,0x80,0,0,0,0xc5,0x78,0x29,0x54,0x24,0x70,0xc5,0x78,0x29,0x4c,0x24,0x60};
constexpr BYTE groundBytes[]{0x56,0x57,0x48,0x83,0xec,0x38,0xc5,0xf8,0x28,0x01,0xc4,0xe2,0x79,0x18,0x0d,0xb9,0x70,0x61,0x04};
constexpr BYTE pedGetter[]{0x84,0xc9,0x75,0x08,0x48,0x8b,0x05,0xfd,0x6a,0x6a,0x0a,0xc3};
template<size_t N> bool matches(BYTE* base,DWORD rva,const BYTE (&bytes)[N]) {
    return accessible(base+rva,N,base,true) && !std::memcmp(base+rva,bytes,N);
}
bool activeSlot(const BYTE* mgr) { return load<uintptr_t>(mgr+8)!=0 || mgr[0x2e]!=0; }
bool routedTo(const BYTE* mgr,Point target) {
    return activeSlot(mgr) && std::abs(load<float>(mgr+0x14)-target.x)<1.f &&
           std::abs(load<float>(mgr+0x18)-target.y)<1.f;
}
constexpr DWORD pedMove=0x052ae150, carMove=0x01a57430, infoLookup=0x04da6540,
                seatLookup=0x04dd7540, vehicleLookup=0x00bc0170;
constexpr BYTE pedMoveBytes[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x83,0xec,0x58};
constexpr BYTE carMoveBytes[]{0x56,0x57,0x53,0x48,0x81,0xec,0x90,0,0,0,0x8a,0x9c,0x24,0xd0,0,0,0};
constexpr BYTE componentBytes[]{0x89,0xc8,0x25,0,0,0x3e,0,0x3d,0,0,6,0,0x75,0x3a};
constexpr BYTE vehicleLookupBytes[]{0x81,0xf9,0xff,0xff,1,0,0x75,3,0x31,0xc0,0xc3,0x48,0x8b,0x15,0x46,0xe7,0xff,9};

bool teleportLayout(BYTE* base) {
    return matches(base,0x004b0330,pedGetter) && matches(base,pedMove,pedMoveBytes) &&
        matches(base,infoLookup,componentBytes) && matches(base,seatLookup,componentBytes) &&
        accessible(base+0x062f7170+0x178,sizeof(void*),base) &&
        load<BYTE*>(base+0x062f7170+0x178)==base+pedMove;
}
Result movePlayer(BYTE* base,Position p) {
    if(!validDestination(p) || !teleportLayout(base)) return Result::Unsupported;
    BYTE* ped=load<BYTE*>(base+0x0ab56e38);
    if(!ped || !accessible(ped,0xa0) || load<BYTE*>(ped)!=base+0x062f7170) return Result::NotReady;
    using Lookup=BYTE* (*)(unsigned);
    unsigned id=load<unsigned>(ped+0x9c);
    BYTE* infoComponent=reinterpret_cast<Lookup>(base+infoLookup)(id);
    BYTE* seat=reinterpret_cast<Lookup>(base+seatLookup)(id);
    BYTE* vehicle=nullptr;
    if(infoComponent) {
        if(!accessible(infoComponent,0x1088)) return Result::NotReady;
        BYTE* info=load<BYTE*>(infoComponent+0x1080);
        if(info && !accessible(info,252)) return Result::NotReady;
        if(info && (info[180]&2)) {
            if(!matches(base,vehicleLookup,vehicleLookupBytes)) return Result::Unsupported;
            vehicle=reinterpret_cast<Lookup>(base+vehicleLookup)(load<unsigned>(info+248));
            if(!vehicle) return Result::NotReady;
        }
    }
    if(seat) {
        if(!accessible(seat,2208)) return Result::NotReady;
        if(load<unsigned>(seat+16)&0x20) {
            auto seated=reinterpret_cast<BYTE*>(load<uintptr_t>(seat+2200)&~uintptr_t(15));
            if(!seated || (vehicle && seated!=vehicle)) return Result::NotReady;
            vehicle=seated;
        }
    }
    BYTE* entity=vehicle?vehicle:ped;
    if(!accessible(entity,0x80)) return Result::NotReady;
    BYTE* vt=load<BYTE*>(entity);
    if(!vt || !accessible(vt,0x180,base)) return Result::Unsupported;
    BYTE* fn=load<BYTE*>(vt+0x178);
    if(fn!=base+(vehicle?carMove:pedMove) || (vehicle && !matches(base,carMove,carMoveBytes)))
        return Result::Unsupported;
    alignas(16) const float dest[]{p.x,p.y,p.z,0};
    using Move=void (*)(void*,const float*,BYTE,BYTE,BYTE);
    reinterpret_cast<Move>(fn)(entity,dest,1,1,1);
    if(!accessible(entity,0x80)) return Result::Unconfirmed;
    const float x=load<float>(entity+0x70)+32.f*load<int16_t>(entity+0x7c);
    const float y=load<float>(entity+0x74)+32.f*load<int16_t>(entity+0x7e);
    return std::abs(x-p.x)<2 && std::abs(y-p.y)<2 && std::abs(load<float>(entity+0x78)-p.z)<2
        ? Result::Moved : Result::Unconfirmed;
}
std::mutex landingGate;
std::optional<Position> streamPosition;
std::optional<float> streamedFloor;
// This exact point was recorded at the player's feet. Adjacent calls can be
// under a canopy or inside a building, so never extend this datum across town.
std::optional<float> surveyedFloor(Point p) {
    if(std::hypot(p.x+2143.64f,p.y+5226.41f)<=.75f) return 3.51f;
    return {};
}
// Player-surveyed outdoor motor pool pad. Map pins on the station building
// can carry a roof or UI elevation. Land vehicles in the forecourt instead.
std::optional<Position> stationLanding(Position pin) {
    constexpr Position pickup{-2767.338f,-6233.175f,3.827f};
    constexpr Position pad{-2749.557f,-6235.724f,3.661f};
    const float dx=pin.x-pickup.x,dy=pin.y-pickup.y;
    if(dx*dx+dy*dy>40.f*40.f) return {};
    return pad;
}
// A map pin may store a UI elevation. Confirm a surface close to the terrain
// sample before moving. A height-map sample alone cannot support the actor.
bool landingFloor(Position point,float terrain,float& floor,bool (*surface)(Position,float&)=collisionFloor) {
    if(const auto survey=surveyedFloor({point.x,point.y})) {
        float hit=0;
        if(!surface({point.x,point.y,*survey+1.5f},hit) || !std::isfinite(hit) || std::abs(hit-*survey)>1.5f) return false;
        floor=hit;return true;
    }
    if(!std::isfinite(terrain)) return false;
    for(float base:{std::abs(point.z-terrain)<=12.f && point.z!=0.f?point.z:terrain,terrain}) {
        Position probe{point.x,point.y,base+3.f};
        float hit=0;
        if(surface(probe,hit) && std::isfinite(hit) && hit<=probe.z && hit>=base-12.f) {
            floor=hit; return true;
        }
    }
    return false;
}
Result update(Action action, Position p, float& height) {
    BYTE* base=retailImage();
    if(!base) return Result::Unsupported;
    if(action==Action::ToCoords) return movePlayer(base,p);
    if(!matches(base,getterRva,getterBytes) || !accessible(base+managerRva,sizeof(void*),base))
        return Result::Unsupported;
    if(action==Action::Place && !matches(base,setterRva,setterBytes)) return Result::Unsupported;
    BYTE* mgr=load<BYTE*>(base+managerRva);
    if(!mgr || !accessible(mgr,0x30)) return Result::NotReady;
    if(action==Action::Clear || action==Action::ClearIfAt) {
        if(action==Action::ClearIfAt && !routedTo(mgr,{p.x,p.y})) return Result::Cleared;
        if(!activeSlot(mgr)) return Result::Cleared;
        if(!matches(base,clearRva,clearBytes)) return Result::Unsupported;
        using ClearWaypoint=void (*)(void*,unsigned);
        reinterpret_cast<ClearWaypoint>(base+clearRva)(mgr,0);
        return load<BYTE*>(base+managerRva)==mgr && accessible(mgr,0x30) && !activeSlot(mgr)
            ? Result::Cleared : Result::Unconfirmed;
    }

    if(action==Action::ToWaypoint) {
        if(!activeSlot(mgr)) return Result::NoWaypoint;
        p={load<float>(mgr+0x14),load<float>(mgr+0x18),load<float>(mgr+0x1c)};
        if(!validDestination(p)) return Result::Unconfirmed;
        if(auto pad=stationLanding(p)) return movePlayer(base,{pad->x,pad->y,pad->z+.45f});
        if(!matches(base,terrainRva,terrainBytes)) return Result::Unsupported;
        const float terrain=reinterpret_cast<float (*)(float,float)>(base+terrainRva)(p.x,p.y);
        const auto groundSeed=surveyedFloor({p.x,p.y}).value_or(terrain);
        if(!std::isfinite(groundSeed)) return Result::NoHeight;
        float floor=0;
        if(!landingFloor(p,terrain,floor)) {
            std::lock_guard<std::mutex> lock(landingGate);
            if(streamPosition && streamPosition->x==p.x && streamPosition->y==p.y && streamPosition->z==groundSeed && streamedFloor) floor=*streamedFloor;
            else {
                streamPosition=Position{p.x,p.y,groundSeed};
                streamedFloor.reset();
                return Result::NoHeight;
            }
        }
        return movePlayer(base,{p.x,p.y,floor+.65f});
    }
    float z=0;
    auto ground=destinationHeight({p.x,p.y},z);
    if(ground!=Result::Set) return ground;
    alignas(16) const float xy[]{p.x,p.y,z,0.f};
    using SetWaypoint=void (*)(void*,const float*,float,uintptr_t);
    reinterpret_cast<SetWaypoint>(base+setterRva)(mgr,xy,z,0);
    if(load<BYTE*>(base+managerRva)!=mgr || !accessible(mgr,0x30)) return Result::Unconfirmed;
    height=z; // The game may normalize the map pin's elevation independently of the route.
    return routedTo(mgr,{p.x,p.y}) ? Result::Set : Result::Unconfirmed;
}

UINT requestMessage() {
    static const UINT msg=RegisterWindowMessageW(ZW(L"TKFR.Dispatch.PlaceDestination.1"));
    return msg;
}
// LARP 1.2.4 keeps the title WndProc in process-local storage. Its GPU host
// appends the build and frame counters to the title window's original caption.
// Read that stored text without sending WM_GETTEXT to a busy title thread.
bool titleWindow(HWND game) {
    if(!game || !IsWindowVisible(game) || GetAncestor(game,GA_ROOT)!=game ||
       GetWindow(game,GW_OWNER) || (GetWindowLongPtrW(game,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)) return false;
    if(GetPropW(game,ZW(L"larp.wndproc"))) return true; // older LARP host
    wchar_t text[512]{};
    const int length=InternalGetWindowText(game,text,static_cast<int>(std::size(text)));
    if(length<=0) return false;
    const std::wstring_view caption(text,static_cast<size_t>(length));
    return caption==ZW(L"Americas") || caption.find(ZW(L" | LarpCity "))!=std::wstring_view::npos;
}
// The TKFR input thread owns the request lifecycle. The one-shot callback runs
// on the same process's LARP title-window thread when it pumps its next message.
std::mutex gate;
HHOOK hook;
HWND window;
WPARAM ticket;
Position target;
Action pendingAction;
float completedZ;
Result status=Result::Idle;
bool executing;
ULONGLONG deadline;
ULONGLONG retryAt;
ULONGLONG regularMessageAfter;
bool waitingForGround=false;
std::optional<Position> lastConfirmedRoute;
Result expiry() {return waitingForGround?Result::NoHeight:Result::TimedOut;}
bool normalTitleMessage(UINT id) {
    return (id>=WM_KEYFIRST && id<=WM_KEYLAST) || (id>=WM_MOUSEFIRST && id<=WM_MOUSELAST) ||
           id==WM_PAINT || id==WM_TIMER;
}
LRESULT CALLBACK deliver(int code,WPARAM remove,LPARAM payload) {
    if(code==HC_ACTION && remove==PM_REMOVE) {
        auto msg=reinterpret_cast<MSG*>(payload);
        const bool privateMessage=msg->message==requestMessage();
        if(privateMessage || normalTitleMessage(msg->message)) {
            Position destination{};
            Action action{};
            bool claimed=false;
            {
                std::lock_guard<std::mutex> lock(gate);
                const auto now=GetTickCount64();
                // A message loop may be filtering for keyboard or rendering messages.
                // Its normal title-window traffic runs on the same verified owner thread.
                if(status==Result::Waiting && !executing && msg->hwnd==window &&
                   (privateMessage?msg->wParam==ticket:(pendingAction==Action::ToWaypoint && now>=regularMessageAfter)) &&
                   (!retryAt || now>=retryAt)) {
                    if(now>=deadline) status=expiry();
                    else {
                        executing=true;
                        destination=target;
                        action=pendingAction;
                        claimed=true;
                        retryAt=0;
                    }
                }
            }
            if(claimed) {
                float z=0;
                Result result=update(action,destination,z);
                std::lock_guard<std::mutex> lock(gate);
                completedZ=z;
                const auto now=GetTickCount64();
                if(action==Action::ToWaypoint && result==Result::NoHeight) {
                    if(!waitingForGround) {waitingForGround=true;deadline=now+6000;}
                    if(now<deadline) retryAt=now+200;
                    else status=Result::NoHeight;
                } else {
                    status=result;
                    if(action==Action::Place && result==Result::Set)
                        lastConfirmedRoute=Position{destination.x,destination.y,surveyedFloor({destination.x,destination.y}).value_or(z)};
                    else if(result==Result::Cleared || result==Result::NoWaypoint) lastConfirmedRoute.reset();
                }
                executing=false;
            }
        }
    }
    return CallNextHookEx(nullptr,code,remove,payload);
}
}
std::optional<Position> landingStreamRequest() {
    std::lock_guard<std::mutex> lock(landingGate);
    return streamPosition;
}
float landingProbeHeight(Position request) {
    if(const auto survey=surveyedFloor({request.x,request.y})) return *survey+1.5f;
    return request.z+8.f;
}
void confirmStreamFloor(Position request,float height) {
    std::lock_guard<std::mutex> lock(landingGate);
    const auto survey=surveyedFloor({request.x,request.y});
    if(streamPosition && streamPosition->x==request.x && streamPosition->y==request.y &&
       streamPosition->z==request.z && std::isfinite(height) && height>=request.z-12.f && height<=request.z+8.f &&
       (!survey || std::abs(height-*survey)<=1.5f))
        streamedFloor=height;
}
bool collisionFloor(Position probe,float& z) {
    auto base=retailImage();
    if(!base || !matches(base,groundRva,groundBytes)) return false;
    using Ground=bool (*)(const float*,float*,float*);
    alignas(16) float from[]{probe.x,probe.y,probe.z,0.f}, normal[4]{};
    float surface=0;
    if(!reinterpret_cast<Ground>(base+groundRva)(from,&surface,normal) || !std::isfinite(surface)) return false;
    z=surface;
    return true;
}
Result destinationHeight(Point p,float& z) {
    auto base=retailImage();
    if(!base) return Result::Unsupported;
    // The height map also covers distant scenes. Refine to the local collision
    // surface when loaded, probing near terrain to avoid a filling-station roof.
    if(!matches(base,terrainRva,terrainBytes)) return Result::Unsupported;
    using Terrain=float (*)(float,float);
    z=reinterpret_cast<Terrain>(base+terrainRva)(p.x,p.y);
    if(!std::isfinite(z)) return Result::NoHeight;
    bool found=z!=0.f;
    if(collisionFloor({p.x,p.y,z+3.f},z)) found=true;
    if(!found) return Result::NoHeight;
    return Result::Set;
}
static BYTE* fromHandle(BYTE* base,Entity entity) {
    constexpr BYTE bytes[]{0x56,0x48,0x83,0xec,0x20,0xe8,0x56,0x71,0x0e,0x00};
    if(!base || !entity.valid() || !matches(base,0x350170,bytes)) return nullptr;
    return reinterpret_cast<BYTE*(*)(const Entity*)>(base+0x350170)(&entity);
}
bool queueWeapon(Ped recipient,unsigned hash,unsigned rounds) {
    BYTE* base=retailImage();
    constexpr BYTE inventory[]{0x48,0x83,0xec,0x28,0xe8,0x17,0,0,0,0x48,0x85,0xc0,0x74,9,0x48,0x8b};
    constexpr BYTE give[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x81,0xec,0xd8};
    if(!base || !matches(base,0x050ab0d0,inventory) ||
       !matches(base,0x02ee4c60,give)) return false;
    BYTE* ped=fromHandle(base,recipient);
    if(!ped || !accessible(ped,0xa0)) return false;
    auto bag=reinterpret_cast<BYTE*(*)(unsigned)>(base+0x050ab0d0)(load<unsigned>(ped+0x9c));
    if(!bag || !accessible(bag,0x1a0)) return false;
    alignas(16) unsigned request[0x88/4]{},callback[0x70/4]{},transaction=0;
    request[0x64/4]=hash;
    request[0x70/4]=0xbc93f7c8;
    request[0x74/4]=rounds;
    request[0x78/4]=0xa1212100;
    reinterpret_cast<void(*)(void*,unsigned*,const void*,const void*)>(base+0x02ee4c60)(bag+0x190,&transaction,request,callback);
    return transaction!=0;
}
bool nameBlip(unsigned id,const char* label) {
    auto base=retailImage();
    constexpr BYTE manager[]{0x48,0x8b,0x05,0x89,0x03,0xd8,0x08,0xc3};
    constexpr BYTE find[]{0x56,0x48,0x83,0xec,0x30,0x48,0x8d,0x74,0x24,0x28,0x49,0x89,0xf0};
    constexpr BYTE make[]{0x41,0x56,0x56,0x57,0x53,0x48,0x83,0xec,0x28,0x48,0x89,0xd6};
    constexpr BYTE set[]{0x56,0x57,0x53,0x48,0x83,0xec,0x20,0x8a,0x81,0x4b,1,0,0};
    constexpr BYTE free[]{0x56,0x48,0x83,0xec,0x20,0x31,0xd2,0x48,0x89,0xce};
    if(!base || !matches(base,0xc1a840,manager) || !matches(base,0xc1a850,find) ||
       !matches(base,0x375e010,make) || !matches(base,0xc1b770,set) || !matches(base,0xc1b950,free)) return false;
    auto mgr=load<void*>(base+0x0999abd0);
    if(!mgr) return false;
    auto b=reinterpret_cast<void*(*)(void*,unsigned)>(base+0xc1a850)(mgr,id);
    if(!b) return false;
    alignas(16) BYTE name[16]{};
    reinterpret_cast<void*(*)(void*,const char*,BYTE)>(base+0x375e010)(name,label,1);
    reinterpret_cast<void(*)(void*,void*)>(base+0xc1b770)(b,name);
    reinterpret_cast<void(*)(void*)>(base+0xc1b950)(name);
    return true;
}
namespace {
template<class T> bool readLocal(uintptr_t address,T& value) {
    SIZE_T count=0;
    return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),&value,sizeof(value),&count) && count==sizeof(value);
}
// GET_ENTITY_HEADING on Scarlett 1.0.2.1 resolves a seated ped's reference
// transform before reading its basis. XYZ always comes from the ped itself.
bool headingBasis(uintptr_t image,const BYTE* entity,float& rightY,float& forwardY) {
    if(entity[0x30]!=3) return true;
    const auto id=load<uint32_t>(entity+0x9c);
    if((id&0x3e0000)!=0x60000) return true;
    uint32_t stride{};
    uintptr_t indices{},pools{};
    if(!readLocal(image+0xabbeecc,stride) || !readLocal(image+0xabbeed8,indices) || !indices) return false;
    const uint32_t index=(id&0x1ffff)*stride+0x47;
    uint16_t slot{};
    if(!readLocal(indices+sizeof(slot)*uintptr_t(index),slot)) return false;
    if(slot==0xffff) return true;
    struct Pool { uintptr_t base,stride; } pool{};
    if(!readLocal(image+0xabbeee8,pools) || !pools || !readLocal(pools+0x470,pool) || !pool.base) return false;
    const uintptr_t component=pool.base+slot*pool.stride;
    BYTE flags{};
    if(!readLocal(component+0x10,flags)) return false;
    if(!(flags&0x20)) return true;
    uintptr_t seated{};
    if(!readLocal(component+0x898,seated)) return false;
    if(!seated) return true;
    float rows[5]{};
    if(!readLocal(seated+0x44,rows)) return false;
    rightY=rows[0];
    forwardY=rows[4];
    return true;
}
}
bool playerPosition(Position& out,std::optional<float>* heading) {
    if(heading) heading->reset();
    BYTE* base=retailImage();
    if(!base || !matches(base,0x004b0330,pedGetter)) return false;
    auto slot=base+0x0ab56e38;
    if(!accessible(slot,sizeof(void*),base)) return false;
    const BYTE* ped=load<BYTE*>(slot);
    if(!ped) return false;
    BYTE entity[0xa0];
    if(!readLocal(reinterpret_cast<uintptr_t>(ped),entity)) return false;
    const BYTE* matrix=entity+0x40;
    for(int row=0;row<3;++row) {
        float length2=0;
        for(int c=0;c<3;++c) {
            float axis=load<float>(matrix+16*row+4*c);
            length2+=axis*axis;
        }
        if(!(length2>0.90f && length2<1.11f)) return false;
    }
    out={load<float>(matrix+48)+32.f*load<int16_t>(matrix+60),
         load<float>(matrix+52)+32.f*load<int16_t>(matrix+62),load<float>(matrix+56)};
    if(!std::isfinite(out.x) || !std::isfinite(out.y) || !std::isfinite(out.z)) return false;
    if(heading) {
        float rightY=load<float>(matrix+4), forwardY=load<float>(matrix+20);
        if(headingBasis(reinterpret_cast<uintptr_t>(base),entity,rightY,forwardY) && std::isfinite(rightY) && std::isfinite(forwardY)) {
            float angle=std::atan2(rightY,forwardY);
            *heading=angle<0?angle+6.283185307179586f:angle;
        }
    }
    return load<BYTE*>(slot)==ped;
}
Result request(HWND game,Point destination,Action action,float z) {
    if(!validDestination({destination.x,destination.y,z}) || !retailImage())
        return Result::Unsupported;
    DWORD pid=0;
    DWORD tid=GetWindowThreadProcessId(game,&pid);
    if(!tid || pid!=GetCurrentProcessId() || !titleWindow(game) || !requestMessage())
        return Result::NotReady;
    std::lock_guard<std::mutex> lock(gate);
    if(hook) return Result::Waiting;
    hook=SetWindowsHookExW(WH_GETMESSAGE,deliver,nullptr,tid);
    if(!hook) return Result::NotReady;
    target={destination.x,destination.y,z};
    pendingAction=action;
    window=game;
    ++ticket;
    const auto now=GetTickCount64();
    deadline=now+(action==Action::ToWaypoint?4500:2500);
    regularMessageAfter=now+200;
    waitingForGround=false;
    if(action==Action::ToWaypoint && lastConfirmedRoute) {
        // Preload only. The delivery callback still reads the actual active waypoint.
        std::lock_guard<std::mutex> streamLock(landingGate);
        streamPosition=lastConfirmedRoute;
        streamedFloor.reset();
    }
    retryAt=0;
    status=Result::Waiting;
    if(!PostMessageW(window,requestMessage(),ticket,0)) status=Result::NotReady;
    return Result::Waiting;
}
Result poll(float* confirmedZ) {
    HHOOK finished=nullptr;
    Result result;
    {
        std::lock_guard<std::mutex> lock(gate);
        if(status==Result::Waiting && !executing) {
            const auto now=GetTickCount64();
            if(now>=deadline) status=expiry();
            else if(retryAt && now>=retryAt) {
                retryAt=0;
                if(!PostMessageW(window,requestMessage(),ticket,0)) status=Result::NotReady;
            }
        }
        result=status;
        if(result==Result::Set && confirmedZ) *confirmedZ=completedZ;
        if(result!=Result::Waiting && hook) {
            finished=hook;
            hook=nullptr;
            status=Result::Idle;
            std::lock_guard<std::mutex> streamLock(landingGate);
            streamPosition.reset();
            streamedFloor.reset();
        }
    }
    if(finished) UnhookWindowsHookEx(finished);
    return result;
}
const wchar_t* description(Result r) {
    switch(r) {
        case Result::Unsupported: return ZW(L"GPS unavailable for this game build.");
        case Result::NotReady: return ZW(L"GPS is not ready. Return to gameplay and retry.");
        case Result::Unconfirmed: return ZW(L"GPS change could not be confirmed. Retry.");
        case Result::TimedOut: return ZW(L"The game did not process the GPS request. Retry.");
        case Result::Waiting: return ZW(L"Updating GPS...");
        case Result::NoHeight: return ZW(L"Ground height unavailable. Retry in free roam.");
        case Result::NoWaypoint: return ZW(L"Set a GPS waypoint first.");
        case Result::Moved: return ZW(L"Teleport confirmed.");
        default: return ZW(L"");
    }
}
}

// VIper's Scarlett 1.0.2.1 script-handle and vehicle appearance interfaces.
bool fleet::hasAppearance(Vehicle car) {
    using namespace gps;
    auto base=retailImage();
    constexpr BYTE appearanceBytes[]{0x89,0xc8,0x25,0x00,0x00,0x3e,0x00,0x3d,0x00,0x00,0x04,0x00};
    if(!base || !matches(base,0x4e68150,appearanceBytes)) return false;
    auto entity=fromHandle(base,car);
    if(!accessible(entity,0xa0)) return false;
    auto comp=reinterpret_cast<BYTE*(*)(unsigned)>(base+0x4e68150)(load<unsigned>(entity+0x9c));
    return accessible(comp,784);
}

// The Scarlett item database uses relative offsets. Take a bounded read-only
// snapshot of candidate item IDs; ViceHook confirms slot and RGB on its fiber.
// Layout documented in Kerosene's src/vehmods.cpp for this title image.
static bool itemPointer(const void* ptr) {
    const auto address=reinterpret_cast<uintptr_t>(ptr);
    return address>=65536 && (address>>47)==0;
}
bool fleet::readSlot(Vehicle car,unsigned slot,unsigned& item) {
    using namespace gps;
    constexpr BYTE getBytes[]{0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x53,0x48,0x83,0xec,0x30,0x48,0x89,0xce};
    constexpr BYTE vehicleBytes[]{0x56,0x48,0x83,0xec,0x20,0xe8,0x76,0x22,0x70,0xff};
    constexpr BYTE recordBytes[]{0xb8,0x11,0x05,0,0,0x48,0x8d,0x15,0xd4,0x71,0xd5,0x05};
    auto base=retailImage();
    if(!base || !car.valid() || !matches(base,0x01244dc0,getBytes) ||
       !matches(base,0xd35050,vehicleBytes) || !matches(base,0x4e681d0,recordBytes)) return false;
    __try {
        const BYTE* entity=reinterpret_cast<const BYTE*(*)(const Vehicle*)>(base+0xd35050)(&car);
        if(!accessible(entity,0xa0)) return false;
        auto ecs=load<unsigned>(entity+0x9c);
        if(!ecs || !reinterpret_cast<const BYTE*(*)(unsigned)>(base+0x4e681d0)(ecs)) return false;
        item=0;
        reinterpret_cast<void(*)(unsigned*,unsigned,unsigned)>(base+0x1244dc0)(&item,ecs,slot);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
static unsigned primaryPaintCandidate(const BYTE* entry) {
    using gps::load;
    __try {
        if(entry[0x19]!=1) return 0;
        const auto hash=load<unsigned>(entry+0x20);
        const auto meta=load<const BYTE*>(entry+0x10);
        if(itemPointer(meta) && load<unsigned>(meta+0xc)==0xfdb508cb) return hash;
        const auto traits=load<const unsigned*>(entry+0x50);
        const auto total=load<unsigned>(entry+0x2c);
        const unsigned first=entry[0x70];
        if(itemPointer(traits) && total>first && total-first<=64)
            for(unsigned j=0;j<total-first;++j) if(traits[entry[0x71]+j]==3) return hash;
        return 0;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return 0;}
}
static size_t collectPaint(BYTE* base,unsigned* output,size_t capacity) {
    using gps::load;
    __try {
        auto catalog=load<BYTE*>(base+0x0ab83eb8);
        auto items=load<BYTE*>(base+0x0ab83ec0);
        if(!itemPointer(catalog) || !itemPointer(items)) return 0;
        const auto count=load<unsigned>(catalog+0x14);
        auto offsets=load<const unsigned*>(catalog+0x18);
        if(!count || count>262144 || !itemPointer(offsets)) return 0;
        size_t found=0;
        for(unsigned i=0;i<count && found<capacity;++i) {
            if(!offsets[i]) continue;
            if(auto hash=primaryPaintCandidate(items+offsets[i])) output[found++]=hash;
        }
        return found;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return 0;}
}
std::vector<unsigned> fleet::paintCandidates() {
    auto base=gps::retailImage();
    if(!base || !gps::accessible(base+0x0ab83eb8,16,base)) return {};
    std::vector<unsigned> hashes(65536);
    hashes.resize(collectPaint(base,hashes.data(),hashes.size()));
    return hashes;
}
