// Only the script fiber resolves entities. The UI receives one displayed action and both original handles.
FieldHint currentFieldHint;
bool besideDriverWindow(Ped me,Ped driver,Vehicle car) {
    if(GET_PED_IN_VEHICLE_SEAT(car,-1)!=driver) return false;
    const auto feet=position(me);
    const auto seat=subjectHead(driver).value_or(position(driver));
    const auto driverLocal=GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(car,seat);
    const auto officerLocal=GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(car,feet);
    return officerLocal.x*(driverLocal.x>0.f?1.f:-1.f)>.4f &&
        std::hypot(seat.x-feet.x,seat.y-feet.y)<2.f && std::abs(seat.z-feet.z)<2.5f;
}
FieldHint resolveField(Ped me,unsigned generation,Vehicle towCar){
    if(!exists(me) || IS_PED_DEAD_OR_DYING(me,FALSE))return {};
    if(!IS_PED_ON_FOOT(me)){
        if(trafficStop.driver.valid())return {};
        const auto target=TrafficStop::aheadOf(me,true,false);
        if(target.driver.valid())return {Action::TrafficStop,target.driver,target.car,ZW(L"Pull over vehicle ahead"),generation};
        return {};
    }
    auto person=[&](Ped p,bool direct)->FieldHint{
        if(!exists(p) || p==me || !IS_ENTITY_A_PED(p) || serviceCrew(p) || !closeTo(me,p,direct?12.f:4.5f))return {};
        if(IS_ENTITY_DEAD(p)){
            if(recoveryUnit.phase==RecoveryUnit::Phase::Idle && recoveryUnit.bodyAllowed(p,me))
                return {Action::Coroner,p,{},ZW(L"Request coroner for this person"),generation};
            return {};
        }
        const auto assignment=medicalScene.assignmentFor(generation);
        if(!responders.units[2].car.valid() && (!assignment || medicalScene.targetFor(assignment,generation)==p) &&
           vh::runtime.exists(Responders::health) && vh::runtime.exists(Responders::maxHealth) &&
           Responders::patientAllowed(p,me) && Responders::injured(p))
            return {Action::RequestEMS,p,{},ZW(L"Call EMS for this person"),generation};
        if(!idEligible(me,p))return {};
        if(atStopWindow(p,me)) {
            if(p!=trafficStop.driver) return {Action::AskID,p,trafficStop.vehicle,ZW(L"Request passenger ID"),generation};
            if(besideDriverWindow(me,p,trafficStop.vehicle))
                return {Action::AskID,p,trafficStop.vehicle,ZW(L"Request driver's license"),generation,true};
            return {};
        }
        if(p!=suspect && !eligible(me,p,3.5f,TargetUse::Freeze))return {};
        if(!direct && !HAS_ENTITY_CLEAR_LOS_TO_ENTITY(me,p,TRUE,FALSE))return {};
        return {Action::AskID,p,{},ZW(L"Ask this person for ID"),generation};
    };
    auto tow=[&]()->FieldHint{
        if(!towCar.valid() || !recoveryUnit.emptyVehicle(towCar))return {};
        if(recoveryUnit.markedShift!=generation || recoveryUnit.marked!=towCar)
            return {Action::MarkTowVehicle,{},towCar,ZW(L"Mark vehicle for tow"),generation,true};
        if(recoveryUnit.phase==RecoveryUnit::Phase::Idle &&
           vh::runtime.exists(RecoveryUnit::attached) && !vh::invoke<bool>(RecoveryUnit::attached,towCar))
            return {Action::Tow,{},towCar,ZW(L"Dispatch tow for marked vehicle"),generation};
        return {};
    };
    if(vh::runtime.exists(0x26A8372BB81C7A4Full)){
        const int player=vh::invoke<int>(0x26A8372BB81C7A4Full);
        for(auto native:{0x6637598F5199C222ull,0xF47CF152597E83EEull}){
            alignas(16) Entity aimed{};
            if(!vh::runtime.exists(native) || !vh::invoke<bool>(native,player,&aimed) || !exists(aimed))continue;
            if(IS_ENTITY_A_PED(aimed))return person(aimed,true);
            if(vh::runtime.exists(RecoveryUnit::isVehicle) && vh::invoke<bool>(RecoveryUnit::isVehicle,aimed)){
                const auto recovery=aimed==towCar?tow():FieldHint{};
                if(recovery.label)return recovery;
                if(aimed==trafficStop.vehicle && trafficStop.canInspectVehicle(me)) {
                    auto driver=person(trafficStop.driver,false);
                    if(driver.native)return driver;
                    return {Action::SearchVehicle,{},aimed,ZW(L"Search stopped vehicle"),generation};
                }
                return recovery;
            }
        }
    }
    for(auto p:{suspect,medicalScene.patient,incidentPeds[0],incidentPeds[1]}){
        auto result=person(p,false);
        if(result.action==Action::RequestEMS || result.action==Action::Coroner)return result;
    }
    auto candidate=selectIDSubject(me,{});
    auto offered=person(candidate,false);
    if(offered.label)return offered;
    if(vh::runtime.exists(0x58807E9B3CC54789ull)){
        alignas(16) Ped local{};
        if(GET_CLOSEST_PED(position(me),4.5f,FALSE,TRUE,reinterpret_cast<Any>(&local),FALSE,FALSE,FALSE,FALSE)){
            auto found=person(local,false);
            if(found.action==Action::RequestEMS || found.action==Action::Coroner)return found;
        }
    }
    return tow();
}
