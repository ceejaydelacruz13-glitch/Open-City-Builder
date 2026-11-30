#include "rz/SpanList.h"

#include <algorithm>
#include <cmath>

#include "gz/Buffer.h"

// 0x1002b42c0: starts at the topmost vertex (the first one on ties) and keeps the vertex order.
void cRZSpanList::SetPolygonSimple(const float* points, int count) {
    spans_.clear();
    if (count < 3) return;
    std::vector<sPolygonPoint> shifted(static_cast<std::size_t>(count));
    int top = 0;
    for (int i = 1; i < count; ++i) {
        if (points[top * 2 + 1] > points[i * 2 + 1]) top = i;
    }
    int source = top;
    for (int i = 0; i < count; ++i) {
        shifted[static_cast<std::size_t>(i)].x = points[source * 2] + -0.5f;
        shifted[static_cast<std::size_t>(i)].y = points[source * 2 + 1] + -0.5f;
        shifted[static_cast<std::size_t>(i)].scanline = static_cast<std::int32_t>(std::ceil(shifted[static_cast<std::size_t>(i)].y));
        if (++source >= count) source = 0;
    }
    RasterizeSimplePolygon(shifted.data(), count);
}

// 0x1002b44aa: the left edge walks the vertices forwards from 0, the right edge backwards from count - 1. Each pass of the
// loop emits one row; an edge that has reached the row of its end vertex picks the next vertex that lies below it.
void cRZSpanList::RasterizeSimplePolygon(const sPolygonPoint* p, int n) {
    int leftNext = 1;          // next candidate vertex of the left edge
    int leftStart = 0;         // vertex the left edge's current segment starts at
    int rightNext = n - 1;     // next vertex of the right edge
    int rightStart = 0;        // vertex the right edge's current segment starts at
    int y = p[0].scanline;
    int leftEnd = y, rightEnd = y;   // scanline at which the current segments end
    std::int64_t xLeft = 0, xRight = 0, stepLeft = 0, stepRight = 0;   // 16.16

    auto edge = [](const sPolygonPoint& from, const sPolygonPoint& to, int row, std::int64_t& x, std::int64_t& step) {
        const double slope = static_cast<double>((to.x - from.x) / (to.y - from.y));
        const double start = ((static_cast<double>(row) - static_cast<double>(from.y)) * slope + static_cast<double>(from.x)) * 65536.0 + 0.5;
        x = static_cast<std::int64_t>(std::floor(start)) + 0xffff;
        step = static_cast<std::int64_t>(std::floor(slope * 65536.0 + 0.5));
    };

    for (;;) {
        if (leftEnd == y) {
            if (leftNext >= n) return;
            int k = leftNext;
            while (p[k].scanline <= leftEnd) {
                leftStart = k;
                if (++k >= n) return;
            }
            edge(p[leftStart], p[k], leftEnd, xLeft, stepLeft);
            leftNext = k + 1;
            leftEnd = p[k].scanline;
            leftStart = k;
        }
        if (rightEnd == y) {
            int j = rightNext;
            if (p[j].scanline <= rightEnd) {
                for (;;) {
                    if (p[j].scanline < rightEnd) return;
                    --j;
                    if (j < 0) return;   // (the original runs off the vertex array here)
                    if (p[j].scanline > rightEnd) break;
                }
                rightStart = j + 1;
            }
            edge(p[rightStart], p[j], rightEnd, xRight, stepRight);
            rightStart = j;
            rightEnd = p[j].scanline;
            rightNext = j - 1;
        }
        cRZSpan span;
        span.y = y;
        span.x0 = static_cast<std::int16_t>(xLeft >> 16);
        span.x1 = static_cast<std::int16_t>(xRight >> 16);
        spans_.push_back(span);
        xLeft += stepLeft;
        xRight += stepRight;
        ++y;
    }
}

// 0x1002b3f86 (Windows 0x009322d0): one span per row from ceil(top - 0.5) to ceil(bottom - 0.5), both included; a row
// covers ceil(centre - w) .. ceil(centre + w) where w is the ellipse's half width at the row's pixel centre. Rows the
// ellipse does not reach (w^2 <= 0) or that round to nothing are left out.
void cRZSpanList::SetEllipse(float left, float top, float right, float bottom) {
    const int first = static_cast<int>(std::ceil(static_cast<double>(top - 0.5f)));
    const int last = static_cast<int>(std::ceil(static_cast<double>(bottom - 0.5f)));
    spans_.clear();
    if (first > last) return;
    const double centreX = static_cast<double>((left + right) * 0.5f - 0.5f);
    const float height = bottom - top;
    spans_.reserve(static_cast<std::size_t>(last - first + 1));
    for (int y = first; y <= last; ++y) {
        const double dy = static_cast<double>(y) - static_cast<double>((top + bottom) * 0.5f - 0.5f);
        const double reach = static_cast<double>(height * height * 0.25f) - dy * dy;
        if (reach > 0.0) {
            const double half = std::sqrt(reach) * static_cast<double>((right - left) / height);
            const int x0 = static_cast<int>(std::ceil(centreX - half));
            const int x1 = static_cast<int>(std::ceil(half + centreX));
            if (x0 < x1) AddSpan(x0, x1, y);
        }
    }
}

void cRZSpanList::AddSpan(int x0, int x1, int y) {
    spans_.push_back(cRZSpan{y, static_cast<std::int16_t>(x0), static_cast<std::int16_t>(x1)});
}

// 0x1002b4122 (Windows 0x00931ef0): the rows above the buffer area are skipped, the walk stops at its bottom; each row is
// clipped to the area's left and right and filled as a one-pixel-high rectangle, all under one write lock.
void cRZSpanList::Draw(cIGZBuffer* buffer, std::uint32_t color) const {
    cRZRect area;
    buffer->GetBufferArea(area);
    auto span = spans_.begin();
    while (span != spans_.end() && span->y < area.top) ++span;
    constexpr auto kLock = static_cast<cIGZBuffer::eLockFlags>(0x8001);
    if (!buffer->Lock(kLock)) return;
    for (; span != spans_.end() && span->y < area.bottom; ++span) {
        const int x0 = std::max<int>(span->x0, area.left);
        const int x1 = std::min<int>(span->x1, area.right);
        if (x0 < x1) buffer->Fill(color, x0, span->y, x1, span->y + 1, nullptr);
    }
    buffer->Unlock(kLock);
}

// Mac i386 0x001fd1ce (Windows 0x00932670): the span list of the ellipse whose pixel edges are left, top, right + 1 and
// bottom + 1, drawn under a write lock.
void FillEllipse(cIGZBuffer* buffer, int left, int top, int right, int bottom, std::uint32_t color) {
    cRZSpanList spans;
    constexpr auto kLock = static_cast<cIGZBuffer::eLockFlags>(0x8001);
    if (buffer->Lock(kLock)) {
        spans.SetEllipse(static_cast<float>(left), static_cast<float>(top), static_cast<float>(right + 1),
                         static_cast<float>(bottom + 1));
        spans.Draw(buffer, color);
        buffer->Unlock(kLock);
    }
}
