// cSC4ResponseCurve::GetOutputValue against the Windows build's own answers (phase 6h step 6). The expected bits come from
// running the Windows function (0x005f4250) on the same segment data in tools/names/winrun.c with the x87 at single
// precision: DirectX 7 puts the game thread there (the game never passes DDSCL_FPUPRESERVE, 0x008f3a90), and at that
// precision the port matched Windows on 43,613 random curve inputs (tools/names/harness/curve_gen.cpp). The comments
// show where the CRT's 53-bit default would have answered differently.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "sc4/cSC4ResponseCurve.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

int main() {
    cSC4ResponseCurve curve;
    curve.SetResponseCurveData(std::vector<SC4Point>{{0.3f, 1.7f}, {2.9f, -4.1f}, {7.31f, 13.33f}, {11.0f, 0.123f}});
    const std::uint32_t cases[][2] = {   // input bits, Windows answer bits
        {0xbf800000u, 0x3fd9999au},
        {0x3e99999au, 0x3fd9999au},
        {0x3e9eb852u, 0x3fd6bea0u},
        {0x3fc00000u, 0xbf7a17a0u},   // 53-bit x87 would give 0xbf7a179f
        {0x4039999au, 0xc0833333u},
        {0x403ccccdu, 0xc079c09cu},
        {0x40a00000u, 0x40866667u},
        {0x40e9999au, 0x4154a5ccu},
        {0x411fd70au, 0x406f3a2cu},   // 53-bit x87 would give 0x406f3a2b
        {0x41280000u, 0x3ff4cf00u},   // 53-bit x87 would give 0x3ff4cefe
        {0x41300000u, 0x3dfbe76du},
        {0x41400000u, 0x3dfbe76du},
    };
    for (const auto& c : cases) {
        float in = 0.0f;
        std::memcpy(&in, &c[0], 4);
        const float out = curve.GetOutputValue(in);
        std::uint32_t bits = 0;
        std::memcpy(&bits, &out, 4);
        if (bits != c[1]) std::printf("input %08x: port %08x, Windows %08x\n", c[0], bits, c[1]);
        CHECK(bits == c[1]);
    }
    std::printf(failures ? "sc4_responsecurve FAILED\n" : "sc4_responsecurve ok\n");
    return failures != 0;
}
