// cRZRandom against the GOG Windows build: RandomDoubleUniform for seed 12345 equals the values the Windows MUL step
// (0x0091372e, run in a 32-bit harness, scratch/s105/winrun) returns, bit for bit.
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "rz/cRZRandom.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

int main() {
    cRZRandom random(12345);
    const std::uint64_t windows[6] = {0x3fed095ec8a00000ull, 0x3fb07bb161000000ull, 0x3fe83d3489a00000ull,
                                      0x3fd997aeb2400000ull, 0x3fce026aca800000ull, 0x3fb5572671000000ull};
    for (std::uint64_t expected : windows) {
        const double value = random.RandomDoubleUniform();
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof bits);
        if (bits != expected) std::printf("got %016llx, Windows %016llx\n", static_cast<unsigned long long>(bits), static_cast<unsigned long long>(expected));
        CHECK(bits == expected);
    }
    std::printf(failures ? "rz_random: FAILED\n" : "rz_random: all passed\n");
    return failures ? 1 : 0;
}
