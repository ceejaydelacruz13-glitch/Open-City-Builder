#include "gz/DrawContext.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include "rz/SpanList.h"


namespace gz {

static IDrawContextHost* g_host = nullptr;
IDrawContextHost* DrawContextHost() { return g_host; }
void SetDrawContextHost(IDrawContextHost* host) { g_host = host; }

namespace {
bool Overlaps(const cRZRect& a, const cRZRect& b) {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}
cRZRect Intersect(const cRZRect& a, const cRZRect& b) {
    return {std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom)};
}
bool NonEmpty(const cRZRect& r) { return r.left < r.right && r.top < r.bottom; }
}  // namespace

cGZDrawContext::cGZDrawContext() = default;

cGZDrawContext::~cGZDrawContext() {
    if (engine_) engine_->Shutdown();
}

bool cGZDrawContext::QueryInterface(std::uint32_t iid, void** out) {
    if (iid != kGZIID_cIGZUnknown && iid != kGZIID_cIGZDrawContext) return false;
    *out = this;
    AddRef();
    return true;
}

std::uint32_t cGZDrawContext::Release() {
    if (--refCount_ == 0) {
        delete this;
        return 0;
    }
    return refCount_;
}

void cGZDrawContext::PushTransform() { transforms_.push_back({originX_, originY_, clip_}); }

void cGZDrawContext::PopTransform() {
    if (transforms_.empty()) return;
    const cTransform& saved = transforms_.back();
    originX_ = saved.x;
    originY_ = saved.y;
    clip_ = saved.clip;
    transforms_.pop_back();
    engine_->SetClipRect(clip_);
}

void cGZDrawContext::ClipReset() { clip_ = canvas_; }

// The new clip is the intersection with the (origin-translated) rectangle, or empty when they miss.
void cGZDrawContext::Clip(const cRZRect& rect) {
    const int dx = static_cast<int>(originX_), dy = static_cast<int>(originY_);
    const cRZRect moved{rect.left + dx, rect.top + dy, rect.right + dx, rect.bottom + dy};
    clip_ = Overlaps(moved, clip_) ? Intersect(moved, clip_) : cRZRect{0, 0, 0, 0};
    RecomputeClipRect();
}

void cGZDrawContext::ClipAbsolute(const cRZRect& rect) {
    clip_ = Overlaps(rect, clip_) ? Intersect(rect, clip_) : cRZRect{0, 0, 0, 0};
    engine_->SetClipRect(clip_);
}

void cGZDrawContext::Offset(const cRZPoint& offset) {
    originX_ += static_cast<float>(offset.x);
    originY_ += static_cast<float>(offset.y);
}

void cGZDrawContext::OffsetAbsolute(const cRZPoint& origin) {
    originX_ = static_cast<float>(origin.x);
    originY_ = static_cast<float>(origin.y);
}

void cGZDrawContext::PushState() { states_.push_back({antialias_, bltModulate_, alphaBlend_, lineThickness_, thicknessPixels_}); }

void cGZDrawContext::PopState() {
    if (states_.empty()) return;
    const cState saved = states_.back();
    SetAntialiasing(saved.antialias);
    SetBltModulate(saved.modulate);
    SetAlphaBlend(saved.alphaBlend);
    SetLineThickness(saved.thickness);
    states_.pop_back();
}

// Attaching a target creates a fresh engine for it and pushes the whole state into it.
void cGZDrawContext::SetTarget(IDrawTargetBuffer* target) {
    if (target_ == target) return;
    if (engine_) {
        engine_->Shutdown();
        cIGZDrawEngine* old = engine_;
        engine_ = nullptr;
        old->Release();
    }
    IDrawTargetBuffer* previous = target_;
    if (target_ != target) {
        if (target) target->AddRef();
        target_ = target;
        if (previous) previous->Release();
    }
    if (!target) return;
    clip_ = *target->GetBufferArea();
    originX_ = originY_ = 0.0f;
    engine_ = g_host->CreateEngine(target);
    engine_->Init(target);
    engine_->SetClipRect(clip_);
    engine_->SetColorTable(0, 4, colors_);
    engine_->SetAlphaBlend(alphaBlend_);
    engine_->SetBltModulate(bltModulate_);
    engine_->SetAntialiasing(antialias_);
    engine_->SetLineThickness(lineThickness_);
    cRZRect scratch;
    engine_->SetBltSource(nullptr, 0.0f, 0.0f, 0.0f, 0.0f, scratch);
    engine_->SetGradientTransform(nullptr, 0.0f, 0.0f);
    engine_->GetCanvasArea(canvas_);
    bltActive_ = false;
    tiling_ = false;
    suspendCount_ = 0;
}

void cGZDrawContext::ResetToDefaultState() {
    SetAlphaBlend(0);
    SetBltModulate(false);
    SetAntialiasing(false);
    SetLineThickness(1.0f);
    ClearBlt();
    ClearBltTiling();
    ClearGradient();
}

void cGZDrawContext::SetColor(std::uint32_t index, std::uint32_t rgb) {
    colors_[index] = rgb;
    nativeColors_[index] = target_->ConvertRGBValueToNative((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
    if (engine_) engine_->SetColorTable(0, 4, colors_);
}

void cGZDrawContext::SetAlphaBlend(int blend) {
    if (alphaBlend_ == blend) return;
    alphaBlend_ = blend;
    if (engine_) engine_->SetAlphaBlend(blend);
}

void cGZDrawContext::SetBltModulate(bool on) {
    if (bltModulate_ == on) return;
    bltModulate_ = on;
    if (engine_) engine_->SetBltModulate(on);
}

void cGZDrawContext::SetAntialiasing(bool on) {
    if (antialias_ == on) return;
    antialias_ = on;
    if (engine_) engine_->SetAntialiasing(on);
}

void cGZDrawContext::SetLineThickness(float thickness) {
    if (lineThickness_ == thickness) return;     // NaN never compares equal, so it always goes through
    lineThickness_ = thickness <= 0.0f ? 0.0f : thickness;
    const int pixels = static_cast<int>(lineThickness_ + 0.5f);
    thicknessPixels_ = pixels != 0 ? pixels : 1;
    if (engine_) engine_->SetLineThickness(lineThickness_);
}

void cGZDrawContext::ClearBlt() {
    SetBlt(nullptr, 0.0f, 0.0f, 1.0f, 1.0f);
    bltActive_ = false;
    RecomputeClipRect();
}

void cGZDrawContext::SetBlt(cIGZUnknown* source, float x, float y, float sx, float sy) {
    bltActive_ = engine_->SetBltSource(source, x + originX_, y + originY_, sx, sy, bltClip_);
    RecomputeClipRect();
}

void cGZDrawContext::ClearBltTiling() {
    tiling_ = false;
    engine_->ClearBltTiling();
    RecomputeClipRect();
}

void cGZDrawContext::SetBltTiling(const cRZRect& tile) {
    tiling_ = true;
    engine_->SetBltTiling(tile);
    RecomputeClipRect();
}

// While a blit source is active (and not tiled) the engine's clip is the user clip intersected with the blit's.
void cGZDrawContext::RecomputeClipRect() {
    if (!bltActive_ || tiling_) {
        engine_->SetClipRect(clip_);
        return;
    }
    const cRZRect effective = Overlaps(bltClip_, clip_) ? Intersect(bltClip_, clip_) : cRZRect{0, 0, 0, 0};
    engine_->SetClipRect(effective);
}

void cGZDrawContext::Suspend() {
    ++suspendCount_;
    engine_->Flush();
    engine_->Suspend();
}

void cGZDrawContext::Resume() {
    if (suspendCount_ != 0 && --suspendCount_ == 0) engine_->Resume();
}

void cGZDrawContext::Clear() {
    const float rect[4] = {static_cast<float>(clip_.left), static_cast<float>(clip_.top), static_cast<float>(clip_.right),
                           static_cast<float>(clip_.bottom)};
    DrawNoTransform(eDrawingOp::FillRect, rect, 2);
}

void cGZDrawContext::Point(int x, int y) {
    const float point[2] = {static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f};
    Draw(eDrawingOp::Point, point, 1);
}

void cGZDrawContext::Line(int x0, int y0, int x1, int y1) {
    const float points[4] = {static_cast<float>(x0) + 0.5f, static_cast<float>(y0) + 0.5f, static_cast<float>(x1) + 0.5f,
                             static_cast<float>(y1) + 0.5f};
    Draw(eDrawingOp::Line, points, 2);
}

void cGZDrawContext::Ellipse(int l, int t, int r, int b) {
    // The original asks for op 5 (the *filled* ellipse) here, exactly like FillEllipse.
    const float box[4] = {static_cast<float>(l), static_cast<float>(t), static_cast<float>(r), static_cast<float>(b)};
    Draw(eDrawingOp::FillEllipse, box, 2);
}

void cGZDrawContext::FillEllipse(int l, int t, int r, int b) {
    const float box[4] = {static_cast<float>(l), static_cast<float>(t), static_cast<float>(r), static_cast<float>(b)};
    Draw(eDrawingOp::FillEllipse, box, 2);
}

void cGZDrawContext::Fill(const cRZRect& rect) {
    const float box[4] = {static_cast<float>(rect.left), static_cast<float>(rect.top), static_cast<float>(rect.right),
                          static_cast<float>(rect.bottom)};
    Draw(eDrawingOp::FillRect, box, 2);
}

void cGZDrawContext::Blt(IDrawTargetBuffer* source, const cRZRect& sourceRect, const cRZRect& destRect) {
    const int sw = sourceRect.right - sourceRect.left, sh = sourceRect.bottom - sourceRect.top;
    const int dw = destRect.right - destRect.left, dh = destRect.bottom - destRect.top;
    if (sw == 0 || sourceRect.left > sourceRect.right || sh == 0 || sourceRect.top > sourceRect.bottom) return;
    if (dw == 0 || destRect.left > destRect.right || dh == 0 || destRect.top > destRect.bottom) return;
    SetBlt(source, static_cast<float>(destRect.left - sourceRect.left), static_cast<float>(destRect.top - sourceRect.top),
           static_cast<float>(dw) / static_cast<float>(sw), static_cast<float>(dh) / static_cast<float>(sh));
    ClearBltTiling();
    Fill(destRect);
    ClearBlt();
}

void cGZDrawContext::BltTiled(IDrawTargetBuffer* source, const cRZRect& tile, const cRZRect& destRect, int dx, int dy) {
    if (!NonEmpty(tile) || !NonEmpty(destRect)) return;
    SetBlt(source, static_cast<float>(destRect.left + dx), static_cast<float>(destRect.top + dy), 1.0f, 1.0f);
    SetBltTiling(tile);
    Fill(destRect);
    ClearBltTiling();
    ClearBlt();
}

void cGZDrawContext::Draw(eDrawingOp op, const float* points, int count) {
    transformed_.resize(static_cast<std::size_t>(count) * 2);
    for (int i = 0; i < count; ++i) {
        transformed_[i * 2] = points[i * 2] + originX_;
        transformed_[i * 2 + 1] = points[i * 2 + 1] + originY_;
    }
    DrawNoTransform(op, transformed_.data(), count);
}

void cGZDrawContext::DrawNoTransform(eDrawingOp op, const float* points, int count) {
    std::swap(scratchA_, scratchB_);
    DirectDraw(op, points, count);
}

void cGZDrawContext::DirectDraw(eDrawingOp op, const float* points, int count) {   // the switch of DrawNoTransform, 0x0045f998
    switch (op) {
        case eDrawingOp::Point: DirectDrawPoint(points, count); return;
        case eDrawingOp::Line: DirectDrawLine(points, count); return;
        case eDrawingOp::CubicBezier: DirectDrawCubicBezier(points, count); return;
        case eDrawingOp::FillRect: DirectFillRect(points, count); return;
        case eDrawingOp::Ellipse: DirectDrawEllipse(points, count); return;
        case eDrawingOp::FillEllipse: DirectFillEllipse(points, count); return;
        case eDrawingOp::FillTri: DirectFillTri(points, count); return;
        case eDrawingOp::FillQuad: DirectFillQuad(points, count); return;
        case eDrawingOp::FillPolygon: DirectFillPolygon(points, count); return;
    }
}

// ---- the engine's answer: 1 tesselate, 2 rasterize (Mac i386 DirectDraw* / DirectFill*) ---------------------------------
void cGZDrawContext::DirectDrawPoint(const float* points, int count) {   // 0x0045e63a
    const eEngineDrawResult how = engine_->Draw(eDrawingOp::Point, points, count);
    if (how == eEngineDrawResult::Tesselate) TesselateDrawPoint(points, count);
    else if (how == eEngineDrawResult::Rasterize) RasterizeDrawPoint(points, count);
}
void cGZDrawContext::DirectDrawLine(const float* points, int count) {   // 0x0045e992
    const eEngineDrawResult how = engine_->Draw(eDrawingOp::Line, points, count);
    if (how == eEngineDrawResult::Tesselate) TesselateLine(points, count);
    else if (how == eEngineDrawResult::Rasterize) RasterizeLine(points, count);
}
void cGZDrawContext::DirectDrawCubicBezier(const float* points, int count) {   // 0x0045f92c
    const eEngineDrawResult how = engine_->Draw(eDrawingOp::CubicBezier, points, count);
    if (how == eEngineDrawResult::Tesselate) TesselateCubicBezier(points, count);
    else if (how == eEngineDrawResult::Rasterize) RasterizeCubicBezier(points, count);
}
void cGZDrawContext::DirectFillRect(const float* points, int count) {   // 0x0045eaca
    const eEngineDrawResult how = engine_->Draw(eDrawingOp::FillRect, points, count);
    if (how == eEngineDrawResult::Tesselate) TesselateFillRect(points, count);
    else if (how == eEngineDrawResult::Rasterize) RasterizeFillRect(points, count);
}
void cGZDrawContext::DirectDrawEllipse(const float* points, int count) {   // 0x0045e216
    const eEngineDrawResult how = engine_->Draw(eDrawingOp::Ellipse, points, count);
    if (how == eEngineDrawResult::Tesselate) TesselateEllipse(points, count);
    else if (how == eEngineDrawResult::Rasterize) RasterizeEllipse(points, count);
}
void cGZDrawContext::DirectFillEllipse(const float* points, int count) {   // 0x0045ed98
    const eEngineDrawResult how = engine_->Draw(eDrawingOp::FillEllipse, points, count);
    if (how == eEngineDrawResult::Tesselate) TesselateFillEllipse(points, count);
    else if (how == eEngineDrawResult::Rasterize) RasterizeFillEllipse(points, count);
}
void cGZDrawContext::DirectFillTri(const float* points, int count) {   // 0x0045cf60: no tesselation for a triangle
    if (engine_->Draw(eDrawingOp::FillTri, points, count) == eEngineDrawResult::Rasterize) RasterizeFillTri(points, count);
}
void cGZDrawContext::DirectFillQuad(const float* points, int count) {   // 0x0045eef0
    const eEngineDrawResult how = engine_->Draw(eDrawingOp::FillQuad, points, count);
    if (how == eEngineDrawResult::Tesselate) TesselateFillQuad(points, count);
    else if (how == eEngineDrawResult::Rasterize) RasterizeFillQuad(points, count);
}
void cGZDrawContext::DirectFillPolygon(const float* points, int count) {   // 0x0045e428
    const eEngineDrawResult how = engine_->Draw(eDrawingOp::FillPolygon, points, count);
    if (how == eEngineDrawResult::Tesselate) TesselateFillPolygon(points, count);
    else if (how == eEngineDrawResult::Rasterize) RasterizeFillPolygon(points, count);
}

// ---- tesselation: the primitive as quads / triangles / a polygon, drawn again (scratchA_ = i386 +0xa0) ------------------
namespace {
constexpr double kTwoPiDouble = 6.28318;   // the double at i386 0x00a71018 is 6.28318, not 2 pi
constexpr float kKappa = std::bit_cast<float>(0x3f0d6289u);      // 0.552285 (i386 0x00a70b28)
constexpr float kMinLength2 = std::bit_cast<float>(0x322bcc77u); // 1e-8 (i386 0x00a70b2c)
}  // namespace

// 0x0045e55a: a one-pixel square per point. Quirk kept: the buffer holds 8 floats per point but each point is written 12
// floats further on, so from the second point on the squares land past the buffer's end (the original overruns its heap
// block); what is drawn is the buffer: the first square and the zeros / the parts that fell inside.
void cGZDrawContext::TesselateDrawPoint(const float* points, int count) {
    scratchA_.assign(static_cast<std::size_t>(count) * 8, 0.0f);
    for (int i = 0; i < count; ++i) {
        const float x0 = points[i * 2] - 0.5f, y0 = points[i * 2 + 1] - 0.5f;
        const float x1 = points[i * 2] + 0.5f, y1 = points[i * 2 + 1] + 0.5f;
        const float square[8] = {x0, y0, x1, y0, x1, y1, x0, y1};
        for (int k = 0; k < 8; ++k) {
            const std::size_t at = static_cast<std::size_t>(i) * 12 + static_cast<std::size_t>(k);
            if (at < scratchA_.size()) scratchA_[at] = square[k];
        }
    }
    DrawNoTransform(eDrawingOp::FillQuad, scratchA_.data(), static_cast<int>(scratchA_.size() / 2));
}

// 0x0045e6a6: one segment as a quad appended to scratchA_. Without antialiasing the quad is the pixel thickness wide
// across the major axis and reaches half a pixel past both ends; with it, the float thickness wide along the normal.
void cGZDrawContext::TesselateLineAdd(const float* p) {
    const std::size_t at = scratchA_.size();
    scratchA_.resize(at + 8, 0.0f);
    float* q = scratchA_.data() + at;
    const float dx = p[2] - p[0];
    float dy = p[3] - p[1];
    if (!antialias_) {
        float half = static_cast<float>(thicknessPixels_) * 0.5f;
        if (std::fabs(dx) < std::fabs(dy)) {
            float end;
            if (dy <= 0.0f) { half = -half; end = -0.5f; }
            else end = 0.5f;
            q[0] = p[0] + half; q[1] = p[1] - end;
            q[2] = p[0] - half; q[3] = p[1] - end;
            q[4] = p[2] - half; q[5] = end + p[3];
            q[6] = half + p[2]; q[7] = end + p[3];
            return;
        }
        float end;
        if (dx <= 0.0f) { half = -half; end = -0.5f; }
        else end = 0.5f;
        q[0] = p[0] - end; q[1] = p[1] - half;
        q[2] = p[0] - end; q[3] = half + p[1];
        q[4] = end + p[2]; q[5] = half + p[3];
        q[6] = end + p[2]; q[7] = p[3] - half;
        return;
    }
    const float length2 = dx * dx + dy * dy;
    if (length2 <= kMinLength2) return;   // quirk kept: the quad stays in the buffer as zeros
    const float scale = (0.5f * lineThickness_) / std::sqrt(length2);
    const float a = dx * scale;
    dy = dy * scale;
    q[0] = p[0] + dy; q[1] = p[1] - a;
    q[2] = p[0] - dy; q[3] = a + p[1];
    q[4] = p[2] - dy; q[5] = a + p[3];
    q[6] = dy + p[2]; q[7] = p[3] - a;
}

void cGZDrawContext::TesselateLine(const float* points, int count) {   // 0x0045e8fe: count / 2 segments
    int segments = count >> 1;
    scratchA_.reserve(static_cast<std::size_t>(segments) * 12);
    scratchA_.clear();
    for (; segments > 0; --segments, points += 4) TesselateLineAdd(points);
    DrawNoTransform(eDrawingOp::FillQuad, scratchA_.data(), static_cast<int>(scratchA_.size() / 2));
}

// 0x0045ef5c: 16 line segments per curve (t = i / 16, power basis evaluated in float as the original orders it).
void cGZDrawContext::TesselateCubicBezier(const float* p, int count) {
    scratchA_.clear();
    for (int curves = count >> 2; curves > 0; --curves, p += 8) {
        const float x0 = p[0], x1 = p[2], x3 = p[6];
        const float ax = (p[4] - x1) * -3.0f;
        const float bx2 = 3.0f * (p[4] + x0);
        const float bx1 = x1 * -6.0f;
        const float cx = 3.0f * (x1 - x0);
        const float y0 = p[1], y1 = p[3], y3 = p[7];
        const float ay = (p[5] - y1) * -3.0f;
        const float by2 = (y0 + p[5]) * 3.0f;
        const float by1 = y1 * -6.0f;
        const float cy = 3.0f * (y1 - y0);
        float px = x0, py = y0;
        for (int i = 1; i <= 16; ++i) {
            const float t = static_cast<float>(static_cast<double>(i) * 0.0625);
            const float nx = (((ax + (x3 - x0)) * t + bx1 + bx2) * t + cx) * t + x0;
            const float ny = ((((y3 - y0) + ay) * t + by2 + by1) * t + cy) * t + y0;
            const float segment[4] = {px, py, nx, ny};
            TesselateLineAdd(segment);
            px = nx;
            py = ny;
        }
    }
    DrawNoTransform(eDrawingOp::FillQuad, scratchA_.data(), static_cast<int>(scratchA_.size() / 2));
}

void cGZDrawContext::TesselateFillRect(const float* p, int count) {   // 0x0045e9fe: each rectangle as a quad
    const int rects = count >> 1;
    scratchA_.assign(static_cast<std::size_t>(rects) * 8, 0.0f);
    float* q = scratchA_.data();
    for (int i = 0; i < rects; ++i, q += 8, p += 4) {
        q[0] = p[0]; q[1] = p[1]; q[2] = p[2]; q[3] = p[1];
        q[4] = p[2]; q[5] = p[3]; q[6] = p[0]; q[7] = p[3];
    }
    DrawNoTransform(eDrawingOp::FillQuad, scratchA_.data(), static_cast<int>(scratchA_.size() / 2));
}

// 0x0045dc98: the outline as a strip of quads one pixel thick, the step count from the square root of the larger radius;
// the thickness vector turns a quarter at each quadrant. With antialiasing on, the curve rasterizer draws it instead.
void cGZDrawContext::TesselateEllipse(const float* p, int count) {
    if (antialias_) {
        RasterizeEllipse(p, count);
        return;
    }
    scratchA_.clear();
    for (int ellipses = count >> 1; ellipses > 0; --ellipses, p += 4) {
        const float cx = 0.5f * (p[0] + p[2]);
        const float cy = 0.5f * (p[1] + p[3]);
        const float rx = 0.5f * std::fabs(p[0] - p[2]);
        const float ry = 0.5f * std::fabs(p[1] - p[3]);
        const float larger = rx <= ry ? ry : rx;
        int quarterSteps = 1.0f < larger ? static_cast<int>(std::ceil(std::sqrt(static_cast<double>(larger)))) + 1 : 2;
        quarterSteps >>= 1;
        const double step = kTwoPiDouble / static_cast<double>(quarterSteps * 8);
        float previous[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        float ax = 0.0f, ay = 0.0f, bx = 0.0f, by = 0.0f;   // the edge: A on the curve, B one thickness step out
        int sinceTurn = quarterSteps - 1;
        float angle = 0.0f, thickX = 1.0f, thickY = 0.0f;
        for (int i = 0; i <= quarterSteps * 8; ++i) {
            const float c = static_cast<float>(std::cos(static_cast<double>(angle)));
            const float sn = static_cast<float>(std::sin(static_cast<double>(angle)));
            previous[0] = bx; previous[1] = by; previous[2] = ax; previous[3] = ay;
            ax = rx * c + cx;
            ay = ry * sn + cy;
            bx = ax + thickX;
            by = ay + thickY;
            auto push = [&]() {
                scratchA_.insert(scratchA_.end(), {previous[0], previous[1], previous[2], previous[3], ax, ay, bx, by});
            };
            if (angle != 0.0f) push();
            if (quarterSteps * 2 <= ++sinceTurn) {
                previous[0] = bx; previous[1] = by; previous[2] = ax; previous[3] = ay;
                const float turned = -thickY;
                ax = rx * c + cx;
                ay = ry * sn + cy;
                bx = ax + turned;
                by = ay + thickX;
                push();
                thickY = thickX;
                sinceTurn = 0;
                thickX = turned;
            }
            angle = angle + static_cast<float>(step);
        }
    }
    DrawNoTransform(eDrawingOp::FillQuad, scratchA_.data(), static_cast<int>(scratchA_.size() / 2));
}

// 0x0045eb36: each ellipse as a polygon of 4 x ceil(sqrt(larger radius)) points, walked clockwise from -step.
void cGZDrawContext::TesselateFillEllipse(const float* p, int count) {
    for (int ellipses = count >> 1; ellipses > 0; --ellipses, p += 4) {
        const float cx = 0.5f * (p[0] + p[2]);
        const float cy = 0.5f * (p[1] + p[3]);
        const float rx = 0.5f * std::fabs(p[0] - p[2]);
        const float ry = 0.5f * std::fabs(p[1] - p[3]);
        const float larger = rx <= ry ? ry : rx;
        int points = 4;
        if (1.0f < larger) points = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(larger)))) * 4;
        const double step = kTwoPiDouble / static_cast<double>(points);
        float angle = -static_cast<float>(step);
        scratchA_.assign(static_cast<std::size_t>(points) * 2, 0.0f);
        float* q = scratchA_.data();
        for (int i = 0; i < points; ++i, q += 2) {
            const float sn = static_cast<float>(std::sin(static_cast<double>(angle)));
            const float c = static_cast<float>(std::cos(static_cast<double>(angle)));
            q[0] = c * rx + cx;
            q[1] = sn * ry + cy;
            angle = angle - static_cast<float>(step);
        }
        DrawNoTransform(eDrawingOp::FillPolygon, scratchA_.data(), static_cast<int>(scratchA_.size() / 2));
    }
}

void cGZDrawContext::TesselateFillQuad(const float* p, int count) {   // 0x0045ee04: each quad as two triangles (0 1 2, 0 2 3)
    const int quads = count >> 2;
    scratchA_.assign(static_cast<std::size_t>(quads) * 12, 0.0f);
    float* q = scratchA_.data();
    for (int i = 0; i < quads; ++i, q += 12, p += 8) {
        q[0] = p[0]; q[1] = p[1]; q[2] = p[2]; q[3] = p[3]; q[4] = p[4]; q[5] = p[5];
        q[6] = p[0]; q[7] = p[1]; q[8] = p[4]; q[9] = p[5]; q[10] = p[6]; q[11] = p[7];
    }
    DrawNoTransform(eDrawingOp::FillTri, scratchA_.data(), static_cast<int>(scratchA_.size() / 2));
}

// 0x0045e354: a triangle fan from the first point, handed straight to the engine (its answer is not looked at).
void cGZDrawContext::TesselateFillPolygon(const float* p, int count) {
    scratchA_.assign(count > 2 ? static_cast<std::size_t>(count) * 6 - 12 : 0, 0.0f);
    float* q = scratchA_.data();
    for (int i = 2; i < count; ++i, q += 6) {
        q[0] = p[0]; q[1] = p[1];
        q[2] = p[i * 2 - 2]; q[3] = p[i * 2 - 1];
        q[4] = p[i * 2]; q[5] = p[i * 2 + 1];
    }
    engine_->Draw(eDrawingOp::FillTri, scratchA_.data(), static_cast<int>(scratchA_.size() / 2));
}

// ---- rasterization: preclipped spans (spans_ = i386 +0xb8), {y << 16 | x0, y << 16 | x1} per row ----------------------
void cGZDrawContext::FlushSpans() {
    if (!spans_.empty()) engine_->DrawPreclippedSpanList(spans_.data(), static_cast<int>(spans_.size() >> 1));
}

void cGZDrawContext::RasterizeDrawPoint(const float* p, int count) {   // 0x0045e282: each point as a one-pixel rectangle
    std::vector<float> rects(static_cast<std::size_t>(count) * 4);
    float* q = rects.data();
    for (int i = 0; i < count; ++i, p += 2, q += 4) {
        q[0] = p[0] - 0.5f; q[1] = p[1] - 0.5f; q[2] = p[0] + 0.5f; q[3] = p[1] + 0.5f;
    }
    DrawNoTransform(eDrawingOp::FillRect, rects.data(), count * 2);
}

namespace {
// 0x0045c3dc: a 24.8 fixed point position lies in the pixel's diamond (|fx - 0.5| + |fy - 0.5| <= 0.5).
bool IsInDiamond(std::int32_t x, std::int32_t y) {
    int dx = (x & 0xff) - 0x80;
    if (dx < 0) dx = -dx;
    int dy = (y & 0xff) - 0x80;
    if (dy < 0) dy = -dy;
    return dx + dy < 0x81;
}
}  // namespace

// 0x0045d2a6: a 24.8 fixed point segment with the diamond-exit rule, clipped in major / minor axis space. Quirk kept: the
// spans are added to spans_ without clearing it and the whole list is handed to the engine after every segment, so the
// spans of earlier segments are drawn again.
void cGZDrawContext::RasterizeLineFixedPt(std::int32_t px0, std::int32_t py0, std::int32_t px1, std::int32_t py1) {
    std::int32_t x0 = px0 | 1, y0 = py0 | 1, x1 = px1 | 1, y1 = py1 | 1;
    int major = x1 - x0;
    if (major < 0) major = -major;
    int minor = y1 - y0;
    if (minor < 0) minor = -minor;
    const bool steep = major < minor;
    if (steep) std::swap(major, minor);
    int majorMin = clip_.left, majorMax = clip_.right - 1;
    if (x1 < x0) { majorMin = clip_.right - 1; majorMax = clip_.left; }
    int minorMin = clip_.top, minorMax = clip_.bottom - 1;
    if (y1 < y0) { minorMin = clip_.bottom - 1; minorMax = clip_.top; }
    std::int32_t startMajor = x0, startMinor = y0, endMajor = x1, endMinor = y1;
    if (steep) {
        std::swap(majorMin, minorMin);
        std::swap(majorMax, minorMax);
        startMajor = y0; startMinor = x0; endMajor = y1; endMinor = x1;
    }
    const bool reversed = majorMax < majorMin;
    if (reversed) {   // walk the major axis upwards
        std::swap(startMajor, endMajor);
        std::swap(startMinor, endMinor);
        std::swap(majorMin, majorMax);
        std::swap(minorMin, minorMax);
    }
    const int minorStep = minorMin < minorMax ? 1 : -1;
    int major0 = startMajor >> 8;
    int minorPos = startMinor >> 8;
    int minorEnd = endMinor >> 8;
    // The diamond-exit rule: whether the first and the last pixel are drawn depends on the fraction (its low byte as a
    // signed char) and the diamond test at each end, read differently for a reversed walk.
    bool includeFirst, includeLast;
    if (reversed) {
        includeFirst = !(static_cast<std::int8_t>(startMajor) < 0 || IsInDiamond(startMajor, startMinor));
        includeLast = !(static_cast<std::int8_t>(endMajor) >= 0 && !IsInDiamond(endMajor, endMinor));
    } else {
        includeFirst = !(static_cast<std::int8_t>(startMajor) < 0 && !IsInDiamond(startMajor, startMinor));
        includeLast = static_cast<std::int8_t>(endMajor) < 0 && !IsInDiamond(endMajor, endMinor);
    }
    const int minorStep2 = minor * -2;
    const int major2 = major * 2;
    int error = (major2 >> 1) +
                ((((major0 * 0x100 - startMajor) + 0x80) * minorStep2 + ((minorPos * 0x100 - startMinor) + 0x80) * minorStep * major2) >> 8);
    if (!includeFirst) {
        ++major0;
        error += minorStep2;
        if (error < 0) {
            error += major2;
            minorPos += minorStep;
        }
    }
    const int lastMajor = (endMajor >> 8) - (includeLast ? 0 : 1);
    if (error < 0) {
        minorPos += minorStep;
        error += major2;
    }
    if (major2 <= error) {
        minorPos -= minorStep;
        error += major * -2;
    }
    if (major0 < majorMin) {
        for (error += (majorMin - major0) * minorStep2; error < 0; error += major2) minorPos += minorStep;
        major0 = majorMin;
    }
    int major1 = majorMax;
    if (lastMajor <= majorMax) major1 = lastMajor;
    if (major1 < major0) return;
    if (minorMin < minorMax) {
        if (minorPos < minorMin) {
            if (minorEnd < minorMin) return;
            error += (minorMin - minorPos) * major2;
            if (major2 <= error) {
                const int advance = (error + major * -2) / (minor * 2) + 1;
                major0 += advance;
                error += advance * minorStep2;
            }
            minorPos = minorMin;
        }
        if (minorMax < minorEnd) {
            if (minorMax < minorPos) return;
            const int last = (error + ((minorMax - minorPos) + 1) * major2 + major * -2) / (minor * 2) + major0;
            if (last < major1) major1 = last;
        }
    } else {
        if (minorMin < minorPos) {
            if (minorMin < minorEnd) return;
            error += major2 * (minorPos - minorMin);
            if (major2 <= error) {
                const int advance = (error + major * -2) / (minor * 2) + 1;
                major0 += advance;
                error += advance * minorStep2;
            }
            minorPos = minorMin;
        }
        if (minorEnd < minorMax) {
            if (minorPos < minorMax) return;
            int last = (error + ((minorPos - minorMax) + 1) * major2 + major * -2) / (minor * 2) + major0;
            if (major1 <= last) last = major1;
            major1 = last;
        }
    }
    if (major0 > major1) return;
    spans_.reserve(spans_.size() + 2 + static_cast<std::size_t>(major1 - major0) * 2);
    do {
        const std::uint32_t span = steep ? static_cast<std::uint32_t>(major0 * 0x10000 + minorPos)
                                         : static_cast<std::uint32_t>(minorPos * 0x10000 + major0);
        spans_.push_back(span);
        spans_.push_back(span + 1);
        ++major0;
        error += minorStep2;
        if (error < 0) {
            error += major2;
            minorPos += minorStep;
        }
    } while (major0 <= major1);
    FlushSpans();
}

namespace {
std::int32_t Fixed8(float v) { return static_cast<std::int32_t>(std::floor(static_cast<double>(v) * 256.0 + 0.5)); }
}  // namespace

void cGZDrawContext::RasterizeLine(const float* p, int count) {   // 0x0045d70e: count / 2 segments in 24.8 fixed point
    spans_.clear();
    for (int segments = count >> 1; segments > 0; --segments, p += 4) {
        const std::int32_t y1 = Fixed8(p[3]);
        const std::int32_t x1 = Fixed8(p[2]);
        const std::int32_t y0 = Fixed8(p[1]);
        const std::int32_t x0 = Fixed8(p[0]);
        RasterizeLineFixedPt(x0, y0, x1, y1);
    }
    FlushSpans();
}

// 0x0045f186: a 64-bit forward difference over 24.8 fixed point control points (2^30 fractional bits); the step count
// doubles (up to 1024) while four times it is below the curve's largest second difference. Quirks kept: the walk takes
// one step more than the count (it overshoots t = 1 by a step), and the start point is widened from 32 bits unsigned.
void cGZDrawContext::RasterizeCubicBezier(const float* p, int count) {
    spans_.clear();
    for (int curves = count >> 2; curves > 0; --curves, p += 8) {
        std::int32_t x0 = Fixed8(p[0]);
        const std::int32_t x1 = Fixed8(p[2]), x2 = Fixed8(p[4]), x3 = Fixed8(p[6]);
        std::int32_t y0 = Fixed8(p[1]);
        const std::int32_t y1 = Fixed8(p[3]), y2 = Fixed8(p[5]), y3 = Fixed8(p[7]);
        const std::int32_t ax = (x3 - x0) + (x2 - x1) * -3, bx = (x0 + x2) * 3 + x1 * -6, cx = (x1 - x0) * 3;
        const std::int32_t ay = (y3 - y0) + (y2 - y1) * -3, by = (y2 + y0) * 3 + y1 * -6, cy = (y1 - y0) * 3;
        auto measure = [](std::int32_t a, std::int32_t b) {
            std::int32_t m1 = (a * 3 + b) * 2;
            if (m1 < 0) m1 = (a * 3 + b) * -2;
            std::int32_t m2 = b * 2;
            if (m2 < 0) m2 = b * -2;
            return m2 < m1 ? m1 : m2;
        };
        const std::int32_t mx = measure(ax, bx), my = measure(ay, by);
        const std::int32_t largest = mx < my ? my : mx;
        int steps = 1, four = 4, tries = 11;
        std::uint32_t h = 0x400;
        while (four < largest && --tries != 0) {
            four <<= 2;
            steps *= 2;
            h = static_cast<std::uint32_t>(static_cast<std::int32_t>(h) >> 1);
        }
        const std::uint64_t h1 = static_cast<std::uint64_t>(h * 0x100000u);
        const std::uint64_t h2 = static_cast<std::uint64_t>(h * 0x400u) * h;
        const std::uint64_t h3 = static_cast<std::uint64_t>(static_cast<std::uint32_t>(h2) >> 10) * h;
        auto mul = [](std::int32_t v, std::uint64_t f) { return static_cast<std::uint64_t>(static_cast<std::int64_t>(v) * static_cast<std::int64_t>(f)); };
        std::uint64_t dx1 = mul(ax, h3) + mul(bx, h2) + mul(cx, h1);
        std::uint64_t dx2 = mul(bx * 2, h2) + mul(ax * 6, h3);
        const std::uint64_t dx3 = mul(ax * 6, h3);
        std::uint64_t dy1 = mul(ay, h3) + mul(by, h2) + mul(cy, h1);
        std::uint64_t dy2 = mul(by * 2, h2) + mul(ay * 6, h3);
        const std::uint64_t dy3 = mul(ay * 6, h3);
        std::uint64_t px = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x0)) << 30) + 0x20000000u;
        std::uint64_t py = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(y0)) << 30) + 0x20000000u;
        for (int i = 0; i <= steps; ++i) {
            px += dx1;
            dx1 += dx2;
            dx2 += dx3;
            py += dy1;
            dy1 += dy2;
            dy2 += dy3;
            const std::int32_t nx = static_cast<std::int32_t>(static_cast<std::uint32_t>(px >> 30));
            const std::int32_t ny = static_cast<std::int32_t>(static_cast<std::uint32_t>(py >> 30));
            RasterizeLineFixedPt(x0, y0, nx, ny);
            x0 = nx;
            y0 = ny;
        }
    }
    FlushSpans();
}

void cGZDrawContext::RasterizeFillRect(const float* p, int count) {   // 0x0045c952: rows ceil(v - 0.5), clipped
    spans_.clear();
    for (int rects = count >> 1; rects > 0; --rects, p += 4) {
        const int l = static_cast<int>(std::ceil(p[0] - 0.5f));
        const int t = static_cast<int>(std::ceil(p[1] - 0.5f));
        const int r = static_cast<int>(std::ceil(p[2] - 0.5f));
        const int b = static_cast<int>(std::ceil(p[3] - 0.5f));
        const int left = clip_.left <= l ? l : clip_.left;
        const int top = t < clip_.top ? clip_.top : t;
        const int right = r <= clip_.right ? r : clip_.right;
        const int bottom = clip_.bottom < b ? clip_.bottom : b;
        if (top < bottom && left < right) {
            for (int row = top; row != bottom; ++row) {
                const std::uint32_t y = static_cast<std::uint32_t>(row * 0x10000);
                spans_.push_back(static_cast<std::uint32_t>(left) + y);
                spans_.push_back(y + static_cast<std::uint32_t>(right));
            }
        }
    }
    FlushSpans();
}

// 0x0045daac: each ellipse as four cubic curves (kappa 0.552285), drawn again as curves.
void cGZDrawContext::RasterizeEllipse(const float* p, int count) {
    const int ellipses = count >> 1;
    std::vector<float> curves(static_cast<std::size_t>(ellipses) * 32);
    float* q = curves.data();
    for (int i = 0; i < ellipses; ++i, q += 32, p += 4) {
        const float cx = (p[0] + p[2]) * 0.5f;
        const float cy = (p[1] + p[3]) * 0.5f;
        const float rx = std::fabs(p[0] - p[2]) * 0.5f;
        const float ry = std::fabs(p[1] - p[3]) * 0.5f;
        const float ky = kKappa * ry;
        const float kx = rx * kKappa;
        const float right = cx + rx, left = cx - rx, bottom = cy + ry, top = cy - ry;
        const float rightK = cx + kx, leftK = cx - kx, bottomK = ky + cy, topK = cy - ky;
        const float values[32] = {right, cy, right, bottomK, rightK, bottom, cx, bottom,
                                  cx, bottom, leftK, bottom, left, bottomK, left, cy,
                                  left, cy, left, topK, leftK, top, cx, top,
                                  cx, top, rightK, top, right, topK, right, cy};
        std::copy(values, values + 32, q);
    }
    DrawNoTransform(eDrawingOp::CubicBezier, curves.data(), static_cast<int>(curves.size() >> 1));
}

// 0x0045cfb0: rows from ceil(top - 0.5) to ceil(bottom - 0.5), each row's half width from the circle equation.
void cGZDrawContext::RasterizeFillEllipse(const float* p, int count) {
    spans_.clear();
    for (int ellipses = count >> 1; ellipses > 0; --ellipses, p += 4) {
        float l = p[0], t = p[1], r = p[2], b = p[3];
        if (r < l) std::swap(l, r);
        if (b < t) std::swap(t, b);
        int row = static_cast<int>(std::ceil(t - 0.5f));
        const int lastRaw = static_cast<int>(std::ceil(b - 0.5f));
        if (row < clip_.top) row = clip_.top;
        const int end = clip_.bottom < lastRaw ? clip_.bottom : lastRaw;
        if (!(row < end)) continue;
        float cx = 0.5f * (l + r);
        float cy = 0.5f * (t + b);
        const float ry = (b - t) * 0.5f;
        if (!(0.0f < ry * ry)) continue;
        const float rx = 0.5f * (r - l);
        spans_.reserve(spans_.size() + static_cast<std::size_t>(end - row) * 2);
        cy = cy - 0.5f;
        cx = cx - 0.5f;
        do {
            float d = static_cast<float>(row) - cy;
            d = ry * ry - d * d;
            if (0.0f < d) {
                const float half = std::sqrt(d) * (rx / ry);
                const int x0 = static_cast<int>(std::ceil(cx - half));
                const int x1 = static_cast<int>(std::ceil(half + cx));
                const int left = x0 < clip_.left ? clip_.left : x0;
                const int right = clip_.right < x1 ? clip_.right : x1;
                if (left < right) {
                    spans_.push_back(static_cast<std::uint32_t>(left + row * 0x10000));
                    spans_.push_back(static_cast<std::uint32_t>(right + row * 0x10000));
                }
            }
            ++row;
        } while (row != end);
    }
    FlushSpans();
}

// The three polygon rasterizers share this loop over cRZSpanList's rows (rows above the clip skipped, the walk stops at
// the first row at or below the clip's bottom).
void cGZDrawContext::AddPolygonSpans(const float* points, int count) {
    cRZSpanList list;
    list.SetPolygonSimple(points, count);
    for (const cRZSpan& span : list.Spans()) {
        const int y = span.y;
        if (y < clip_.top) continue;
        if (clip_.bottom <= y) break;
        const int left = clip_.left <= span.x0 ? span.x0 : clip_.left;
        const int right = span.x1 <= clip_.right ? span.x1 : clip_.right;
        if (left < right) {
            spans_.push_back(static_cast<std::uint32_t>(left + y * 0x10000));
            spans_.push_back(static_cast<std::uint32_t>(right + y * 0x10000));
        }
    }
}

void cGZDrawContext::RasterizeFillTri(const float* p, int count) {   // 0x0045cdf0: count / 3 triangles
    spans_.clear();
    for (int i = 0; i < count / 3; ++i, p += 6) AddPolygonSpans(p, 3);
    FlushSpans();
}

// 0x0045cc64. Quirk kept: the quad pointer advances by 4 floats (two points), not 8, so the second quad of a list starts
// at the first quad's third point.
void cGZDrawContext::RasterizeFillQuad(const float* p, int count) {
    spans_.clear();
    for (int i = 0; i < count >> 2; ++i, p += 4) AddPolygonSpans(p, 4);
    FlushSpans();
}

void cGZDrawContext::RasterizeFillPolygon(const float* p, int count) {   // 0x0045cb00
    spans_.clear();
    AddPolygonSpans(p, count);
    FlushSpans();
}

}  // namespace gz
