// SNDMEMI: the library's allocator over the memory block the game hands to SNDSYSI_init (i386 0x00589450..0x005898b0).
//
// The block starts with a header (H = _sndgs+0x204): +0 the data base (block + 0x18 rounded up to 16), +4 the allocation
// table (8-byte entries {offset from the base, size}, growing DOWNWARD from block + size - 8: entry 0 at the table
// address, entry -1 below it, ...), +8 the block size, +0xc the highest usable offset (size - 0x2f, minus 8 per entry),
// +0x10 its low-water mark, +0x14 minus the number of entries. Entries are kept in increasing offset order (entry 0 is the
// lowest); allocz takes the first gap that fits, free removes the entry. Neither touches the bytes (allocz does not zero
// despite its name: callers clear what they need).
#include "sndsys/SndSys.h"

namespace sndsys {

namespace {
Addr Header() { return rd32(g_sndgs + gs::kMemory); }
}  // namespace

// SNDMEMI_constrain(unsigned*, int*) @ 0x00589450: clip a candidate gap so it ends at the highest usable offset.
void SNDMEMI_constrain(Addr offset, Addr gap) {
    const std::uint32_t limit = rd32(Header() + 0xc);
    if (limit < rd32(offset) + rd32(gap)) wr32(gap, limit - rd32(offset));
}

// SNDMEMI_init(void*, int) @ 0x00589482
void SNDMEMI_init(Addr block, std::int32_t size) {
    wr32(g_sndgs + gs::kMemory, block);
    wr32(block + 8, static_cast<std::uint32_t>(size));
    wr32(Header() + 4, block + static_cast<std::uint32_t>(size) - 8);
    wr32(Header(), block + 0x18);
    wr32(Header(), rd32(Header()) + 0xf);
    wr32(Header(), rd32(Header()) & 0xfffffff0u);
    wr32(Header() + 0xc, static_cast<std::uint32_t>(size - 0x2f));
    wr32(Header() + 0x10, static_cast<std::uint32_t>(size - 0xf));
}

// SNDMEMI_restore() @ 0x005894ea
void SNDMEMI_restore() { _SNDMEM_gethighwater(); }

// _SNDMEMI_allocz @ 0x005894f4
Addr _SNDMEMI_allocz(std::int32_t bytes) {
    const std::int32_t size = static_cast<std::int32_t>((static_cast<std::uint32_t>(bytes) + 0xfu) & 0xfffffff0u);
    Frame locals(8);
    const Addr off = locals.at();       // -0x20
    const Addr gap = locals.at() + 4;   // -0x1c
    std::int32_t slot = 0;              // -0x30: byte offset of the new entry from the table address
    Addr H = Header();
    if (rds32(H + 0x14) == 0) {
        wr32(off, 0);
        wr32(gap, rd32(H + 0xc));
        SNDMEMI_constrain(off, gap);
        if (size > rds32(gap)) return 0;
        slot = 0;
    } else {
        std::int32_t k = 0;
        std::int32_t esi = 0;
        bool found = false;
        for (;;) {
            H = Header();
            if (!(k > rds32(H + 0x14))) break;
            slot = esi;
            const Addr e = static_cast<Addr>(esi) + rd32(H + 4);
            if (k == 0) {
                wr32(off, 0);
                wr32(gap, rd32(e));
            } else {
                const std::uint32_t end = rd32(e + 8) + rd32(e + 0xc);
                wr32(off, end);
                wr32(gap, rd32(e) - end);
            }
            SNDMEMI_constrain(off, gap);
            esi -= 8;
            if (size <= rds32(gap)) {
                // open slot k: entries k .. count+1 move one place down
                std::int32_t j = rds32(Header() + 0x14);
                std::int32_t s = j * 8;
                while (j < k) {
                    const Addr c = static_cast<Addr>(s) + rd32(Header() + 4);
                    wr32(c, rd32(c + 8));
                    wr32(c + 4, rd32(c + 0xc));
                    ++j;
                    s += 8;
                }
                found = true;
                break;
            }
            --k;
        }
        if (!found) {
            const std::int32_t s = k * 8;
            const Addr e = static_cast<Addr>(s) + rd32(H + 4);
            const std::uint32_t end = rd32(e + 8) + rd32(e + 0xc);
            wr32(off, end);
            wr32(gap, rd32(H + 0xc) - end);
            SNDMEMI_constrain(off, gap);
            if (size > rds32(gap)) return 0;
            slot = s;
        }
    }
    const Addr entry = static_cast<Addr>(slot) + rd32(Header() + 4);
    wr32(entry, rd32(off));
    wr32(entry + 4, static_cast<std::uint32_t>(size));
    H = Header();
    wr32(H + 0x14, rd32(H + 0x14) - 1);
    wr32(H + 0xc, rd32(H + 0xc) - 8);
    const Addr result = rd32(off) + rd32(H);
    const std::int32_t left = rds32(H + 0xc) - static_cast<std::int32_t>(rd32(off) + static_cast<std::uint32_t>(size));
    if (left < rds32(H + 0x10)) wr32(H + 0x10, static_cast<std::uint32_t>(left));
    return result;
}

// _SNDMEMI_free @ 0x005896a8: a pointer that is not the start of a block is ignored.
void _SNDMEMI_free(Addr p) {
    Addr H = Header();
    const std::uint32_t rel = p - rd32(H);
    const std::int32_t count = rds32(H + 0x14);
    for (std::int32_t i = 0; i > count; --i) {
        if (rd32(rd32(H + 4) + static_cast<Addr>(i * 8)) != rel) continue;
        wr32(H + 0x14, static_cast<std::uint32_t>(count + 1));
        H = Header();
        wr32(H + 0xc, rd32(H + 0xc) + 8);
        std::int32_t s = i * 8;
        while (i > rds32(Header() + 0x14)) {
            const Addr c = static_cast<Addr>(s) + rd32(Header() + 4);
            wr32(c, rd32(c - 8));
            wr32(c + 4, rd32(c - 4));
            --i;
            s -= 8;
        }
        return;
    }
}

// _SNDMEM_gethighwater @ 0x00589870: percentage of the block ever used (-10 before init).
std::int32_t _SNDMEM_gethighwater() {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    const Addr H = Header();
    const std::int32_t size = rds32(H + 8);
    return ((size - rds32(H + 0x10)) * 100) / size;
}

}  // namespace sndsys
