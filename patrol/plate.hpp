// Read the title's existing eight-character plate field on the script fiber.
// Scarlett 1.0.2.1 layout documented in Geckomacabre/VIMenu, vi_addr.hpp.
static bool plateLayout(const BYTE* base) {
    constexpr BYTE vehicleCode[]{0x56,0x48,0x83,0xec,0x20,0xe8,0x76,0x22,0x70,0xff};
    constexpr BYTE recordCode[]{0xb8,0x11,0x05,0,0,0x48,0x8d,0x15,0xd4,0x71,0xd5,0x05};
    return base && !memcmp(base+0xd35050,vehicleCode,sizeof(vehicleCode)) &&
           !memcmp(base+0x4e681d0,recordCode,sizeof(recordCode));
}
static bool readPlateBytes(Vehicle car,char (&out)[8]) {
    auto base=reinterpret_cast<const BYTE*>(GetModuleHandleW(ZW(L"larp-image-b99f876b74d4a77f.dll")));
    if(!car.valid()) return false;
    __try {
        if(!plateLayout(base)) return false;
        using ResolveVehicle=const BYTE* (*)(const Vehicle*);
        using ResolveRecord=const BYTE* (*)(uint32_t);
        const auto entity=reinterpret_cast<ResolveVehicle>(base+0xd35050)(&car);
        if(!entity) return false;
        uint32_t handle;
        memcpy(&handle,entity+0x9c,sizeof(handle));
        const auto record=reinterpret_cast<ResolveRecord>(base+0x4e681d0)(handle);
        if(!record) return false;
        memcpy(out,record+0x508,sizeof(out));
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static bool readPlate(Vehicle car,std::wstring& value) {
    char bytes[8]{};
    if(!readPlateBytes(car,bytes)) return false;
    std::wstring plate;
    for(char c:bytes) {
        if(!c) break;
        if(c!=' ' && !(c>='0' && c<='9') && !(c>='A' && c<='Z')) return false;
        plate.push_back(c);
    }
    const auto first=plate.find_first_not_of(L' ');
    if(first==plate.npos) return false;
    value=plate.substr(first,plate.find_last_not_of(L' ')-first+1);
    return true;
}
