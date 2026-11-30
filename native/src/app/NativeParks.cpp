// The park manager's environment (sc4::IParkEnvironment): the game never installed one, so cSC4ParkManager had no budget
// (no Parks department, park buildings never on its lines), never became a monthly agent (no run-down parks when funding
// falls under the threshold, no zoo escapes) and never read its tuning. Windows: cSC4ParkManager::ReadTuningParams
// 0x006d5990, the zoo escape 0x006d54f0.
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "app/NativeCity.h"
#include "gz/cGZPersistResourceManager.h"
#include "rz/cRZString.h"
#include "sc4/AutomataControllerManager.h"
#include "sc4/BudgetSimulator.h"
#include "sc4/Exemplar.h"
#include "sc4/Lot.h"
#include "sc4/Occupant.h"
#include "sc4/ParkManager.h"
#include "sc4/ServiceLocator.h"
#include "sc4/ZoneDeveloper.h"
#include "sc4/cSC4City.h"

namespace native {
namespace {
using namespace sc4;

template <class T> T* SerializableComponent(CityComponent c, std::uint32_t clsid) {
    cSC4City* city = HostCity();
    cIGZUnknown* object = city ? city->GetComponent(c) : nullptr;
    void* raw = nullptr;
    if (!object || !object->QueryInterface(0xe4fda3d4, &raw) || !raw) return nullptr;
    auto* serializable = static_cast<cIGZSerializable*>(raw);
    T* out = serializable->GetGZCLSID() == clsid ? static_cast<T*>(serializable) : nullptr;
    serializable->Release();
    return out;
}

class ParkEnvironment final : public IParkEnvironment {
public:
    cSC4BudgetSimulator* Budget() override {
        return SerializableComponent<cSC4BudgetSimulator>(CityComponent::BudgetSimulator, kGZCLSID_cSC4BudgetSimulator);
    }
    // the tuning exemplar {6534284a, 67cd5fa1, 8a4805bc} (Windows 0x006d5990: funding threshold 0xca480830, escape curve
    // 0x4a6676ad); kept for the process, as the simulator host keeps its own
    cISCPropertyHolder* TuningExemplar() override {
        if (!tuning_ && SL::spRM) {
            void* resource = nullptr;
            if (SL::spRM->GetResource(cGZPersistResourceKey{0x6534284a, 0x67cd5fa1, 0x8a4805bc}, 0xa52160f5, &resource, 0, nullptr) &&
                resource)
                tuning_ = static_cast<cISCResExemplar*>(resource)->AsISCPropertyHolder();
        }
        return tuning_;
    }
    void SetLotCondition(cISC4Occupant* occupant, std::uint32_t condition) override {
        if (cSC4Lot* lot = LotUnder(occupant)) lot->SetCondition(condition);
    }
    void* LotWhereOccupantResides(cISC4Occupant* occupant) override { return LotUnder(occupant); }
    // Windows 0x006d54f0: the city's automata controller manager (city slot 0xbc) adds the controllers of occupant group
    // "zoomanji" on the zoo (slot 0x28: group name, occupant, no position)
    void StartZooEscape(cISC4Occupant* zoo) override {
        cSC4City* city = HostCity();
        auto* manager = city ? dynamic_cast<cSC4AutomataControllerManager*>(city->GetComponent(CityComponent::AutomataControllerManager))
                             : nullptr;
        if (manager) manager->AddControllersFromOccupantGroup(cRZString("zoomanji"), zoo, nullptr);
    }
    void AddMonthlyAgent(cIGZMessageTarget2* target) override {
        const bool added = AddCitySimulatorAgent(target, 6, "cSC4ParkManager", 2);
        if (std::getenv("SC4_DEBUG")) std::fprintf(stderr, "parks: monthly agent %s, tuning %s\n", added ? "added" : "refused", TuningExemplar() ? "found" : "missing");
    }
    void RemoveAgent(cIGZMessageTarget2* target) override { RemoveCitySimulatorAgent(target); }

private:
    static cSC4Lot* LotUnder(cISC4Occupant* occupant) {
        if (!occupant) return nullptr;
        auto* lots = SerializableComponent<cSC4ZoneDeveloper>(CityComponent::ZoneDeveloper, cSC4ZoneDeveloper::kZoneDeveloperClassId);
        if (!lots) return nullptr;
        float position[3] = {};
        occupant->GetPosition(position);
        return lots->GetLot(int(position[0] / 16.0f), int(position[2] / 16.0f), false);
    }
    cISCPropertyHolder* tuning_ = nullptr;
} g_parks;

}  // namespace

void InstallParkEnvironment() { sc4::SetParkEnvironment(&g_parks); }

}  // namespace native
