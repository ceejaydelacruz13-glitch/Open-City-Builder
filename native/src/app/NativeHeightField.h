// The load-height-field dialog's game host and runs (app/NativeHeightField.cpp).
#pragma once

class cRZString;
class cSC4App;

namespace native {
// The dialog's host (file browser, gutters, filter title) and the app's establish-city hook for it.
void InstallLoadHeightFieldHost(cSC4App* app);
// cSC4WinRegionScreen::MakeWholeRegion's run of the dialog: the chosen file, false when none.
bool RunLoadHeightFieldDialog(cRZString& path);
}  // namespace native
