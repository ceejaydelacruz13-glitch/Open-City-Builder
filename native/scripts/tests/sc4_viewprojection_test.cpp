// SC4ViewUtilities' projections against the Windows build's own answers (sc4_viewprojection_windows.inc, phase 6h step 6).
#include <cstdint>
#include <cstdio>
#include <cstring>

#define private public   // the test sets the camera state the Windows object held
#include "sc4/ViewUtilities.h"
#undef private

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

int main() {
    struct Case { int fn; std::uint32_t camera[13], point[3], windows[3]; };
    static const Case kCases[] = {
#include "sc4_viewprojection_windows.inc"
    };
    auto f = [](std::uint32_t bits) { float v; std::memcpy(&v, &bits, 4); return v; };
    for (const Case& c : kCases) {
        SC4ViewUtilities v;
        v.eye_ = cS3DVector3{f(c.camera[0]), f(c.camera[1]), f(c.camera[2])};
        v.sinYaw_ = f(c.camera[3]); v.cosYaw_ = f(c.camera[4]); v.sinPitch_ = f(c.camera[5]); v.cosPitch_ = f(c.camera[6]);
        v.view_.subLeft = f(c.camera[7]); v.view_.subHigh = f(c.camera[8]); v.view_.nearPlane = f(c.camera[9]);
        v.scaleX_ = f(c.camera[10]); v.scaleY_ = f(c.camera[11]); v.scaleZ_ = f(c.camera[12]);
        float p[3] = {f(c.point[0]), f(c.point[1]), f(c.point[2])};
        switch (c.fn) {
            case 0: v.ProjectPointToViewCoordinates(p); break;
            case 1: v.ProjectPointToFixedViewCoordinates(p); break;
            case 2: v.ProjectPointFromViewCoordinatesToViewportCoordinates(p); break;
            case 3: v.ProjectPointToViewportCoordinates(p); break;
            case 4: v.ProjectPointToViewportCoordinates2D(p); break;
        }
        std::uint32_t got[3];
        std::memcpy(got, p, 12);
        const bool same = got[0] == c.windows[0] && got[1] == c.windows[1] && got[2] == c.windows[2];
        if (!same) std::printf("fn %d: port %08x %08x %08x, Windows %08x %08x %08x\n", c.fn, got[0], got[1], got[2], c.windows[0], c.windows[1], c.windows[2]);
        CHECK(same);
    }
    std::printf(failures ? "sc4_viewprojection FAILED\n" : "sc4_viewprojection ok\n");
    return failures != 0;
}
