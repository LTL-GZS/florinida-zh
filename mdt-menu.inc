// Runs on the radio thread. The patrol fiber publishes only the current custody subject.
namespace terminal {
enum class Screen { Home, Name, Matches, Plate, Registration, Person, Tickets, Charges, Proof, Confirm, History, Docket, Case, Keyboard, Letters, Booking, BookingEvidence, BookingReview, PresentedLicense, LicenseCheck, Priors, Warrants, ConfirmWarrant };
enum class Command { ScreenLink, Contact, Find, RunPlate, OpenPerson, Driver, Offense, Proof, File, OpenCase, Back, Group, Append, Erase, Done,
    ToggleCharge, BookingNext, BookingProof, SubmitBooking, ReadAhead, VerifyLicense, RequestWarrant, IssueWarrant };
using mdt::Text;
struct Item { Text label; Command cmd; Text value; };
struct View { Screen screen; Text value; };
static mdt::Database db;
static std::vector<View> pages;
static std::vector<Item> items;
static Text input, summary, person, plate;
static std::vector<std::pair<Text,Text>> plateDetails;
static bool plateRequested;
struct HeldLicense {
    patrol::PresentedSubject subject;
    Text holder;
    mdt::License document;
};
static std::optional<HeldLicense> heldLicense;
static std::optional<Page> licenseRequestPage;
static void cancelLicenseRequest() {licenseRequestPage.reset();}
static Page licenseReturnPage=Page::Radio;
static void clearLicense() {heldLicense.reset(); licenseRequestPage.reset();}
static void requestLicense(Ped pinned={}) {
    licenseRequestPage=menu;
    patrol::send(patrol::Action::AskID,0,pinned);
    positionNote=ZW(L"Requesting identification.");
}
static const wchar_t* groups[]{ZW(L"ABCDEF"),ZW(L"GHIJKL"),ZW(L"MNOPQR"),ZW(L"STUVWX"),ZW(L"YZ0123"),ZW(L"456789"),ZW(L" -")};
static size_t offense, proof;
static unsigned hearingMinutes=5;
static std::vector<std::pair<Ped,Text>> knownContacts;
static Ped bookingTarget{};
static patrol::BookingForm booking;
static patrol::Action bookingAction=patrol::Action::Book;
static Text bookingName;
static Screen screen(){return pages.back().screen;}
static constexpr Screen desks[]{Screen::Home,Screen::Name,Screen::Plate,Screen::Docket};
static bool atSectionHome(){return !pages.empty() && std::find(std::begin(desks),std::end(desks),screen())!=std::end(desks);}
static unsigned section() {
    for(auto v=pages.rbegin();v!=pages.rend();++v) {
        if(v->screen==Screen::LicenseCheck || v->screen==Screen::PresentedLicense) return 1;
        if(v->screen==Screen::Person || v->screen==Screen::Matches || v->screen==Screen::Name) return 1;
        if(v->screen==Screen::Plate || v->screen==Screen::Registration) return 2;
        if(v->screen==Screen::Case || v->screen==Screen::Docket) return 3;
    }
    return 0;
}
static bool editing(){return !pages.empty() && (screen()==Screen::Name || screen()==Screen::Plate);}
static void add(Text label,Command cmd,Text value={}){items.push_back({std::move(label),cmd,std::move(value)});}
static void go(Screen next,Text value={}){pages.push_back({next,std::move(value)});}
static unsigned observedFor(const Text& holder){
    for(const auto& contact:knownContacts)if(contact.second==holder)return patrol::observedCharges(contact.first);
    return 0;
}
static void build() {
    items.clear();
    summary.clear();
    plateDetails.clear();
    auto linkTo=[](Text label,Screen next){add(std::move(label),Command::ScreenLink,std::to_wstring(int(next)));};
    switch(screen()) {
        case Screen::PresentedLicense:
            heading=ZW(L"DRIVER LICENSE");
            if(heldLicense) add(ZW(L"Verify in MDT"),Command::VerifyLicense);
            break;
        case Screen::LicenseCheck: {
            heading=ZW(L"LICENSE VERIFICATION");
            if(!heldLicense) {summary=ZW(L"No ID has been presented this shift.");break;}
            const auto& document=heldLicense->document;
            const bool matches=db.verifyLicense(heldLicense->holder,document);
            summary=matches?ZW(L"TRUE  /  Presented ID matches the licensing record."):ZW(L"FALSE  /  Presented ID does not match the licensing record.");
            plateDetails={{ZW(L"Presented name"),document.first+ZW(L" ")+document.last},{ZW(L"License number"),document.number},
                {ZW(L"Date of birth"),document.dob},{ZW(L"Expiration"),document.expires}};
            if(matches) add(ZW(L"Open matched person record"),Command::OpenPerson,heldLicense->holder);
            break;
        }
        case Screen::Booking:
            heading=ZW(L"JAIL INTAKE / CHARGES");
            summary=bookingName+ZW(L" | Select all applicable charges.");
            for(size_t i=0;i<std::size(mdt::offenses);++i)
                if(!mdt::offenses[i].fine) add(Text(booking.charges&(1u<<i)?ZW(L"[x] "):ZW(L"[ ] "))+mdt::offenses[i].label,
                    Command::ToggleCharge,std::to_wstring(i));
            add(ZW(L"Continue to evidence"),Command::BookingNext);
            break;
        case Screen::BookingEvidence: {
            const auto index=std::stoul(pages.back().value);
            heading=ZW(L"JAIL INTAKE / EVIDENCE");
            summary=Text(mdt::offenses[index].label)+ZW(L" | Select the evidence for this charge.");
            if(patrol::observedCharges(bookingTarget)&(1u<<index))add(mdt::observed[index],Command::BookingProof,ZW(L"3"));
            for(size_t i=0;i<std::size(mdt::evidence);++i) add(mdt::evidence[i],Command::BookingProof,std::to_wstring(i));
            break;
        }
        case Screen::BookingReview:
            heading=ZW(L"REVIEW BOOKING");
            summary=bookingName;
            for(size_t i=0;i<std::size(mdt::offenses);++i)
                if(booking.charges&(1u<<i)) plateDetails.push_back({mdt::offenses[i].label,mdt::basis(i,(booking.proof>>(2*i))&3u)});
            add(bookingAction==patrol::Action::Book?ZW(L"Confirm jail booking"):ZW(L"Confirm prisoner pickup"),Command::SubmitBooking);
            break;
        case Screen::Home:
            heading=ZW(L"MOBILE DATA TERMINAL");
            summary=ZW(L"Key Lento records desk");
            add(ZW(L"Run stopped subject ID"),Command::Contact);
            if(heldLicense) add(ZW(L"Verify last presented ID"),Command::VerifyLicense);
            linkTo(ZW(L"Search names"),Screen::Name);
            linkTo(ZW(L"Run a plate"),Screen::Plate);
            linkTo(ZW(L"Court docket"),Screen::Docket);
            break;
        case Screen::Name: case Screen::Plate:
            heading=screen()==Screen::Name?ZW(L"PERSON SEARCH"):ZW(L"PLATE LOOKUP");
            if(screen()==Screen::Name) {
                add(ZW(L"Search by name or ID"),Command::Find);
                linkTo(ZW(L"On-screen keyboard"),Screen::Keyboard);
                add(ZW(L"Browse all people"),Command::ScreenLink,std::to_wstring(int(Screen::Matches)));
            } else {
                add(ZW(L"Run entered plate"),Command::RunPlate);
                add(ZW(L"Run plate of vehicle ahead"),Command::ReadAhead);
                linkTo(ZW(L"On-screen keyboard"),Screen::Keyboard);
                for(const auto& r:db.query("SELECT plate FROM plates ORDER BY plate"))
                    add(r[0],Command::RunPlate,r[0]);
            }
            break;
        case Screen::Keyboard:
            heading=ZW(L"ON-SCREEN KEYBOARD"); summary=input+ZW(L"_");
            add(ZW(L"Done"),Command::Done); add(ZW(L"Backspace"),Command::Erase);
            for(auto group:groups) add(group==Text(ZW(L" -"))?ZW(L"Space or hyphen"):group,Command::Group,group);
            break;
        case Screen::Letters:
            heading=ZW(L"CHOOSE CHARACTER"); summary=input+ZW(L"_");
            for(wchar_t c:pages.back().value) add(c==L' '?ZW(L"Space"):Text(1,c),Command::Append,Text(1,c));
            break;
        case Screen::Matches: {
            heading=ZW(L"NAME RESULTS");
            auto people=db.query("SELECT id,name FROM people WHERE instr(lower(name),lower(?))>0 OR cast(id as text)=? ORDER BY name,id",{pages.back().value,pages.back().value});
            summary=std::to_wstring(people.size())+ZW(L" matching records.");
            for(const auto& r:people) add(r[1]+ZW(L"  #")+r[0],Command::OpenPerson,r[0]);
            break;
        }
        case Screen::Registration: {
            heading=ZW(L"VEHICLE REGISTRATION");
            auto r=db.query("SELECT p.id,p.name FROM people p JOIN plates v ON v.owner=p.id WHERE v.plate=?",{plate}).at(0);
            summary=ZW(L"Plate ")+plate+ZW(L" | Registered to ")+r[1]+ZW(L" #")+r[0];
            const auto report=db.registration(plate);
            const auto observed=[](const Text& value){return value.empty()?Text(ZW(L"Unconfirmed")):value;};
            plateDetails={{ZW(L"Insurance"),report[0]},{ZW(L"Registration"),report[1]},{ZW(L"Tags"),report[2]},{ZW(L"BOLO"),report[3]},
                {ZW(L"Make"),observed(report[4])},{ZW(L"Model"),observed(report[5])},{ZW(L"Color"),observed(report[6])}};
            add(ZW(L"View registered owner"),Command::OpenPerson,r[0]);
            add(ZW(L"Identify stopped driver"),Command::Driver);
            break;
        }
        case Screen::Person: {
            person=pages.back().value;
            db.resolve(time(nullptr));
            auto r=db.query("SELECT name,(SELECT count(*) FROM cases WHERE person=people.id) FROM people WHERE id=?",{person}).at(0);
            const auto counts=db.historyCounts(person);
            heading=ZW(L"PERSON RECORD");
            summary=r[0]+ZW(L" #")+person+ZW(L" | ")+r[1]+ZW(L" filings");
            if(!plate.empty()) summary+=ZW(L" | Plate ")+plate;
            plateDetails={{ZW(L"Active warrants"),counts[3]},{ZW(L"Prior convictions"),counts[0]},
                          {ZW(L"Pending criminal charges"),counts[1]},{ZW(L"Traffic citations"),counts[2]}};
            linkTo(ZW(L"Issue a ticket"),Screen::Tickets);
            linkTo(ZW(L"File a criminal charge"),Screen::Charges);
            linkTo(ZW(L"View case history"),Screen::History);
            linkTo(ZW(L"Prior convictions"),Screen::Priors);
            linkTo(ZW(L"Warrant history"),Screen::Warrants);
            break;
        }
        case Screen::Priors: {
            heading=ZW(L"PRIOR CONVICTIONS");db.resolve(time(nullptr));
            auto prior=db.query("SELECT id,offense,date(due,'unixepoch','localtime') FROM cases "
                                "WHERE person=? AND fine=0 AND verdict='Guilty' ORDER BY due DESC,id DESC",{person});
            summary=prior.empty()?ZW(L"No criminal convictions on file."):ZW(L"Select a conviction for the court record.");
            for(const auto& item:prior) add(item[2]+ZW(L"  ")+item[1]+ZW(L"  #")+item[0],Command::OpenCase,item[0]);
            break;
        }
        case Screen::Warrants: {
            heading=ZW(L"WARRANT HISTORY");db.resolve(time(nullptr));
            auto list=db.query("SELECT case_id,offense,status FROM person_warrants WHERE person=? "
                               "ORDER BY (status='Active') DESC,issued DESC,case_id DESC",{person});
            summary=list.empty()?ZW(L"No warrants on file."):ZW(L"Select a warrant to view its criminal case.");
            for(const auto& w:list) add(w[2]+ZW(L"  /  ")+w[1]+ZW(L"  #")+w[0],Command::OpenCase,w[0]);
            break;
        }
        case Screen::ConfirmWarrant:
            heading=ZW(L"REQUEST ARREST WARRANT");
            summary=ZW(L"Record a court warrant for criminal case #")+pages.back().value+ZW(L"?");
            add(ZW(L"Confirm warrant request"),Command::IssueWarrant,pages.back().value);
            add(ZW(L"Back"),Command::Back);
            break;
        case Screen::Tickets: case Screen::Charges:
            heading=screen()==Screen::Tickets?ZW(L"CITATION"):ZW(L"CRIMINAL CHARGE");
            for(size_t i=0;i<std::size(mdt::offenses);++i) {
                auto& o=mdt::offenses[i];
                if((o.fine>0)==(screen()==Screen::Tickets))
                    add(Text(o.label)+(o.fine?ZW(L"  $")+std::to_wstring(o.fine):ZW(L"")),Command::Offense,std::to_wstring(i));
            }
            break;
        case Screen::Proof:
            heading=ZW(L"EVIDENCE");
            summary=Text(mdt::offenses[offense].label)+ZW(L" | Select evidence.");
            if(observedFor(person)&(1u<<offense))add(mdt::observed[offense],Command::Proof,ZW(L"3"));
            for(size_t i=0;i<std::size(mdt::evidence);++i) add(mdt::evidence[i],Command::Proof,std::to_wstring(i));
            break;
        case Screen::Confirm: {
            heading=ZW(L"REVIEW FILING");
            auto name=db.query("SELECT name FROM people WHERE id=?",{person}).at(0)[0];
            summary=name+ZW(L" #")+person+ZW(L" | ")+mdt::offenses[offense].label+ZW(L" | ")+mdt::basis(offense,proof);
            if(!plate.empty()) summary+=ZW(L" | ")+plate;
            add(ZW(L"Confirm and schedule hearing"),Command::File);
            break;
        }
        case Screen::History: case Screen::Docket: {
            heading=screen()==Screen::History?ZW(L"PERSON CASE HISTORY"):ZW(L"COURT DOCKET");
            db.resolve(time(nullptr));
            const bool all=screen()==Screen::Docket;
            auto cases=db.query("SELECT id,offense,verdict FROM cases WHERE ?='' OR person=? ORDER BY id DESC",
                {all?ZW(L""):person,person});
            summary=cases.empty()?ZW(L"No cases on file."):ZW(L"Select a case for its hearing and result.");
            for(auto& r:cases) add(ZW(L"#")+r[0]+ZW(L"  ")+r[1]+ZW(L" / ")+r[2],Command::OpenCase,r[0]);
            break;
        }
        case Screen::Case: {
            const Text& id=pages.back().value;
            db.resolve(time(nullptr));
            auto r=db.query("SELECT name,person,plate,offense,fine,evidence,strftime('%Y-%m-%d %H:%M',due,'unixepoch','localtime'),verdict "
                "FROM cases JOIN people ON people.id=cases.person WHERE cases.id=?",{id}).at(0);
            heading=ZW(L"COURT CASE #")+id;
            summary=r[0]+ZW(L" #")+r[1]+ZW(L" | ")+r[3]+ZW(L" | ")+r[5]+ZW(L" | Hearing ")+r[6]+ZW(L" | ")+r[7];
            if(r[4]!=ZW(L"0")) summary+=ZW(L" | ")+(r[7]==ZW(L"Not guilty")?Text(ZW(L"Fine waived")):ZW(L"$")+r[4]+(r[7]==ZW(L"Guilty")?ZW(L" assessed"):ZW(L" proposed")));
            if(!r[2].empty()) summary+=ZW(L" | Plate ")+r[2];
            auto warrants=db.query("SELECT status FROM person_warrants WHERE case_id=?",{id});
            if(!warrants.empty()) summary+=ZW(L" | Warrant ")+warrants[0][0];
            linkTo(ZW(L"Refresh case status"),Screen::Case);
            if(warrants.empty() && r[4]==ZW(L"0") && r[7]==ZW(L"Pending")) add(ZW(L"Request arrest warrant"),Command::RequestWarrant,id);
            break;
        }
    }
    if(items.empty()) add(ZW(L"Back"),Command::Back);
}
static void refresh() {
    cancelLicenseRequest();
    rows.clear();
    selected=0;
    positionNote.clear();
    try {
        db.open(directory+ZW(L"Florinida FR-records.sqlite3"));
        build();
    } catch(const std::exception&) {
        items.clear();
        heading=ZW(L"MOBILE DATA TERMINAL");
        summary=ZW(L"Records unavailable. Check that the mods folder is writable, then reopen the MDT.");
        add(ZW(L"Back"),Command::Back);
    }
    for(const auto& i:items) rows.push_back({i.label.c_str(),{}, "",Tool::Terminal});
}
static void open() {
    plateRequested=false;
    pages={{Screen::Home,{}}};
    plate.clear(); person.clear(); input.clear();
    refresh();
}
static bool back() {
    plateRequested=false;
    if(pages.size()==1 && screen()==Screen::PresentedLicense) {
        if(heldLicense && heldLicense->subject.fromWorld) {closeRadio();return true;}
        changePage(licenseReturnPage); return true;
    }
    if(pages.size()<=1) return false;
    pages.pop_back();
    if(screen()==Screen::Home) {plate.clear();person.clear();}
    refresh();
    return true;
}
static Text identifyContact(Ped ped) {
    if(!ped.valid()) return {};
    for(const auto& contact:knownContacts) if(contact.first==ped) return contact.second;
    auto token=db.query("SELECT hex(randomblob(16))").at(0)[0];
    auto id=db.identify(token,false);
    knownContacts.emplace_back(ped,id);
    return id;
}
static void receiveLicense(const patrol::PresentedSubject& subject) {
    if(subject.fromWorld) {
        if(opened || ownsHold || phoneRequested || state==State::Off || !gameFocused() || !subject.ped.valid() || !subject.token)return;
        toggle(Page::Patrol);
        if(!opened)return;
        licenseRequestPage=menu;
    }
    auto from=std::exchange(licenseRequestPage,std::nullopt);
    if(!from || !opened || *from!=menu || state==State::Off || !subject.ped.valid() || !subject.token) return;
    try {
        db.open(directory+ZW(L"Florinida FR-records.sqlite3"));
        auto holder=identifyContact(subject.ped);
        auto document=db.presentLicense(holder,subject.male);
        heldLicense=HeldLicense{subject,std::move(holder),std::move(document)};
        record(subject.portrait?"MDT / license presented / portrait acquired":"MDT / license presented / portrait unavailable");
        if(menu!=Page::MDT) {
            licenseReturnPage=menu;
            menu=Page::MDT;
            pages.clear(); plate.clear(); person.clear(); plateRequested=false;
        }
        if(pages.empty() || screen()!=Screen::PresentedLicense) go(Screen::PresentedLicense);
        refresh();
    } catch(const std::exception&) {positionNote=ZW(L"Could not retrieve the presented license. Try again.");}
}
static void beginBooking(patrol::Action action,Ped displayed={}) {
    const auto ped=patrol::bookingSubject();
    auto fail=[](const wchar_t* text){ if(opened) positionNote=text; else inform(text); };
    if(!ped.valid() || (displayed.valid() && ped!=displayed)) {fail(ZW(L"Select a cuffed prisoner before booking."));return;}
    try {
        db.open(directory+ZW(L"Florinida FR-records.sqlite3"));
        auto id=identifyContact(ped);
        auto name=db.query("SELECT name FROM people WHERE id=?",{id}).at(0)[0];
        if(!opened) {toggle(Page::MDT); if(!opened) return;}
        menu=Page::MDT; bookingTarget=ped; bookingAction=action;
        booking={std::stoll(id),0,0,hearingMinutes}; bookingName=name+ZW(L" #")+id;
        pages={{Screen::Booking,{}}};
        refresh();
    } catch(const std::exception&) {fail(ZW(L"Booking records unavailable. Check the MDT database and retry."));}
}
static void runLicense(){
    if(!heldLicense)return;
    const auto& card=*heldLicense;
    const auto name=card.document.first+ZW(L" ")+card.document.last;
    const auto matched=db.verifyLicense(card.holder,card.document);
    Text line=ZW(L"Dispatch to patrol. ")+name+ZW(L". ");
    if(matched){
        line+=ZW(L"License confirmed. ");
        const auto count=db.historyCounts(card.holder).back();
        line+=count==ZW(L"0")?ZW(L"No active warrants."):(count==ZW(L"1")?ZW(L"One active warrant on file."):count+ZW(L" active warrants on file."));
    }else line+=ZW(L"The presented ID does not match the licensing record.");
    logTransmission(line); radioAudio.offer(line); ++shiftIDs;
    go(Screen::LicenseCheck);
}
static void choose() {
    auto item=items.at(selected);
    try {
        switch(item.cmd) {
            case Command::ToggleCharge: {
                booking.charges^=1u<<std::stoul(item.value);
                auto row=selected; refresh(); selected=(std::min)(row,items.size()-1); return;
            }
            case Command::BookingNext:
                if(!booking.charges) {positionNote=ZW(L"Select at least one charge.");return;}
                booking.individual=true; booking.proof=0;
                for(size_t i=0;i<std::size(mdt::offenses);++i)if(booking.charges&(1u<<i)){go(Screen::BookingEvidence,std::to_wstring(i));break;}
                break;
            case Command::BookingProof: {
                auto index=std::stoul(pages.back().value);
                booking.proof=(booking.proof&~(3u<<(2*index)))|(std::stoul(item.value)<<(2*index));
                while(++index<std::size(mdt::offenses) && !(booking.charges&(1u<<index))){}
                if(index<std::size(mdt::offenses))go(Screen::BookingEvidence,std::to_wstring(index));else go(Screen::BookingReview);
                break;
            }
            case Command::SubmitBooking: {
                auto failure=patrol::submitBooking(bookingAction,bookingTarget,booking);
                if(!failure.empty()) {positionNote=std::move(failure);return;}
                changePage(Page::Patrol); positionNote=ZW(L"Request sent. Awaiting intake confirmation.");return;
            }
            case Command::ScreenLink: {
                auto next=Screen(std::stoi(item.value));
                if(next==Screen::Name || next==Screen::Plate) {input.clear();plate.clear();}
                if(next!=Screen::Case) go(next);
                break;
            }
            case Command::Contact: case Command::Driver: {
                const auto current=patrol::recordsSubject();
                if(!current.valid()){positionNote=ZW(L"Stop or cuff a subject first, or use Ask for ID beside a civilian.");return;}
                if(!heldLicense || heldLicense->subject.ped!=current) {requestLicense(current);return;}
                runLicense(); break;
            }
            case Command::VerifyLicense: if(heldLicense) runLicense(); break;
            case Command::RequestWarrant: go(Screen::ConfirmWarrant,item.value);break;
            case Command::IssueWarrant: {
                const auto holder=db.query("SELECT person FROM cases WHERE id=?",{item.value});
                if(!holder.empty()) db.issueWarrant(holder.front().front(),item.value,time(nullptr));
                pages.pop_back();break;
            }
            case Command::Find: go(Screen::Matches,input); break;
            case Command::ReadAhead:
                plateRequested=true;
                patrol::send(patrol::Action::ReadPlate);
                positionNote=ZW(L"Reading the vehicle ahead.");
                return;
            case Command::RunPlate: {
                Text key=item.value.empty()?input:item.value;
                key.erase(std::remove(key.begin(),key.end(),L' '),key.end());
                if(key.empty() || key.size()>12){positionNote=ZW(L"Enter 1 to 12 plate characters.");return;}
                db.identify(key,true); plate=key;
                go(Screen::Registration); break;
            }
            case Command::OpenPerson: go(Screen::Person,item.value); break;
            case Command::Offense: offense=std::stoul(item.value); go(Screen::Proof);break;
            case Command::Proof: proof=std::stoul(item.value); go(Screen::Confirm);break;
            case Command::File: {
                auto id=db.file(person,plate,offense,proof,time(nullptr),hearingMinutes);
                while(screen()!=Screen::Person) pages.pop_back();
                go(Screen::Case,id);
                break;
            }
            case Command::Group: go(Screen::Letters,item.value);break;
            case Command::Append: if(input.size()<48) input+=item.value;pages.pop_back();break;
            case Command::Erase: if(!input.empty()) input.pop_back();break;
            case Command::Done: pages.pop_back();break;
            case Command::OpenCase: go(Screen::Case,item.value);break;
            case Command::Back: if(!back()) changePage(Page::Radio);return;
        }
        refresh();
    } catch(const std::exception&) {positionNote=ZW(L"Records request failed. Check storage and retry.");}
}
static void receivePlate(const patrol::PlateScan& scan) {
    if(!std::exchange(plateRequested,false) || !opened || menu!=Page::MDT || screen()!=Screen::Plate) return;
    try {
        Text key=scan.plate;
        key.erase(std::remove(key.begin(),key.end(),L' '),key.end());
        if(key.empty()) {positionNote=ZW(L"No readable plate. Enter the visible plate manually.");return;}
        db.identify(key,true);
        db.registration(key,scan.make,scan.model,scan.color);
        plate=key;
        go(Screen::Registration);
        refresh();
    } catch(const std::exception&) {positionNote=ZW(L"Could not open the vehicle registration.");}
}
static const wchar_t* detail() {
    if(editing() && items.size() && items.front().cmd!=Command::Back) {
        static Text entry;
        entry=(screen()==Screen::Name?ZW(L"Name or record number: "):ZW(L"Type the plate you can see: "))+input+ZW(L"_");
        return entry.c_str();
    }
    return summary.c_str();
}
static bool key(UINT vk) {
    if(vk==VK_TAB && atSectionHome()) {
        auto next=desks[(section()+1)%std::size(desks)];
        open();
        if(next!=Screen::Home) {go(next);refresh();}
        return true;
    }
    if(!editing()) return false;
    if(vk==VK_BACK) {if(!input.empty()) input.pop_back();}
    else {
        wchar_t c=0;
        if((vk>='A' && vk<='Z') || (vk>='0' && vk<='9')) c=static_cast<wchar_t>(vk);
        else if(vk>=VK_NUMPAD0 && vk<=VK_NUMPAD9) c=static_cast<wchar_t>(L'0'+vk-VK_NUMPAD0);
        else if(vk==VK_SPACE) c=L' ';
        else if(vk==VK_OEM_MINUS) c=L'-';
        else return false;
        if(input.size()<48) input+=c;
    }
    positionNote.clear(); selected=0; return true;
}
}
