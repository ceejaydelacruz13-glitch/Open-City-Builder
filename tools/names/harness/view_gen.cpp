// tools/names/harness/view_gen.cpp — phase 6h step 6: random cameras and points through the port's SC4ViewUtilities
// projections, written as a tools/names/winrun.c spec that runs the Windows functions on the same object state (Windows
// offsets: eye +0x3c, sin/cos yaw +0x448/+0x44c, sin/cos pitch +0x450/+0x454, sub-view left +0x108, high +0x114,
// near +0x118, scales +0x458..+0x460, inverse scales +0x464..+0x46c).
//   view_gen N SEED spec.txt port.txt     (port.txt: the three output floats' bits per spec line)
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

#define private public
#define protected public
#include "sc4/ViewUtilities.h"
#undef private
#undef protected

int main(int argc, char** argv) {
    if (argc < 5) return 2;
    const int n = std::atoi(argv[1]);
    std::mt19937 rng(static_cast<unsigned>(std::atoi(argv[2])));
    FILE* spec = std::fopen(argv[3], "w");
    FILE* port = std::fopen(argv[4], "w");
    std::uniform_real_distribution<float> wide(-5000.0f, 5000.0f), angle(-3.2f, 3.2f), scale(0.01f, 4.0f), small(-800.0f, 800.0f);
    struct Fn { std::uint32_t addr; int kind; };
    const Fn fns[] = {{0x007f77d0, 0}, {0x007f6710, 1}, {0x007f66c0, 2}, {0x007f7850, 3}, {0x007f78e0, 4}, {0x007f79b0, 5}};
    for (int c = 0; c < n; ++c) {
        SC4ViewUtilities v;
        v.eye_ = cS3DVector3{wide(rng), wide(rng) * 0.2f, wide(rng)};
        const float yaw = angle(rng), pitch = angle(rng);
        v.sinYaw_ = std::sin(yaw); v.cosYaw_ = std::cos(yaw); v.sinPitch_ = std::sin(pitch); v.cosPitch_ = std::cos(pitch);
        v.view_.subLeft = small(rng); v.view_.subHigh = small(rng); v.view_.nearPlane = small(rng);
        v.scaleX_ = scale(rng); v.scaleY_ = scale(rng); v.scaleZ_ = scale(rng);
        v.invScaleX_ = 1.0f / v.scaleX_; v.invScaleY_ = 1.0f / v.scaleY_; v.invScaleZ_ = 1.0f / v.scaleZ_;
        unsigned char obj[0x470] = {};
        auto put = [&](int off, float f) { std::memcpy(obj + off, &f, 4); };
        put(0x3c, v.eye_.x); put(0x40, v.eye_.y); put(0x44, v.eye_.z);
        put(0x448, v.sinYaw_); put(0x44c, v.cosYaw_); put(0x450, v.sinPitch_); put(0x454, v.cosPitch_);
        put(0x108, v.view_.subLeft); put(0x114, v.view_.subHigh); put(0x118, v.view_.nearPlane);
        put(0x458, v.scaleX_); put(0x45c, v.scaleY_); put(0x460, v.scaleZ_);
        put(0x464, v.invScaleX_); put(0x468, v.invScaleY_); put(0x46c, v.invScaleZ_);
        for (const Fn& f : fns) {
            float p[3] = {wide(rng), wide(rng) * 0.1f, wide(rng)};
            std::fprintf(spec, "%08x thiscall fpu24 this:%zu:", f.addr, sizeof obj);
            for (unsigned char b : obj) std::fprintf(spec, "%02x", b);
            std::fprintf(spec, " buf:12:");
            const unsigned char* pb = reinterpret_cast<const unsigned char*>(p);
            for (int k = 0; k < 12; ++k) std::fprintf(spec, "%02x", pb[k]);
            std::fprintf(spec, "\n");
            switch (f.kind) {
                case 0: v.ProjectPointToViewCoordinates(p); break;
                case 1: v.ProjectPointToFixedViewCoordinates(p); break;
                case 2: v.ProjectPointFromViewCoordinatesToViewportCoordinates(p); break;
                case 3: v.ProjectPointToViewportCoordinates(p); break;
                case 4: v.ProjectPointToViewportCoordinates2D(p); break;
                case 5: v.UnProjectPointFromViewportCoordinatesToWorldCoordinates(p); break;
            }
            std::uint32_t b[3];
            std::memcpy(b, p, 12);
            std::fprintf(port, "%08x%08x%08x\n", b[0], b[1], b[2]);
        }
    }
    std::fclose(spec);
    std::fclose(port);
    return 0;
}
