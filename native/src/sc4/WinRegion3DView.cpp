#include "sc4/WinRegion3DView.h"

namespace sc4 {

// ----------------------------------------------------------------------------------------------- region 3d

namespace {
IRegion3DRenderer* g_renderer = nullptr;
}
IRegion3DRenderer* WinRegion3DRendererService() { return g_renderer; }
void SetWinRegion3DRendererService(IRegion3DRenderer* renderer) { g_renderer = renderer; }

cSC4WinRegion3DView::~cSC4WinRegion3DView() {
    if (renderer_) renderer_->Release();
}

bool cSC4WinRegion3DView::Init() {
    IRegion3DRenderer* service = g_renderer;
    IRegion3DRenderer* old = renderer_;
    if (old != service) {
        if (service) service->AddRef();
        renderer_ = service;
        if (old) old->Release();
    }
    return cGZWin::Init();
}

bool cSC4WinRegion3DView::Shutdown() {
    if (IRegion3DRenderer* r = renderer_) {
        renderer_ = nullptr;
        r->Release();
    }
    return cGZWin::Shutdown();
}

bool cSC4WinRegion3DView::GZPaint() {
    auto* context = static_cast<gz::cIGZDrawContext*>(drawContext_);
    context->Suspend();                // vslot 0x150
    if (renderer_) renderer_->DrawRegion3D();   // renderer vslot 0xa8 (the port's region screen has no renderer: never shown)
    context->Resume();                 // vslot 0x158
    return true;
}

}  // namespace sc4
