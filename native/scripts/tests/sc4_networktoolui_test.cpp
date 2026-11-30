// cSC4NetworkToolUI::DoWinProcMessage (Windows 0x00647000): commands are handled only from the button and slider senders.
#include <cstdio>

#include "gz/WinInterfaces.h"
#include "sc4/NetworkToolUI.h"
#include "sc4/ResourceAsFile.h"
#include "sc4/ServiceLocator.h"

// The link set's resource seams (the bridge type loader), unused here.
namespace SL {
cIGZPersistResourceManager* spRM = nullptr;
}
namespace sc4 {
bool SC4GetResourceAsFile(const cGZPersistResourceKey&, cIGZFile** out, bool) {
    *out = nullptr;
    return false;
}
}  // namespace sc4

// A tool whose dragged cells the test sets.
struct DragTool final : sc4::cSC4NetworkTool {
    DragTool() : sc4::cSC4NetworkTool(0) {}
    std::vector<sc4::SC4PointU> dragged;
    void GetDraggedCells(std::vector<sc4::SC4PointU>& out) override { out = dragged; }
};

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

int main() {
    sc4::cSC4NetworkToolUI ui;
    cGZMessage message;
    message.type = kGZMsgKeyDown;
    CHECK(!ui.DoWinProcMessage(nullptr, message));
    message.type = kGZMsgCommand;
    message.param1 = 0x12345678;                      // another sender's command
    CHECK(!ui.DoWinProcMessage(nullptr, message));
    message.param1 = 0x887113a3;                      // the bridge chooser's sliders, no chooser open
    message.param2 = 0x3000;
    CHECK(ui.DoWinProcMessage(nullptr, message));
    {
        // LastDragDirection (Windows 0x00645be0): the octant of the last dragged cell against the cell two before it
        // (0 = -z, clockwise in eighths); fewer than three cells, or no movement between those two, answer -1.
        auto* tool = new DragTool();
        tool->AddRef();
        sc4::cSC4NetworkToolUI dragUi;
        dragUi.Init(tool, 0);
        tool->dragged = {{5, 5}, {6, 5}};
        CHECK(dragUi.LastDragDirection() == -1);
        tool->dragged = {{5, 5}, {6, 5}, {7, 5}};          // +x
        CHECK(dragUi.LastDragDirection() == 2);
        tool->dragged = {{5, 5}, {5, 6}, {6, 6}};          // a corner: (+1, +1) over the last two steps, not the last +x step
        CHECK(dragUi.LastDragDirection() == 3);
        tool->dragged = {{5, 5}, {5, 4}, {5, 3}};          // -z
        CHECK(dragUi.LastDragDirection() == 0);
        tool->dragged = {{5, 5}, {6, 5}, {5, 5}};          // back where it was two cells ago
        CHECK(dragUi.LastDragDirection() == -1);
        dragUi.Shutdown();
        tool->Release();
    }
    std::printf(failures ? "sc4_networktoolui FAILED\n" : "sc4_networktoolui ok\n");
    return failures != 0;
}
