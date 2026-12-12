enum class TalkRole { Pedestrian,Driver,Passenger,Witness,Clerk,StoreSuspect,Patient,Detained };
enum class Topic : unsigned { Main=1, Destination,TripTime,Stop,Vehicle,PassengerView,
    Local,Saw,Detail,Statement,OtherWitness,Alarm,Description,Injuries,Needs,Account,Clarify,StoreAccount,StorePartner,
    Symptoms,Onset,FeelingNow,Ambulance };
struct TalkSession {
    TalkRole role=TalkRole::Pedestrian;
    Ped person{};
    unsigned generation=0,assignment=0;
    Vehicle stoppedCar{};
    std::string call;
    unsigned variant=0;
    ULONGLONG nextPause=0;
    ULONGLONG nextCheck=0;
};
// Gameplay state is fiber-owned, while talkView and talkSpeech belong to gate.
TalkSession speaking;
Ped dialogueClerk{};
unsigned clerkAssignment=0,clerkShift=0;
Ped currentIDClerk() {
    if(!dialogueClerk.valid()) return {};
    std::lock_guard<std::mutex> lock(gate);
    return desired.duty && desired.accepted && desired.incident=="KL-ALARM" &&
        desired.assignment==clerkAssignment && shift==clerkShift?dialogueClerk:Ped{};
}
unsigned dialogueSurrenderMask=0;
bool surrenderedShopSubject(Ped who) {
    for(unsigned i=0;i<incidentPeds.size();++i)
        if((dialogueSurrenderMask&(1u<<i)) && who==incidentPeds[i]) return true;
    return false;
}
Conversation talkView;
std::optional<std::wstring> talkSpeech;
struct TalkStatement {unsigned shift,assignment;std::string call;};
std::optional<TalkStatement> talkStatement;
std::optional<std::pair<unsigned,unsigned>> lastStatement;
std::optional<std::string> takeTalkStatementLocked() {
    auto statement=std::exchange(talkStatement,{});
    if(statement && desired.duty && desired.accepted && desired.onScene && shift==statement->shift &&
       desired.assignment==statement->assignment && desired.incident==statement->call) return statement->call;
    return {};
}
unsigned nextTalkEpoch(unsigned epoch) { return epoch==UINT_MAX?1:epoch+1; }
void resetTalkLocked() {
    unsigned epoch=nextTalkEpoch(talkView.epoch);
    talkView={}; talkView.epoch=epoch; talkSpeech.reset();
}
const wchar_t* speakerName(TalkRole role) {
    switch(role) {
        case TalkRole::Driver:return ZW(L"Driver");
        case TalkRole::Passenger:return ZW(L"Passenger");
        case TalkRole::Witness:return ZW(L"Reporting party");
        case TalkRole::Clerk:return ZW(L"24/7 clerk");
        case TalkRole::StoreSuspect:return ZW(L"Store suspect");
        case TalkRole::Patient:return ZW(L"Medical patient");
        case TalkRole::Detained:return ZW(L"Detained subject");
        default:return ZW(L"Pedestrian");
    }
}
struct WitnessAccount {std::string_view call; const wchar_t *statement,*detail;};
const WitnessAccount witnessAccounts[]{
    {"KL-FUEZW(L",L")They drove off before I could settle the pump.",ZW(L"I kept the pump receipt. It has the sale time and the amount.")},
    {"KL-SHOP",ZW(L"I saw them leave the store with groceries they hadn't paid for."),ZW(L"I've written down each item that was missing.")},
    {"KL-ATM",ZW(L"I used the ATM. I don't know where the wallet went."),ZW(L"The machine has a camera. You can check when I was here.")},
    {"KL-HOME",ZW(L"My parcel was on the porch when the delivery notice came through."),ZW(L"I can show you the timestamp on the doorbell recording.")},
    {"KL-DOCK",ZW(L"I found the boat rail broken this morning."),ZW(L"The marina manager knows when it was last checked.")},
    {"KL-TOW",ZW(L"The vehicle stopped pulling as I reached the forecourt exit."),ZW(L"It won't move under its own power. I could use a tow.")},
    {"KL-COLD",ZW(L"I found a sealed cooler after the ferry crew left."),ZW(L"There's a ferry sticker on it. I haven't opened it.")},
    {"KL-COLD-2",ZW(L"I left my cooler at the supermarket after my shift."),ZW(L"Check under the handle. There's a dent beside the ferry sticker.")},
    {"KL-SWIPE",ZW(L"Someone scraped my car while we were unloading."),ZW(L"There's blue paint on the door. The gas clerk may have seen the van.")},
    {"KL-SWIPE-2",ZW(L"A blue delivery van went past with its mirror cracked."),ZW(L"The pump receipt gives you the time. I couldn't read the plate.")},
    {"KL-KEYS",ZW(L"My keys were on the porch. They were gone when I came back."),ZW(L"There's a faded pelican on the fob.")},
    {"KL-KEYS-2",ZW(L"Someone turned a set of keys in at the desk."),ZW(L"Three keys, a brass tag and a faded pelican fob.")}
};
std::wstring talkReply(const TalkSession& s,Topic topic) {
    if(topic==Topic::Statement || topic==Topic::Detail) {
        for(const auto& account:witnessAccounts) if(account.call==s.call)
            return topic==Topic::Statement?account.statement:account.detail;
    }
    const bool first=s.variant==0;
    switch(topic) {
        case Topic::Symptoms:return ZW(L"I felt faint waiting here. For a moment my vision went blurry.");
        case Topic::Onset:return ZW(L"A few minutes ago. I was standing by the pumps in the heat.");
        case Topic::FeelingNow:
            if(medicalScene.outcome==MedicalScene::Outcome::Treated) return ZW(L"I'm feeling better since the medic saw me. Thank you for staying.");
            if(medicalScene.outcome==MedicalScene::Outcome::Recovered) return ZW(L"My head feels clearer now. The dizziness has eased.");
            return ZW(L"I can hear you. I still feel a little light-headed.");
        case Topic::Ambulance: {
            if(medicalScene.outcome==MedicalScene::Outcome::Treated) return ZW(L"The medic's checked on me. I told them what happened.");
            for(size_t i=0;i<responders.units.size();++i) {
                const auto& u=responders.units[i];
                if(Responders::types[i].action!=Action::RequestEMS || !u.crew.valid() || u.focus!=s.person ||
                   u.medicalAssignment!=s.assignment || u.shiftId!=s.generation) continue;
                if(u.phase==Responders::Phase::Working) return ZW(L"I'll tell the medic about the dizziness.");
                return ZW(L"Thanks for calling them. Could you wait here with me?");
            }
            if(medicalScene.outcome==MedicalScene::Outcome::Recovered) return ZW(L"I feel steadier. Please let dispatch know how I'm doing.");
            return ZW(L"Could you ask an ambulance to come and check on me?");
        }
        case Topic::Destination:return first?ZW(L"I'm headed to the marina to pick someone up."):ZW(L"I'm on my way home from work.");
        case Topic::TripTime:return first?ZW(L"I told them I'd be there around now. They're waiting by the dock."):ZW(L"I clocked out a few minutes ago. I usually take this road.");
        case Topic::Stop:return first?ZW(L"I saw your lights and pulled over. What happened?"):ZW(L"I'm not sure why you stopped me, officer.");
        case Topic::Vehicle:return first?ZW(L"I've been driving this car today. You can run the plate."):ZW(L"I have the paperwork here if you need to check it.");
        case Topic::PassengerView:return first?ZW(L"I was looking out my window when we pulled over."):ZW(L"I was checking my phone. I didn't see much of the road.");
        case Topic::Local:return first?ZW(L"I live a couple of streets from here."):ZW(L"I'm just passing through town.");
        case Topic::Saw:return first?ZW(L"I heard traffic, but I didn't see anything I could identify."):ZW(L"I've only just got here. I didn't see what happened.");
        case Topic::OtherWitness:return ZW(L"I don't know who else got a good look. You'd have to ask them.");
        case Topic::Alarm:return ZW(L"I called about two people in the store. I was behind the counter.");
        case Topic::Description:return ZW(L"I saw two of them from the counter. I can't tell you their names.");
        case Topic::Injuries:return ZW(L"I can talk. I haven't checked on everyone else.");
        case Topic::StoreAccount:return first?ZW(L"I was here when the alarm went off. I'll keep my hands up."):ZW(L"I hear you. I'll stay here, but I don't want to answer questions.");
        case Topic::StorePartner:return first?ZW(L"I can only tell you what I did. Ask them yourself."):ZW(L"I'd like to talk to a lawyer first.");
        case Topic::Needs:return first?ZW(L"Could you tell me what happens next?"):ZW(L"I'd like to speak with someone before answering more questions.");
        case Topic::Account:return first?ZW(L"I'll give you my side, but I can't speak for anyone else."):ZW(L"I'd rather not answer questions right now.");
        case Topic::Clarify:return first?ZW(L"That's what I remember. I don't want to guess about the rest."):ZW(L"I don't have anything to add to that.");
        default:return ZW(L"I'm listening.");
    }
}
std::vector<Entry> talkTopics(TalkRole role,Topic last) {
    std::vector<Entry> out;
    auto add=[&](const wchar_t* label,Topic topic){out.push_back({label,unsigned(topic)});};
    if(last==Topic::Main) {
        switch(role) {
            case TalkRole::Driver: add(ZW(L"Where are you headed?"),Topic::Destination);add(ZW(L"Do you know why I stopped you?"),Topic::Stop);add(ZW(L"Tell me about the vehicle"),Topic::Vehicle);break;
            case TalkRole::Passenger: add(ZW(L"What did you see from your seat?"),Topic::PassengerView);add(ZW(L"Where were you going?"),Topic::Destination);break;
            case TalkRole::Witness: add(ZW(L"Tell me what happened"),Topic::Statement);add(ZW(L"What detail can you confirm?"),Topic::Detail);break;
            case TalkRole::Clerk: add(ZW(L"Who called in the alarm?"),Topic::Alarm);add(ZW(L"How many people did you see?"),Topic::Description);add(ZW(L"Is anyone hurt?"),Topic::Injuries);break;
            case TalkRole::StoreSuspect:add(ZW(L"What happened in the store?"),Topic::StoreAccount);add(ZW(L"Do you need anything?"),Topic::Needs);break;
            case TalkRole::Patient:add(ZW(L"Tell me how you felt"),Topic::Symptoms);add(ZW(L"How do you feel now?"),Topic::FeelingNow);add(ZW(L"Talk about the ambulance"),Topic::Ambulance);break;
            case TalkRole::Detained:add(ZW(L"Do you need anything?"),Topic::Needs);add(ZW(L"Do you want to give an account?"),Topic::Account);break;
            case TalkRole::Pedestrian:add(ZW(L"Are you from around here?"),Topic::Local);add(ZW(L"Did you see what happened?"),Topic::Saw);break;
        }
    } else {
        if(last==Topic::Destination) add(ZW(L"Tell me more about that trip"),Topic::TripTime);
        if(last==Topic::Stop) add(ZW(L"Can you identify the vehicle?"),Topic::Vehicle);
        if(last==Topic::Statement) add(ZW(L"What specific detail do you remember?"),Topic::Detail);
        if(last==Topic::Saw || last==Topic::Detail || last==Topic::PassengerView) add(ZW(L"Who else might have seen it?"),Topic::OtherWitness);
        if(last==Topic::Alarm) add(ZW(L"Describe who you saw"),Topic::Description);
        if(last==Topic::Description) add(ZW(L"Was anyone hurt?"),Topic::Injuries);
        if(last==Topic::StoreAccount) add(ZW(L"Do you know the other person?"),Topic::StorePartner);
        if(last==Topic::Symptoms) add(ZW(L"When did it start?"),Topic::Onset);
        if(last==Topic::Onset || last==Topic::Ambulance) add(ZW(L"How do you feel now?"),Topic::FeelingNow);
        if(last==Topic::FeelingNow || last==Topic::Symptoms) add(ZW(L"Talk about the ambulance"),Topic::Ambulance);
        if(last!=Topic::Clarify) add(ZW(L"Anything else you want to add?"),Topic::Clarify);
        add(ZW(L"Repeat your answer"),last);
        add(ZW(L"Other questions"),Topic::Main);
    }
    return out;
}
bool trafficParticipant(Ped who,Ped me) {
    return trafficStop.parked && !trafficStop.pursuit && (who==trafficStop.driver || atStopWindow(who,me) ||
        std::find(trafficStop.orderedOut.begin(),trafficStop.orderedOut.end(),who)!=trafficStop.orderedOut.end());
}
bool medicalTalkTarget(const Dispatch& state,unsigned generation,Ped who) {
    return who.valid() && who==medicalScene.patient && state.duty && state.accepted && state.incident=="KL-MED" &&
        state.assignment==medicalScene.assignment && generation==medicalScene.generation &&
        medicalScene.outcome!=MedicalScene::Outcome::Died && medicalScene.outcome!=MedicalScene::Outcome::Missing;
}
bool willingToTalk(Ped me,Ped who,const Dispatch& state,unsigned generation) {
    if(!exists(me) || IS_PED_DEAD_OR_DYING(me,FALSE) || !IS_PED_ON_FOOT(me)) return false;
    // The injured call actor can be conscious while the game suppresses the on-foot or healthy-ped flags.
    if(who.valid() && who==medicalScene.patient)
        return medicalTalkTarget(state,generation,who) && exists(who) && !IS_ENTITY_DEAD(who) &&
            closeTo(me,who,3.5f) && HAS_ENTITY_CLEAR_LOS_TO_ENTITY(me,who,TRUE,FALSE);
    return idEligible(me,who) &&
        (!IS_PED_ON_FOOT(who) || HAS_ENTITY_CLEAR_LOS_TO_ENTITY(me,who,TRUE,FALSE)) &&
        !(who==suspect && stage==Custody::Fled) &&
        !vh::invoke<bool>(0xC7E07B7D44331FF4ull,who) && !vh::invoke<bool>(0x9959D871B7A60E03ull,who,me);
}
Ped talkTarget(Ped me,Ped pinned,const Dispatch& state,unsigned generation,bool trafficOnly) {
    const auto patient=medicalScene.patient;
    if(!trafficOnly && medicalTalkTarget(state,generation,patient)) {
        if(pinned.valid()) return pinned==patient?patient:selectIDSubject(me,pinned);
        // A deliberate aim wins in a crowd. Without aim the marked patient takes priority in speaking range.
        if(willingToTalk(me,patient,state,generation)) {
            const int player=vh::invoke<int>(0x26A8372BB81C7A4Full);
            for(auto id:{0x6637598F5199C222ull,0xF47CF152597E83EEull}) {
                alignas(16) Entity aimedAt{};
                if(vh::runtime.exists(id) && vh::invoke<bool>(id,player,&aimedAt) && exists(aimedAt) && IS_ENTITY_A_PED(aimedAt))
                    return aimedAt==patient?patient:selectIDSubject(me,aimedAt);
            }
            return patient;
        }
    }
    return selectIDSubject(me,pinned);
}
bool stillTalking(Ped me,const Dispatch& state,unsigned generation) {
    if(!state.duty || speaking.generation!=generation || !willingToTalk(me,speaking.person,state,generation)) return false;
    if(speaking.role==TalkRole::Patient && !medicalTalkTarget(state,generation,speaking.person)) return false;
    if(speaking.stoppedCar.valid() && (trafficStop.vehicle!=speaking.stoppedCar || !trafficParticipant(speaking.person,me))) return false;
    if(!speaking.call.empty() && (!state.accepted || state.assignment!=speaking.assignment || state.incident!=speaking.call)) return false;
    if(speaking.role==TalkRole::StoreSuspect && !surrenderedShopSubject(speaking.person)) return false;
    return true;
}
void monitorTalk(Ped me,const Dispatch& state,unsigned generation,Ped clerk,unsigned surrenderMask=0) {
    dialogueClerk=clerk;
    clerkAssignment=state.assignment;clerkShift=generation;
    dialogueSurrenderMask=surrenderMask;
    if(!speaking.person.valid()) return;
    {
        std::lock_guard<std::mutex> lock(gate);
        if(speaking.person!=talkView.subject) {speaking={};return;}
    }
    const auto now=GetTickCount64();
    if(speaking.generation==generation && state.duty && now<speaking.nextCheck) return;
    speaking.nextCheck=now+250;
    if(stillTalking(me,state,generation)) {
        // Use a short, expiring task only on ambient pedestrians. Seated
        // drivers, scene actors and prisoners keep their existing tasks.
        if(speaking.role==TalkRole::Pedestrian && now>=speaking.nextPause &&
           !IS_ENTITY_A_MISSION_ENTITY(speaking.person) && speaking.person!=suspect) {
            if(!speaking.nextPause && vh::runtime.exists(0xEEACAC53A52DC2BFull)) {
                TASK_TURN_PED_TO_FACE_ENTITY(speaking.person,me,650,0.f,0.f,0.f);
                speaking.nextPause=now+650;
            } else if(vh::runtime.exists(0x126CE6A66E641EC1ull)) {
                vh::invoke<void>(0x126CE6A66E641EC1ull,speaking.person,1800);
                speaking.nextPause=now+1200;
            }
        }
        return;
    }
    std::lock_guard<std::mutex> lock(gate);
    if(talkView.subject==speaking.person) {resetTalkLocked();talkView.line=ZW(L"Conversation ended. The person is no longer available.");}
    speaking={};
}
std::wstring talkAction(const Request& request,Ped me) {
    const auto epoch=unsigned(request.key>>32),choice=unsigned(request.key);
    Dispatch state;
    {
        std::lock_guard<std::mutex> lock(gate);
        if(talkView.epoch!=epoch || !desired.duty || shift!=request.shift) return {};
        state=desired;
        if(request.action==Action::TalkChoice &&
           (!speaking.person.valid() || request.target!=speaking.person || request.target!=talkView.subject ||
            std::none_of(talkView.options.begin(),talkView.options.end(),[&](const Entry& item){return item.key==choice;}))) return {};
    }
    if(request.action==Action::Talk) {
        const bool trafficOnly=choice==1;
        Ped who=talkTarget(me,request.target,state,request.shift,trafficOnly);
        if(!willingToTalk(me,who,state,request.shift) || (trafficOnly && !trafficParticipant(who,me))) {
            const wchar_t* reason=trafficOnly?ZW(L"Approach the stopped driver or a passenger at their window."):ZW(L"Approach a person on foot and face them. Aim to choose someone in a crowd.");
            std::lock_guard<std::mutex> lock(gate);
            if(talkView.epoch==epoch) talkView.line=reason;
            return {};
        }
        TalkSession next;
        next.person=who; next.generation=request.shift;
        next.variant=unsigned((who.a^(who.a>>32)^who.b^(who.b>>32))%2);
        if(medicalTalkTarget(state,request.shift,who)) next.role=TalkRole::Patient;
        else if(state.accepted && state.incident=="KL-ALARM" && who==dialogueClerk) next.role=TalkRole::Clerk;
        else if(state.accepted && who==contact) next.role=TalkRole::Witness;
        else if(who==suspect && stage!=Custody::None) next.role=TalkRole::Detained;
        else if(state.accepted && state.incident=="KL-ALARM" && surrenderedShopSubject(who)) next.role=TalkRole::StoreSuspect;
        else if(trafficParticipant(who,me)) {
            next.role=who==trafficStop.driver?TalkRole::Driver:TalkRole::Passenger;
            next.stoppedCar=trafficStop.vehicle;
        }
        if(next.role==TalkRole::Clerk || next.role==TalkRole::Witness || next.role==TalkRole::StoreSuspect || next.role==TalkRole::Patient) {
            next.call=state.incident;next.assignment=state.assignment;
        }
        if(next.role==TalkRole::Pedestrian && (IS_ENTITY_A_MISSION_ENTITY(who) || who==incidentPeds[0] || who==incidentPeds[1])) {
            std::lock_guard<std::mutex> lock(gate);
            if(talkView.epoch==epoch) talkView.line=ZW(L"This person is occupied. Try a different contact.");
            return {};
        }
        std::lock_guard<std::mutex> lock(gate);
        if(talkView.epoch!=epoch || !desired.duty || shift!=request.shift) return {};
        speaking=std::move(next);
        talkView.epoch=nextTalkEpoch(epoch); talkView.subject=who;
        talkView.heading=speakerName(speaking.role);talkView.options=talkTopics(speaking.role,Topic::Main);
        talkView.line=ZW(L"Choose a question.");return {};
    }
    if(!stillTalking(me,state,request.shift)) {
        speaking.nextCheck=0; monitorTalk(me,state,request.shift,dialogueClerk,dialogueSurrenderMask);return {};
    }
    const auto topic=Topic(choice);
    std::lock_guard<std::mutex> lock(gate);
    if(talkView.epoch!=epoch || !desired.duty || shift!=request.shift) return {};
    talkView.options=talkTopics(speaking.role,topic);talkView.epoch=nextTalkEpoch(epoch);
    if(topic==Topic::Main) {talkView.line=ZW(L"Choose a question.");return {};}
    talkView.line=talkReply(speaking,topic);talkSpeech=talkView.line;
    if(topic==Topic::Statement && speaking.role==TalkRole::Witness && desired.accepted && desired.onScene &&
       speaking.assignment==desired.assignment && speaking.call==desired.incident) {
        const auto call=townStopById(speaking.call);
        const auto key=std::make_pair(shift,desired.assignment);
        if(call && call->interview && lastStatement!=key) {
            talkStatement=TalkStatement{shift,desired.assignment,desired.incident};
            lastStatement=key;
        }
    }
    return {};
}
