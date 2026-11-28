#include "sc4/ViewInputControlGameOfLife.h"

namespace sc4 {
namespace {
IGameOfLifeHost* g_host = nullptr;

constexpr float kCellColorRGBA[4] = {0.0f, 0.8f, 0.2f, 0.7f};   // _kCellColorRGBA (i386 0x00848780)
constexpr std::uint32_t kTipStringGroup = 0x6a231eaa, kTipStringInstance = 0x4a56b5fb;
constexpr std::uint32_t kTickFlags = 0xff;
constexpr std::uint32_t kCursorTextId = 0xa9c87d93;
// OnKeyDown's keys (virtual key codes)
constexpr std::uint32_t kKeyClear = 0x43, kKeyDelete = 0x2e, kKeyBackspace = 8, kKeyRandomize = 0x52;
}  // namespace

IGameOfLifeHost* GameOfLifeHost() { return g_host; }
void SetGameOfLifeHost(IGameOfLifeHost* host) { g_host = host; }

cSC4ViewInputControlGameOfLife::cSC4ViewInputControlGameOfLife() {
    id_ = kGameOfLifeToolId;
    cursorId_ = 0;
}

cSC4ViewInputControlGameOfLife::~cSC4ViewInputControlGameOfLife() { simulator_.Shutdown(); }

// The original answers its message-target id with the control itself and everything else through the base.
bool cSC4ViewInputControlGameOfLife::QueryInterface(std::uint32_t iid, void** out) {
    if (iid == kGameOfLifeMessageTargetId) {
        *out = static_cast<cIGZMessageTarget2*>(this);
        AddRef();
        return true;
    }
    return cSC4ViewInputControl::QueryInterface(iid, out);
}
std::uint32_t cSC4ViewInputControlGameOfLife::AddRef() { return cSC4ViewInputControl::AddRef(); }
std::uint32_t cSC4ViewInputControlGameOfLife::Release() { return cSC4ViewInputControl::Release(); }

// The animation tick: one step.
bool cSC4ViewInputControlGameOfLife::DoMessage(cIGZMessage2*) {
    Update();
    return true;
}

void cSC4ViewInputControlGameOfLife::Update() {
    if (markedCellView_) markedCellView_->ClearMarkedCells();
    simulator_.DoNextIteration();
}

void cSC4ViewInputControlGameOfLife::StaticCellOnFunction(int x, int z, void* context) {
    auto* self = static_cast<cSC4ViewInputControlGameOfLife*>(context);
    if (self->markedCellView_) self->markedCellView_->AddMarkedCell(x, z);
}

bool cSC4ViewInputControlGameOfLife::Init() {
    if (initialized_) return true;
    cSC4ViewInputControl::Init();
    if (!g_host) return true;
    g_host->AddTickTarget(static_cast<cIGZMessageTarget2*>(this), kTickFlags);
    if (!terrainHeld_) {
        terrainHeld_ = true;
        cellSize_ = g_host->TerrainCellWidth();
        inverseCellSize_ = 1.0f / cellSize_;
    }
    if (!markedCellView_) {
        markedCellView_ = g_host->CreateMarkedCells();
        if (markedCellView_) {
            markedCellView_->Init();
            markedCellView_->SetShouldIgnoreDepthBuffer(true);
            markedCellView_->SetCellSize(cellSize_, cellSize_);
            markedCellView_->SetShouldUseWaterAltitude(true);
            markedCellView_->SetCellColor(kCellColorRGBA);
            g_host->AddMarkedCellsView(markedCellView_);
        }
        g_host->SetAutomaticCellCursorUpdate(false);
    }
    simulator_.dragMode = 0;
    simulator_.Init(g_host->TerrainCellCountX(), g_host->TerrainCellCountZ(), true);
    simulator_.cellOn = &StaticCellOnFunction;
    simulator_.cellOff = nullptr;
    simulator_.context = this;
    RefreshMarkedCellView();
    g_host->LoadString(kTipStringGroup, kTipStringInstance, tipText_);
    return true;
}

bool cSC4ViewInputControlGameOfLife::Shutdown() {
    if (!initialized_) return true;
    if (g_host) {
        g_host->ClearCursorText(kCursorTextId);
        if (markedCellView_) {
            g_host->RemoveMarkedCellsView(markedCellView_);
            markedCellView_->Shutdown();
            g_host->ReleaseMarkedCells(markedCellView_);
            markedCellView_ = nullptr;
        }
    }
    simulator_.cellOn = nullptr;
    simulator_.cellOff = nullptr;
    simulator_.context = nullptr;
    simulator_.Shutdown();
    terrainHeld_ = false;
    if (g_host) g_host->RemoveTickTarget(static_cast<cIGZMessageTarget2*>(this), kTickFlags);
    return cSC4ViewInputControl::Shutdown();
}

void cSC4ViewInputControlGameOfLife::RefreshMarkedCellView() {
    markedCells_.clear();
    const std::uint8_t* cell = simulator_.cells;
    for (std::uint32_t z = 0; z < simulator_.height; ++z)
        for (std::uint32_t x = 0; x < simulator_.width; ++x, ++cell)
            if (*cell != 0) markedCells_.push_back({static_cast<std::int32_t>(x), static_cast<std::int32_t>(z)});
    if (markedCellView_) markedCellView_->SetMarkedCells(markedCells_);
}

bool cSC4ViewInputControlGameOfLife::OnKeyDown(std::uint32_t key, std::uint32_t modifiers) {
    if (key == kKeyClear || key == kKeyDelete || key == kKeyBackspace) {
        simulator_.ClearCells();
        if (markedCellView_) markedCellView_->ClearMarkedCells();
        return true;
    }
    if (key == kKeyRandomize) {
        simulator_.RandomizeCells();
        RefreshMarkedCellView();
        return true;
    }
    return !IsKeyToBePassed(key, modifiers);
}

bool cSC4ViewInputControlGameOfLife::OnKeyUp(std::uint32_t key, std::uint32_t modifiers) { return !IsKeyToBePassed(key, modifiers); }

void cSC4ViewInputControlGameOfLife::Paint(int cellX, int cellZ) {
    lastZ_ = cellZ;
    lastX_ = cellX;
    const int index = cellX + cellZ * static_cast<int>(simulator_.width);
    std::uint8_t& current = simulator_.cells[index];
    std::uint8_t& previous = simulator_.previous[index];
    if (simulator_.dragMode == 0) {
        current = 1;
        if (previous == 0) previous = 2;
    } else if (simulator_.dragMode == 1) {
        current = 0;
        if (previous != 0) previous = 0;
    }
    RefreshMarkedCellView();
}

// A press on a live cell erases (drag mode 1), on a dead one draws (0).
bool cSC4ViewInputControlGameOfLife::OnMouseDownL(int x, int y, std::uint32_t) {
    float position[3] = {0.0f, 0.0f, 0.0f};
    if (!g_host || !g_host->PickTerrain(x, y, position, false)) return true;
    SetCapture();
    const int cellX = static_cast<int>(inverseCellSize_ * position[0]);
    const int cellZ = static_cast<int>(inverseCellSize_ * position[2]);
    simulator_.dragMode = simulator_.cells[cellX + cellZ * static_cast<int>(simulator_.width)] != 0 ? 1 : 0;
    Paint(cellX, cellZ);
    return true;
}

bool cSC4ViewInputControlGameOfLife::OnMouseMove(int x, int y, std::uint32_t) {
    if (!AmCapturing()) return true;
    float position[3] = {0.0f, 0.0f, 0.0f};
    if (!g_host || !g_host->PickTerrain(x, y, position, true)) return true;
    const int cellX = static_cast<int>(inverseCellSize_ * position[0]);
    const int cellZ = static_cast<int>(inverseCellSize_ * position[2]);
    if (cellX != lastX_ || cellZ != lastZ_) Paint(cellX, cellZ);
    return true;
}

bool cSC4ViewInputControlGameOfLife::OnMouseUpL(int, int, std::uint32_t) {
    if (AmCapturing()) ReleaseCapture();
    return true;
}

}  // namespace sc4
