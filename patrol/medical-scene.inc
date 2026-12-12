// Only the script fiber reads/writes the patient. The assignment counters reject
// treatment callbacks from a previous call, including reaccepting the same call.
struct MedicalScene {
    enum class Outcome { Waiting, Treated, Recovered, Died, Missing };
    static constexpr uint64_t readHealth=0x158C3F087DC97878ull,readMaximum=0x92E8F3C3EA28A89Full,setHealth=0x742054EA53D89812ull;
    Ped patient{};
    unsigned assignment=0,generation=0;
    Outcome outcome=Outcome::Waiting;
    int baseline=0;

    unsigned assignmentFor(unsigned shiftId) const {
        std::lock_guard<std::mutex> lock(gate);
        return desired.duty && desired.accepted && desired.incident=="KL-MED" && shift==shiftId?desired.assignment:0;
    }
    Ped targetFor(unsigned id,unsigned shiftId) const {
        if(!id || id!=assignment || shiftId!=generation || assignmentFor(shiftId)!=id ||
           outcome!=Outcome::Waiting || !exists(patient) || IS_ENTITY_DEAD(patient)) return {};
        return patient;
    }
    void confirmTreatment(Ped treated,unsigned id,unsigned shiftId,int beforeTreatment) {
        if(treated.valid() && treated==targetFor(id,shiftId) &&
           vh::invoke<int>(readHealth,treated)>beforeTreatment) outcome=Outcome::Treated;
    }
    bool prepare(unsigned id,unsigned shiftId) {
        assignment=id; generation=shiftId;
        const int maximum=vh::invoke<int>(readMaximum,patient,FALSE);
        if(maximum<=2 || IS_ENTITY_DEAD(patient)) return false;
        const int requested=maximum-maximum/4;
        vh::invoke<void>(setHealth,patient,requested,Entity{},FALSE,FALSE);
        baseline=vh::invoke<int>(readHealth,patient);
        if(baseline<=0 || baseline>=maximum || IS_ENTITY_DEAD(patient)) return false;
        if(vh::runtime.exists(blockAmbientEvents)) vh::invoke<void>(blockAmbientEvents,patient,TRUE);
        TASK_PAUSE(patient,INT_MAX);
        return true;
    }
    const wchar_t* assess() {
        if(outcome==Outcome::Waiting) {
            if(!exists(patient)) outcome=Outcome::Missing;
            else if(IS_ENTITY_DEAD(patient)) outcome=Outcome::Died;
            else {
                const int maximum=vh::invoke<int>(readMaximum,patient,FALSE);
                if(maximum>baseline && vh::invoke<int>(readHealth,patient)>=maximum) outcome=Outcome::Recovered;
            }
        }
        switch(outcome) {
            case Outcome::Treated: return ZW(L"EMS treated the patient. Dispatch can close the medical assist.");
            case Outcome::Recovered: return ZW(L"Patient recovered before EMS treatment. Report the recovery to dispatch.");
            case Outcome::Died: return ZW(L"The patient died before treatment. Notify dispatch.");
            case Outcome::Missing: return ZW(L"Patient contact lost. Condition unconfirmed. Notify dispatch.");
            default: return ZW(L"Approach the marked patient. Use Requests > EMS and stay until the crew treats them.");
        }
    }
    void finish() {
        if(exists(patient)) {
            if(patient==suspect) releasedWithCustody=patient;
            else if(patient!=pickupPassenger) {
                if(vh::runtime.exists(blockAmbientEvents)) vh::invoke<void>(blockAmbientEvents,patient,FALSE);
                if(!IS_ENTITY_DEAD(patient)) CLEAR_PED_TASKS(patient,TRUE,FALSE);
                vh::invoke<void>(0xE9D4698BB68E2D07ull,&patient);
            }
        }
        *this={};
    }
};
MedicalScene medicalScene;
