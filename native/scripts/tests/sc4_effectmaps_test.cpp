#include <cmath>
#include <cstdio>

#include "sc4/EffectMaps.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
using namespace sc4;

namespace {
struct Terrain final : ITerrainMapSource {
    float water = 100.0f;
    float WaterLevel() override { return water; }
    int CellsX() override { return 8; }
    int CellsZ() override { return 6; }
    float CellSize() override { return 16.0f; }
    float VertexHeight(int x, int z) override { return 150.0f + x * 2.0f + z; }
};
// The surface the Windows normal was run on (scratch/s105/winrun/normal.c): not planar, not symmetric.
struct Bumpy final : ITerrainMapSource {
    float WaterLevel() override { return 0.0f; }
    int CellsX() override { return 8; }
    int CellsZ() override { return 6; }
    float CellSize() override { return 16.0f; }
    float VertexHeight(int a, int b) override { return 100.0f + 3.0f * a + 7.0f * b + 0.5f * a * b + float((a * a + 2 * b) % 5); }
};
}  // namespace

// MapLerpedNormal against the GOG Windows function itself (0x005860a0 run in a 32-bit harness on the same surface).
static void TestNormalAgainstWindows() {
    Bumpy bumpy;
    SetTerrainMapSource(&bumpy);
    auto* maps = new cSC4EffectMaps();
    maps->AddRef();
    CHECK(maps->Init());
    maps->ClearMaps();
    struct Case { float x, z, n[3]; };
    const Case cases[] = {{20, 28, {-0.207691535f, 0.893597186f, -0.397929996f}}, {40, 24, {-0.206391633f, 0.880604267f, -0.426542699f}},
                          {16, 16, {-0.169299796f, 0.902932227f, -0.395032853f}}, {5, 70, {-0.21874392f, 0.900930226f, -0.37480104f}},
                          {100, 3, {-0.253557771f, 0.90153873f, -0.350622863f}}, {0, 0, {-0.119469538f, 0.955756307f, -0.268806458f}},
                          {127, 95, {-0.184706703f, 0.947771549f, -0.260023981f}}};
    for (const Case& c : cases) {
        float n[3];
        maps->MapLerpedNormal(1, c.x, c.z, n);
        bool same = true;
        for (int k = 0; k < 3; ++k) same = same && std::fabs(n[k] - c.n[k]) < 2e-6f;
        if (!same) std::printf("normal at %g,%g: %.9g %.9g %.9g, Windows %.9g %.9g %.9g\n", c.x, c.z, n[0], n[1], n[2], c.n[0], c.n[1], c.n[2]);
        CHECK(same);
    }
    // MapLerpedHeight against Windows 0x00585b00 on the same surface (the x-then-z blend of e297f4f2)
    const float heights[][3] = {{20, 28, 116.78125f}, {40, 24, 121.875f}, {16, 16, 113.5f}, {5, 70, 134.558594f},
                                {100, 3, 122.914062f}, {0, 0, 100.0f}, {127, 95, 190.126953f}};
    for (const auto& c : heights) {
        const float h = maps->MapLerpedHeight(1, c[0], c[1]);
        if (std::fabs(h - c[2]) > 1e-4f) std::printf("height at %g,%g: %.9g, Windows %.9g\n", c[0], c[1], h, c[2]);
        CHECK(std::fabs(h - c[2]) <= 1e-4f);
    }
    maps->Release();
}

int main() {
    TestNormalAgainstWindows();
    Terrain terrain;
    SetTerrainMapSource(&terrain);
    auto* maps = new cSC4EffectMaps();
    maps->AddRef();
    CHECK(maps->Init() && maps->MapCount() == 2 && maps->MapVertsX() == 9 && maps->MapVertsZ() == 7);
    CHECK(maps->MapVertexHeight(1, 3, 2) == 150.0f + 6.0f + 2.0f);

    maps->AddRectToMap(1, {2, 2, 3, 3}, 6.0f, 1);            // 3 per cell in the rectangle, 3 in the ring around it
    CHECK(maps->Dirty() && maps->MapValue(1, 2, 2) == 6.0f);   // ring 0 and ring 1 both cover it
    CHECK(maps->MapValue(1, 1, 1) == 3.0f && maps->MapValue(1, 4, 4) == 3.0f && maps->MapValue(1, 0, 0) == 0.0f);
    CHECK(maps->MapVertexHeight(1, 2, 2) == 150.0f + 4.0f + 2.0f + 6.0f);
    maps->ClearMaps();
    CHECK(maps->MapValue(1, 2, 2) == 0.0f);
    // a rectangle wholly outside the map: the clip zeroes it, so its next ring paints the map's corner (Windows
    // 0x005863d0 with the clip 0x0048ed90)
    maps->AddRectToMap(1, {100, 100, 101, 101}, 4.0f, 1);
    CHECK(maps->MapValue(1, 0, 0) == 2.0f && maps->MapValue(1, 1, 1) == 2.0f && maps->MapValue(1, 2, 2) == 0.0f);
    maps->ClearMaps();

    maps->SetValueAboveTerrain(1, {4, 3, 4, 3}, 8.0f, 2);       // 8, then 8*(2/3), then 8*(4/9) in the rings
    CHECK(maps->MapValue(1, 4, 3) == 8.0f);
    CHECK(maps->MapValue(1, 3, 3) > 5.3f && maps->MapValue(1, 3, 3) < 5.4f);
    CHECK(maps->MapValue(1, 2, 3) > 3.5f && maps->MapValue(1, 2, 3) < 3.6f);
    maps->SetValueAboveTerrain(1, {4, 3, 4, 3}, 1.0f, 0);       // never lowers a cell
    CHECK(maps->MapValue(1, 4, 3) == 8.0f);
    maps->ResetValueToTerrain(1, {0, 0, 8, 6});
    CHECK(maps->MapValue(1, 4, 3) == 0.0f);

    // below the water surface the offset only lifts the vertex towards (water + offset - 50)
    terrain.water = 200.0f;
    maps->AddRectToMap(1, {0, 0, 0, 0}, 5.0f, 0);
    CHECK(maps->MapVertexHeight(1, 0, 0) == 155.0f);            // 150 <= 200 + 5 - 50 -> 155
    CHECK(maps->MapVertexHeight(1, 8, 6) == 150.0f + 16.0f + 6.0f);   // untouched vertex: offset -50+200=150 < 172

    // out-of-range map index is ignored
    maps->AddRectToMap(3, {0, 0, 1, 1}, 1.0f, 0);
    CHECK(maps->MapValue(1, 1, 1) == 0.0f);
    float n[3];
    maps->MapLerpedNormal(1, 20.0f, 20.0f, n);
    CHECK(n[1] > 0.9f && n[1] <= 1.0f);
    CHECK(maps->MapLerpedHeight(1, 16.0f, 16.0f) == maps->MapVertexHeight(1, 1, 1));
    // between vertices (Windows 0x00585b00): the z-neighbours blend by the x fraction, then by the z fraction
    maps->AddRectToMap(1, {2, 2, 2, 2}, 40.0f, 0);   // a bump on one corner: the surface is not planar
    {
        const float h00 = maps->MapVertexHeight(1, 1, 1), h01 = maps->MapVertexHeight(1, 1, 2);
        const float h10 = maps->MapVertexHeight(1, 2, 1), h11 = maps->MapVertexHeight(1, 2, 2);
        const float tx = 0.25f, tz = 0.75f;   // x 20, z 28 at 16 units a cell
        const float low = h00 + (h01 - h00) * tx, high = h10 + (h11 - h10) * tx;
        const float expected = low + (high - low) * tz;
        const float lowOld = h00 + (h01 - h00) * tz, highOld = h10 + (h11 - h10) * tz;
        CHECK(lowOld + (highOld - lowOld) * tx != expected);   // the check can tell the two blends apart
        CHECK(maps->MapLerpedHeight(1, 20.0f, 28.0f) == expected);
    }
    maps->Release();
    std::printf(failures ? "FAILED\n" : "OK\n");
    return failures != 0;
}
