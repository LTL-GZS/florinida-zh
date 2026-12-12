#pragma once
#include "gps.hpp"
#include <algorithm>
#include <array>
#include <numeric>
#include <random>
#include <string_view>
#include "i18n/zh.hpp"

// Every dispatch destination is relative to the starter town, independent of player position.
enum class Incident { Report, Shooting, Pursuit, StoreAlarm, Medical };
struct TownCall {
    const char* id;
    const char* mapLabel;
    gps::Point destination;
    const wchar_t* location;
    const wchar_t* report;
    const wchar_t* approach;
    const wchar_t* finding;
    const wchar_t* radioAction;
    const wchar_t* outcome;
    const TownCall* followUp=nullptr;
    const wchar_t* localAction=nullptr;
    const wchar_t* localOutcome=nullptr;
    const wchar_t* interview=nullptr;
    Incident incident=Incident::Report;
};
// Follow-up stops use the same surveyed town locations as the first response.
inline const TownCall coolerReturn{"KL-COLD-2", "Dispatch - marina handoff", {-2538.6f,-5858.3f}, ZW(L"Brian's marina"),
    ZW(L"The deckhand is waiting by the marina entrance."), ZW(L"Meet the deckhand at the marina entrance."),
    ZW(L"The deckhand reads the ferry sticker and describes the dent under the handle. Both match the clerk's receipt."),
    ZW(L"Confirm the cooler handoff"), ZW(L"The deckhand confirmed collection. Dispatch closed the lost-property report."), nullptr, nullptr, nullptr, ZW(L"Speak to the deckhand")};
inline const TownCall collisionWitness{"KL-SWIPE-2", "Dispatch - gas station witness", {-2151.5f,-5219.0f}, ZW(L"Arrow Gas / Route 1"),
    ZW(L"The gas clerk saw the van after the collision."), ZW(L"Meet the second witness at Arrow Gas."),
    ZW(L"The clerk remembers a blue delivery van with a cracked mirror. The pump receipt fixes the time, but the plate is unreadable."),
    ZW(L"Broadcast the van description"), ZW(L"Dispatch circulated the van description and linked both statements to the collision."), nullptr, nullptr, nullptr, ZW(L"Interview the gas clerk")};
inline const TownCall keyDesk{"KL-KEYS-2", "Dispatch - property desk", {-2767.338f,-6233.175f}, ZW(L"Key Lento Police / front entrance"),
    ZW(L"The property desk has a matching set of keys."), ZW(L"Meet the property clerk outside Key Lento Police."),
    ZW(L"The clerk checks the brass tag against the resident's description. Three keys and a faded pelican fob are on the ring."),
    ZW(L"Arrange verified collection"), ZW(L"The desk held the matching keys for collection by the resident."), nullptr, nullptr, nullptr, ZW(L"Check with the property clerk")};

inline const TownCall keyLentoCalls[]{
    {"KL-SHOTS","Dispatch - shots fired",{-2151.5f,-5219.f},ZW(L"Arrow Gas / Route 1"),
     ZW(L"Shots fired. A caller reports a gunman on the forecourt."),ZW(L"Respond to Arrow Gas. Locate the marked gunman."),
     ZW(L"Resolve the armed encounter."),ZW(L"Transmit disposition"),ZW(L"Shots fired response concluded."),nullptr,nullptr,nullptr,nullptr,Incident::Shooting},
    {"KL-PURSUIT","Dispatch - vehicle pursuit",{-2151.5f,-5219.f},ZW(L"Route 1 by Arrow Gas"),
     ZW(L"A stolen Buffalo was last seen heading along Route 1 by Arrow Gas."),ZW(L"Locate the Buffalo on Route 1. Keep visual contact when it flees."),
     ZW(L"Stop the fleeing driver."),ZW(L"Transmit disposition"),ZW(L"Vehicle pursuit concluded."),nullptr,nullptr,nullptr,nullptr,Incident::Pursuit},
    {"KL-ALARM","Dispatch - robbery in progress",{-2003.62f,-5352.98f},ZW(L"24/7 Supermarket"),
     ZW(L"Store alarm. The clerk reports two robbers inside the 24/7."),ZW(L"Approach the entrance on foot and look inside for the robbers."),
     ZW(L"Account for both marked robbers."),ZW(L"Transmit disposition"),ZW(L"Store alarm response concluded."),nullptr,nullptr,nullptr,nullptr,Incident::StoreAlarm},
    {"KL-FUEZW(L", ")Dispatch - fuel theft", {-2151.5f,-5219.0f}, ZW(L"Arrow Gas / Route 1"), ZW(L"Fuel theft. The clerk reports a driver left without paying."),
     ZW(L"Meet the reporting clerk at the station entrance on Route 1."),
     ZW(L"The clerk has a receipt with the pump number, sale time and unpaid amount."),
     ZW(L"Log unpaid fuel sale"), ZW(L"Dispatch logged the fuel theft for follow-up.")},
    {"KL-SHOP", "Dispatch - shoplifting", {-2003.62f,-5352.98f}, ZW(L"24/7 Supermarket"), ZW(L"Shoplifting report. A customer left with unpaid groceries."),
     ZW(L"Use the Key Lento 24/7 entrance. The manager is the reporting party."),
     ZW(L"The manager has an itemized list and confirms the customer has left."),
     ZW(L"File store loss report"), ZW(L"Dispatch attached the store's list to the theft report.")},
    {"KL-ATM", "Dispatch - wallet theft", {-2003.62f,-5352.98f}, ZW(L"ATM at the 24/7"), ZW(L"Wallet theft. The caller saw a possible suspect near the store entrance."),
     ZW(L"Go to the 24/7 entrance. Approach the marked ATM subject on foot."),
     ZW(L"The caller identified a possible suspect. Request the store's ATM footage."),
     ZW(L"Request footage retention"), ZW(L"Dispatch logged the witness account and the footage request.")},
    {"KL-HOME", "Dispatch - porch theft", {-2351.5f,-5530.0f}, ZW(L"Homes near Jason's starter house"), ZW(L"Package theft. A resident saw a parcel taken from their porch."),
     ZW(L"Go to the residential street by Jason's Key Lento house. Use the street-side approach."),
     ZW(L"The resident has the delivery time and a doorbell recording of the missing parcel."),
     ZW(L"Log resident's statement"), ZW(L"Dispatch recorded the parcel description and the resident's statement.")},
    {"KL-DOCK", "Dispatch - marina vandalism", {-2538.6f,-5858.3f}, ZW(L"Brian's marina"), ZW(L"Vandalism. A boat owner found fresh damage at the dock."),
     ZW(L"Head to the land entrance to Brian's marina in Key Lento."),
     ZW(L"The owner found a broken rail this morning. The marina manager can confirm the last inspection."),
     ZW(L"File property damage report"), ZW(L"Dispatch recorded the damage and the marina contact.")},
    {"KL-TOW", "Dispatch - breakdown", {-2151.5f,-5219.0f}, ZW(L"Arrow Gas / forecourt exit"), ZW(L"Disabled vehicle. A motorist reports a breakdown at the station exit."),
     ZW(L"Go to Arrow Gas on Route 1 in Key Lento. Approach the forecourt exit."),
     ZW(L"Check the marked vehicle on foot, or pass the driver's account to the tow desk if no vehicle is visible."),
     ZW(L"Request tow"), ZW(L"Dispatch has relayed the tow request.")},
    {"KL-COLD", "Dispatch - missing cooler", {-2003.62f,-5352.98f}, ZW(L"24/7 Supermarket"), ZW(L"Lost medical cooler. A clerk found an insulated bag after the ferry crew left."),
     ZW(L"Meet the reporting clerk at the 24/7 entrance."), ZW(L"The sealed cooler has a ferry sticker. A deckhand called from the marina and offered to identify it."),
     ZW(L"Follow the marina lead"), ZW(L""), &coolerReturn, ZW(L"Arrange pickup at the store"),
     ZW(L"The clerk secured the cooler and dispatch gave the deckhand the store pickup details."), ZW(L"Speak to the store clerk")},
    {"KL-SWIPE", "Dispatch - parked car collision", {-2538.6f,-5858.3f}, ZW(L"Brian's marina"), ZW(L"Hit-and-run at the marina. A parked car was sideswiped during unloading."),
     ZW(L"Meet the owner at the marina entrance."), ZW(L"The owner found blue paint on the door. A fuel receipt puts a possible witness at Arrow Gas."),
     ZW(L"Interview the gas clerk"), ZW(L""), &collisionWitness, ZW(L"File the owner's statement"),
     ZW(L"Dispatch filed the parked-car damage report. The gas-station witness remains a follow-up lead."), ZW(L"Take the owner's statement")},
    {"KL-KEYS", "Dispatch - missing keys", {-2351.5f,-5530.0f}, ZW(L"Starter house / residential street"), ZW(L"Missing keys. A resident thinks someone took them from the porch."),
     ZW(L"Meet the resident on the street outside the starter house."), ZW(L"The resident describes a pelican fob. Dispatch has a found-property entry with the same description."),
     ZW(L"Check the property desk"), ZW(L""), &keyDesk, ZW(L"Give the resident the case number"),
     ZW(L"Dispatch linked both reports. The resident will contact the property desk directly."), ZW(L"Interview the resident")},
    {"KL-MED","Dispatch - medical assist",{-2143.64f,-5226.41f},ZW(L"Arrow Gas / forecourt"),
     ZW(L"A motorist feels faint after waiting in the heat. The clerk has called for help."),
     ZW(L"Meet the patient on the Arrow Gas forecourt and request EMS from beside them."),
     ZW(L"Stay with the marked patient while the ambulance responds."),ZW(L"Transmit patient disposition"),
     ZW(L"Medical assist concluded."),nullptr,nullptr,nullptr,nullptr,Incident::Medical}
};

inline const TownCall* townStopById(std::string_view id) {
    for(const auto& call:keyLentoCalls) {
        if(id==call.id) return &call;
        if(call.followUp && id==call.followUp->id) return call.followUp;
    }
    return nullptr;
}

class TownDispatch {
public:
    const TownCall& offer() {
        if(cursor==count) {
            count=0;
            for(size_t i=0;i<std::size(keyLentoCalls);++i)
                if(keyLentoCalls[i].incident!=Incident::Report) order[count++]=i;
            std::shuffle(order.begin(),order.begin()+count,rng);
            cursor=0;
        }
        if(order[cursor]==current && cursor+1<count) std::swap(order[cursor],order[cursor+1]);
        current=order[cursor++];
        return active();
    }
    bool choose(size_t index) {
        if(index>=std::size(keyLentoCalls) || keyLentoCalls[index].incident==Incident::Report) return false;
        current=index;
        return true;
    }
    const TownCall& active() const { return keyLentoCalls[current]; }
private:
    std::array<size_t,std::size(keyLentoCalls)> order{};
    size_t count=0,cursor=0;
    size_t current=std::size(keyLentoCalls);
    std::mt19937 rng{std::random_device{}()};
};

