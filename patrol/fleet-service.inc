// Kerosene vehcustom/nokey document these title APIs; all calls run on the story script fiber.
constexpr unsigned primaryPaintSlot=0xfdb508cb, rimSlot=0x5fbd8e4d;
constexpr uint64_t removePart=0xBAF45734DD937C4Eull, itemSlot=0xAC7E989CA0303B7Aull, paintRgb=0xCC9674C536710C5Cull;
constexpr uint64_t unlockDoor=0xF8A2AA2669087595ull, immobilizerA=0xE0EF4FFB6A7C23C7ull, immobilizerB=0xEF7185CF3B34C7C6ull;
constexpr uint64_t playerOwned=0x12C6863A44A5C057ull, stolenFlag=0x200DA36593CD037Eull;
bool canIssueKeys() {
    for(auto id:{unlockDoor,immobilizerA,immobilizerB,playerOwned,stolenFlag})
        if(!vh::runtime.exists(id)) return false;
    return true;
}
void applyFleetKeys(Vehicle car) {
    vh::invoke<void>(playerOwned,car,TRUE);
    vh::invoke<void>(stolenFlag,car,FALSE);
    vh::invoke<void>(unlockDoor,car,1);
    vh::invoke<void>(immobilizerA,car,FALSE);
    vh::invoke<void>(immobilizerB,car,FALSE);
}
struct KeyDelivery {Vehicle car; ULONGLONG issued; bool repeated;};
std::vector<KeyDelivery> keyDeliveries;
void finishFleetKeys(ULONGLONG now) {
    for(auto it=keyDeliveries.begin();it!=keyDeliveries.end();) {
        const auto elapsed=now-it->issued;
        if(!exists(it->car)) {it=keyDeliveries.erase(it); continue;}
        if(elapsed>=4000) {applyFleetKeys(it->car); it=keyDeliveries.erase(it); continue;}
        if(!it->repeated && elapsed>=1000) {applyFleetKeys(it->car); it->repeated=true;}
        ++it;
    }
}
constexpr std::array<std::array<int,3>,4> paintTargets{{{240,240,240},{12,12,14},{17,36,68},{165,170,178}}};
unsigned fittedSlot(Vehicle car,unsigned slot) {
    unsigned item=0;
    if(::fleet::readSlot(car,slot,item)) return item;
    return vh::invoke<unsigned>(getPart,car,slot);
}
std::wstring wheelKey(uint64_t model) {
    wchar_t value[24]{};
    swprintf_s(value,ZW(L"%016llX"),static_cast<unsigned long long>(model));
    return value;
}
unsigned observedFleetRim(const ::fleet::Trim& trim) {
    if(path.empty() || !vh::runtime.exists(itemSlot)) return 0;
    wchar_t value[24]{},*end=nullptr;
    GetPrivateProfileStringW(ZW(L"FleetWheels"),wheelKey(trim.model).c_str(),ZW(L""),value,24,path.c_str());
    if(wcslen(value)!=8) return 0;
    auto rim=wcstoul(value,&end,16);
    return rim && !*end && vh::invoke<unsigned>(itemSlot,rim)==rimSlot?rim:0;
}
std::wstring saveWheels(Vehicle car,const ::fleet::Trim& trim) {
    const auto rim=fittedSlot(car,rimSlot);
    if(!rim || rim==rimSlot || !vh::runtime.exists(itemSlot) || vh::invoke<unsigned>(itemSlot,rim)!=rimSlot)
        return ZW(L"Could not read the wheels on this vehicle.");
    wchar_t hex[12]{};
    swprintf_s(hex,ZW(L"%08X"),rim);
    if(path.empty() || !WritePrivateProfileStringW(ZW(L"FleetWheels"),wheelKey(trim.model).c_str(),hex,path.c_str()))
        return ZW(L"Could not save this wheel selection.");
    return std::wstring(ZW(L"Wheels saved for future "))+trim.label+ZW(L" units.");
}
std::wstring cycleWheels(Vehicle car,const ::fleet::Trim& trim) {
    if(!vh::runtime.exists(removePart)) return ZW(L"Wheel changes unavailable on this build.");
    const auto current=fittedSlot(car,rimSlot);
    if(!current || current==rimSlot) return ZW(L"Current wheel item unreadable.");
    // Each alternative is a model in this chassis's catalog in the rims slot.
    const auto standard=::fleet::stockRim(trim);
    const auto alternate=trim.model==::fleet::marked[0].model || trim.model==::fleet::marked[1].model?0xad78e3e0u:0xabb1e036u;
    const auto next=current==standard?alternate:standard;
    vh::invoke<void>(removePart,car,current);
    vh::invoke<void>(installPart,car,next,FALSE);
    for(int tick=0;tick<30 && exists(car);++tick) {
        if(fittedSlot(car,rimSlot)==next) return saveWheels(car,trim);
        vh::runtime.wait(0);
    }
    if(exists(car)) vh::invoke<void>(installPart,car,current,FALSE);
    return ZW(L"Wheel change unconfirmed. Original wheels requested.");
}
std::array<unsigned,4> matchPaints(const std::vector<unsigned>& items) {
    std::array<unsigned,4> chosen{};
    std::array<int,4> scores;
    // Omit distant colours if the build only exposes part of its catalog.
    scores.fill(80*80);
    if(!vh::runtime.exists(itemSlot) || !vh::runtime.exists(paintRgb)) return chosen;
    for(size_t i=0;i<items.size();++i) {
        if(i && i%128==0) vh::runtime.wait(0);
        auto item=items[i];
        if(!item || vh::invoke<unsigned>(itemSlot,item)!=primaryPaintSlot) continue;
        alignas(16) int r=0,g=0,b=0;
        if(!vh::invoke<bool>(paintRgb,item,&r,&g,&b)) continue;
        const std::array<int,3> rgb{r,g,b};
        if(std::any_of(rgb.begin(),rgb.end(),[](int v){return v<0 || v>255;})) continue;
        for(size_t colour=0;colour<chosen.size();++colour) {
            int error=0;
            for(size_t n=0;n<3;++n) {int d=static_cast<int>(rgb[n])-paintTargets[colour][n];error+=d*d;}
            if(error<scores[colour]) {scores[colour]=error;chosen[colour]=item;}
        }
    }
    return chosen;
}
const wchar_t* paintFailure=ZW(L"Paint fitting unavailable on this build.");
bool fitPrimaryPaintItem(Vehicle car,unsigned part) {
    const auto old=fittedSlot(car,primaryPaintSlot);
    if(old==primaryPaintSlot) {paintFailure=ZW(L"The primary paint slot could not be read.");return false;}
    if(old==part) return true;
    if(old) vh::invoke<void>(removePart,car,old);
    vh::invoke<void>(installPart,car,part,FALSE);
    for(int frame=0;frame<30 && exists(car);++frame) {
        if(fittedSlot(car,primaryPaintSlot)==part) return true;
        vh::runtime.wait(0);
    }
    if(old && exists(car)) vh::invoke<void>(installPart,car,old,FALSE);
    paintFailure=ZW(L"The vehicle kit did not accept this paint item.");
    return false;
}
bool fitFleetPaint(Vehicle car,uint64_t colour) {
    paintFailure=ZW(L"Paint fitting unavailable on this build.");
    if(colour>=paintTargets.size() || !vh::runtime.exists(removePart)) return false;
    static std::array<unsigned,4> matched{};
    static bool catalogReady=false;
    if(!catalogReady) {
        auto candidates=::fleet::paintCandidates();
        if(candidates.empty()) {paintFailure=ZW(L"The primary paint catalog is unavailable. Retry in free roam.");return false;}
        matched=matchPaints(candidates);
        catalogReady=std::any_of(matched.begin(),matched.end(),[](unsigned id){return id!=0;});
    }
    auto part=matched[static_cast<size_t>(colour)];
    if(!part || !exists(car)) {paintFailure=ZW(L"No usable primary paint item for this vehicle.");return false;}
    return fitPrimaryPaintItem(car,part);
}
