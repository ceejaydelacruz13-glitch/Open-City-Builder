// cSC4GameOfLifeSimulator (Mac i386 0x002381fc..0x002385e6): Conway's game of life on a wrapping grid, the engine of the GOL
// cheat's view input control. Two byte grids: the one a step reads and the one it writes swap at the start of each step. A
// live cell holds its age (1 when born, +1 per survived step, capped at 0xbf); the step calls the cell-on callback for every
// cell live after it and the cell-off callback for every dead one.
// Layout (i386, 0x24 bytes): +0 paused, +4 the control's drag mode (draw / erase), +8 width, +0xc height, +0x10 the current
// grid, +0x14 the previous one, +0x18 cell-on callback, +0x1c cell-off callback, +0x20 callback context.
//
// Quirks kept:
//  * A surviving cell's age is written to both grids, the one being read included (the counts only test for non-zero, so the
//    step is not changed by it).
//  * RandomizeCells seeds a fresh cRZRandom with 0xffffffff (the clock and the time) every time.
#pragma once
#include <cstdint>

namespace sc4 {

struct cSC4GameOfLifeSimulator {
    using CellFunction = void (*)(int x, int z, void* context);

    bool paused = false;                 // +0
    int dragMode = 0;                    // +4 (the control's: 0 draws, 1 erases)
    std::uint32_t width = 0;             // +8
    std::uint32_t height = 0;            // +0xc
    std::uint8_t* cells = nullptr;       // +0x10 the current generation (drawn, and written by the mouse)
    std::uint8_t* previous = nullptr;    // +0x14 the one before (a step swaps the two and reads this one)
    CellFunction cellOn = nullptr;       // +0x18
    CellFunction cellOff = nullptr;      // +0x1c
    void* context = nullptr;             // +0x20

    void Init(std::uint32_t width, std::uint32_t height, bool randomize);   // @ 0x002385e6 (0 -> 16)
    void Shutdown();                                                       // @ 0x002381fc
    void ClearCells();                                                     // @ 0x00238232
    void RandomizeCells();                                                 // @ 0x00238580
    void DoNextIteration();                                                // @ 0x002382d8
};

}  // namespace sc4
