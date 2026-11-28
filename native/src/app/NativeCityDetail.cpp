// ICityDetailHost on the native city: the city detail manager's preference (the Graphic Options' city detail) and the city
// components its Reduce/IncreaseCityDetail walk (the original reaches them through SL::spCity's getters and
// SL::spNetworkLotManager).
#include <cstdint>
#include <cstdio>
#include <list>
#include <vector>

#include "app/NativeBoot.h"
#include "app/NativeCity.h"
#include "app/NativeFlora.h"
#include "app/NativeLotConstruction.h"
#include "app/NativeZoneDeveloperHost.h"
#include "rz/cRZAutoRefCount.h"
#include "sc4/App.h"
#include "sc4/CityDetailManager.h"
#include "sc4/CommonIIDs.h"
#include "sc4/FloraOccupant.h"
#include "sc4/FloraSimulator.h"
#include "sc4/Lot.h"
#include "sc4/LotConfiguration.h"
#include "sc4/LotConfigurationManager.h"
#include "sc4/LotDeveloper.h"
#include "sc4/NetworkLotManager.h"
#include "sc4/OccupantManager.h"
#include "sc4/PropManager.h"
#include "sc4/PropOccupant.h"
#include "sc4/ZoneDeveloper.h"
#include "sc4/cSC4City.h"

namespace native {
namespace {
using namespace sc4;

cIGZUnknown* Component(CityComponent c) {
    cSC4City* city = HostCity();
    return city ? city->GetComponent(c) : nullptr;
}
template <class T> T* Plain(CityComponent c) {
    cIGZUnknown* object = Component(c);
    void* raw = nullptr;
    return object && object->QueryInterface(kGZIID_PlainObject, &raw) ? static_cast<T*>(raw) : nullptr;
}
template <class T> T* Serializable(CityComponent c, std::uint32_t clsid) {
    cIGZUnknown* object = Component(c);
    void* raw = nullptr;
    if (!object || !object->QueryInterface(0xe4fda3d4, &raw) || !raw) return nullptr;
    auto* serializable = static_cast<cIGZSerializable*>(raw);
    T* out = serializable->GetGZCLSID() == clsid ? dynamic_cast<T*>(serializable) : nullptr;
    serializable->Release();
    return out;
}
cSC4ZoneDeveloper* ZoneDeveloper() {   // the lot manager (spCity vslot 0x84)
    cIGZUnknown* object = Component(CityComponent::ZoneDeveloper);
    void* raw = nullptr;
    if (!object || !object->QueryInterface(0xe4fda3d4, &raw) || !raw) return nullptr;
    auto* serializable = static_cast<cIGZSerializable*>(raw);
    auto* out = dynamic_cast<cSC4ZoneDeveloper*>(serializable);
    serializable->Release();
    return out;
}

// cSC4SafeListIterator<cISC4Lot*> over the zone developer's lot list (the lot manager): the list as it was when the pass began,
// each lot referenced; a lot no longer standing at its own cell (deleted since) is skipped, as the safe list drops removed lots.
class LotIterator final : public ICityDetailLotIterator {
public:
    explicit LotIterator(cSC4ZoneDeveloper& lots) {
        for (cSC4Lot* lot : lots.Lots()) lots_.emplace_back(lot);
        at_ = lots_.begin();
    }
    bool GetNext(cSC4Lot*& lot) override {
        while (at_ != lots_.end()) {
            cSC4Lot* candidate = (at_++)->get();
            std::int32_t rect[4] = {0, 0, 0, 0};
            candidate->GetBoundingRect(rect);
            if (NativeLotAtCell(rect[0], rect[1], false) != candidate) continue;
            lot = candidate;
            return true;
        }
        return false;
    }
    void Release() override { delete this; }
private:
    std::list<cRZAutoRefCount<cSC4Lot>> lots_;
    std::list<cRZAutoRefCount<cSC4Lot>>::iterator at_;
};

class Host final : public ICityDetailHost {
public:
    std::uint8_t DetailPreference() override {   // SL::spPreferences + 0xf16: the Graphic Options' city detail (1..3)
        cSC4App* app = BootApplication();
        const std::uint8_t* preferences = app ? app->GetPreferences() : nullptr;
        return preferences ? preferences[0xf16] : 0;
    }
    ICityDetailLotIterator* SafeLotIterator() override {
        auto* lots = ZoneDeveloper();
        return lots ? new LotIterator(*lots) : nullptr;
    }
    cISC4OccupantManager* OccupantManager() override {
        cIGZUnknown* object = Component(CityComponent::OccupantManager);
        void* raw = nullptr;
        if (!object || !object->QueryInterface(kGZIID_cISC4OccupantManager, &raw) || !raw) return nullptr;
        auto* manager = static_cast<cISC4OccupantManager*>(raw);
        manager->Release();   // the city keeps the manager
        return manager;
    }
    cSC4PropManager* PropManager() override { return Plain<cSC4PropManager>(CityComponent::PropManager); }
    cSC4LotConfigurationManager* LotConfigurationManager() override {
        return Plain<cSC4LotConfigurationManager>(CityComponent::LotConfigurationManager);
    }
    cSC4FloraSimulator* FloraSimulator() override { return CityFloraSimulator(); }
    cSC4LotDeveloper* LotDeveloper() override {
        return Serializable<cSC4LotDeveloper>(CityComponent::LotDeveloper, kGZCLSID_cSC4LotDeveloper);
    }
    cSC4NetworkLotManager* NetworkLotManager() override {
        return dynamic_cast<cSC4NetworkLotManager*>(Component(CityComponent::NetworkLotManager));
    }
    cSC4LotConfiguration* LotConfiguration(cSC4Lot* lot) override {
        return lot ? NativeLotConfiguration(lot->GetLotConfiguration()) : nullptr;
    }
    void LotOccupants(cSC4Lot* lot, std::vector<cISC4Occupant*>& out) override {
        std::vector<cIGZUnknown*> found;
        lot->GetLotOccupants(found);   // borrowed: the occupant manager holds them
        for (cIGZUnknown* object : found) {
            auto* occupant = static_cast<cISC4Occupant*>(object);
            occupant->AddRef();
            out.push_back(occupant);
        }
    }
} g_host;

}  // namespace

void InstallCityDetailHost() { sc4::SetCityDetailHost(&g_host); }

// Kit verb `citydetail [N]`: N (1..3) is written where the Graphics options keep the city detail (read at the next city load);
// then the preference and, in a city, the props and flora standing on lots (each lot's occupants by type, as Reduce reads them).
void NativeCityDetailCommand(int preference) {
    cSC4App* app = BootApplication();
    std::uint8_t* preferences = app ? app->GetPreferences() : nullptr;
    if (preferences && preference >= 1 && preference <= 3) preferences[0xf16] = static_cast<std::uint8_t>(preference);
    int lots = 0, props = 0, flora = 0, tagged = 0;
    if (ICityDetailLotIterator* iterator = HostCity() ? g_host.SafeLotIterator() : nullptr) {
        cSC4Lot* lot = nullptr;
        while (iterator->GetNext(lot)) {
            ++lots;
            std::vector<cISC4Occupant*> occupants;
            g_host.LotOccupants(lot, occupants);
            for (cISC4Occupant* occupant : occupants) {
                const std::uint32_t type = occupant->GetType();
                std::uint32_t tag = 0;
                if (type == kOccupantTypeProp) ++props;
                else if (type == kOccupantTypeFlora) ++flora;
                if ((type == kOccupantTypeProp || type == kOccupantTypeFlora) && occupant->GetLotTag(tag)) ++tagged;
                occupant->Release();
            }
        }
        iterator->Release();
    }
    std::printf("citydetail: preference %d lots %d lot props %d lot flora %d tagged %d\n",
                preferences ? preferences[0xf16] : -1, lots, props, flora, tagged);
}

}  // namespace native
