// The edge reconcile dialogs (i386 0x004d4c9a..0x004d5330): cSTEEdgeReconcileInformNoMismatch (script 0x0a4d0c43, "the edges
// match"), cSTEEdgeReconcileInformMismatch (0x8a4d0a17, "fix the edges?", with the box 0x6a4d345b that keeps the check at load
// on: preference +0x4ec) and cSTEEdgeReconcileInformDamage (0xca4d0b22, "this changes the cells shown, go on?"). Each is the
// script window 0x6a4d0a59 of group 0x96a006b0 under the app window, run as a popup; its buttons 0x6a4d0a6b (yes / OK) and
// 0x6a4d0a71 (no) end it, and DoDialog answers whether yes was pressed.
#pragma once
#include <cstdint>

#include "sc4/DialogWinProcs.h"

namespace sc4 {

enum class EdgeReconcileDialog { kNoMismatch = 0, kMismatch = 1, kDamage = 2 };

class cSTEEdgeReconcileDialog final : public cSC4DialogWinProcBase {
public:
    static constexpr std::uint32_t kWindowId = 0x6a4d0a59, kYes = 0x6a4d0a6b, kNo = 0x6a4d0a71, kCheckEdgesBox = 0x6a4d345b;
    static constexpr std::size_t kPreferenceCheckEdges = 0x4ec;   // SL::spPreferences +0x4ec (the game preferences' box 0x4a7f19f4)

    explicit cSTEEdgeReconcileDialog(EdgeReconcileDialog kind);
    // DoDialog (NoMismatch 0x004d5330, Mismatch 0x004d512a, Damage 0x004d4f3a). `preferences` is the blob the mismatch box
    // writes (+0x4ec = the box unticked ^ 1); `savePreferences` runs when it changed (cISC4App vslot 0x44).
    bool DoDialog(cIGZWin* appWindow, std::uint8_t* preferences, void (*savePreferences)());
    bool GZOnButtonActivate(std::uint32_t id) override;   // DoMessage 0x004d4d0a: window 0x6a4d0a59, a button click

private:
    EdgeReconcileDialog kind_;
    bool boxSeen_ = false, boxChecked_ = false;
};

}  // namespace sc4
