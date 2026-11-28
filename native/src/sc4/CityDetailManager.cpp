#include "sc4/CityDetailManager.h"

#include <cstdio>
#include <cstdlib>
#include <unordered_set>

#include "gz/cIGZIStream.h"
#include "gz/cIGZOStream.h"
#include "platform/Unwired.h"
#include "rz/cRZRandom.h"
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

namespace sc4 {

namespace {
ICityDetailHost* g_host = nullptr;

// Lot configuration object types (cSC4LotConfigurationObject +0) the detail passes touch.
constexpr std::uint8_t kObjectTypeProp = 1, kObjectTypeFlora = 4;

bool Trace() {
    static const bool on = std::getenv("SC4_CITYDETAILDEBUG") != nullptr;
    return on;
}

// The ids (lot tags, object +0x24) of a configuration's prop and flora objects. Increase skips the objects whose flag bit 0
// is set (asm 0x0012f5fa); Reduce keeps them all.
using TagSet = std::unordered_set<std::uint32_t>;
void CollectObjectTags(const std::vector<cSC4LotConfigurationObject>& objects, TagSet& tags, bool skipFlagged) {
    for (const cSC4LotConfigurationObject& object : objects) {
        if (object.type != kObjectTypeProp && object.type != kObjectTypeFlora) continue;
        if (skipFlagged && (object.flags & 1u) != 0) continue;
        tags.insert(object.id);
    }
}

// AdjustNetworkLotCityDetail @ i386 0x0012f3d2: the context is the network lot manager; every lot is redeveloped.
bool AdjustNetworkLotCityDetail(std::uint32_t x, std::uint32_t z, cSC4NetworkLot* lot, void* context) {
    static_cast<cSC4NetworkLotManager*>(context)->RedevelopLot(x, z, lot);   // vslot 0x30
    return true;
}

// IncreaseCityDetailIterationFunction @ i386 0x0012fb6c: a prop or flora already standing on the lot's cells takes its tag out of
// the set of objects still to place.
bool IncreaseCityDetailIterationFunction(cISC4Occupant* occupant, void* context) {
    const std::uint32_t type = occupant->GetType();   // vslot 0x1c
    if (type == kOccupantTypeFlora || type == kOccupantTypeProp) {
        std::uint32_t tag = 0;
        if (occupant->GetLotTag(tag)) static_cast<TagSet*>(context)->erase(tag);   // vslot 0x6c
    }
    return true;
}

void RedevelopNetworkLots() {   // SL::spNetworkLotManager vslot 0x2c IterateAllNetworkLots(AdjustNetworkLotCityDetail, manager)
    cSC4NetworkLotManager* networkLots = g_host->NetworkLotManager();
    if (networkLots) networkLots->IterateAllNetworkLots(AdjustNetworkLotCityDetail, networkLots);
}
}  // namespace

void SetCityDetailHost(ICityDetailHost* host) { g_host = host; }

bool cSC4CityDetailManager::QueryInterface(std::uint32_t iid, void** out) {
    if (iid != kGZIID_cISC4CityDetailManager && iid != 1 && iid != kGZIID_cSC4CityDetailManagerPrimary) return false;
    *out = this;
    AddRef();
    return true;
}

std::uint32_t cSC4CityDetailManager::Release() {
    if (--refs_ != 0) return refs_;
    delete this;
    return 0;
}

bool cSC4CityDetailManager::Write(cIGZOStream& stream) const {
    stream.SetUint32(0);   // record version
    stream.SetUint32(detailLevel_);
    return true;
}

bool cSC4CityDetailManager::Read(cIGZIStream& stream) {
    std::uint32_t version = 0;
    stream.GetUint32(version);
    if (version == 0) stream.GetUint32(detailLevel_);
    return version == 0;
}

// @ i386 0x0012f8a2. For every lot: the tags of its configuration's props and flora (the configurations hold only the objects of
// the current detail), then each prop or flora on the lot whose tag is not among them is removed.
void cSC4CityDetailManager::ReduceCityDetail() {
    if (!g_host) return;
    ICityDetailLotIterator* lots = g_host->SafeLotIterator();
    if (!lots) return;
    int removedProps = 0, removedFlora = 0, lotCount = 0;
    cSC4Lot* lot = nullptr;
    while (lots->GetNext(lot)) {
        cSC4LotConfiguration* configuration = g_host->LotConfiguration(lot);   // lot vslot 0x24
        if (!configuration) continue;
        ++lotCount;
        TagSet tags;
        CollectObjectTags(configuration->GetLotConfigurationObjectArray(), tags, false);   // vslot 0x5c
        std::vector<cISC4Occupant*> occupants;
        g_host->LotOccupants(lot, occupants);   // lot vslot 0xc4
        for (cISC4Occupant* occupant : occupants) {
            const std::uint32_t type = occupant->GetType();   // vslot 0x1c
            std::uint32_t tag = 0;
            if (type == kOccupantTypeFlora) {
                if (occupant->GetLotTag(tag) && tags.find(tag) == tags.end()) {   // vslot 0x6c
                    if (cSC4FloraSimulator* flora = g_host->FloraSimulator()) {   // spCity 0xec, vslot 0x4c
                        flora->DemolishFloraOccupant(occupant, 0);
                        ++removedFlora;
                    }
                }
            } else if (type == kOccupantTypeProp) {
                if (occupant->GetLotTag(tag) && tags.find(tag) == tags.end()) {
                    if (cSC4PropManager* props = g_host->PropManager()) {   // spCity 0x8c, vslot 0x74
                        props->RemovePropA(occupant);
                        ++removedProps;
                    }
                }
            }
            occupant->Release();   // the list's reference
        }
    }
    lots->Release();
    if (Trace())
        std::fprintf(stderr, "city detail: reduce: %d lots, removed %d props and %d flora\n", lotCount, removedProps, removedFlora);
    RedevelopNetworkLots();
}

// @ i386 0x0012f4e0. For every lot: the tags of its configuration's unflagged props and flora, less those already standing on the
// lot's cells (IncreaseCityDetailIterationFunction); each object left is placed where the lot developer puts it, as one of its
// prop or flora types picked at random, and tagged with the object's id.
void cSC4CityDetailManager::IncreaseCityDetail() {
    if (!g_host) return;
    cISC4OccupantManager* occupantManager = g_host->OccupantManager();
    cSC4FloraSimulator* flora = g_host->FloraSimulator();
    cSC4LotConfigurationManager* configurations = g_host->LotConfigurationManager();
    cSC4LotDeveloper* lotDeveloper = g_host->LotDeveloper();
    cSC4PropManager* props = g_host->PropManager();
    cRZRandom random(0xffffffffu);
    ICityDetailLotIterator* lots = g_host->SafeLotIterator();
    if (!lots) return;
    int addedProps = 0, addedFlora = 0, lotCount = 0;
    cSC4Lot* lot = nullptr;
    while (lots->GetNext(lot)) {
        cSC4LotConfiguration* configuration = g_host->LotConfiguration(lot);   // lot vslot 0x24
        if (!configuration) continue;
        ++lotCount;
        std::vector<cSC4LotConfigurationObject>& objects = configuration->GetLotConfigurationObjectArray();   // vslot 0x5c
        TagSet tags;
        CollectObjectTags(objects, tags, true);
        std::int32_t rect[4] = {0, 0, 0, 0};
        lot->GetBoundingRect(rect);   // vslot 0x38
        const int minimum[2] = {rect[0], rect[1]}, maximum[2] = {rect[2], rect[3]};
        if (occupantManager)   // vslot 0xbc (type 0: every occupant)
            occupantManager->IterateOccupantsByStandardCityCell(IncreaseCityDetailIterationFunction, &tags, minimum, maximum,
                                                                static_cast<std::uint32_t>(0));
        for (cSC4LotConfigurationObject& object : objects) {
            if (tags.find(object.id) == tags.end()) continue;
            float position[3] = {0.0f, 0.0f, 0.0f};
            std::int32_t rotation = 0;
            if (lotDeveloper) lotDeveloper->GetPositionForLotConfigurationObject(lot, configuration, &object, position, rotation);   // 0x9c
            std::vector<std::uint32_t> ids;
            if (configurations) configurations->GetObjectIDArray(&object, ids);   // vslot 0x6c
            if (ids.empty()) continue;
            const std::uint32_t id = ids[random.RandomUint32Uniform(static_cast<std::uint32_t>(ids.size()))];
            if (id == 0) continue;
            cISC4Occupant* added = nullptr;
            if (object.type == kObjectTypeProp) {
                // vslot 0x64 AddLotProp(type, position, rotation). The port's manager returns the prop with one reference of
                // its own; the original's pointer is borrowed (the occupant manager keeps the prop).
                cSC4PropOccupant* prop = props ? props->AddLotProp(id, position, rotation) : nullptr;
                if (prop) {
                    added = prop;
                    added->Release();
                    ++addedProps;
                }
            } else if (object.type == kObjectTypeFlora) {
                added = flora ? flora->AddNewFloraOccupant(id, position, false) : nullptr;   // vslot 0x48 (borrowed)
                if (added) ++addedFlora;
            }
            if (added) added->SetLotTag(object.id);   // vslot 0x70
        }
    }
    lots->Release();
    if (Trace())
        std::fprintf(stderr, "city detail: increase: %d lots, added %d props and %d flora\n", lotCount, addedProps, addedFlora);
    RedevelopNetworkLots();
}

// @ i386 0x0012fb24.
bool cSC4CityDetailManager::Init() {
    if (!g_host) SC4_UNWIRED("cSC4CityDetailManager::Init: no host: the city detail preference is not compared and Reduce/IncreaseCityDetail never run");
    const std::uint32_t preference = g_host ? g_host->DetailPreference() : 0;
    if (Trace())
        std::fprintf(stderr, "city detail: Init: saved %d preference %u\n", static_cast<int>(detailLevel_), preference);
    if (detailLevel_ != 0xffffffff) {
        if (preference < detailLevel_) ReduceCityDetail();
        else if (detailLevel_ < preference) IncreaseCityDetail();
    }
    detailLevel_ = preference;
    return true;
}

}  // namespace sc4
