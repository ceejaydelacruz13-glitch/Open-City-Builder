#include "sc4/STEChangeTerrainUI.h"

#include <cstdio>
#include <cstdlib>

#include "gz/RZServices.h"
#include "gz/WinGen.h"
#include "gz/WinOptGrp.h"
#include "sc4/DialogWinProcs.h"
#include "sc4/ServiceLocator.h"
#include "sc4/WinLocationSaver.h"
#include "sc4/WinSC4App.h"

namespace sc4 {
namespace {
constexpr std::uint32_t kButtonSender = 0x287259f6;
bool Trace() { static const bool on = std::getenv("SC4_DEBUG") != nullptr; return on; }
}  // namespace

std::uint32_t ChangeTerrainOptionForType(int type) {
    constexpr int count = static_cast<int>(sizeof kChangeTerrainWinTerrainTypeOptionIds / sizeof kChangeTerrainWinTerrainTypeOptionIds[0]);
    return type >= 0 && type < count ? kChangeTerrainWinTerrainTypeOptionIds[type] : 0;
}

bool cSTEChangeTerrainUI::QueryInterface(std::uint32_t iid, void** out) {
    if (iid != 1 && iid != kGZIID_cSTEChangeTerrainUI) return false;
    *out = this;
    AddRef();
    return true;
}

std::uint32_t cSTEChangeTerrainUI::Release() {
    if (refCount_ < 2) {
        delete this;
        return 0;
    }
    return --refCount_;
}

// Every button command of the dialog window is taken; OK (0xb) also ends the modal loop (RZ::WM() vslot 0x24 GZWinMsgPost(0xf,
// window, 0xb)).
bool cSTEChangeTerrainUI::DoMessage(cIGZWin* window, cGZMessage& message) {
    if (window->GetID() != kChangeTerrainWindowId || message.type != kGZMsgCommand || message.param1 != kButtonSender) return false;
    if (static_cast<std::uint32_t>(message.param2) == kChangeTerrainOkButtonId)
        if (cIGZWinMgr* windows = RZ::WM()) windows->EndDialog(0xf, window, static_cast<std::int32_t>(kChangeTerrainOkButtonId));
    return true;
}

bool cSTEChangeTerrainUI::DoDialog(int& type) {
    // SL::spWinSC4AppWin: the app window under the window manager's root
    cIGZWinMgr* root = RZ::WM();
    cIGZWin* parent = root && root->GetMainWindow() ? root->GetMainWindow()->GetChildWindowFromID(kWinSC4AppId) : nullptr;
    if (!parent) return false;
    type_ = type;
    cIGZWin* window = SC4CreateWindowFromScript(cGZPersistResourceKey{0, kUIScriptGroup, kChangeTerrainScript}, parent, kChangeTerrainWindowId);
    if (!window) {
        if (Trace()) std::printf("change terrain: no dialog window\n");
        return false;
    }
    window->AddMessageFilter(this);                                       // window vslot 0x1d0
    gz::cIGZWinGen* frame = nullptr;
    if (window->QueryInterface(gz::kGZIID_cIGZWinGen, reinterpret_cast<void**>(&frame)) && frame) {
        frame->SetWinProc(nullptr);
        frame->Release();
    }
    gz::cIGZWinOptGrp* options = nullptr;
    if (window->GetChildAs(kChangeTerrainOptionGroupId, gz::kGZIID_cIGZWinOptGrp, reinterpret_cast<void**>(&options)) && options) {
        options->SetValue(ChangeTerrainOptionForType(type_));
        options->Release();
    }
    cIGZWinMgr* windows = RZ::WM();
    auto* saver = static_cast<cSLWinLocationSaver*>(SL::spWinLocationSaver);
    if (saver) saver->RestoreWindowLocation(window, true);
    const int result = windows ? windows->RunPopup(window) : 0;          // WM vslot 0xa4 DoModalWin
    if (saver) saver->SaveWindowLocation(window);
    const bool ok = result == static_cast<std::int32_t>(kChangeTerrainOkButtonId);
    if (ok) {
        options = nullptr;
        if (window->GetChildAs(kChangeTerrainOptionGroupId, gz::kGZIID_cIGZWinOptGrp, reinterpret_cast<void**>(&options)) && options) {
            if (options->GetValue() == 1) type_ = 0;
            options->Release();
        }
        type = type_;
    }
    if (Trace()) std::printf("change terrain: dialog result %d, terrain type %d\n", result, type);
    if (windows) windows->DestroyWindow(window);                         // WM vslot 0x5c
    window->Release();
    return ok;
}

}  // namespace sc4
