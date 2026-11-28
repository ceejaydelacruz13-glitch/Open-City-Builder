#include "sc4/ViewInputControlTollBooth.h"

#include "gz/cGZPersistResourceKey.h"
#include "sc4/LotConfiguration.h"

namespace sc4 {
namespace {
ITollBoothHost* g_host = nullptr;

constexpr std::uint32_t kTollNetworkMask = 0x144d;      // FindNetworkOccupant's network types
constexpr std::uint32_t kNetworkTypeMask = 0x1f4f;      // the network flag bits that name a network type
constexpr std::uint32_t kBoothOnPieceTypes = 0x409;     // road, street, one-way road (types 0, 3, 10)
constexpr std::uint32_t kBoothBesideTypes = 0x1044;     // highway, avenue, ground highway (types 2, 6, 12)
constexpr float kBesideOffset = 8.0f;                   // half a cell (i386 0x00a706a8)
// The toll booth lot configuration of each network type (_kLotConfigForNetworkType, i386 0x0084f560).
constexpr std::uint32_t kLotConfigForNetworkType[13] = {0xebf9a440, 0, 0x8bf9b356, 0x2bf9b3a8, 0, 0, 0xabf9a45c,
                                                        0, 0, 0, 0x4bf9b3e1, 0, 0x2bf9b222};
constexpr std::uint32_t kPropPreviewFlag = 0x10;
constexpr std::uint32_t kPreviewPropertyA = 0x029244db, kPreviewPropertyB = 0x29f013e6;   // set true on the preview prop
}  // namespace

ITollBoothHost* TollBoothHost() { return g_host; }
void SetTollBoothHost(ITollBoothHost* host) { g_host = host; }

cSC4ViewInputControlTollBooth::cSC4ViewInputControlTollBooth() = default;

cSC4ViewInputControlTollBooth::~cSC4ViewInputControlTollBooth() {
    if (effect_) effect_->Release();
    if (prop_) prop_->Release();
}

bool cSC4ViewInputControlTollBooth::Init() {
    if (initialized_) return true;
    id_ = kTollBoothToolId;
    cursorId_ = kTollBoothCursorId;
    cSC4ViewInputControl::Init();
    state_ = kTollOnPiece;
    return true;
}

// The effect stops and goes; the preview prop is left (the original keeps its reference until the tool is destroyed).
bool cSC4ViewInputControlTollBooth::Shutdown() {
    if (!initialized_) return true;
    if (effect_) {
        effect_->Stop(0);
        effect_->Release();
        effect_ = nullptr;
    }
    return cSC4ViewInputControl::Shutdown();
}

void cSC4ViewInputControlTollBooth::PickLotAndState(int cellX, int cellZ, TollCursorState& state, std::uint32_t& lotConfiguration,
                                                    std::uint32_t& orientation, float position[3]) {
    state = kTollNotOk;
    lotConfiguration = 0;
    orientation = 0;
    if (!g_host) return;
    g_host->CellCenterToPosition(cellX, cellZ, position[0], position[2]);
    ITollBoothNetworkPiece* piece = g_host->FindNetworkOccupant(cellX, cellZ, kTollNetworkMask, true);
    if (!piece) return;
    int type;
    if (piece->IsOfType(0)) type = 0;
    else if (piece->IsOfType(2)) type = 2;
    else if (piece->IsOfType(3)) type = 3;
    else if (piece->IsOfType(6)) type = 6;
    else if (piece->IsOfType(10)) type = 10;
    else if (piece->IsOfType(12)) type = 12;
    else return;
    // only that one network on the piece
    const std::uint32_t flags = piece->GetNetworkFlag() & kNetworkTypeMask;
    if (flags != ((1u << type) & flags)) return;
    // the four sides (one byte each): 1 or 3 in the low bits rejects the piece, 2 is a joined side; bit 2 is the side's
    // direction bit
    std::uint32_t edges = piece->GetEdgeTypesFlag(type);
    bool joined[5] = {}, direction[5] = {};
    int joinedCount = 0;
    for (int side = 1; side <= 4; ++side) {
        const std::uint32_t kind = edges & 3;
        if (kind == 1 || kind == 3) return;
        joined[side] = kind == 2;
        if (kind == 2) ++joinedCount;
        direction[side] = ((edges >> 2) & 1) != 0;
        edges >>= 8;
    }
    if (joinedCount != 2) return;
    const std::uint32_t typeBit = 1u << type;
    if (typeBit & kBoothOnPieceTypes) {
        if (joined[1] && joined[3]) {
            state = kTollOnPiece;
            orientation = 2;
        } else if (joined[2] && joined[4]) {
            state = kTollOnPiece;
            orientation = 1;
        } else {
            return;
        }
    } else if (typeBit & kBoothBesideTypes) {
        if (joined[1] && joined[3]) {
            state = kTollBesidePiece;
            orientation = 2;
            position[2] += direction[2] ? -kBesideOffset : kBesideOffset;
        } else if (joined[2] && joined[4]) {
            state = kTollBesidePiece;
            orientation = 1;
            position[0] += direction[1] ? -kBesideOffset : kBesideOffset;
        } else {
            return;
        }
    } else {
        return;
    }
    lotConfiguration = kLotConfigForNetworkType[type];
}

bool cSC4ViewInputControlTollBooth::OnMouseMove(int x, int y, std::uint32_t) {
    if (!g_host) return true;
    float picked[3] = {0.0f, 0.0f, 0.0f};
    if (!g_host->PickTerrain(x, y, picked)) return true;
    int cellX = 0, cellZ = 0;
    g_host->PositionToCell(picked[0], picked[2], cellX, cellZ);
    g_host->CellCenterToPosition(cellX, cellZ, picked[0], picked[2]);
    float position[3] = {0.0f, 0.0f, 0.0f};
    TollCursorState state = kTollNotOk;
    std::uint32_t lot = 0, orientation = 0;
    PickLotAndState(cellX, cellZ, state, lot, orientation, position);
    position[1] = g_host->TerrainAltitude(position[0], position[2]);

    if (state_ != state) {
        if (effect_) {
            if (effect_->IsStarted()) effect_->Stop(0);
            effect_->Release();
            effect_ = nullptr;
        }
        state_ = state;
        if (state == kTollOnPiece || state == kTollBesidePiece) effect_ = g_host->CreateVisualEffect("building_footprint_ok");
        else if (state == kTollNotOk) effect_ = g_host->CreateVisualEffect("building_footprint_notok");
    }
    if (effect_) {
        if (!effect_->IsStarted()) effect_->Start(0);
        cS3DTransform transform;
        effect_->GetSourceTransform(transform);
        transform.translation[0] = position[0];
        transform.translation[1] = position[1];
        transform.translation[2] = position[2];
        transform.changeCounter = static_cast<std::uint8_t>(transform.changeCounter + 1);
        transform.flags |= 1;
        effect_->SetSourceTransform(transform);
    }

    if (lotConfiguration_ != lot) {
        lotConfiguration_ = lot;
        if (prop_) {
            g_host->RemoveProp(prop_);
            prop_->Release();
            prop_ = nullptr;
        }
        cSC4LotConfiguration* configuration = lot != 0 ? g_host->GetLotConfiguration(lot) : nullptr;
        if (configuration) {
            std::uint32_t sizeX = 0, sizeZ = 0;
            configuration->GetSize(sizeX, sizeZ);
            const cSC4LotConfigurationObject* object = configuration->GetPrimaryBuildingConfigurationObject();
            cGZPersistResourceKey key{};
            if (object && !object->extra.empty() && g_host->BuildingKeyFromType(object->extra[0], key)) {
                // the building's place on the lot, measured from the lot's centre
                const float offset[3] = {object->x - static_cast<float>((sizeX & 0xfffffff) << 3), object->y,
                                         object->z - static_cast<float>((sizeZ & 0xfffffff) << 3)};
                prop_ = g_host->CreateGenericProp(key);
                if (prop_) {
                    prop_->SetFlag(kPropPreviewFlag);
                    prop_->SetBoolProperty(kPreviewPropertyA, true);
                    prop_->SetBoolProperty(kPreviewPropertyB, true);
                    prop_->SetPosition(offset);
                }
            }
        }
    }
    if (prop_) {
        prop_->SetPosition(position);
        prop_->SetOrientation(static_cast<int>(orientation));
    }
    return true;
}

}  // namespace sc4
