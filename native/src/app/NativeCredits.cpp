// The credits dialog's text and opener, as the Windows build does them.
#include "app/NativeCredits.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#include "app/NativeWinMgr.h"
#include "gz/GZCOM.h"
#include "gz/GZCOMDirector.h"
#include "gz/WinHTML.h"
#include "rz/cRZString.h"
#include "sc4/DialogWinProcs.h"
#include "sc4/SLString.h"

namespace native {
namespace {
using namespace sc4;

constexpr std::uint32_t kCreditsTextPlaceholderId = 0x0a5d0e13;
constexpr std::uint32_t kCreditsTextGroup = 0x8a4924f3, kCreditsTextInstance = 0x4a5d648f;
constexpr std::uint32_t kCreditsTextSizes[7] = {8, 10, 12, 16, 19, 24, 48};   // Windows 0x00ab4ad0

// cSC4CreditsWinProc::InitDialog, Windows 0x0076a120: the script's placeholder child 0x0a5d0e13 gives way to an HTML
// view (clsid 0xaa12e5f5) in the same place that shows the credits text (string 0x8a4924f3 / 0x4a5d648f, tokens
// converted): the text goes into the placeholder's caption and from there into the view's document.
struct CreditsView final : ICreditsView {
    bool Build(cIGZWin* creditsWindow, cIGZUnknown*& htmlView) override {
        if (!creditsWindow || htmlView) return false;
        cIGZWin* placeholder = creditsWindow->GetChildWindowFromIDRecursive(kCreditsTextPlaceholderId);
        if (!placeholder) return false;
        cIGZWin* parent = placeholder->GetParentWin();
        if (!parent) return false;
        void* out = nullptr;
        if (!GZCOM() || !GZCOM()->CreateInstance(gzcom::kCLSID_cGZWinHTML, kGZIID_cIGZWinHTML, &out) || !out) return false;
        auto* html = static_cast<cIGZWinHTML*>(out);
        htmlView = html;
        cRZRect area;
        placeholder->GetArea(area);
        placeholder->SetCaption(cSLString(kCreditsTextGroup, kCreditsTextInstance, true));
        const cRZString text(placeholder->GetCaption());
        html->SetTextSizeTable(kCreditsTextSizes);
        cIGZWin* view = html->AsIGZWin();
        view->SetArea(area);
        view->SetFillColor(200, 220, 220);
        html->ClearFlag(0x40);
        html->ClearFlag(4);
        html->SetFlag(8);
        parent->ChildAdd(view);
        html->SetDocument(std::string(text.ToChar()), cRZString());
        parent->ChildDelete(placeholder);
        if (std::getenv("SC4_DEBUG")) std::printf("credits: text view %u chars\n", static_cast<unsigned>(text.Strlen()));
        return true;
    }
};

}  // namespace

// Windows 0x0076b3a1..0x0076b401: the focused window is remembered, a new cSC4CreditsWinProc runs modally, and the focus
// returns to that window when it still exists.
void ShowCreditsDialog() {
    cIGZWinMgr* manager = static_cast<cIGZWinMgr*>(ActiveWinMgr());
    if (!manager) return;
    static CreditsView view;
    SetCreditsView(&view);
    cIGZWin* focus = manager->GZGetFocus();
    auto* proc = new cSC4CreditsWinProc();
    proc->AddRef();
    if (proc->ShowDialog(cSC4CreditsWinProc::kStandard)) proc->DoModalWin();   // DoModalWin needs the window ShowDialog built
    if (manager->IsWindowValid(focus)) manager->GZSetFocus(focus);
    proc->Release();
}

}  // namespace native
