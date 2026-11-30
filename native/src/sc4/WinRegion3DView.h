// cSC4WinRegion3DView (Mac 0x10023d4d2..0x10023d5d8; Windows init 0x007ab520, paint 0x007ab590, vtable 0x00ab8f50): the region
// screen's backdrop window that paints the region renderer (SL::spRenderer) between the draw context's Suspend and Resume.
// The region screen creates it hidden and nothing shows it (Windows 0x007b1ac1), so retail never draws the region effects.
#pragma once
#include "gz/DrawContext.h"
#include "gz/Win.h"

namespace sc4 {

// The renderer service (SL::spRenderer): slot 0xa8 draws the region.
class IRegion3DRenderer : public cIGZUnknown {
public:
    virtual void DrawRegion3D() = 0;   // vslot 0xa8
};
// Stands for the global SL::spRenderer read by cSC4WinRegion3DView::Init.
IRegion3DRenderer* WinRegion3DRendererService();
void SetWinRegion3DRendererService(IRegion3DRenderer* renderer);

class cSC4WinRegion3DView : public cGZWin {
public:
    explicit cSC4WinRegion3DView(cIGZWinMgr* mgr) : cGZWin(mgr) {}
    ~cSC4WinRegion3DView() override;       // @ 0x10023d5d8 (+ 0x10023d5a0 / 0x10023d5aa)

    bool Init() override;       // @ 0x10023d4d2
    bool Shutdown() override;   // @ 0x10023d52a
    bool GZPaint() override;    // @ 0x10023d55e

private:
    IRegion3DRenderer* renderer_ = nullptr;   // +0x150
};

}  // namespace sc4
