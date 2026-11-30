// cRZSpanList — a list of horizontal pixel spans covering a polygon (ctor 0x1002b3f72, dtor 0x1002b41ec,
// SetPolygonSimple 0x1002b42c0, RasterizeSimplePolygon 0x1002b44aa, SetEllipse 0x1002b3f86, Draw 0x1002b4122; Windows
// SetEllipse 0x009322d0, Draw 0x00931ef0, FillEllipse 0x00932670).
//
// Layout of the original: three vector pointers. Each entry is {int y, short x0, short x1} (8 bytes): row y covers the pixels
// x0 .. x1 - 1 (x1 may be smaller than x0 for a degenerate row).
//
// SetPolygonSimple takes a convex-ish polygon as x,y float pairs, shifts it by -0.5 (pixel centres), and walks its left
// and right edges from the topmost vertex downwards in 16.16 fixed point; the scanlines are the integer rows from
// ceil(top - 0.5) on.
#pragma once
#include <cstdint>
#include <vector>

class cIGZBuffer;

struct cRZSpan {
    std::int32_t y;
    std::int16_t x0, x1;
};
static_assert(sizeof(cRZSpan) == 8);

class cRZSpanList {
public:
    // A polygon vertex after the half pixel shift: x, y and the first scanline at or below y.
    struct sPolygonPoint {
        float x, y;
        std::int32_t scanline;
    };

    void SetPolygonSimple(const float* points, int count);                   // 0x1002b42c0 (fewer than 3 points: empty)
    void RasterizeSimplePolygon(const sPolygonPoint* points, int count);     // 0x1002b44aa
    void SetEllipse(float left, float top, float right, float bottom);       // 0x1002b3f86 (pixel edges)
    void AddSpan(int x0, int x1, int y);                                     // Windows 0x00932260
    void Draw(cIGZBuffer* buffer, std::uint32_t color) const;               // 0x1002b4122 (clipped to the buffer area)
    const std::vector<cRZSpan>& Spans() const { return spans_; }
    bool Empty() const { return spans_.empty(); }
    void Clear() { spans_.clear(); }

private:
    std::vector<cRZSpan> spans_;
};

// FillEllipse (Mac i386 0x001fd1ce, Windows 0x00932670): the ellipse inside the pixels left..right, top..bottom (inclusive).
void FillEllipse(cIGZBuffer* buffer, int left, int top, int right, int bottom, std::uint32_t color);
