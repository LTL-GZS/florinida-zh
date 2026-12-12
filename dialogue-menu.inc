namespace conversationMenu {
static patrol::Conversation view;
static std::vector<Choice> rows;
static bool trafficOnly=false;
static Ped originalTarget{};
static void refresh() {
    auto next=patrol::conversation();
    if(next.epoch==view.epoch && next.line==view.line && !rows.empty()) return;
    view=std::move(next);
    rows.clear();
    for(const auto& option:view.options)
        rows.push_back({option.label.c_str(),{},"",Tool::DialogueChoice,0,(uint64_t(view.epoch)<<32)|option.key});
    if(!view.subject.valid())
        rows.push_back({ZW(L"Try speaking again"),{},"",Tool::DialogueChoice,0,(uint64_t(view.epoch)<<32)|UINT_MAX});
    rows.push_back({ZW(L"End conversation"),{},"",Tool::DialogueChoice});
}
static const std::vector<Choice>& choices(){refresh();return rows;}
static const wchar_t* heading(){refresh();return view.subject.valid()?view.heading.c_str():ZW(L"Conversation");}
static const wchar_t* detail(){refresh();return view.line.empty()?ZW(L"Making contact..."):view.line.c_str();}
static void open(bool traffic,Ped target={}) {
    trafficOnly=traffic; originalTarget=target;
    patrol::endConversation();
    refresh();
    patrol::send(patrol::Action::Talk,(uint64_t(view.epoch)<<32)|(traffic?1:0),target);
}
static void leave(){patrol::endConversation();}
static bool select(uint64_t key) {
    if(!key) {leave();return false;}
    refresh();
    if(unsigned(key>>32)!=view.epoch) return true;
    if(unsigned(key)==UINT_MAX) {open(trafficOnly,originalTarget);return true;}
    patrol::send(patrol::Action::TalkChoice,key,view.subject);
    return true;
}
static bool back() {
    refresh();
    for(const auto& row:view.options) if(row.key==1) { // Topic::Main, present on follow-up pages
        patrol::send(patrol::Action::TalkChoice,(uint64_t(view.epoch)<<32)|row.key,view.subject);
        return true;
    }
    return false;
}
}
