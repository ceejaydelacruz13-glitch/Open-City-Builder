// The toll cheat's tool host (sc4/ViewInputControlTollBooth.h): the city view's pick, the city's cells, the traffic network
// map's masked find, the terrain, the effects manager, the lot configurations, the building keys and the prop manager.
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "app/NativeBuildingDevelopment.h"
#include "app/NativeCity.h"
#include "app/NativeCitySystems.h"
#include "app/NativeEffects.h"
#include "gz/cGZPersistResourceKey.h"
#include "sc4/CommonIIDs.h"
#include "sc4/LotConfigurationManager.h"
#include "sc4/NetworkOccupant.h"
#include "sc4/PropManager.h"
#include "sc4/PropOccupant.h"
#include "sc4/SCPropertyHelp.h"
#include "sc4/TrafficNetworkMap.h"
#include "sc4/View3DWin.h"
#include "sc4/ViewInputControlTollBooth.h"
#include "sc4/VisualEffect.h"
#include "sc4/cSC4City.h"
#include "sc4/cSTETerrain.h"

namespace native {
namespace {
using namespace sc4;

bool Trace() {
    static const bool on = std::getenv("SC4_TOLLDEBUG") != nullptr;
    return on;
}

template <class T> T* Component(CityComponent c) {
    cSC4City* city = HostCity();
    cIGZUnknown* object = city ? city->GetComponent(c) : nullptr;
    return object ? dynamic_cast<T*>(object) : nullptr;
}
template <class T> T* Plain(CityComponent c) {
    cSC4City* city = HostCity();
    cIGZUnknown* object = city ? city->GetComponent(c) : nullptr;
    void* raw = nullptr;
    return object && object->QueryInterface(kGZIID_PlainObject, &raw) ? static_cast<T*>(raw) : nullptr;
}

// The piece the map found (borrowed; the map keeps it).
struct Piece final : ITollBoothNetworkPiece {
    cSC4NetworkOccupant* network = nullptr;
    bool IsOfType(int type) override { return network->IsOfType(static_cast<std::uint32_t>(type)); }
    std::uint32_t GetNetworkFlag() override { return network->GetNetworkFlag(); }
    std::uint32_t GetEdgeTypesFlag(int type) override { return network->GetEdgeTypesFlag(static_cast<std::uint8_t>(type)); }
} g_piece;

class Effect final : public ITollBoothEffect {
public:
    explicit Effect(cSC4VisualEffect* effect) : effect_(effect) {}
    bool QueryInterface(std::uint32_t, void**) override { return false; }
    std::uint32_t AddRef() override { return ++refs_; }
    std::uint32_t Release() override {
        if (--refs_ != 0) return refs_;
        effect_->Release();
        delete this;
        return 0;
    }
    void Start(int transition) override { effect_->Start(transition); }
    void Stop(int transition) override { effect_->Stop(transition); }
    bool IsStarted() override { return effect_->IsStarted(); }
    void GetSourceTransform(cS3DTransform& out) override { effect_->GetSourceTransform(out); }
    void SetSourceTransform(const cS3DTransform& transform) override { effect_->SetSourceTransform(transform); }
private:
    cSC4VisualEffect* effect_;
    std::uint32_t refs_ = 1;
};

class Prop final : public ITollBoothProp {
public:
    explicit Prop(cSC4PropOccupant* occupant) : occupant_(occupant) {}
    bool QueryInterface(std::uint32_t, void**) override { return false; }
    std::uint32_t AddRef() override { return ++refs_; }
    std::uint32_t Release() override {
        if (--refs_ != 0) return refs_;
        occupant_->Release();
        delete this;
        return 0;
    }
    void SetFlag(std::uint32_t flag) override { occupant_->SetFlag(flag); }
    void SetBoolProperty(std::uint32_t property, bool value) override {
        cSCPropertyHelp::SetPropertyValue(occupant_->AsPropertyHolder(), property, value);
    }
    void SetPosition(const float position[3]) override { occupant_->SetPosition(position); }
    void SetOrientation(int orientation) override { occupant_->SetOrientation(orientation); }
    cSC4PropOccupant* Occupant() const { return occupant_; }
private:
    cSC4PropOccupant* occupant_;
    std::uint32_t refs_ = 1;
};

class Host final : public ITollBoothHost {
public:
    bool PickTerrain(int x, int y, float out[3]) override {
        cSC4View3DWin* view = CityView3DWin();
        return view && view->PickTerrain(x, y, out, false);
    }
    void PositionToCell(float x, float z, int& cellX, int& cellZ) override {
        if (cSC4City* city = HostCity()) city->PositionToCell(x, z, cellX, cellZ);
    }
    void CellCenterToPosition(int cellX, int cellZ, float& x, float& z) override {
        if (cSC4City* city = HostCity()) city->CellCenterToPosition(cellX, cellZ, x, z);
    }
    ITollBoothNetworkPiece* FindNetworkOccupant(int cellX, int cellZ, std::uint32_t mask, bool flag) override {
        auto* map = Component<cSC4TrafficNetworkMap>(CityComponent::TrafficNetwork);
        ITrafficNetworkMapOccupant* found = map ? map->FindNetworkOccupant(cellX, cellZ, mask, flag) : nullptr;
        auto* network = found ? dynamic_cast<cSC4NetworkOccupant*>(found->AsOccupant()) : nullptr;   // the map holds the piece by its interface
        if (Trace())
            std::fprintf(stderr, "toll: cell %d,%d mask %x (map %s) -> %s flags %08x edges(0) %08x\n", cellX, cellZ, mask, map ? (map->FindNetworkOccupant(cellX, cellZ) ? "tile" : map->CellsX() ? "no tile" : "empty") : "no", network ? "piece" : "none",
                         network ? network->GetNetworkFlag() : 0u, network ? network->GetEdgeTypesFlag(0) : 0u);
        if (!network) return nullptr;
        g_piece.network = network;
        return &g_piece;
    }
    float TerrainAltitude(float x, float z) override {
        cSC4City* city = HostCity();
        cIGZUnknown* object = city ? city->GetComponent(CityComponent::Terrain) : nullptr;
        auto* terrain = object ? dynamic_cast<cSTETerrain*>(object) : nullptr;
        return terrain ? terrain->GetAltitude(x, z) : 0.0f;
    }
    ITollBoothEffect* CreateVisualEffect(const char* name) override {
        cSC4VisualEffect* effect = CreateNamedEffect(name);
        return effect ? new Effect(effect) : nullptr;
    }
    cSC4LotConfiguration* GetLotConfiguration(std::uint32_t id) override {
        cSC4LotConfigurationManager* manager = Plain<cSC4LotConfigurationManager>(CityComponent::LotConfigurationManager);
        return manager ? manager->GetLotConfiguration(id) : nullptr;
    }
    bool BuildingKeyFromType(std::uint32_t type, cGZPersistResourceKey& key) override { return NativeBuildingKeyFromType(type, key); }
    ITollBoothProp* CreateGenericProp(const cGZPersistResourceKey& key) override {
        cSC4PropManager* props = Plain<cSC4PropManager>(CityComponent::PropManager);
        cSC4PropOccupant* occupant = nullptr;
        if (!props || !props->CreateGenericProp(key, occupant) || !occupant) return nullptr;
        return new Prop(occupant);
    }
    void RemoveProp(ITollBoothProp* prop) override {
        cSC4PropManager* props = Plain<cSC4PropManager>(CityComponent::PropManager);
        if (props && prop) props->RemovePropA(static_cast<Prop*>(prop)->Occupant());
    }
} g_host;

struct Installer { Installer() { sc4::SetTollBoothHost(&g_host); } } g_installer;

}  // namespace

sc4::cSC4ViewInputControl* CreateTollBoothTool() { return new sc4::cSC4ViewInputControlTollBooth(); }

}  // namespace native
