static const HudApi* hud;
static bool hudVisible;

static void clearHud() {
    if(hudVisible && hud) hud->clear();
    hudVisible=false;
}

static std::wstring menuRowLabel(const Choice& row,size_t i) {
    if(menu==Page::Radio && state==State::Scene && row.tool==Tool::None && i==0) return stop().radioAction;
    if(row.tool==shown && shown==Tool::Show) return ZW(L"Hide XYZ");
    if(row.tool==shown && shown==Tool::ShowH) return ZW(L"Hide XYZH");
    if(row.tool==Tool::Character) return dialCharacters[dialIndex]==L'<'?L"Backspace":std::wstring(L"Enter   ")+dialCharacters[dialIndex];
    return row.label;
}
// Conservative Segoe UI advances keep radio and terminal text inside each column.
static float hudAdvance(wchar_t c,float px) {
    if(c==L' ') return .31f*px;
    if(wcschr(ZW(L"ilI.,:!|'()"),c)) return .35f*px;
    if(wcschr(ZW(L"MWmw@%&#"),c)) return .92f*px;
    return (iswupper(c)?.74f:.61f)*px;
}
static std::wstring fitLabel(const std::wstring& label,float width,float px) {
    float used=0;
    size_t end=0;
    for(;end<label.size();++end) {
        used+=hudAdvance(label[end],px);
        if(used>width) break;
    }
    if(end==label.size()) return label;
    while(end && used+px>width) used-=hudAdvance(label[--end],px);
    return label.substr(0,end)+ZW(L"…");
}
static std::vector<std::wstring> wrapHud(std::wstring value,float width,float px,size_t maxLines) {
    std::vector<std::wstring> lines;
    while(!value.empty() && lines.size()<maxLines) {
        float used=0;
        size_t end=0,space=0;
        for(;end<value.size() && value[end]!=L'\n';++end) {
            used+=hudAdvance(value[end],px);
            if(used>width) break;
            if(value[end]==L' ') space=end;
        }
        if(end<value.size() && value[end]!=L'\n' && space) end=space;
        if(end<value.size() && lines.size()+1==maxLines) {lines.push_back(fitLabel(value,width,px));break;}
        if(end==0 && value.front()!=L'\n') end=1;
        lines.push_back(value.substr(0,end));
        value.erase(0,end);
        value.erase(0,value.find_first_not_of(ZW(L" \n")));
    }
    return lines;
}
#include "radio-face.inc"

static std::wstring printedDate(const std::wstring& iso) {
    if(iso.size()!=10 || iso[4]!=L'-' || iso[7]!=L'-') return iso;
    return iso.substr(5,2)+ZW(L"/")+iso.substr(8,2)+ZW(L"/")+iso.substr(0,4);
}

static void paintLicense(float screenX,const terminal::HeldLicense& card) {
    constexpr float width=728.f,height=424.f;
    const float scale=(std::min)(1.f,.94f/(width*screenX));
    const float dx=screenX*scale,dy=scale/1080.f;
    const float left=(1.f-width*dx)/2,top=(1.f-(height+54)*dy)/2;
    auto rect=[&](float x,float y,float w,float h,uint32_t color){
        hud->rect(left+x*dx,top+y*dy,w*dx,h*dy,color);
    };
    auto text=[&](const std::wstring& value,float x,float y,float px,uint32_t color,int font=0){
        hud->text(value.c_str(),left+x*dx,top+y*dy,px*dy/.06f,color,0,font);
    };
    constexpr uint32_t green=0x12554cff, ink=0x152f32ff;
    auto field=[&](const wchar_t* label,const std::wstring& value,float x,float y,float maxWidth){
        text(label,x,y,13,green,1);
        float units=0;
        for(const auto c:value) units+=hudAdvance(c,1.f);
        const float size=units>0?(std::min)(20.f,maxWidth/units):20.f;
        text(value,x,y+16,size,ink,1);
    };
    hud->licensePaper(left,top,width*dx,height*dy);
    text(ZW(L"Leonida"),23,9,49,green,2);
    text(ZW(L"DRIVER LICENSE"),249,26,28,green,1);
    rect(22,68,width-44,2,0x286a6055);
    constexpr float photoX=24,photoY=91,photoW=168,photoH=224;
    rect(photoX-2,photoY-2,photoW+4,photoH+4,0x89aba3ff);
    rect(photoX,photoY,photoW,photoH,0xd5e4dcff);
    text(ZW(L"PHOTO"),photoX+53,photoY+84,17,green,1);
    text(ZW(L"Unavailable"),photoX+37,photoY+112,17,ink);
    if(card.subject.portrait)hud->portrait(card.subject.token,left+photoX*dx,top+photoY*dy,photoW*dx,photoH*dy,0,0,0,0);
    const auto& d=card.document;
    field(ZW(L"DLN"),d.number,215,85,299);
    field(ZW(L"CLASS"),d.licenseClass,565,85,135);
    text(fitLabel(d.last,475,33),214,133,33,ink,1);
    text(fitLabel(d.first,475,24),215,171,24,ink);
    field(ZW(L"ADDRESS"),d.address,215,209,477);
    field(ZW(L"DATE OF BIRTH"),printedDate(d.dob),215,261,184);
    field(ZW(L"SEX"),d.sex,408,261,75);
    field(ZW(L"HEIGHT"),d.height,528,261,163);
    rect(22,327,width-44,1,0x286a6077);
    field(ZW(L"ISSUED"),printedDate(d.issued),24,340,173);
    field(ZW(L"EXPIRES"),printedDate(d.expires),215,340,177);
    field(ZW(L"RESTRICTIONS"),d.restrictions,402,340,155);
    field(ZW(L"ENDORSEMENTS"),d.endorsements,566,340,143);
    text(ZW(L"KEY LENTO   /   MOTOR VEHICLE DIVISION"),24,394,13,green,1);
    rect(10,height+7,width-20,40,0x152b36f2);
    text(ZW(L"Enter / Right   Verify in MDT"),25,height+17,17,0xf3fcf9ff,1);
    text(ZW(L"Left   Back"),width-114,height+17,17,0xd3e3dfff);
}

static std::wstring unitStatus() {
    if(state==State::Off) return ZW(L"Off duty");
    if(patrol::trafficPursuit()) return ZW(L"In call  /  Pursuit");
    if(state==State::Busy) return ZW(L"Busy");
    if(state<State::EnRoute) return ZW(L"Available");
    return ZW(L"In call  /  ")+subjectOf(stop());
}
static void paintMenu(HWND game) {
    if(!hud) return;
    RECT client{};
    GetClientRect(game,&client);
    // Layout in units of 1080p height. Preserve the proportions on ultrawide displays.
    float sx=client.right>0 && client.bottom>0 ? float(client.bottom)/(1080.f*client.right) : 1.f/1920.f;
    constexpr float sy=1.f/1080.f;
    constexpr float width=398, pad=15;
    float left=22;
    constexpr uint32_t paper=0xfff6ffff, ink=0x201829ff, muted=0xead9ebff, pink=0xff77baff;
    float y=36;
    auto rect=[&](float x,float top,float w,float h,uint32_t color){
        hud->rect((left+x)*sx,top*sy,w*sx,h*sy,color);
    };
    auto text=[&](const std::wstring& value,float x,float top,float pixels,uint32_t color,int font=0,int align=0){
        hud->text(value.c_str(),(left+x)*sx,top*sy,pixels/(1080.f*.06f),color,align,font);
    };
    auto note=[&](std::wstring value,uint32_t color){
        while(!value.empty()){
            size_t n=(std::min)(value.size(),size_t(43));
            if(n<value.size()){
                auto space=value.rfind(L' ',n);
                if(space!=std::wstring::npos && space>0) n=space;
            }
            rect(0,y,width,23,0x211a2bf0);
            text(value.substr(0,n),pad,y+2,15,color);
            value.erase(0,n);
            value.erase(0,value.find_first_not_of(L' '));
            y+=23;
        }
    };
    if(state!=State::Off && (!opened || menu!=Page::MDT)) {
        const auto status=unitStatus();
        const uint32_t accent=status==ZW(L"Available")?0x75dab3ff:status==ZW(L"Busy")?0xf1ba65ff:0x77bdffff;
        const float x=0.024f/sx, top=681.f, w= (std::min)(342.f,.92f/sx);
        rect(x,top,w,32,0x12202de8);
        rect(x,top,4,32,accent);
        text(ZW(L"STATUS"),x+12,top+8,13,accent,1);
        text(fitLabel(status,w-86,18),x+74,top+5,18,paper,1);
        if(const auto lidar=patrol::lidarReading()) {
            const float row=top-49;
            rect(x,row,w,47,0x12202de8);
            rect(x,row,4,47,0x77bdffff);
            text(ZW(L"FRONT ALPR"),x+12,row+3,12,0x77bdffff,1);
            text(ZW(L"LIDAR"),x+w-12,row+3,12,0x77bdffff,1,2);
            const auto plate=lidar->hasTarget?(lidar->plate.empty()?ZW(L"Plate unreadable"):lidar->plate):ZW(L"No target");
            text(plate,x+12,row+20,18,paper,1);
            text(lidar->mph?std::to_wstring(*lidar->mph)+ZW(L" mph"):ZW(L"-- mph"),x+w-12,row+20,18,paper,1,2);
        }
    }
    const bool showingLicense=opened && menu==Page::MDT && !terminal::pages.empty() &&
        terminal::screen()==terminal::Screen::PresentedLicense && terminal::heldLicense.has_value();
    if(showingLicense) {
        paintLicense(sx,*terminal::heldLicense);
    } else if(opened && menu==Page::MDT) {
        const float w=(std::min)(1010.f,.96f/sx);
        const float side=w>=690.f?186.f:0.f, body=side+22.f, right=w-22.f;
        constexpr float top=207.f, bottom=855.f;
        constexpr uint32_t navy=0x142a3aff, white=0xfbfdfdff, charcoal=0x173344ff, teal=0x006a70ff;
        left=(1.f/sx-w)*.5f;
        rect(-6,top-6,w+12,bottom-top+12,0x11191efa);
        rect(0,top,w,bottom-top,0xecf1f2ff);
        rect(0,top,w,78,navy);
        hud->badge((left+17)*sx,(top+9)*sy,49*sx,59*sy);
        text(ZW(L"KEY LENTO POLICE"),80,top+12,25,white,1);
        text(ZW(L"Mobile data terminal"),81,top+44,16,0xc7d8dcff);
        SYSTEMTIME time{}; GetLocalTime(&time);
        wchar_t clock[16]{}; swprintf_s(clock,ZW(L"%02u:%02u"),unsigned(time.wHour),unsigned(time.wMinute));
        text(clock,right,top+25,20,white,1,2);
        rect(0,top+78,w,3,0xcda85eff);
        if(side) {
            rect(0,top+81,side,bottom-top-119,0x203949ff);
            text(ZW(L"RECORDS DESK"),16,top+108,13,0xacc5ccff,1);
            const wchar_t* desks[]{ZW(L"Overview"),ZW(L"Persons"),ZW(L"Vehicle plates"),ZW(L"Court docket")};
            for(unsigned i=0;i<4;++i) {
                const float row=top+142.f+41*i;
                const bool active=terminal::section()==i;
                if(active) {rect(0,row,side,38,0x355365ff);rect(0,row,4,38,0xe6c47dff);}
                text(desks[i],17,row+8,17,white,active);
            }
            rect(16,bottom-144,side-32,1,0x56717eff);
            text(ZW(L"UNIT STATUS"),16,bottom-129,13,0xacc5ccff,1);
            float statusY=bottom-106;
            for(const auto& line:wrapHud(unitStatus(),side-30,16,2)) {
                text(line,16,statusY,16,white,1);statusY+=20;
            }
        }
        y=top+104;
        text(fitLabel(title(),right-body,27),body,y,27,charcoal,1);
        y+=46;
        const auto message=std::wstring(detail());
        for(const auto& line:wrapHud(message,right-body,17,4)) {
            text(line,body,y,17,0x415b66ff); y+=22;
        }
        y+=13;
        if(!terminal::plateDetails.empty()) {
            const float cellW=(right-body)/2;
            const float cellH=54;
            for(size_t i=0;i<terminal::plateDetails.size();++i) {
                const auto& field=terminal::plateDetails[i];
                float x=body+(i%2)*cellW, row=y+static_cast<float>(i/2)*cellH;
                rect(x,row,cellW-3,cellH-3,white);
                text(field.first,x+10,row+4,13,teal,1);
                text(fitLabel(field.second,cellW-22,17),x+10,row+22,17,charcoal,1);
            }
            y+=static_cast<float>((terminal::plateDetails.size()+1)/2)*cellH+10;
        }
        const auto& rows=choices(state);
        const size_t count=static_cast<size_t>((std::max)(1.f,(bottom-49-y)/38.f));
        const size_t first=selected>=count?selected-count+1:0;
        for(size_t i=first;i<rows.size() && i<first+count;++i) {
            const bool active=i==selected;
            rect(body,y,right-body,35,active?teal:white);
            if(active) rect(body,y,4,35,0xd9ba79ff);
            text(std::to_wstring(i+1),body+9,y+8,13,active?white:teal);
            text(fitLabel(rows[i].label,right-body-55,17),body+35,y+6,17,active?white:charcoal,active?1:0);
            y+=38;
        }
        rect(0,bottom-38,w,38,navy);
        const auto help=terminal::atSectionHome()?ZW(L"Tab  Desks     ↑↓  Browse     Enter  Select     ←  Back"):ZW(L"↑↓  Browse     Enter  Select     ←  Back");
        text(fitLabel(help,w-132,14),15,bottom-27,14,white);
        text(std::to_wstring(rows.empty()?0:selected+1)+ZW(L" / ")+std::to_wstring(rows.size()),right,bottom-27,14,white,1,2);
    } else if(opened && menu!=Page::Tools && menu!=Page::Coordinates && menu!=Page::Dial) {
        paintRadioFace(sx);
    } else if(!opened) {
        std::wstring hint;
        const bool tow=displayedField.label && displayedField.action==patrol::Action::MarkTowVehicle;
        if(tow && (keys[MarkTowKey] || chords[MarkTowKey])) {
            const auto binding=keys[MarkTowKey]?keyLabel(keys[MarkTowKey]):std::wstring(ZW(L"Controller shortcut"));
            const auto label=binding+ZW(L"   Mark for tow");
            float halfWidth=0;
            for(auto c:label)halfWidth+=hudAdvance(c,18)*sx*.5f;
            const float x=std::clamp(displayedField.screenX,halfWidth,1.f-halfWidth);
            const float top=std::clamp(displayedField.screenY,.025f,.955f);
            hud->text(label.c_str(),x+sx,top+sy,18.f/(1080.f*.06f),0x141414ff,1,1);
            hud->text(label.c_str(),x,top,18.f/(1080.f*.06f),paper,1,1);
        }
        if(targetMask || (displayedField.label && !tow)) {
            left=1.f/sx-width-22; y=652;
            rect(0,y-3,width,3,pink);
            for(bool primary:{true,false}) {
                auto button=contextButton(targetMask,primary);
                if(button.label) note((primary?freezeKey+ZW(L" / D-pad Left"):cuffKey+ZW(L" / D-pad Right"))+ZW(L"   ")+button.label,paper);
            }
            if(displayedField.label && !tow){
                const auto binding=fieldHotkeyLabel();
                if(!binding.empty())note(binding+ZW(L"   ")+displayedField.label,paper);
            }
            if(GetTickCount64()<noticeUntil) note(notice,muted);
            hud->publish();
            hudVisible=true;
            return;
        }
        if(GetTickCount64()<noticeUntil) hint=notice;
        else if(shown!=Tool::None) hint=liveXYZ;
        else if(pickupAvailable()) hint=state==State::Off?ZW(L"Motor pool | Go on duty in the radio"):pickupHint;
        if(!hint.empty()) {rect(0,y-3,width,3,pink);note(hint,paper);}
    } else {
        for(int i=0;i<32;++i){
            unsigned r=168+2*i,g=42+i,b=113+i;
            rect(width*i/32,y,width/32+.1f,61,(r<<24)|(g<<16)|(b<<8)|255);
        }
        text(ZW(L"Florinida Coords"),pad,y+8,39,paper,2);
        y+=61;
        const auto& rows=choices(state);
        rect(0,y,width,34,0x332336ff);
        text(title(),pad,y+7,16,pink,1);
        text(std::to_wstring(selected+1)+ZW(L" / ")+std::to_wstring(rows.size()),width-pad,y+7,16,paper,1,2);
        y+=34;
        if(menu==Page::Radio && state>=State::Offer) {
            note(stop().location,pink);
            if(state==State::EnRoute && !routeDistance.empty()) note(routeDistance,muted);
        }
        if(menu==Page::Coordinates || menu==Page::Dial) note(coordText.empty()?ZW(L"X, Y, Z"):coordText,pink);
        if(menu==Page::Tools && shown!=Tool::None) note(liveXYZ,pink);
        note(detail(),muted);
        const size_t first=selected<7?0:selected-6;
        for(size_t i=first;i<rows.size() && i<first+7;++i){
            const auto& row=rows[i];
            bool active=i==selected;
            auto label=menuRowLabel(row,i);
            rect(0,y,width,34,active?0xfff4fcff:0x191522ec);
            if(active) rect(0,y,4,34,pink);
            text(std::to_wstring(i+1),pad,y+8,13,active?ink:pink);
            text(label,pad+24,y+6,18,active?ink:paper,active?1:0);
            if(row.tool==Tool::Navigate) text(ZW(L">"),width-pad,y+6,18,active?ink:pink,1,2);
            y+=34;
        }
        rect(0,y,width,29,0x82305cff);
        text(logFailed?ZW(L"Florinida FR.log write failed"):ZW(L"Up/Down  Browse     Right/Enter/LMB  Select     Left  Back"),pad,y+6,13,paper,1);
    }
    if(opened && (editingRow || editingControl || (enteringNumber && rowNumber))) {
        constexpr float promptWidth=510;
        const auto lines=wrapHud(positionNote,promptWidth-22,16,3);
        const float x=(1.f/sx-promptWidth)*.5f;
        const float height=14.f+21.f*lines.size();
        hud->rect(x*sx,.06f,promptWidth*sx,height/1080.f,0x10232ffa);
        for(size_t i=0;i<lines.size();++i)
            hud->text(lines[i].c_str(),(x+11)*sx,.06f+(7.f+21.f*i)/1080.f,16.f/1080.f/.06f,0xf5f9fbff,0,1);
    }
    hud->publish();
    hudVisible=true;
}
