// nRZSimGL colour-key blits against the GOG Windows functions' own outputs (0x008d0750 ARGB8888, 0x008d0660 ARGB1555,
// run in a 32-bit harness, scratch/s105/winrun): a pixel whose colour matches the key becomes 0, alpha included.
#include <cstdint>
#include <cstdio>

#include "render/SimGL.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

int main() {
    std::uint32_t src[4] = {0xff112233u, 0x80445566u, 0xff445567u, 0x00445566u}, dst[4] = {};
    nRZSimGL::BltColorkeyToAlpha_ARGB8888(dst, 16, src, 16, 4, 1, 0x00445566u);
    CHECK(dst[0] == 0xff112233u && dst[1] == 0 && dst[2] == 0xff445567u && dst[3] == 0);
    std::uint16_t s16[4] = {0x8123, 0x8456, 0x0456, 0x8457}, d16[4] = {};
    nRZSimGL::BltColorkeyToAlpha_ARGB1555(d16, 8, s16, 8, 4, 1, 0x0456);
    CHECK(d16[0] == 0x8123 && d16[1] == 0 && d16[2] == 0 && d16[3] == 0x8457);
    std::printf(failures ? "render_simgl_colorkey: FAILED\n" : "render_simgl_colorkey: all passed\n");
    return failures ? 1 : 0;
}
