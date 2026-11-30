// tools/names/harness/curve_gen.cpp — phase 6h step 6: random response curves built by the port's
// cSC4ResponseCurve::SetResponseCurveData, evaluated by the port's GetOutputValue, and written as a tools/names/winrun.c
// spec that evaluates the same segment data with the Windows GetOutputValue (0x005f4250).
//   curve_gen N SEED spec.txt port.txt     (port.txt: one float's bits per spec line)
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#define private public   // the tool reads the segment table the Windows object holds
#include "sc4/cSC4ResponseCurve.h"
#undef private

int main(int argc, char** argv) {
    if (argc < 5) return 2;
    const int n = std::atoi(argv[1]);
    std::mt19937 rng(static_cast<unsigned>(std::atoi(argv[2])));
    FILE* spec = std::fopen(argv[3], "w");
    FILE* port = std::fopen(argv[4], "w");
    std::uniform_real_distribution<float> y(-1000.0f, 1000.0f), gap(0.0f, 50.0f), start(-200.0f, 200.0f), u(0.0f, 1.0f);
    std::uniform_int_distribution<int> points(1, 8);
    for (int c = 0; c < n; ++c) {
        std::vector<SC4Point> p;
        float x = start(rng);
        const int count = points(rng);
        for (int i = 0; i < count; ++i) {
            p.push_back({x, (c % 7 == 0) ? std::round(y(rng)) : y(rng)});
            x += (c % 5 == 0 && u(rng) < 0.3f) ? 0.0f : gap(rng);   // some repeated x
        }
        cSC4ResponseCurve curve;
        curve.SetResponseCurveData(p);
        const auto& d = curve.data_;
        if (d.empty()) continue;   // the Windows function reads data[0] even when empty: not a case to compare
        std::vector<float> inputs = {p.front().x - 10.0f, p.front().x, p.back().x, p.back().x + 5.0f};
        for (int k = 0; k < 6; ++k) inputs.push_back(p.front().x + u(rng) * (p.back().x - p.front().x + 1.0f));
        for (const SC4Point& q : p) inputs.push_back(q.x);
        for (float in : inputs) {
            std::fprintf(spec, "005f4250 thiscall this:16:");
            const std::uint32_t zero = 0, cnt = static_cast<std::uint32_t>(d.size());
            for (std::uint32_t w : {zero, zero, zero, cnt}) std::fprintf(spec, "%02x%02x%02x%02x", w & 0xff, (w >> 8) & 0xff, (w >> 16) & 0xff, w >> 24);
            std::fprintf(spec, " mem:%zu:", d.size() * 20);
            for (const auto& e : d) {
                const float f[5] = {e.x, e.y, e.previousX, e.previousY, e.slope};
                const unsigned char* b = reinterpret_cast<const unsigned char*>(f);
                for (int k = 0; k < 20; ++k) std::fprintf(spec, "%02x", b[k]);
            }
            std::uint32_t inBits;
            std::memcpy(&inBits, &in, 4);
            std::fprintf(spec, " set:0:0:1 i:0x%08x\n", inBits);
            const float out = curve.GetOutputValue(in);
            std::uint32_t outBits;
            std::memcpy(&outBits, &out, 4);
            std::fprintf(port, "%08x\n", outBits);
        }
    }
    std::fclose(spec);
    std::fclose(port);
    return 0;
}
