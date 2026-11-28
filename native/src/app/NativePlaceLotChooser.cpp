// The place-lot tool's two debug pick dialogs and its two lot configuration filters (the LotPlop / BuildingPlop cheats).
// cSC4ViewInputControlPlaceLot::DoUserLotConfigurationTypePick (i386 0x002d4a74) and DoUserBuildingTypePick (0x002d4574) build
// a cGZWinGen with a two-column cGZWinGrid (the id as "0x%08x" and the name), sort it by name, run it as a modal window and
// read the id back from the selected row. cSC4LotConfigurationFilterMonopoly (0x006f8e6e) keeps out the configurations whose
// building is a reward building (property 0x2781283f) unless the tool is a reward tool; cSC4LotConfigurationFilterByBuildingType
// (0x006f86a4) keeps the configurations holding one building type (LotConfigurationHasBuildingType).
// Own file: gz/WinGrid.h declares gz::cIGZBuffer.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <unordered_set>
#include <vector>

#include "app/NativePlaceLot.h"
#include "app/NativeBuildingDevelopment.h"
#include "app/NativeCity.h"
#include "gz/RZServices.h"
#include "gz/WinGen.h"
#include "gz/WinGrid.h"
#include "rz/RZStringUtils.h"
#include "rz/cRZString.h"
#include "sc4/CommonIIDs.h"
#include "sc4/Exemplar.h"
#include "sc4/LotConfiguration.h"
#include "sc4/LotConfigurationManager.h"
#include "sc4/SCPropertyHelp.h"
#include "sc4/ServiceLocator.h"
#include "sc4/ViewInputControlPlaceLot.h"
#include "sc4/WinLocationSaver.h"
#include "sc4/cSC4City.h"

namespace native {
namespace {
using namespace sc4;

constexpr std::uint32_t kLotPickWindowId = 0x4a974bf3;        // "Lot Plop"
constexpr std::uint32_t kBuildingPickWindowId = 0x4a974b9b;   // "Building Selection"
constexpr std::uint32_t kRewardBuildingProperty = 0x2781283f;
constexpr std::uint32_t kGZIID_cISCResExemplarLocal = 0xa52160f5;

cSC4LotConfigurationManager* Manager() {
    cSC4City* city = HostCity();
    cIGZUnknown* object = city ? city->GetComponent(CityComponent::LotConfigurationManager) : nullptr;
    void* raw = nullptr;
    if (!object || !object->QueryInterface(kGZIID_PlainObject, &raw) || !raw) return nullptr;
    return static_cast<cSC4LotConfigurationManager*>(raw);
}

// The building exemplar's reward flag (the Monopoly filter's resource read: GetBuildingKeyFromType, RM GetResource(key,
// 0xa52160f5), property 0x2781283f).
bool IsRewardBuilding(std::uint32_t type) {
    cGZPersistResourceKey key{};
    cIGZPersistResourceManager* resources = SL::RM();
    if (!resources || !NativeBuildingKeyFromType(type, key)) return false;
    cISCResExemplar* exemplar = nullptr;
    if (!resources->GetResource(key, kGZIID_cISCResExemplarLocal, reinterpret_cast<void**>(&exemplar), 0, nullptr) || !exemplar) return false;
    bool reward = false;
    cSCPropertyHelp::GetPropertyValue(exemplar->AsISCPropertyHolder(), kRewardBuildingProperty, reward);
    exemplar->Release();
    return reward;
}

class LotFilter final : public IPlaceLotFilter {
public:
    LotFilter(bool isReward, std::uint32_t buildingType) : isReward_(isReward), buildingType_(buildingType) {}
    bool QueryInterface(std::uint32_t, void**) override { return false; }
    std::uint32_t AddRef() override { return ++refs_; }
    std::uint32_t Release() override {
        if (--refs_ == 0) { delete this; return 0; }
        return refs_;
    }
    bool Matches(cSC4LotConfiguration* configuration) override {
        if (!configuration) return false;
        cSC4LotConfigurationManager* manager = Manager();
        if (buildingType_ != 0)   // cSC4LotConfigurationFilterByBuildingType
            return manager && manager->LotConfigurationHasBuildingType(configuration, buildingType_, nullptr);
        // cSC4LotConfigurationFilterMonopoly: a reward tool takes every configuration
        if (isReward_) return true;
        const cSC4LotConfigurationObject* object = configuration->GetPrimaryBuildingConfigurationObject();
        if (!object || !manager) return true;
        std::vector<std::uint32_t> ids;
        manager->GetObjectIDArray(object, ids);
        for (std::uint32_t id : ids)
            if (IsRewardBuilding(id)) return false;
        return true;
    }
private:
    std::uint32_t refs_ = 0;
    bool isReward_;
    std::uint32_t buildingType_;
};

// The manager's own filter type around the tool's.
class ManagerFilter final : public cISC4LotConfigurationFilter {
public:
    explicit ManagerFilter(IPlaceLotFilter* filter) : filter_(filter) {}
    bool Matches(cSC4LotConfiguration* configuration) override { return !filter_ || filter_->Matches(configuration); }
private:
    IPlaceLotFilter* filter_;
};

// The shared body of the two pick dialogs. `rows` are (id, name) in the tool's id order.
std::uint32_t RunPickDialog(std::uint32_t windowId, const char* caption, int width, int nameWidth, std::uint32_t current,
                            const std::vector<std::pair<std::uint32_t, cRZString>>& rows) {
    cIGZWinMgr* windows = RZ::WM();
    if (!windows) return current;
    auto* dialog = new gz::cGZWinGen(windows);
    dialog->AddRef();
    dialog->SetID(windowId);
    dialog->SetCaption(cRZString(caption));
    dialog->GZWinMoveTo(100, 100);
    dialog->SetSize(width, 300);
    dialog->SetFillColor(0x80, 0x80, 0xff);
    dialog->SetWinGenFlag(gz::kGenMovable, true);
    dialog->SetWinGenFlag(gz::kGenResizable, false);
    dialog->SetWinGenFlag(gz::kGenCloseButton, true);
    dialog->PrivateBuffer(true);
    cRZString text;
    auto* grid = new gz::cGZWinGrid(windows, 0x19bff);
    grid->AddRef();
    cIGZWin* gridWin = grid->AsIGZWin();
    gridWin->GZWinMoveTo(4, 0x26);
    gridWin->SetSize(width - 8, 0x102);
    gridWin->SetFillColor(0xff, 0xff, 0xff);
    grid->ActLikeAListbox(2, 1, false);
    grid->SetColumnWidth(0, 1, 100);
    grid->SetColumnWidth(1, 1, nameWidth);
    int row = 0;
    for (const auto& [id, name] : rows) {
        text.Sprintf("0x%08x", id);
        grid->SetCellTextValue(0, 0x7fffffff, text.ToChar(), 0xffffffffu, 1, false);
        grid->SetCellTextValue(1, 0x7fffffff, name.ToChar(), 0xffffffffu, 1, false);
        if (id == current) grid->SetSelection(0, row);
        ++row;
    }
    grid->SortColumn(1, 0, true, nullptr);
    int column = 0;
    row = 0;
    grid->GetSelection(column, row);
    grid->ScrollToRow(row);
    dialog->ChildAdd(gridWin);
    auto* saver = static_cast<cSLWinLocationSaver*>(SL::spWinLocationSaver);
    if (saver) saver->RestoreWindowLocation(dialog, true);
    windows->RunPopup(dialog);   // DoModalWin (vslot 0xa4)
    if (saver) saver->SaveWindowLocation(dialog);
    grid->GetSelection(column, row);
    const std::uint32_t asked = current;
    if (grid->GetCellTextValue(0, row, text)) current = RZAtoUint32HexA(text.ToChar());
    if (std::getenv("SC4_PLOPDEBUG"))
        std::fprintf(stderr, "plop pick: dialog %08x, %zu rows, current %08x -> row %d %08x\n", windowId, rows.size(), asked, row, current);
    dialog->Release();
    grid->Release();
    windows->DestroyWindow(dialog);
    return current;
}

class Chooser final : public IPlaceLotChooser {
public:
    // DoUserLotConfigurationTypePick: the configuration ids with their names (a missing configuration gets an empty name).
    std::uint32_t PickLotConfiguration(std::uint32_t current, const std::unordered_set<std::uint32_t>& ids) override {
        std::vector<std::pair<std::uint32_t, cRZString>> rows;
        cSC4LotConfigurationManager* manager = Manager();
        for (std::uint32_t id : ids) {
            cRZString name;
            if (cSC4LotConfiguration* configuration = manager ? manager->GetLotConfiguration(id) : nullptr) configuration->GetName(name);
            rows.emplace_back(id, name);
        }
        return RunPickDialog(kLotPickWindowId, "Lot Plop", 600, 0x1e0, current, rows);
    }
    // DoUserBuildingTypePick: the building types with their exemplar names (simulator vslot 0x94 GetExemplarName).
    std::uint32_t PickBuildingType(std::uint32_t current, const std::vector<std::uint32_t>& types) override {
        std::vector<std::pair<std::uint32_t, cRZString>> rows;
        for (std::uint32_t type : types) rows.emplace_back(type, cRZString(NativeBuildingExemplarName(type)));
        return RunPickDialog(kBuildingPickWindowId, "Building Selection", 0x15e, 0xe6, current, rows);
    }
} g_chooser;

}  // namespace

IPlaceLotChooser* NativePlaceLotChooser() { return &g_chooser; }

IPlaceLotFilter* NativeCreatePlopFilter(bool isReward, std::uint32_t buildingType) {
    auto* filter = new LotFilter(isReward, buildingType);
    filter->AddRef();
    return filter;
}

int NativeLotConfigurationIDsByFilter(std::unordered_set<std::uint32_t>& out, IPlaceLotFilter* filter) {
    cSC4LotConfigurationManager* manager = Manager();
    if (!manager) return 0;
    ManagerFilter adapter(filter);
    return manager->GetLotConfigurationIDsByFilter(out, &adapter);
}

}  // namespace native
