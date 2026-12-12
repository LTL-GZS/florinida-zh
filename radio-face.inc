// Menu coordinates inside the handset display, in design pixels.
static void paintRadioFace(float screenX) {
    constexpr float bodyW=450, bodyH=1120;
    const float scale=(std::min)(.88f,.95f/(bodyW*screenX));
    const float dx=screenX*scale, dy=scale/1080.f;
    const float left=1.f-bodyW*dx-22.f*screenX, top=(1.f-bodyH*dy)*.5f;
    hud->handset(left,top,bodyW*dx,bodyH*dy);
    constexpr float faceX=88, faceY=470, w=273, h=494;
    auto rect=[&](float x,float y,float width,float height,uint32_t color){
        hud->rect(left+(faceX+x)*dx,top+(faceY+y)*dy,width*dx,height*dy,color);
    };
    auto text=[&](const std::wstring& value,float x,float y,float px,uint32_t color,int font=0,int align=0){
        hud->text(value.c_str(),left+(faceX+x)*dx,top+(faceY+y)*dy,px*dy/.06f,color,align,font);
    };
    constexpr uint32_t white=0xf5f9fbff, ink=0x142a36ff, quiet=0x425d69ff, teal=0x006c78ff;
    rect(0,0,w,h,0xeef3f3ff);
    rect(0,0,w,36,ink);
    text(ZW(L"FLORINIDA FR"),11,7,17,white,1);
    text(ZW(L"KEY LENTO"),w-10,9,14,0x94ddd6ff,1,2);
    rect(0,36,w,48,0xdbe8e8ff);
    const auto& rows=choices(state);
    text(fitLabel(title(),w-67,19),11,48,19,ink,1);
    text(std::to_wstring(selected+1)+ZW(L"/")+std::to_wstring(rows.size()),w-10,51,15,quiet,1,2);
    float y=94;
    auto lines=[&](std::wstring message,bool strong,size_t maxLines){
        for(auto& line:wrapHud(std::move(message),w-24,16,maxLines)) {
            text(line,12,y,16,strong?ink:quiet,strong?1:0); y+=20;
        }
    };
    if(menu==Page::Radio && state>=State::Offer) {
        lines(stop().location,true,2);
        if(state==State::EnRoute && !routeDistance.empty()) lines(routeDistance,false,1);
    }
    lines(detail(),false,5);
    y+=10;
    // Every selected row has room for two lines, including long workshop and booking actions.
    const size_t capacity=static_cast<size_t>((std::max)(1,int((h-43-y)/45)));
    const size_t first=selected>=capacity?selected-capacity+1:0;
    for(size_t i=first;i<rows.size() && i<first+capacity;++i) {
        const bool active=i==selected;
        rect(5,y,w-10,43,active?teal:white);
        if(!active) rect(5,y+42,w-10,1,0xcbd6d8ff);
        text(std::to_wstring(i+1),12,y+13,12,active?white:quiet);
        const auto wrapped=wrapHud(menuRowLabel(rows[i],i),w-55,17,2);
        float lineY=y+(wrapped.size()>1?2.f:11.f);
        for(const auto& line:wrapped) {
            text(line,32,lineY,17,active?white:ink,active); lineY+=19;
        }
        if(rows[i].tool==Tool::Navigate) text(ZW(L">"),w-13,y+11,16,active?white:quiet,1,2);
        y+=45;
    }
    rect(0,h-35,w,35,ink);
    text(ZW(L"Alt + row"),10,h-26,14,white);
    text(ZW(L"Enter Select"),w*.5f,h-26,14,white,0,1);
    text(ZW(L"F2 Bind"),w-10,h-26,14,white,0,2);
}

