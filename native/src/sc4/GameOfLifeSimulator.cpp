#include "sc4/GameOfLifeSimulator.h"

#include <cstring>

#include "rz/cRZRandom.h"

namespace sc4 {

void cSC4GameOfLifeSimulator::Init(std::uint32_t w, std::uint32_t h, bool randomize) {
    Shutdown();
    width = w == 0 ? 0x10 : w;
    height = h == 0 ? 0x10 : h;
    previous = new std::uint8_t[width * height];
    cells = new std::uint8_t[width * height];
    if (randomize) RandomizeCells();
    else ClearCells();
}

void cSC4GameOfLifeSimulator::Shutdown() {
    delete[] cells;
    cells = nullptr;
    delete[] previous;
    previous = nullptr;
}

void cSC4GameOfLifeSimulator::ClearCells() {
    if (previous) std::memset(previous, 0, width * height);
    if (cells) std::memset(cells, 0, width * height);
}

void cSC4GameOfLifeSimulator::RandomizeCells() {
    cRZRandom random(0xffffffffu);
    for (std::uint32_t z = 0; z < height; ++z)
        for (std::uint32_t x = 0; x < width; ++x) {
            const auto value = static_cast<std::uint8_t>(random.RandomUint32Uniform(2));
            const std::uint32_t i = z * width + x;
            previous[i] = value;
            cells[i] = value;
        }
}

void cSC4GameOfLifeSimulator::DoNextIteration() {
    if (paused) return;
    std::uint8_t* swap = cells;
    cells = previous;
    previous = swap;
    const std::uint8_t* src = previous;
    for (std::uint32_t z = 0; z < height; ++z) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint32_t w = width;
            std::uint8_t* from = previous + (w * z + x);
            std::uint8_t* to = cells + (w * z + x);
            int count;
            if (x == 0 || z == 0 || x == w - 1 || z == height - 1) {   // the edges wrap
                const std::uint32_t left = (w + x - 1) % w, right = (w + x + 1) % w;
                const std::uint32_t up = ((z + height - 1) % height) * w, down = ((z + height + 1) % height) * w, row = w * z;
                count = (src[up + left] != 0) + (src[up + x] != 0) + (src[up + right] != 0) + (src[row + left] != 0) +
                        (src[row + right] != 0) + (src[down + left] != 0) + (src[down + x] != 0) + (src[down + right] != 0);
            } else {
                const std::uint8_t* above = from - w;
                const std::uint8_t* below = from + w;
                count = (above[-1] != 0) + (above[0] != 0) + (above[1] != 0) + (from[-1] != 0) + (from[1] != 0) +
                        (below[-1] != 0) + (below[0] != 0) + (below[1] != 0);
            }
            CellFunction call;
            if (count == 2 || count == 3) {
                const std::uint8_t age = *from;
                if (age == 0 && count == 3) {   // born
                    *to = 1;
                    call = cellOn;
                } else if (age != 0 && age != 0xbf) {   // survives one step older
                    *from = static_cast<std::uint8_t>(age + 1);
                    *to = static_cast<std::uint8_t>(age + 1);
                    call = cellOn;
                } else {   // stays dead (2 neighbours) or stays at the cap
                    *to = age;
                    call = *from == 0 ? cellOff : cellOn;
                }
            } else {
                *to = 0;
                call = cellOff;
            }
            if (call) call(static_cast<int>(x), static_cast<int>(z), context);
        }
    }
}

}  // namespace sc4
