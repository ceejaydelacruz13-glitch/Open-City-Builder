#include "app/NativeGraphics.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "gz/DrawContextRenderToBuffer.h"

namespace native {

namespace {

// The recovered hardware engine with its hardware half attached. The original is one object (the SimGL class derives from the
// engine); the port keeps them as two and ties them here. Points and lines it answers Tesselate for are tesselated by the
// draw context (cGZDrawContext::TesselateDrawPoint / TesselateLine).
class HardwareEngine final : public cGZDrawContextRenderToHardware {
public:
    explicit HardwareEngine(ISimGLDrawServices* services) : simgl_(this, services) { SetHardwareRenderHost(&simgl_); }

private:
    cGZDrawContextRenderToSimGL simgl_;
};

// The software engine for private buffers: every non-antialiased primitive it answers Rasterize for is turned into spans by the
// draw context (cGZDrawContext::Rasterize*) and comes back through DrawPreclippedSpanList.
class SoftwareEngine final : public gz::cIGZDrawEngine {
public:
    explicit SoftwareEngine(cGZDrawContextRenderToBuffer* inner) : inner_(inner) {}
    ~SoftwareEngine() { inner_->Release(); }
    bool QueryInterface(std::uint32_t iid, void** out) override { return inner_->QueryInterface(iid, out); }
    std::uint32_t AddRef() override { return ++refs_; }
    std::uint32_t Release() override { if (--refs_ == 0) { delete this; return 0; } return refs_; }
    bool Init(gz::IDrawTargetBuffer* t) override { return inner_->Init(t); }
    void Shutdown() override { inner_->Shutdown(); }
    void GetCanvasArea(cRZRect& o) override { inner_->GetCanvasArea(o); }
    void SetClipRect(const cRZRect& c) override { inner_->SetClipRect(c); }
    void SetColorTable(int a, int b, const std::uint32_t* c) override { inner_->SetColorTable(a, b, c); }
    void SetAlphaBlend(int b) override { inner_->SetAlphaBlend(b); }
    void SetBltModulate(bool o) override { inner_->SetBltModulate(o); }
    void SetAntialiasing(bool o) override { inner_->SetAntialiasing(o); }
    void SetLineThickness(float t) override { inner_->SetLineThickness(t); }
    void SetGradientTransform(const float (*m)[4], float a, float b) override { inner_->SetGradientTransform(m, a, b); }
    bool SetBltSource(cIGZUnknown* s, float x, float y, float sx, float sy, cRZRect& c) override { return inner_->SetBltSource(s, x, y, sx, sy, c); }
    void ClearBltTiling() override { inner_->ClearBltTiling(); }
    void SetBltTiling(const cRZRect& t) override { inner_->SetBltTiling(t); }
    void Flush() override { inner_->Flush(); }
    void Suspend() override { inner_->Suspend(); }
    void Resume() override { inner_->Resume(); }
    bool LockTarget(gz::cGZBufferSurfaceDesc& d, bool w) override { return inner_->LockTarget(d, w); }
    void UnlockTarget() override { inner_->UnlockTarget(); }
    void DrawPreclippedSpanList(const std::uint32_t* s, int c) override { inner_->DrawPreclippedSpanList(s, c); }

    gz::eEngineDrawResult Draw(gz::eDrawingOp op, const float* p, int count) override { return inner_->Draw(op, p, count); }

private:
    cGZDrawContextRenderToBuffer* inner_;
    std::uint32_t refs_ = 1;
};

// The screen buffer's pixels (its context asks for the engine lazily, when it first needs a target, so the choice is made by
// the target rather than by when the request arrives).
gz::IDrawTargetBuffer* g_screenTarget = nullptr;
std::vector<Buffer*> g_buffers;

}  // namespace

const std::vector<Buffer*>& Buffer::All() { return g_buffers; }

Buffer::Buffer(int width, int height, bool onScreen) : onScreen_(onScreen) {
    g_buffers.push_back(this);
    buffer_ = new cGZBuffer();
    buffer_->AddRef();   // this object's own reference (the draw-context wrappers hold theirs)
    if (onScreen) g_screenTarget = buffer_;
    // The screen is only a size and a colour space (the driver holds the pixels). A private buffer is shown by uploading it as a
    // texture, and cGZBufferSimGLCache only knows the formats the shipped game used: ARGB8888 for 32-bit, 16-bit otherwise.
    buffer_->Init(std::uint32_t(width), std::uint32_t(height), cGZBufferColorType{onScreen ? kBufferColorXRGB8888 : kBufferColorARGB8888, 32});
    buffer_->Fill(0, nullptr);
    context_ = new gz::cGZDrawContext();
    context_->AddRef();
    context_->SetTarget(buffer_);   // asks the draw-context host for the engine
    asBuffer_ = new gz::cGZDrawContextAsBuffer();
    asBuffer_->AddRef();
    asBuffer_->Init(context_, buffer_);
}

Buffer::~Buffer() {
    g_buffers.erase(std::remove(g_buffers.begin(), g_buffers.end(), this), g_buffers.end());
    if (asBuffer_) asBuffer_->Release();
    if (context_) context_->Release();
    if (buffer_) buffer_->Release();
}

// On the screen a fill is a context operation (it reaches the driver); in a private buffer it writes pixels.
bool Buffer::Fill(std::uint32_t color, const cRZRect& rect) {
    return onScreen_ ? asBuffer_->Fill(color, rect, nullptr) : buffer_->Fill(color, rect, nullptr);
}

bool Buffer::Blt(IWinBuffer* source, const cRZRect& sourceRect, const cRZRect& destRect) {
    cGZBuffer* from = static_cast<Buffer*>(source)->buffer_;
    return onScreen_ ? asBuffer_->Blt(from, sourceRect, destRect, nullptr) : buffer_->Blt(from, sourceRect, destRect, nullptr);
}

Graphics::Graphics(gd::cIGZGDriver* driver, int width, int height) : driver_(driver), services_(driver) {
    SetWinGraphics(this);
    gz::SetDrawContextHost(this);
    SetBufferHost(this);
    primary_.reset(new Buffer(width, height, true));   // the screen: its context gets the hardware engine
}
Graphics::~Graphics() = default;

gz::cIGZDrawEngine* Graphics::CreateEngine(gz::IDrawTargetBuffer* target) {
    if (target == g_screenTarget) {
        auto* engine = new HardwareEngine(&services_);
        engine->AddRef();
        engine->Init(target);
        return engine;   // one counted reference, as the context expects
    }
    auto* inner = new cGZDrawContextRenderToBuffer();
    inner->AddRef();
    inner->Init(target);
    return new SoftwareEngine(inner);
}

}  // namespace native
