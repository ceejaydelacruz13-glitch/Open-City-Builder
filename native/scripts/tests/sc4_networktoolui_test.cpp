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
    std::printf(failures ? "sc4_networktoolui FAILED\n" : "sc4_networktoolui ok\n");
    return failures != 0;
}
