#pragma once
#include <winsqlite/winsqlite3.h>
#include <array>
#include <ctime>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>
#include "i18n/zh.hpp"
#pragma comment(lib,"winsqlite3.lib")

namespace mdt {
using Text = std::wstring;
using Row = std::vector<Text>;
using Rows = std::vector<Row>;
struct License {
    Text number,first,last,address,dob,expires,issued,sex,height,licenseClass,restrictions,endorsements;
};
struct Offense { const wchar_t* label; int fine; };
inline const Offense offenses[]{
    {ZW(L"Speeding"),150},{ZW(L"Failure to yield"),125},{ZW(L"Unsafe operation"),200},
    {ZW(L"Vehicle theft"),0},{ZW(L"Evading arrest"),0},{ZW(L"Armed robbery"),0},{ZW(L"Assault"),0}
};
inline const wchar_t* evidence[]{ZW(L"Witness statement"),ZW(L"Officer observation"),ZW(L"Corroborated evidence")};
// Specific observations are offered only when recorded for this person during play.
inline const wchar_t* observed[]{ZW(L""),ZW(L"Driver fled the signaled traffic stop"),ZW(L""),
    ZW(L"Identified at the wheel of the dispatched stolen Buffalo"),ZW(L"Driver fled from the officer"),
    ZW(L"Armed suspect engaged the officer inside the alarmed store"),ZW(L"Armed suspect engaged the officer")};
inline Text basis(size_t offense,size_t proof){
    if(offense>=std::size(offenses))throw std::invalid_argument("Unknown offense");
    if(proof<std::size(evidence))return evidence[proof];
    if(proof==3 && *observed[offense])return observed[offense];
    throw std::invalid_argument("Invalid evidence");
}
inline unsigned criminalCharges() {
    static_assert(std::size(offenses)<=32);
    unsigned mask=0;
    for(size_t i=0;i<std::size(offenses);++i) if(!offenses[i].fine) mask|=1u<<i;
    return mask;
}

class Database {
    sqlite3* db=nullptr;
public:
    Database()=default;
    Database(const Database&)=delete;
    Database& operator=(const Database&)=delete;
    ~Database(){ if(db) sqlite3_close(db); }

    Rows query(const char* sql,const Row& args={}) {
        sqlite3_stmt* raw=nullptr;
        if(!db || sqlite3_prepare_v2(db,sql,-1,&raw,nullptr)!=SQLITE_OK)
            throw std::runtime_error("MDT statement unavailable");
        std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)> stmt(raw,sqlite3_finalize);
        int i=0;
        for(const auto& value:args)
            if(sqlite3_bind_text16(raw,++i,value.c_str(),-1,SQLITE_TRANSIENT)!=SQLITE_OK)
                throw std::runtime_error("MDT parameter failed");
        Rows rows;
        int rc;
        while((rc=sqlite3_step(raw))==SQLITE_ROW) {
            Row row;
            for(int col=0;col<sqlite3_column_count(raw);++col) {
                auto s=static_cast<const wchar_t*>(sqlite3_column_text16(raw,col));
                row.emplace_back(s?s:ZW(L""));
            }
            rows.push_back(std::move(row));
        }
        if(rc!=SQLITE_DONE) throw std::runtime_error("MDT read or write failed");
        return rows;
    }
    void open(const Text& path) {
        if(db) return;
        try {
            if(sqlite3_open16(path.c_str(),&db)!=SQLITE_OK) throw std::runtime_error("MDT open failed");
            sqlite3_busy_timeout(db,400);
            query("PRAGMA foreign_keys=ON");
            query("CREATE TABLE IF NOT EXISTS people(id INTEGER PRIMARY KEY,name TEXT NOT NULL COLLATE NOCASE,contact TEXT UNIQUE)");
            query("CREATE TABLE IF NOT EXISTS plates(plate TEXT PRIMARY KEY,owner INTEGER NOT NULL REFERENCES people(id))");
            query("CREATE TABLE IF NOT EXISTS registrations(plate TEXT PRIMARY KEY REFERENCES plates(plate),"
                  "insurance TEXT NOT NULL,status TEXT NOT NULL,tags TEXT NOT NULL,bolo TEXT NOT NULL,"
                  "make TEXT NOT NULL,model TEXT NOT NULL,color TEXT NOT NULL)");
            query("CREATE TABLE IF NOT EXISTS cases(id INTEGER PRIMARY KEY,person INTEGER NOT NULL REFERENCES people(id),"
                  "plate TEXT REFERENCES plates(plate),offense TEXT NOT NULL,fine INTEGER NOT NULL,evidence TEXT NOT NULL,"
                  "filed INTEGER NOT NULL,due INTEGER NOT NULL,verdict TEXT NOT NULL DEFAULT 'Pending',threshold INTEGER NOT NULL)");
            query("CREATE INDEX IF NOT EXISTS person_cases ON cases(person,id)");
            query("CREATE TABLE IF NOT EXISTS case_warrants(case_id INTEGER PRIMARY KEY REFERENCES cases(id) ON DELETE CASCADE,"
                  "issued INTEGER NOT NULL,served INTEGER)");
            query("CREATE VIEW IF NOT EXISTS person_warrants AS SELECT c.person,w.case_id,c.offense,w.issued,w.served,"
                  "CASE WHEN w.served IS NOT NULL THEN 'Served' WHEN c.verdict='Pending' THEN 'Active' ELSE 'Closed' END AS status "
                  "FROM case_warrants w JOIN cases c ON c.id=w.case_id");
            const std::string licenseColumns="(person INTEGER PRIMARY KEY REFERENCES people(id) ON DELETE CASCADE,"
                "number TEXT NOT NULL,first TEXT NOT NULL,last TEXT NOT NULL,address TEXT NOT NULL,dob TEXT NOT NULL,"
                "expires TEXT NOT NULL,issued TEXT NOT NULL,sex TEXT NOT NULL,height TEXT NOT NULL,"
                "class TEXT NOT NULL,restrictions TEXT NOT NULL,endorsements TEXT NOT NULL)";
            query(("CREATE TABLE IF NOT EXISTS license_registry"+licenseColumns).c_str());
            query("CREATE UNIQUE INDEX IF NOT EXISTS license_number ON license_registry(number)");
            query(("CREATE TABLE IF NOT EXISTS license_cards"+licenseColumns).c_str());
        } catch(...) {
            if(db) sqlite3_close(db);
            db=nullptr;
            throw;
        }
    }
    // A plate and its simulated registered owner are created together, even across two clients.
    Text identify(const Text& key,bool plate) {
        query("BEGIN IMMEDIATE");
        try {
            Rows rows=plate?query("SELECT owner FROM plates WHERE plate=?",{key})
                           :query("SELECT id FROM people WHERE contact=?",{key});
            Text id;
            if(rows.empty()) {
                static const wchar_t* first[]{ZW(L"Alex"),ZW(L"Robin"),ZW(L"Marisol"),ZW(L"Casey"),ZW(L"Drew"),ZW(L"Jordan"),
                    ZW(L"Riley"),ZW(L"Quinn"),ZW(L"Reese"),ZW(L"Taylor"),ZW(L"Avery"),ZW(L"Jamie"),ZW(L"Morgan"),ZW(L"Sam"),ZW(L"Noel"),ZW(L"Blair")};
                static const wchar_t* last[]{ZW(L"Mercer"),ZW(L"Alvarez"),ZW(L"Brooks"),ZW(L"Vega"),ZW(L"Navarro"),ZW(L"Banks"),
                    ZW(L"Cruz"),ZW(L"Delaney"),ZW(L"Reed"),ZW(L"Ward"),ZW(L"Tran"),ZW(L"Velez"),ZW(L"Park"),ZW(L"Price"),ZW(L"Rivera"),ZW(L"Cole")};
                static thread_local std::mt19937 random(std::random_device{}());
                auto name=Text(first[random()%std::size(first)])+ZW(L" ")+last[random()%std::size(last)];
                query("INSERT INTO people(name,contact) VALUES(?,nullif(?,''))",{name,plate?ZW(L""):key});
                id=std::to_wstring(sqlite3_last_insert_rowid(db));
                if(plate) query("INSERT INTO plates VALUES(?,?)",{key,id});
            } else id=rows.front().front();
            query("COMMIT");
            return id;
        } catch(...) { sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr); throw; }
    }
    License presentLicense(const Text& person,bool male,unsigned fakePercent=10) {
        if(fakePercent>100) throw std::invalid_argument("Invalid license probability");
        query("BEGIN IMMEDIATE");
        try {
            constexpr char readCard[]="SELECT number,first,last,address,dob,expires,issued,sex,height,class,restrictions,endorsements "
                                      "FROM license_cards WHERE person=?";
            auto cards=query(readCard,{person});
            if(cards.empty()) {
                const auto names=query("SELECT name FROM people WHERE id=?",{person});
                if(names.empty()) throw std::invalid_argument("Unknown license holder");
                const auto& name=names.front().front();
                const auto space=name.find(L' ');
                const auto first=name.substr(0,space);
                const auto last=space==Text::npos?Text{}:name.substr(space+1);
                // Dates and all optional fields are drawn once. Keep the document snapshot
                // independent of the registry so later corrections can be detected.
                query("WITH dates AS (SELECT date('now',printf('-%d years',25+abs(random()%42)),"
                      "printf('-%d days',abs(random()%365))) AS birth,"
                      "date('now',printf('-%d days',30+abs(random()%2150))) AS issue) "
                      "INSERT INTO license_registry SELECT ?, 'FR-'||upper(hex(randomblob(5))), ?, ?, "
                      "printf('%d %s, Key Lento',10+abs(random()%990),"
                      "CASE abs(random()%4) WHEN 0 THEN 'Marina Lane' WHEN 1 THEN 'Bay Road' "
                      "WHEN 2 THEN 'Causeway Drive' ELSE 'Pelican Street' END),"
                      "birth,date(issue,'+8 years'),issue,?,printf('%d cm',151+abs(random()%47)),"
                      "'D',CASE WHEN abs(random()%5)=0 THEN 'Corrective lenses' ELSE 'None' END,"
                      "CASE WHEN abs(random()%6)=0 THEN 'Motorcycle' ELSE 'None' END FROM dates "
                      "WHERE NOT EXISTS (SELECT 1 FROM license_registry WHERE person=?)",
                      {person,first,last,male?ZW(L"M"):ZW(L"F"),person});
                query("INSERT INTO license_cards SELECT person,number,first,last,address,"
                      "CASE WHEN abs(random()%100)<CAST(? AS INTEGER) THEN date(dob,'-1 year') ELSE dob END,"
                      "expires,issued,sex,height,class,restrictions,endorsements FROM license_registry WHERE person=?",
                      {std::to_wstring(fakePercent),person});
                cards=query(readCard,{person});
            }
            const auto& r=cards.at(0);
            License presented{r[0],r[1],r[2],r[3],r[4],r[5],r[6],r[7],r[8],r[9],r[10],r[11]};
            query("COMMIT");
            return presented;
        } catch(...) { sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr); throw; }
    }
    bool verifyLicense(const Text& person,const License& shown) {
        return !query("SELECT 1 FROM license_registry WHERE person=? AND number=? AND first=? AND last=? "
                      "AND address=? AND dob=? AND expires=? AND issued=? AND sex=? AND height=? "
                      "AND class=? AND restrictions=? AND endorsements=?",
                      {person,shown.number,shown.first,shown.last,shown.address,shown.dob,shown.expires,
                       shown.issued,shown.sex,shown.height,shown.licenseClass,shown.restrictions,shown.endorsements}).empty();
    }
    Text file(const Text& person,const Text& plate,size_t offense,size_t proof,time_t now,unsigned minutes) {
        const auto& item=offenses[offense];
        // An observed plate identifies a registered owner, never an inferred driver.
        query("INSERT INTO cases(person,plate,offense,fine,evidence,filed,due,threshold) VALUES(?,nullif(?,''),?,?,?,?,?,?)",
            {person,plate,item.label,std::to_wstring(item.fine),basis(offense,proof),std::to_wstring(now),
             std::to_wstring(now+60LL*minutes),std::to_wstring(45+20*(proof>2?2:proof))});
        return std::to_wstring(sqlite3_last_insert_rowid(db));
    }
    Row registration(const Text& number,const Text& make={},const Text& model={},const Text& color={}) {
        // Fictional records are drawn once. Later scans may fill in the physical description.
        query("INSERT INTO registrations VALUES(?,"
              "CASE WHEN abs(random()%100)<90 THEN 'Insured' ELSE 'Coverage lapsed' END,"
              "CASE WHEN abs(random()%100)<93 THEN 'Active' ELSE 'Suspended' END,"
              "CASE WHEN abs(random()%100)<91 THEN 'Current' ELSE 'Expired' END,"
              "CASE WHEN abs(random()%100)<6 THEN 'Active bulletin' ELSE 'No active bulletin' END,?,?,?) "
              "ON CONFLICT(plate) DO UPDATE SET make=coalesce(nullif(excluded.make,''),make),"
              "model=coalesce(nullif(excluded.model,''),model),color=coalesce(nullif(excluded.color,''),color)"
              " WHERE excluded.make<>'' OR excluded.model<>'' OR excluded.color<>''",{number,make,model,color});
        return query("SELECT insurance,status,tags,bolo,make,model,color FROM registrations WHERE plate=?",{number}).at(0);
    }
    void resolve(time_t now) {
        query("UPDATE cases SET verdict=CASE WHEN ((random() % 100 + 100) % 100)<threshold THEN 'Guilty' ELSE 'Not guilty' END "
              "WHERE verdict='Pending' AND due<=?",{std::to_wstring(now)});
    }
    Row historyCounts(const Text& person) {
        return query("SELECT COUNT(CASE WHEN fine=0 AND verdict='Guilty' THEN 1 END),"
                     "COUNT(CASE WHEN fine=0 AND verdict='Pending' THEN 1 END),COUNT(CASE WHEN fine>0 THEN 1 END),"
                     "(SELECT count(*) FROM person_warrants WHERE person=? AND status='Active') FROM cases WHERE person=?",
                     {person,person}).at(0);
    }
    bool issueWarrant(const Text& person,const Text& caseId,time_t now) {
        query("INSERT OR IGNORE INTO case_warrants(case_id,issued) SELECT id,? FROM cases "
              "WHERE person=? AND id=? AND fine=0 AND verdict='Pending' AND due>?",
              {std::to_wstring(now),person,caseId,std::to_wstring(now)});
        return sqlite3_changes(db)==1;
    }
    void fileBooking(const Text& person,unsigned charges,unsigned proof,time_t now,unsigned minutes,bool individual=false) {
        if(!charges || (charges&~criminalCharges()) || (!individual && proof>=std::size(evidence))) throw std::invalid_argument("Invalid booking charges");
        query("BEGIN IMMEDIATE");
        try {
            query("UPDATE case_warrants SET served=? WHERE served IS NULL AND case_id IN "
                  "(SELECT id FROM cases WHERE person=? AND verdict='Pending' AND due>?)",
                  {std::to_wstring(now),person,std::to_wstring(now)});
            for(size_t i=0;i<std::size(offenses);++i)
                if(charges&(1u<<i)) file(person,ZW(L""),i,individual?(proof>>(2*i))&3u:proof,now,minutes);
            query("COMMIT");
        } catch(...) { sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr); throw; }
    }
};
}
