// cSC4CityDetailManager - applies the "city detail" preference to the city (class id 0xead4ba36, interface 0x6ad4b9f1 /
// 0xe4fda3d4). Its saved state is the detail level the city was last shown at; Init compares it with the preference and
// reduces or increases the detail of the city's lots when they differ. Recovered from SimCity 4 Deluxe Edition 1.2.1
// (0x10019720a..0x1001973d0) and the Mac i386 build (Init 0x0012fb24, IncreaseCityDetail 0x0012f4e0, ReduceCityDetail
// 0x0012f8a2, IncreaseCityDetailIterationFunction 0x0012fb6c, AdjustNetworkLotCityDetail 0x0012f3d2).
//
// The lot configurations are loaded at the preference's detail (cSC4LotConfiguration::Load drops the objects above it), so
// Reduce removes the props and flora of each lot whose lot tag no longer names an object of its configuration, and Increase
// adds the configuration's props and flora the lot does not show yet; both then redevelop every network lot.
//
// The class is a single cIGZSerializable here (the original also has a second interface at +8 that QueryInterface answers for
// 0xe4fda3d4).
#pragma once
#include <cstdint>
#include <vector>

#include "gz/cIGZSerializable.h"

namespace sc4 {

class cISC4Occupant;
class cISC4OccupantManager;
class cSC4FloraSimulator;
class cSC4Lot;
class cSC4LotConfiguration;
class cSC4LotConfigurationManager;
class cSC4LotDeveloper;
class cSC4NetworkLotManager;
class cSC4PropManager;

constexpr std::uint32_t kGZCLSID_cSC4CityDetailManager = 0xead4ba36;
constexpr std::uint32_t kGZIID_cISC4CityDetailManager = 0xe4fda3d4;
constexpr std::uint32_t kGZIID_cSC4CityDetailManagerPrimary = 0x6ad4b9f1;

// cSC4SafeListIterator<cISC4Lot*>: the lot manager's lots as the pass walks them.
class ICityDetailLotIterator {
public:
    virtual ~ICityDetailLotIterator() = default;
    virtual bool GetNext(cSC4Lot*& lot) = 0;   // cSC4SafeListIterator::GetNext
    virtual void Release() = 0;                 // cSC4SafeListIterator::Release
};

// What the class reaches outside itself: the preference and the city's components (SL::spCity getters, i386 vslots).
class ICityDetailHost {
public:
    virtual ~ICityDetailHost() = default;
    virtual std::uint8_t DetailPreference() = 0;                         // SL::spPreferences + 0xf16
    virtual ICityDetailLotIterator* SafeLotIterator() = 0;               // GetLotManager (0x84) vslot 0x3c GetSafeLotIterator
    virtual cISC4OccupantManager* OccupantManager() = 0;                 // GetOccupantManager (0x88)
    virtual cSC4PropManager* PropManager() = 0;                          // GetPropManager (0x8c)
    virtual cSC4LotConfigurationManager* LotConfigurationManager() = 0;  // GetLotConfigurationManager (0x94)
    virtual cSC4FloraSimulator* FloraSimulator() = 0;                    // GetFloraSimulator (0xec)
    virtual cSC4LotDeveloper* LotDeveloper() = 0;                        // GetLotDeveloper (0x13c)
    virtual cSC4NetworkLotManager* NetworkLotManager() = 0;              // SL::spNetworkLotManager
    // lot vslot 0x24 GetLotConfiguration: the port's lot keeps the manager's reference, the host resolves it (null = none).
    virtual cSC4LotConfiguration* LotConfiguration(cSC4Lot* lot) = 0;
    // lot vslot 0xc4 GetLotOccupants(ilist&): every entry holds one reference, as the original's list does.
    virtual void LotOccupants(cSC4Lot* lot, std::vector<cISC4Occupant*>& out) = 0;
};
void SetCityDetailHost(ICityDetailHost* host);

class cSC4CityDetailManager final : public cIGZSerializable {
public:
    bool QueryInterface(std::uint32_t iid, void** out) override;    // 0x10019723a
    std::uint32_t AddRef() override { return ++refs_; }             // 0x10019727c
    std::uint32_t Release() override;                               // 0x100197298
    bool Write(cIGZOStream& stream) const override;                 // 0x1001972d0
    bool Read(cIGZIStream& stream) override;                        // 0x100197328
    std::uint32_t GetGZCLSID() const override { return kGZCLSID_cSC4CityDetailManager; }   // 0x1001973b8
    bool Init();                                                    // 0x1001973d0
    std::uint32_t DetailLevel() const { return detailLevel_; }      // GetDetailSetting (i386 0x0012f3c6)
    static void ReduceCityDetail();                                 // i386 0x0012f8a2
    static void IncreaseCityDetail();                               // i386 0x0012f4e0

private:
    std::uint32_t detailLevel_ = 0xffffffff;   // +0x10 (-1: the city has never been shown)
    std::uint32_t refs_ = 0;                   // +0x14
};

}  // namespace sc4
