// cSTEChangeTerrainUI (Mac i386 0x004d49d8..0x004d4c6c, 0xc bytes): the god-mode "change terrain type" dialog that
// cSC4View3DWin::ChangeTerrainType runs (global terrain tool 0). The object is the dialog window's message filter: its OK
// button (id 0xb) ends the modal loop with 0xb. The dialog is UI script {0, 0x96a006b0, 0x69189a5f} under the app window,
// window id 0x10000001; its option group 0x10 starts at the terrain type's option and, after OK, option 1 answers type 0.
#pragma once
#include <cstdint>

#include "gz/WinInterfaces.h"

namespace sc4 {

constexpr std::uint32_t kChangeTerrainScript = 0x69189a5f;
constexpr std::uint32_t kChangeTerrainWindowId = 0x10000001;
constexpr std::uint32_t kChangeTerrainOptionGroupId = 0x10;
constexpr std::uint32_t kChangeTerrainOkButtonId = 0xb;
constexpr std::uint32_t kGZIID_cSTEChangeTerrainUI = 0xc6ae7085;   // what QueryInterface answers besides 1

// _kChangeTerrainWinTerrainTypeOptionIds (i386 0x008502c0): the option of each terrain type. The table has one entry; the
// original indexes it with the type unchecked (the words after it are zero).
constexpr std::uint32_t kChangeTerrainWinTerrainTypeOptionIds[1] = {1};
std::uint32_t ChangeTerrainOptionForType(int type);

class cSTEChangeTerrainUI final : public cIGZWinMessageFilter {
public:
    bool QueryInterface(std::uint32_t iid, void** out) override;                  // @ 0x004d4a7c
    std::uint32_t AddRef() override { return ++refCount_; }                        // @ 0x004d49d8
    std::uint32_t Release() override;                                              // @ 0x004d4c6c
    // The OK button of the dialog window ends its modal loop with the button id.
    bool DoMessage(cIGZWin* window, cGZMessage& message) override;                 // @ 0x004d4a12
    // Runs the dialog for `type`; true when the player pressed OK (`type` then holds the chosen type).
    bool DoDialog(int& type);                                                      // @ 0x004d4ab4
    int Type() const { return type_; }

private:
    int type_ = 0;                  // +4
    std::uint32_t refCount_ = 0;    // +8
};

}  // namespace sc4
