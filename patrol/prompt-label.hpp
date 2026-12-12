#pragma once
#include <windows.h>
#include <cstring>

namespace promptLabel {
// VISE 1.0.2.1 interaction_text profile, resolved against the supported Series X image.
// Verify the title's label command and its lock pair before calling any of them.
inline constexpr DWORD handler=0x45077b0, guard=0xaad44e0, acquire=0x4b40, release=0x4d9dab0, assign=0x20f48d0;
inline DWORD relative(const BYTE* base,DWORD displacement) {
    LONG offset;
    std::memcpy(&offset,base+displacement,sizeof(offset));
    return displacement+4+offset;
}
inline bool compatible(const BYTE* base) {
    if(!base)return false;
    auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE)return false;
    auto pe=reinterpret_cast<const IMAGE_NT_HEADERS64*>(base+dos->e_lfanew);
    if(pe->Signature!=IMAGE_NT_SIGNATURE || pe->FileHeader.TimeDateStamp!=0x6af783d4 ||
       pe->OptionalHeader.SizeOfImage<guard+64)return false;
    constexpr BYTE setter[]{0x41,0x56,0x56,0x57,0x53,0x48,0x83,0xec,0x38,0x48,0x89,0xd3};
    constexpr BYTE enter[]{0x41,0x57,0x41,0x56,0x56,0x57,0x55,0x53,0x48,0x83,0xec,0x28};
    constexpr BYTE leave[]{0x48,0x8b,0x01,0xff,0x49,0x10,0x75,0x2a};
    const DWORD impl=relative(base,handler+0x88);
    return impl<pe->OptionalHeader.SizeOfImage-0x20 && relative(base,impl+0x1a)==assign &&
        relative(base,handler+0x15)==guard && relative(base,handler+0x1a)==acquire &&
        relative(base,handler+0x94)==release && !std::memcmp(base+assign,setter,sizeof(setter)) &&
        !std::memcmp(base+acquire,enter,sizeof(enter)) && !std::memcmp(base+release,leave,sizeof(leave));
}
inline bool apply(BYTE* base,int id,const char* label) {
    using Lock=void (*)(void*);
    using Set=void (*)(int,const char*);
    __try {
        reinterpret_cast<Lock>(base+acquire)(base+guard);
        __try { reinterpret_cast<Set>(base+assign)(id,label); }
        __finally { reinterpret_cast<Lock>(base+release)(base+guard); }
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    return true;
}
inline bool set(int id,const char* label) {
    static auto base=reinterpret_cast<BYTE*>(GetModuleHandleW(ZW(L"larp-image-b99f876b74d4a77f.dll")));
    static bool enabled=compatible(base);
    if(enabled)enabled=apply(base,id,label);
    return enabled;
}
}
