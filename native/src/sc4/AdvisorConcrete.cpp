#include "sc4/AdvisorConcrete.h"
#include "sc4/NeighborDeal.h"
#include "sc4/AdviceNeighborDeal.h"

#include <cstddef>

#include "gz/MiscFunctions.h"
#include "rz/cRZMessage2Standard.h"
#include "sc4/CommonIIDs.h"
#include "sc4/Disaster.h"
#include "sc4/DisasterManagers.h"

namespace sc4 {

namespace {
IAdvisorConcreteHost* g_host = nullptr;
constexpr std::uint32_t kAdvisorMessageCityStarted = 0x26d31ec1;   // shared with cSC4AdvisorSystem
}  // namespace

IAdvisorConcreteHost* AdvisorConcreteHost() { return g_host; }
void SetAdvisorConcreteHost(IAdvisorConcreteHost* host) { g_host = host; }

// ---- cSC4AdvisorBase ----------------------------------------------------------------------------------------

// The original constructor runs the cSC4Advisor constructor, sets the four vtable groups, then marks the update
// pending (1) and clears the dirty mask; the subscribed flag is left false until Init.
cSC4AdvisorBase::cSC4AdvisorBase() = default;

cSC4AdvisorBase::~cSC4AdvisorBase() = default;

// Reads the advisor row and its advices (cSC4Advisor::Init), then subscribes to the five base messages once.
bool cSC4AdvisorBase::Init(int advisorType) {
    if (!cSC4Advisor::Init(advisorType)) return false;
    updatePending_ = true;
    if (!subscribed_) {
        subscribed_ = true;
        cIGZMessageServer2* messages = g_host ? g_host->Messages() : nullptr;
        if (messages) {
            messages->AddNotification(this, kAdvisorBaseMessageBuildingChanged);
            messages->AddNotification(this, kAdvisorBaseMessageBuildingChanged2);
            messages->AddNotification(this, kAdvisorMessageCityStarted);
            messages->AddNotification(this, kAdvisorBaseMessageRewardAdviceReeval);
            messages->AddNotification(this, kAdvisorBaseMessagePostUpdate2);
        }
    }
    return true;
}

bool cSC4AdvisorBase::Shutdown() {
    cSC4Advisor::Shutdown();
    if (subscribed_) {
        subscribed_ = false;
        cIGZMessageServer2* messages = g_host ? g_host->Messages() : nullptr;
        if (messages) {
            messages->RemoveNotification(this, kAdvisorBaseMessageBuildingChanged);
            messages->RemoveNotification(this, kAdvisorBaseMessageBuildingChanged2);
            messages->RemoveNotification(this, kAdvisorMessageCityStarted);
            messages->RemoveNotification(this, kAdvisorBaseMessageRewardAdviceReeval);
            messages->RemoveNotification(this, kAdvisorBaseMessagePostUpdate2);
        }
    }
    return true;
}

// The deferred self-update: a cRZMessage2Standard of type 0xca8f3db6 posted straight back to this advisor's
// message-target view (data1 = the update kind, data2 = an advice guid).
void cSC4AdvisorBase::post_self_update(std::uint32_t kind, std::uint32_t value) {
    IAdvisorConcreteHost* host = g_host;
    if (!host) return;
    cRZMessage2Standard* message = new cRZMessage2Standard();
    message->AddRef();
    message->SetType(kAdvisorBaseMessageSelfUpdate);
    message->SetData1(kind);
    message->SetData2(value);
    cIGZMessageServer2* messages = host->Messages();
    if (messages) messages->GeneralMessagePostToTarget(message, static_cast<cIGZMessageTarget2*>(this));
    message->Release();
}

// The base message routing: building-change messages re-run the building-development lookup, the deferred
// self-update (data1 1) forces the matching advice and clears its no-link flag unless the civic-building simulator
// marks it as a landmark, data1 2 re-triggers every advice carrying flag 0x1000, 0xea8ae29a re-evaluates every
// cSC4RewardAdvice, and the city-started message runs update_variables. Everything else falls through to cSC4Advisor.
bool cSC4AdvisorBase::DoMessage(cIGZMessage2* message) {
    auto* standard = static_cast<cIGZMessage2Standard*>(message);
    const std::uint32_t type = message->GetType();
    IAdvisorConcreteHost* host = g_host;
    if (type == kAdvisorBaseMessageBuildingChanged || type == kAdvisorBaseMessageBuildingChanged2) {
        if (host && host->MessageVoid1OccupantType(message) == kAdvisorOccupantTypeBuilding &&
            host->MessageVoid1PropertyTrue(message, kAdvisorBuildingAdvicePropertyId)) {
            std::uint32_t guid = 0;
            if (host->BuildingDevelopmentLookup(message, &guid)) post_self_update(1, guid);
        }
    } else if (type == kAdvisorBaseMessagePostUpdate2) {
        post_self_update(2, 0);
    } else if (type == kAdvisorMessageCityStarted) {
        update_variables();
    } else if (type == kAdvisorBaseMessageRewardAdviceReeval) {
        for (const cAdviceInfo& info : AdviceInfos()) {
            if (!info.advice) continue;
            void* serializable = nullptr;
            if (info.advice->QueryInterface(kGZIID_cIGZSerializable, &serializable) && serializable) {
                if (static_cast<cIGZSerializable*>(serializable)->GetGZCLSID() == kGZCLSID_cSC4RewardAdvice) {
                    info.advice->GetTrigger();   // reward advices re-check their condition in GetTrigger
                }
                static_cast<cIGZUnknown*>(serializable)->Release();
            }
        }
    } else if (type == kAdvisorBaseMessageSelfUpdate) {
        const std::uint64_t data1 = standard->GetData1();
        if (data1 == 1) {
            const std::uint32_t data2 = static_cast<std::uint32_t>(standard->GetData2());
            cISC4Advice* advice = GetAdviceByGUID(static_cast<int>(data2));
            if (advice) {
                advice->GetTrigger();
                if (!host || host->CivicBuildingAllowsLinks(data2)) {
                    advice->SetFlags(kAdviceFlagNoLinks, true);
                    updatePending_ = true;
                }
            }
        } else if (data1 == 2) {
            for (const cAdviceInfo& info : AdviceInfos()) {
                if (info.advice && info.advice->CheckFlags(0x1000)) info.advice->GetTrigger();
            }
        }
    }
    return cSC4Advisor::DoMessage(message);
}

void cSC4AdvisorBase::update_variables() {}

// A pending update runs the (possibly overridden) update_variables once before the regular day simulation.
void cSC4AdvisorBase::simulate_day() {
    if (updatePending_) {
        update_variables();
        updatePending_ = false;
    }
    cSC4Advisor::simulate_day();
}

// Every month the variables are refreshed unconditionally.
void cSC4AdvisorBase::simulate_month() { update_variables(); }

// ---- cSC4AdvisorFinance --------------------------------------------------------------------------------------

bool cSC4AdvisorFinance::Init(int advisorType) {
    updatePending_ = true;   // the original sets the pending flag before the base Init
    return cSC4AdvisorBase::Init(advisorType);
}

bool cSC4AdvisorFinance::Shutdown() { return cSC4AdvisorBase::Shutdown(); }

bool cSC4AdvisorFinance::DoMessage(cIGZMessage2* message) {
    const std::uint32_t type = message->GetType();
    IAdvisorConcreteHost* host = g_host;
    if (type == kAdvisorBaseMessageBuildingChanged || type == kAdvisorBaseMessageBuildingChanged2) {
        if (host && host->MessageVoid1OccupantType(message) == kAdvisorOccupantTypeBuilding) {
            if (dirtyMask_ == 0) post_self_update(0, 0);
            dirtyMask_ |= 1;
        }
    } else if (type != kAdvisorBaseMessageSelfUpdate) {
        return cSC4AdvisorBase::DoMessage(message);
    } else {
        dirtyMask_ = 0;   // quirk kept: the set flag is never acted on, only cleared
    }
    return cSC4AdvisorBase::DoMessage(message);
}

std::uint32_t cSC4AdvisorFinance::GetGZCLSID() const { return kGZCLSID_cSC4AdvisorFinance; }

// The finance record: funds, the income/expense, the eleven tax rates, tax income, debt and the neighbour-deal
// income/expense, each read from the budget / neighbours simulators and stored as a Lua global.
void cSC4AdvisorFinance::update_variables() {
    IAdvisorConcreteHost* host = g_host;
    if (!host) return;
    host->SetGlobal("g_funds", static_cast<double>(host->BudgetInt(0x30)));
    host->SetGlobal("g_income_monthly", static_cast<double>(host->BudgetInt(0x80)));
    host->SetGlobal("g_expense_monthly", static_cast<double>(host->BudgetInt(0x70)));
    host->SetGlobal("g_tax_rate_r_low", static_cast<double>(host->BudgetTaxRate(0)));
    host->SetGlobal("g_tax_rate_r_med", static_cast<double>(host->BudgetTaxRate(1)));
    host->SetGlobal("g_tax_rate_r_high", static_cast<double>(host->BudgetTaxRate(2)));
    host->SetGlobal("g_tax_rate_cs_low", static_cast<double>(host->BudgetTaxRate(3)));
    host->SetGlobal("g_tax_rate_cs_med", static_cast<double>(host->BudgetTaxRate(4)));
    host->SetGlobal("g_tax_rate_cs_high", static_cast<double>(host->BudgetTaxRate(5)));
    host->SetGlobal("g_tax_rate_co_med", static_cast<double>(host->BudgetTaxRate(6)));
    host->SetGlobal("g_tax_rate_co_high", static_cast<double>(host->BudgetTaxRate(7)));
    host->SetGlobal("g_tax_rate_i_resource", static_cast<double>(host->BudgetTaxRate(8)));
    host->SetGlobal("g_tax_rate_i_dirty", static_cast<double>(host->BudgetTaxRate(9)));
    host->SetGlobal("g_tax_rate_i_manufacturing", static_cast<double>(host->BudgetTaxRate(10)));
    host->SetGlobal("g_tax_rate_i_hightech", static_cast<double>(host->BudgetTaxRate(11)));
    host->SetGlobal("g_tax_income", static_cast<double>(host->BudgetInt(0x90)));
    host->SetGlobal("g_borrowed", static_cast<double>(host->BudgetInt(0x148)));
    host->SetGlobal("g_borrowing_limit", static_cast<double>(host->BudgetInt(0x150)));
    host->SetGlobal("g_bond_payments_monthly", static_cast<double>(host->BudgetInt(0x168)));
    host->SetGlobal("g_nd_income", static_cast<double>(host->NeighborsInt(0x100)));
    host->SetGlobal("g_nd_expense", static_cast<double>(host->NeighborsInt(0x108)));
}

// ---- cSC4AdvisorHQ -------------------------------------------------------------------------------------------

bool cSC4AdvisorHQ::Init(int advisorType) {
    if (!cSC4AdvisorBase::Init(advisorType)) return false;
    updatePending_ = true;
    if (!groupsInitialized_) {
        groupsInitialized_ = true;
        // The original fills the file-scope occupant group vectors (_kElementarySchoolsGroupVector, ...) with the
        // occupant-type ids of each civic group here; those id arrays are unrecovered, so the vectors stay empty.
    }
    return true;
}

bool cSC4AdvisorHQ::Shutdown() {
    if (groupsInitialized_) {
        groupsInitialized_ = false;
        // The original clears the ten file-scope occupant group vectors here.
    }
    return cSC4AdvisorBase::Shutdown();
}

bool cSC4AdvisorHQ::DoMessage(cIGZMessage2* message) {
    const std::uint32_t type = message->GetType();
    IAdvisorConcreteHost* host = g_host;
    if (type == kAdvisorBaseMessageBuildingChanged || type == kAdvisorBaseMessageBuildingChanged2) {
        if (host && host->MessageVoid1OccupantType(message) == kAdvisorOccupantTypeBuilding) {
            if (dirtyMask_ == 0) post_self_update(0, 0);
            dirtyMask_ |= 1;
        }
    } else if (type != kAdvisorBaseMessageSelfUpdate) {
        return cSC4AdvisorBase::DoMessage(message);
    } else {
        if ((dirtyMask_ & 1) != 0) update_occupant_variables();
        dirtyMask_ = 0;
    }
    return cSC4AdvisorBase::DoMessage(message);
}

std::uint32_t cSC4AdvisorHQ::GetGZCLSID() const { return kGZCLSID_cSC4AdvisorHQ; }

// Health and education: funding from the budget, life expectancy / health / education from the residential
// simulator, the best/worst tract values as location-bearing locals, then the occupant walk.
void cSC4AdvisorHQ::update_variables() {
    IAdvisorConcreteHost* host = g_host;
    if (!host) return;
    host->SetGlobal("g_health_funding_p", static_cast<double>(host->BudgetLineItemFunding(0x9188f42) * 100.0f));
    host->SetGlobal("ga_life_exp", static_cast<double>(host->ResidentialInt(0x110)));
    host->SetGlobal("ga_health", static_cast<double>(host->ResidentialFloat(0x108)));
    host->SetGlobal("ga_education", static_cast<double>(host->ResidentialFloat(0x100)));
    float bestValue = 0, worstValue = 0;
    int bestX = 0, bestZ = 0, worstX = 0, worstZ = 0;
    host->ResidentialTracts(0x160, bestValue, bestX, bestZ, worstValue, worstX, worstZ);
    cISC4AdviceSubject* subject = nullptr;
    if (host->CreateAdviceSubject(&subject) && subject) {
        subject->SetLocation(static_cast<float>(bestX), static_cast<float>(bestZ));
        host->SetLocal("l_tract_life_exp_l", static_cast<double>(bestValue), subject);
        subject->Release();
    }
    subject = nullptr;
    if (host->CreateAdviceSubject(&subject) && subject) {
        subject->SetLocation(static_cast<float>(bestX), static_cast<float>(bestZ));
        host->SetLocal("l_tract_hq_l", static_cast<double>(bestValue), subject);
        subject->Release();
    }
    subject = nullptr;
    if (host->CreateAdviceSubject(&subject) && subject) {
        subject->SetLocation(static_cast<float>(worstX), static_cast<float>(worstZ));
        host->SetLocal("l_tract_life_exp_h", static_cast<double>(worstValue), subject);
        subject->Release();
    }
    subject = nullptr;
    if (host->CreateAdviceSubject(&subject) && subject) {
        subject->SetLocation(static_cast<float>(worstX), static_cast<float>(worstZ));
        host->SetLocal("l_tract_hq_h", static_cast<double>(worstValue), subject);
        subject->Release();
    }
    host->SetGlobal("g_num_treated_patients", 0.0);
    host->SetGlobal("g_health_capacity", 0.0);
    host->SetGlobal("g_education_funding_p", static_cast<double>(host->BudgetLineItemFunding(0x9188f4c) * 100.0f));
    bestValue = worstValue = 0;
    host->ResidentialTracts(0x158, bestValue, bestX, bestZ, worstValue, worstX, worstZ);
    subject = nullptr;
    if (host->CreateAdviceSubject(&subject) && subject) {
        subject->SetLocation(static_cast<float>(bestX), static_cast<float>(bestZ));
        host->SetLocal("l_tract_eq_l", static_cast<double>(bestValue), subject);
        subject->Release();
    }
    subject = nullptr;
    if (host->CreateAdviceSubject(&subject) && subject) {
        subject->SetLocation(static_cast<float>(worstX), static_cast<float>(worstZ));
        host->SetLocal("l_tract_eq_h", static_cast<double>(worstValue), subject);
        subject->Release();
    }
    update_occupant_variables();
}

void cSC4AdvisorHQ::update_occupant_variables() {
    // see ADVISOR-CONCRETE-1: the occupant walk over the hospitals / clinics / schools / museums / libraries group
    // lists (spResidentialSim vslot 0x178/0x188, spOccupantManager vslot 0x180) is unrecovered.
    if (g_host) g_host->UpdateSimulatorStatistics(kGZCLSID_cSC4AdvisorHQ);
}

// ---- cSC4AdvisorUtility --------------------------------------------------------------------------------------

bool cSC4AdvisorUtility::Init(int advisorType) {
    if (!cSC4AdvisorBase::Init(advisorType)) return false;
    updatePending_ = true;
    if (!subscribed_) {
        cIGZMessageServer2* messages = g_host ? g_host->Messages() : nullptr;
        if (messages) {
            messages->AddNotification(this, kAdvisorUtilityMessageBuilding);
            messages->AddNotification(this, kAdvisorUtilityMessagePowerStrikeOn);
            messages->AddNotification(this, kAdvisorUtilityMessagePowerStrikeOff);
        }
        if (g_host) {   // Windows 0x004229c0
            g_host->SetRegionalUtilityAdvisorName(GetPersonalName());
            g_host->NeighborDealDetokenizer(true);
        }
        subscribed_ = true;
    }
    return true;
}

bool cSC4AdvisorUtility::Shutdown() {
    if (subscribed_) {
        cIGZMessageServer2* messages = g_host ? g_host->Messages() : nullptr;
        if (messages) {
            messages->RemoveNotification(this, kAdvisorUtilityMessageBuilding);
            messages->RemoveNotification(this, kAdvisorUtilityMessagePowerStrikeOn);
            messages->RemoveNotification(this, kAdvisorUtilityMessagePowerStrikeOff);
        }
        if (g_host) g_host->NeighborDealDetokenizer(false);   // Windows 0x00422aa0
        subscribed_ = false;
    }
    return cSC4AdvisorBase::Shutdown();
}

std::uint32_t cSC4AdvisorUtility::GetGZCLSID() const { return kGZCLSID_cSC4AdvisorUtility; }

bool cSC4AdvisorUtility::DoMessage(cIGZMessage2* message) {
    auto* standard = static_cast<cIGZMessage2Standard*>(message);
    const std::uint32_t type = message->GetType();
    IAdvisorConcreteHost* host = g_host;
    if (type == kAdvisorBaseMessageBuildingChanged || type == kAdvisorBaseMessageBuildingChanged2) {
        const std::uint32_t occupantType = host ? host->MessageVoid1OccupantType(message) : 0;
        if (occupantType == kAdvisorOccupantTypeBuilding || occupantType == kAdvisorOccupantTypeNetwork) {
            if (dirtyMask_ == 0) post_self_update(0, 0);
            dirtyMask_ |= 3;
        }
    } else if (type == kAdvisorUtilityMessageBuilding) {
        if (dirtyMask_ == 0) post_self_update(0, 0);
        dirtyMask_ |= 4;
        const std::uint64_t data1 = standard->GetData1();
        if (data1 >= 3 && data1 <= 6) {
            // The event id comes from a static table keyed by the data word (3..6).
            static const std::uint32_t kEventIds[4] = {0x3a383059, 0x0a383053, 0xaa383052, 0x4a383049};
            const std::uint32_t eventId = kEventIds[data1 - 3];
            cISC4AdviceSubject* subject = nullptr;
            if (host && host->CreateAdviceSubject(&subject) && subject) {
                subject->SetObject(static_cast<cIGZUnknown*>(standard->GetIGZUnknown()));
                host->PushEvent(static_cast<int>(eventId), subject);
                subject->Release();
            }
        }
    } else if (type == kAdvisorUtilityMessagePowerStrikeOff) {
        if (host) host->SetGlobal("g_power_strike", 0.0);
        if (host) host->PushEvent(0x2a31a30f, nullptr);
    } else if (type == kAdvisorUtilityMessagePowerStrikeOn) {
        if (host) host->SetGlobal("g_power_strike", 1.0);
        if (host) host->PushEvent(0xea31a30a, nullptr);
    } else if (type != kAdvisorBaseMessageSelfUpdate) {
        return cSC4AdvisorBase::DoMessage(message);
    } else {
        if ((dirtyMask_ & 3) != 0) update_occupant_variables();
        if ((dirtyMask_ & 4) != 0) update_neighbor_deal_variables();
        dirtyMask_ = 0;
    }
    return cSC4AdvisorBase::DoMessage(message);
}

// Windows 0x00422b40. Every queued event activates the advices the event map lists for it, front to back, as the base walk
// does, with two differences:
//  * an advice already current gets the new subject first and keeps it only when its trigger holds (else the old one
//    returns); a new advice is triggered before it gets the subject;
//  * the four neighbor-deal events (0x4a383049, 0xaa383052, 0x3a383059, 0x0a383053) go to one advice per deal: the advice
//    whose deal type (advice iid 0xea3848ba, slot 0x7c) is the deal's type (subject object, iid 0x773fef1, slot 0x20).
//    A free advice of that type takes the deal; one already showing the same deal is refreshed; when every advice of
//    the type shows another deal, the last of them is cloned and the clone joins the advisor for this deal.
void cSC4AdvisorUtility::simulate_day_events() {
    EventList& events = MutableEvents();
    std::vector<cAdviceInfo>& advices = MutableAdvices();
    AdviceMap& current = MutableCurrentAdvices();
    int remaining = static_cast<int>(events.size());
    while (remaining != 0) {
        --remaining;
        if (events.empty()) break;
        const int eventId = events.front().first;
        cISC4AdviceSubject* subject = events.front().second.get();
        const bool dealEvent = eventId == 0x4a383049 || eventId == static_cast<int>(0xaa383052u) || eventId == 0x3a383059 ||
                               eventId == 0x0a383053;
        bool matched = false;
        AdviceRef pattern;   // the advice to clone for a deal no advice shows yet
        std::vector<int> indices;
        const auto range = EventAdvices().equal_range(eventId);
        for (auto it = range.first; it != range.second; ++it) indices.push_back(it->second);
        for (const int index : indices) {
            cAdviceInfo& info = advices[static_cast<std::size_t>(index)];
            cISC4Advice* advice = info.advice.get();
            if (!advice) continue;
            if (!dealEvent) {
                if (!advice->CheckFlags(kAdviceFlagCurrent)) {
                    info.lastMonth = Month();
                    if (advice->GetTrigger()) {
                        current[info.advice] = index;
                        advice->SetEventSubject(subject);
                        on_advice_activation(info);
                    }
                } else {
                    cRZAutoRefCount<cISC4AdviceSubject> previous(advice->GetEventSubject());
                    advice->SetFlags(kAdviceFlagTextDirty, true);
                    advice->SetEventSubject(subject);
                    if (!advice->GetTrigger()) advice->SetEventSubject(previous.get());
                }
                continue;
            }
            if (matched || !subject || !subject->GetObjectA()) continue;
            void* raw = nullptr;
            if (!advice->QueryInterface(kGZIID_cISC4AdviceNeighborDeal, &raw) || !raw) continue;
            auto* dealAdvice = dynamic_cast<cSC4AdviceNeghborDeal*>(static_cast<cISC4Advice*>(raw));
            static_cast<cISC4Advice*>(raw)->Release();
            void* dealRaw = nullptr;
            if (!dealAdvice || !subject->GetObjectA()->QueryInterface(kGZIID_cISC4NeighborDeal, &dealRaw) || !dealRaw) continue;
            auto* deal = static_cast<cISC4NeighborDeal*>(dealRaw);
            const bool sameType = static_cast<int>(deal->GetType()) == dealAdvice->GetDealType();
            deal->Release();
            if (!sameType) continue;
            if (!advice->CheckFlags(kAdviceFlagCurrent)) {
                info.lastMonth = Month();
                if (advice->GetTrigger()) {
                    info.lastMonth = Month();
                    current[info.advice] = index;
                    advice->SetEventSubject(subject);
                    on_advice_activation(info);
                }
                matched = true;
                continue;
            }
            cISC4AdviceSubject* shown = advice->GetEventSubject();
            if (shown && subject->GetObjectA() == shown->GetObjectA()) {
                advice->SetFlags(kAdviceFlagTextDirty, true);
                advice->SetEventSubject(subject);
                matched = true;
                continue;
            }
            pattern = info.advice;
        }
        if (dealEvent && !matched && pattern) {
            cISC4Advice* clone = nullptr;
            if (pattern->Clone(&clone) && clone) {
                void* raw = nullptr;
                if (clone->GetTrigger() && clone->QueryInterface(kGZIID_cISC4AdviceNeighborDeal, &raw) && raw) {
                    static_cast<cISC4Advice*>(raw)->Release();
                    advices.push_back(cAdviceInfo{});
                    const int index = static_cast<int>(advices.size()) - 1;
                    AddEventAdvice(clone->GetEventID(), index);
                    cAdviceInfo& info = advices.back();
                    info.advice = AdviceRef(clone);
                    info.lastMonth = Month();
                    current[info.advice] = index;
                    clone->SetEventSubject(subject);
                    on_advice_activation(info);
                }
                clone->Release();
            }
        }
        events.pop_front();
    }
}

void cSC4AdvisorUtility::update_variables() {
    // see ADVISOR-CONCRETE-3: the utility record (power / water production, capacity, usage) reads spPowerSim /
    // spWaterSim / spBudgetSim and is unrecovered.
    if (g_host) g_host->UpdateSimulatorStatistics(kGZCLSID_cSC4AdvisorUtility);
}

void cSC4AdvisorUtility::update_occupant_variables() {
    // see ADVISOR-CONCRETE-4: the utility occupant walk (power plants / pumps) is unrecovered.
    if (g_host) g_host->UpdateSimulatorStatistics(kGZCLSID_cSC4AdvisorUtility);
}

void cSC4AdvisorUtility::update_neighbor_deal_variables() {
    // see ADVISOR-CONCRETE-5: the neighbour-deal reads (spNeighborsSim deals) are unrecovered.
    if (g_host) g_host->UpdateSimulatorStatistics(kGZCLSID_cSC4AdvisorUtility);
}

// ---- cSC4AdvisorSafety ---------------------------------------------------------------------------------------

bool cSC4AdvisorSafety::Init(int advisorType) {
    if (!cSC4AdvisorBase::Init(advisorType)) return false;
    updatePending_ = true;
    if (!subscribed_) {
        cIGZMessageServer2* messages = g_host ? g_host->Messages() : nullptr;
        if (messages) {
            static const std::uint32_t kMessages[16] = {
                0xea1f0dcd, 0xa8daf511, 0xa8daf512, 0x2a614891, 0x2a614892, 0xaa667ce2, 0x68f54ce1, 0x68f54ce2,
                0xca1b1e64, 0xaa1b2002, 0x69247dc4, 0x69247dc5, 0x077accd0, 0x077accd2, 0xca8dcdb4, 0xaa552f77};
            for (std::uint32_t type : kMessages) messages->AddNotification(this, type);
        }
        subscribed_ = true;
    }
    return true;
}

bool cSC4AdvisorSafety::Shutdown() {
    if (subscribed_) {
        cIGZMessageServer2* messages = g_host ? g_host->Messages() : nullptr;
        if (messages) {
            static const std::uint32_t kMessages[16] = {
                0xea1f0dcd, 0xa8daf511, 0xa8daf512, 0x2a614891, 0x2a614892, 0xaa667ce2, 0x68f54ce1, 0x68f54ce2,
                0xca1b1e64, 0xaa1b2002, 0x69247dc4, 0x69247dc5, 0x077accd0, 0x077accd2, 0xca8dcdb4, 0xaa552f77};
            for (std::uint32_t type : kMessages) messages->RemoveNotification(this, type);
        }
        subscribed_ = false;
    }
    return cSC4AdvisorBase::Shutdown();
}

std::uint32_t cSC4AdvisorSafety::GetGZCLSID() const { return kGZCLSID_cSC4AdvisorSafety; }

namespace {
// A subject naming the message's object (subject vslot 0x1c SetObject), pushed with the event and released.
void PushWithObject(IAdvisorConcreteHost* host, std::uint32_t eventId, cIGZUnknown* object) {
    cISC4AdviceSubject* subject = nullptr;
    if (host->CreateAdviceSubject(&subject) && subject) subject->SetObject(object);
    host->PushEvent(static_cast<int>(eventId), subject);
    if (subject) subject->Release();
}
// A subject at a city cell (subject vslot 0xc SetLocation; the 32-bit message words widened to float).
cISC4AdviceSubject* SubjectAt(IAdvisorConcreteHost* host, std::uint64_t x, std::uint64_t z) {
    cISC4AdviceSubject* subject = nullptr;
    if (host->CreateAdviceSubject(&subject) && subject)
        subject->SetLocation(static_cast<float>(static_cast<std::uint32_t>(x)), static_cast<float>(static_cast<std::uint32_t>(z)));
    return subject;
}
}  // namespace

// i386 0x003383f8. The strikes, the jailbreak, the zoo escape, a failed nuclear plant, a pipe burst, an emergency
// vehicle that cannot reach its call and the disasters each set their g_* flag and push their event to the advisor
// system; the building messages and the deferred self-update follow the shared pattern.
bool cSC4AdvisorSafety::DoMessage(cIGZMessage2* message) {
    auto* standard = static_cast<cIGZMessage2Standard*>(message);
    const std::uint32_t type = message->GetType();
    IAdvisorConcreteHost* host = g_host;
    if (!host) return cSC4AdvisorBase::DoMessage(message);
    switch (type) {
        case kAdvisorBaseMessageBuildingChanged:
        case kAdvisorBaseMessageBuildingChanged2:
            if (host->MessageVoid1OccupantType(message) == kAdvisorOccupantTypeBuilding) {
                if (dirtyMask_ == 0) post_self_update(0, 0);
                dirtyMask_ |= 1;
            }
            cSC4AdvisorBase::DoMessage(message);
            return true;
        case kAdvisorBaseMessageSelfUpdate:
            if ((dirtyMask_ & 1) != 0) update_occupant_variables();
            dirtyMask_ = 0;
            cSC4AdvisorBase::DoMessage(message);
            return true;
        case 0xa8daf511:   // police strike began
            host->SetGlobal("g_police_strike", 1.0);
            PushWithObject(host, 0x6a31a2fe, standard->GetIGZUnknown());
            return true;
        case 0xa8daf512:   // police strike ended
            host->SetGlobal("g_police_strike", 0.0);
            host->PushEvent(static_cast<int>(0x8a31a303u), nullptr);
            return true;
        case 0x68f54ce1:   // fire strike began
            host->SetGlobal("g_fire_strike", 1.0);
            PushWithObject(host, 0x0a31a314, standard->GetIGZUnknown());
            return true;
        case 0x68f54ce2:   // fire strike ended
            host->SetGlobal("g_fire_strike", 0.0);
            host->PushEvent(0x6a31a319, nullptr);
            return true;
        case 0x69247dc4:   // transit strike began
            host->SetGlobal("g_transit_strike", 1.0);
            host->PushEvent(0x69247dc4, nullptr);
            return true;
        case 0x69247dc5:   // transit strike ended
            host->SetGlobal("g_transit_strike", 0.0);
            host->PushEvent(0x69247dc5, nullptr);
            return true;
        case 0x077accd0:   // school strike: data2 on / off
        case 0x077accd2: { // health strike
            const bool health = type == 0x077accd2;
            const bool on = static_cast<std::uint32_t>(standard->GetData2()) != 0;
            host->SetGlobal(health ? "g_health_strike" : "g_school_strike", on ? 1.0 : 0.0);
            const std::uint32_t eventId = health ? (on ? 0xaa60facau : 0x2a60facfu) : (on ? 0xea60fabfu : 0x2a60fac7u);
            if (on) PushWithObject(host, eventId, standard->GetIGZUnknown());
            else host->PushEvent(static_cast<int>(eventId), nullptr);
            return true;
        }
        case 0x2a614891:   // jailbreak began / ended (only with the prison)
        case 0x2a614892: {
            cIGZUnknown* prison = standard->GetIGZUnknown();
            if (!prison) return true;
            const bool began = type == 0x2a614891;
            host->SetGlobal("g_jailbreak", began ? 1.0 : 0.0);
            PushWithObject(host, began ? 0xca616650u : 0x6a61665au, prison);
            return true;
        }
        case 0xaa667ce2: {   // an animal escaped from a zoo
            cIGZUnknown* zoo = standard->GetIGZUnknown();
            if (!zoo) return true;
            PushWithObject(host, 0x2a667fc3, zoo);
            return true;
        }
        case 0xaa552f77:   // a nuclear plant failed
            PushWithObject(host, 0xaa552f77, standard->GetIGZUnknown());
            return true;
        case 0xca8dcdb4: {   // an emergency vehicle repathed three times: data1 the dispatch type (0 police, 1 fire)
            const std::uint32_t dispatchType = static_cast<std::uint32_t>(standard->GetData1());
            const std::uint32_t repaths = static_cast<std::uint32_t>(standard->GetData2());
            if (!standard->GetIGZUnknown() || repaths < 3) return true;
            if (dispatchType == 0) host->PushEvent(static_cast<int>(0xca3fcefau), nullptr);
            else if (dispatchType == 1) host->PushEvent(static_cast<int>(0xca3fcef4u), nullptr);
            return true;
        }
        case 0xea1f0dcd: {   // a pipe burst at data1, data2
            cISC4AdviceSubject* subject = SubjectAt(host, standard->GetData1(), standard->GetData2());
            if (!eventsHeld_) host->PushEvent(0x4a31cf15, subject);
            if (subject) subject->Release();
            return true;
        }
        case kMessageDisasterBegan: {   // IGZUnknown the disaster instance, data2 / data3 its cell
            cIGZUnknown* unknown = standard->GetIGZUnknown();
            if (unknown) unknown->AddRef();
            void* raw = nullptr;
            if (unknown && unknown->QueryInterface(kGZIID_cISC4DisasterInstance, &raw) && raw) {
                auto* instance = static_cast<cISC4DisasterInstance*>(raw);
                host->SetGlobal("g_disasters_in_progress", 1.0);
                cISC4AdviceSubject* subject = SubjectAt(host, standard->GetData2(), standard->GetData3());
                cISC4DisasterManager* manager = instance->GetManager();
                const std::uint32_t kind = manager ? manager->GetID() : 0;
                const bool fire = kind == kDisasterManagerIdFire;
                host->SetGlobal("g_disasters_fire_started", fire ? 1.0 : 0.0);
                host->SetGlobal("g_disasters_fire_ended", 0.0);
                if (fire) {
                    fireStarted_ = true;
                    void* fireRaw = nullptr;
                    instance->QueryInterface(kGZIID_cISC4DisasterInstanceFire, &fireRaw);
                    host->SetGlobal("g_disasters_fire_cause_arson", 0.0);
                    host->SetGlobal("g_disasters_fire_cause_effects", 0.0);
                    host->SetGlobal("g_disasters_fire_cause_flammability", 0.0);
                    if (fireRaw) {
                        auto* fireInstance = static_cast<cISC4DisasterInstanceFire*>(fireRaw);
                        switch (fireInstance->GetCause()) {
                            case 1: case 3: eventsHeld_ = true; break;
                            case 2: host->SetGlobal("g_disasters_fire_cause_arson", 1.0); break;
                            case 4:
                                host->SetGlobal("g_disasters_fire_cause_effects", 1.0);
                                eventsHeld_ = true;
                                break;
                            case 5: host->SetGlobal("g_disasters_fire_cause_flammability", 1.0); break;
                            default: break;
                        }
                        fireInstance->Release();
                    }
                }
                const bool riot = kind == kDisasterManagerIdRiot;
                if (riot) riotStarted_ = true;
                host->SetGlobal("g_disasters_riot_started", riot ? 1.0 : 0.0);
                host->SetGlobal("g_disasters_riot_ended", 0.0);
                if (!eventsHeld_ && !fire && !riot && kind != kDisasterManagerIdPipeBurst) eventsHeld_ = true;
                const std::uint32_t eventId = gCombineGUIDs(static_cast<int>(eventsHeld_ ? 0xcc3298dcu : kMessageDisasterBegan),
                                                            static_cast<int>(kind));
                host->PushEvent(static_cast<int>(eventId), subject);
                if (subject) subject->Release();
            }
            if (!eventsHeld_) host->PushEvent(static_cast<int>(0xca3c0412u), nullptr);
            if (raw) static_cast<cISC4DisasterInstance*>(raw)->Release();
            if (unknown) unknown->Release();
            return true;
        }
        case kMessageDisasterEnded: {
            std::uint32_t buildings = 0;
            std::int64_t cost = 0;
            float fireDispatch = 0.0f, policeDispatch = 0.0f;
            if (host->DisasterDamage(buildings, cost, fireDispatch, policeDispatch)) {
                host->SetGlobal("g_disasters_in_progress", 0.0);
                host->SetGlobal("g_disasters_damage_building_count", static_cast<double>(buildings));
                host->SetGlobal("g_disasters_damage_cost", static_cast<double>(cost));
                host->SetGlobal("g_disasters_police_dispatch_effectiveness", static_cast<double>(policeDispatch * 100.0f));
                host->SetGlobal("g_disasters_fire_dispatch_effectiveness", static_cast<double>(100.0f * fireDispatch));
                if (fireStarted_) {
                    host->SetGlobal("g_disasters_fire_ended", 1.0);
                    host->SetGlobal("g_disasters_fire_started", 0.0);
                }
                if (riotStarted_) {
                    host->SetGlobal("g_disasters_riot_ended", 1.0);
                    host->SetGlobal("g_disasters_riot_started", 0.0);
                }
                fireStarted_ = false;
                riotStarted_ = false;
            }
            host->PushEvent(static_cast<int>(0xaa31a2f7u), nullptr);
            eventsHeld_ = false;
            return true;
        }
        default:
            return cSC4AdvisorBase::DoMessage(message);
    }
}

void cSC4AdvisorSafety::update_variables() {
    // see ADVISOR-CONCRETE-7: the safety record (crime / fire / health) reads spCrimeSim / spFireProtectionSim and is
    // unrecovered.
    if (g_host) g_host->UpdateSimulatorStatistics(kGZCLSID_cSC4AdvisorSafety);
}

void cSC4AdvisorSafety::update_occupant_variables() {
    // see ADVISOR-CONCRETE-8: the safety occupant walk (police / fire stations) is unrecovered.
    if (g_host) g_host->UpdateSimulatorStatistics(kGZCLSID_cSC4AdvisorSafety);
}

// ---- cSC4AdvisorTraffic --------------------------------------------------------------------------------------

cSC4AdvisorTraffic::~cSC4AdvisorTraffic() = default;

bool cSC4AdvisorTraffic::Init(int advisorType) {
    if (!subscribed_) {
        cIGZMessageServer2* messages = g_host ? g_host->Messages() : nullptr;
        if (messages) messages->AddNotification(this, kAdvisorTrafficMessageCarZot);
        subscribed_ = true;
    }
    updatePending_ = true;
    return cSC4AdvisorBase::Init(advisorType);
}

bool cSC4AdvisorTraffic::Shutdown() {
    if (subscribed_) {
        cIGZMessageServer2* messages = g_host ? g_host->Messages() : nullptr;
        if (messages) messages->RemoveNotification(this, kAdvisorTrafficMessageCarZot);
        subscribed_ = false;
    }
    return cSC4AdvisorBase::Shutdown();
}

std::uint32_t cSC4AdvisorTraffic::GetGZCLSID() const { return kGZCLSID_cSC4AdvisorTraffic; }

bool cSC4AdvisorTraffic::DoMessage(cIGZMessage2* message) {
    auto* standard = static_cast<cIGZMessage2Standard*>(message);
    const std::uint32_t type = message->GetType();
    IAdvisorConcreteHost* host = g_host;
    if (type == kAdvisorBaseMessageBuildingChanged || type == kAdvisorBaseMessageBuildingChanged2) {
        const std::uint32_t occupantType = host ? host->MessageVoid1OccupantType(message) : 0;
        if (occupantType == kAdvisorOccupantTypeBuilding || occupantType == kAdvisorOccupantTypeNetwork) {
            if (dirtyMask_ == 0) post_self_update(0, 0);
            dirtyMask_ |= 3;
        }
    } else if (type == kAdvisorTrafficMessageCarZot) {
        const std::uint64_t data1 = standard->GetData1();
        void* occupant = static_cast<void*>(standard->GetIGZUnknown());
        if (data1 == 2) {
            carZots_.erase(occupant);
        } else if (data1 == 1) {
            carZots_.insert(occupant);
        }
        if (host) host->SetGlobal("g_car_zot_count", static_cast<double>(carZots_.size()));
        return true;
    } else if (type != kAdvisorBaseMessageSelfUpdate) {
        return cSC4AdvisorBase::DoMessage(message);
    } else {
        if ((dirtyMask_ & 3) != 0) update_occupant_variables();
        dirtyMask_ = 0;
    }
    return cSC4AdvisorBase::DoMessage(message);
}

void cSC4AdvisorTraffic::update_variables() {
    // see ADVISOR-CONCRETE-9: the traffic record (congestion / funding / station utilization) reads spTrafficSim and
    // the city's airport / seaport managers and is unrecovered.
    if (g_host) g_host->UpdateSimulatorStatistics(kGZCLSID_cSC4AdvisorTraffic);
}

void cSC4AdvisorTraffic::update_occupant_variables() {
    // see ADVISOR-CONCRETE-10: the traffic occupant walk (station / depot counts) reads spTrafficSim and is
    // unrecovered.
    if (g_host) g_host->UpdateSimulatorStatistics(kGZCLSID_cSC4AdvisorTraffic);
}

// ---- cSC4AdvisorCityPlanning ---------------------------------------------------------------------------------

// The primary interface id is the class id itself; anything else defers to cSC4Advisor::QueryInterface.
bool cSC4AdvisorCityPlanning::QueryInterface(std::uint32_t iid, void** out) {
    if (iid == kGZCLSID_cSC4AdvisorCityPlanning) {
        *out = this;
        AddRef();
        return true;
    }
    return cSC4Advisor::QueryInterface(iid, out);
}

bool cSC4AdvisorCityPlanning::Init(int advisorType) {
    if (!cSC4AdvisorBase::Init(advisorType)) return false;
    updatePending_ = true;
    if (!subscribed_) {
        subscribed_ = true;
        cIGZMessageServer2* messages = g_host ? g_host->Messages() : nullptr;
        if (messages) {
            static const std::uint32_t kMessages[8] = {
                kAdvisorCityPlanningMessagePlop,      kAdvisorCityPlanningMessageBulldoze,
                kAdvisorCityPlanningMessageBulldoze2, kAdvisorCityPlanningMessageRezone,
                kAdvisorCityPlanningMessageRezone2,   kAdvisorCityPlanningMessageDevelop,
                kAdvisorCityPlanningMessageDevelop2,  kAdvisorCityPlanningMessageDevelop3};
            for (std::uint32_t type : kMessages) messages->AddNotification(this, type);
        }
    }
    return true;
}

bool cSC4AdvisorCityPlanning::Shutdown() {
    if (subscribed_) {
        subscribed_ = false;
        cIGZMessageServer2* messages = g_host ? g_host->Messages() : nullptr;
        if (messages) {
            static const std::uint32_t kMessages[8] = {
                kAdvisorCityPlanningMessagePlop,      kAdvisorCityPlanningMessageBulldoze,
                kAdvisorCityPlanningMessageBulldoze2, kAdvisorCityPlanningMessageRezone,
                kAdvisorCityPlanningMessageRezone2,   kAdvisorCityPlanningMessageDevelop,
                kAdvisorCityPlanningMessageDevelop2,  kAdvisorCityPlanningMessageDevelop3};
            for (std::uint32_t type : kMessages) messages->RemoveNotification(this, type);
        }
    }
    return cSC4AdvisorBase::Shutdown();
}

std::uint32_t cSC4AdvisorCityPlanning::GetGZCLSID() const { return kGZCLSID_cSC4AdvisorCityPlanning; }

// A building was plopped / bulldozed: the direction (+1/-1) moves the building / park / recreation counts, a
// landmark (property 0x150a) also moves the landmark map, and the change is deferred with a self-update.
bool cSC4AdvisorCityPlanning::DoMessage(cIGZMessage2* message) {
    const std::uint32_t type = message->GetType();
    IAdvisorConcreteHost* host = g_host;
    if (type == kAdvisorBaseMessageBuildingChanged || type == kAdvisorBaseMessageBuildingChanged2) {
        if (host && host->MessageVoid1OccupantType(message) == kAdvisorOccupantTypeBuilding) {
            const int direction = type == kAdvisorBaseMessageBuildingChanged ? 1 : -1;
            buildingCount_ += direction;
            if (host->MessageVoid1InOccupantGroup(message, 0x1006)) parkCount_ += direction;
            if (host->MessageVoid1InOccupantGroup(message, 0x1006)) recreationCount_ += direction;   // quirk: 0x1006 twice
            if (host->MessageVoid1InOccupantGroup(message, 0x150a)) {
                std::uint32_t landmarkType = 0;
                if (host->BuildingDevelopmentLookup(message, &landmarkType)) {
                    if (type == kAdvisorBaseMessageBuildingChanged) {
                        landmarks_[static_cast<int>(landmarkType)] += 1;
                    } else if (landmarks_.find(static_cast<int>(landmarkType)) != landmarks_.end()) {
                        landmarks_[static_cast<int>(landmarkType)] -= 1;   // never erased (kept quirk)
                    }
                }
            }
            if (dirtyMask_ == 0) post_self_update(0, 0);
            dirtyMask_ |= 1;
        }
    } else if (type == kAdvisorBaseMessageSelfUpdate) {
        if ((dirtyMask_ & 1) != 0) update_occupant_variables();
        dirtyMask_ = 0;
    } else {
        return cSC4AdvisorBase::DoMessage(message);
    }
    return cSC4AdvisorBase::DoMessage(message);
}

int cSC4AdvisorCityPlanning::GetLandmarkCount(int landmarkType) {
    auto it = landmarks_.find(landmarkType);
    return it == landmarks_.end() ? 0 : it->second;
}

bool cSC4AdvisorCityPlanning::HasLandmark(int landmarkType) {
    return landmarks_.find(landmarkType) != landmarks_.end();
}

bool cSC4AdvisorCityPlanning::Write(cIGZOStream& stream) const {
    stream.SetUint16(3);   // the same version number the advisor record uses
    if (!cSC4Advisor::Write(stream)) return false;
    stream.SetSint32(buildingCount_);
    stream.SetSint32(parkCount_);
    stream.SetSint32(recreationCount_);
    stream.SetSint32(static_cast<std::int32_t>(landmarks_.size()));
    for (const auto& entry : landmarks_) {
        stream.SetSint32(entry.first);
        stream.SetSint32(entry.second);
    }
    return !stream.GetError();
}

bool cSC4AdvisorCityPlanning::Read(cIGZIStream& stream) {
    std::uint16_t version = 0;
    stream.GetUint16(version);
    if (!cSC4Advisor::Read(stream)) return false;
    stream.GetSint32(buildingCount_);
    stream.GetSint32(parkCount_);
    stream.GetSint32(recreationCount_);
    if (version >= 3) {
        landmarks_.clear();
        std::int32_t count = 0;
        stream.GetSint32(count);
        for (; count != 0; --count) {
            std::int32_t type = 0, value = 0;
            stream.GetSint32(type);
            stream.GetSint32(value);
            landmarks_[type] = value;
        }
    }
    return !stream.GetError();
}

// Parks / landmarks funding and the three member counts; the building / park / recreation sweep is the large
// update_variables walk (unrecovered).
void cSC4AdvisorCityPlanning::update_occupant_variables() {
    IAdvisorConcreteHost* host = g_host;
    if (!host) return;
    host->SetGlobal("g_parks_funding_p", static_cast<double>(host->BudgetLineItemFunding(0x8a4260a6) * 100.0f));
    host->SetGlobal("g_landmarks_funding_p", static_cast<double>(host->BudgetLineItemFunding(0x8a416368) * 100.0f));
    host->SetGlobal("g_num_buildings", static_cast<double>(buildingCount_));
    host->SetGlobal("g_num_parks", static_cast<double>(parkCount_));
    host->SetGlobal("g_num_recreation", static_cast<double>(recreationCount_));
}

void cSC4AdvisorCityPlanning::update_variables() {
    // see ADVISOR-CONCRETE-11: the building / park / recreation sweep reads spBuildingDevelopmentSim / spCity and is
    // unrecovered; the member-derived counts are refreshed by update_occupant_variables.
    if (g_host) g_host->UpdateSimulatorStatistics(kGZCLSID_cSC4AdvisorCityPlanning);
    update_occupant_variables();
}

}  // namespace sc4
