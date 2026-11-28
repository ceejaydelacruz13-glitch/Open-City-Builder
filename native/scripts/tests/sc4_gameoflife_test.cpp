// cSC4GameOfLifeSimulator (sc4/GameOfLifeSimulator.h): the step rules, the wrap at the edges, the ages and the callbacks.
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#include "sc4/GameOfLifeSimulator.h"

using sc4::cSC4GameOfLifeSimulator;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_fail; } } while (0)

struct Calls { int on = 0, off = 0; };
static void On(int, int, void* c) { ++static_cast<Calls*>(c)->on; }
static void Off(int, int, void* c) { ++static_cast<Calls*>(c)->off; }

static void Set(cSC4GameOfLifeSimulator& s, int x, int z) { s.cells[z * s.width + x] = 1; }
static int Live(const cSC4GameOfLifeSimulator& s) {
    int n = 0;
    for (std::uint32_t i = 0; i < s.width * s.height; ++i) n += s.cells[i] != 0;
    return n;
}

int main() {
    cSC4GameOfLifeSimulator s;
    s.Init(0, 0, false);   // 0 means 16
    CHECK(s.width == 16 && s.height == 16);
    CHECK(Live(s) == 0);

    // a blinker in the middle: horizontal -> vertical -> horizontal
    Set(s, 4, 5); Set(s, 5, 5); Set(s, 6, 5);
    Calls calls;
    s.cellOn = On; s.cellOff = Off; s.context = &calls;
    s.DoNextIteration();
    CHECK(Live(s) == 3);
    CHECK(s.cells[4 * 16 + 5] && s.cells[5 * 16 + 5] && s.cells[6 * 16 + 5]);
    CHECK(calls.on == 3 && calls.off == 16 * 16 - 3);
    CHECK(s.cells[5 * 16 + 5] == 2);   // the centre survived one step: age 2
    s.DoNextIteration();
    CHECK(s.cells[5 * 16 + 4] && s.cells[5 * 16 + 5] && s.cells[5 * 16 + 6] && Live(s) == 3);

    // a blinker across the left / right edge wraps
    s.ClearCells();
    Set(s, 15, 0); Set(s, 0, 0); Set(s, 1, 0);
    s.DoNextIteration();
    CHECK(Live(s) == 3);
    CHECK(s.cells[15 * 16 + 0] && s.cells[0] && s.cells[16]);

    // paused: nothing moves, no callbacks
    calls = Calls();
    s.paused = true;
    s.DoNextIteration();
    CHECK(calls.on == 0 && calls.off == 0 && Live(s) == 3);
    s.paused = false;

    // a block holds; its ages stop at 0xbf
    s.ClearCells();
    Set(s, 7, 7); Set(s, 8, 7); Set(s, 7, 8); Set(s, 8, 8);
    for (int i = 0; i < 300; ++i) s.DoNextIteration();
    CHECK(Live(s) == 4 && s.cells[7 * 16 + 7] == 0xbf);

    // randomize fills both grids alike with 0 / 1
    s.RandomizeCells();
    CHECK(std::memcmp(s.cells, s.previous, 256) == 0);
    bool binary = true;
    for (int i = 0; i < 256; ++i) binary = binary && s.cells[i] <= 1;
    CHECK(binary && Live(s) > 0 && Live(s) < 256);

    s.Shutdown();
    CHECK(s.cells == nullptr && s.previous == nullptr);
    std::printf(g_fail ? "FAILED %d\n" : "sc4_gameoflife: all checks passed\n", g_fail);
    return g_fail ? 1 : 0;
}
