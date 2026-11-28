// Sound banks and their timbres (i386 0x00596480..0x0059a868 and the driver's timbre table).
//
// A bank (BANKVER5, "BNKl" version 5) sits inside a module bank file: +6 u16 patch count, +0x14 one 4-byte offset per
// patch, relative to the offset's own position. A patch starts with "PT\0\0" and is a list of tags (SNDI_gettag): a tag
// byte, a length byte (0xff: a 4-byte big-endian length follows) and a big-endian value; 0xfc is padding, 0xfd opens a
// timbre, 0xfe ends a timbre with more to follow, 0xff ends the patch. SNDI_parsetimbre turns one timbre into an
// SNDIPATCHHEADER (0xa0 bytes): tags 0x00..0x25 are playback parameters, 0x80..0xa7 describe the sample (0x82 channels,
// 0x84 rate, 0x85 samples, 0x86 / 0x87 loop start / end, 0x88 / 0x89 / 0x94 / 0x95 per-channel data offsets, 0x8a its
// data pointer, 0x8c render flags, 0xa0 codec, 0xa1 render bits), tag 0x14 user data (up to 4) and 0x98..0x9b the
// channel extras.
#include "sndsys/SndSys.h"

#include "platform/Unwired.h"

namespace sndsys {

// SNDI_getb(void*, int) @ 0x005962c8: big-endian, sign-extended for 1..3 bytes.
std::int32_t SNDI_getb(Addr p, std::int32_t bytes) {
    std::int32_t v = 0;
    for (std::int32_t i = 0; i != bytes; ++i) v = static_cast<std::int32_t>(static_cast<std::uint32_t>(v) * 0x100u + rd8(p + static_cast<Addr>(i)));
    if (bytes == 1) {
        if (v > 0x7f) v -= 0x100;
    } else if (bytes == 2) {
        if (v > 0x7fff) v -= 0x10000;
    } else if (bytes == 3 && v > 0x7fffff) {
        v -= 0x1000000;
    }
    return v;
}

// SNDI_gettag(SNDTAGINFO*) @ 0x00599f1c: 0 at the end tag (the cursor stays on it), 1 otherwise.
std::int32_t SNDI_gettag(Addr info) {
    Addr p;
    while (p = rd32(info), rd8(p) == 0xfc) wr32(info, p + 1);
    const std::uint32_t tag = rd8(p);
    wr32(info + 4, tag);
    if (tag == 0xff) return 0;
    Addr q = p + 1;
    wr32(info, q);
    if (tag != 0xfd && tag != 0xfe) {
        const std::uint32_t length = rd8(p + 1);
        wr32(info + 0x10, length);
        if (length == 0xff) {
            wr32(info + 0x10, static_cast<std::uint32_t>(SNDI_getb(p + 2, 4)));
            q = rd32(info) + 4;
            wr32(info, q);
        }
        q += 1;
        wr32(info, q);
        wr32(info + 0xc, q);
        std::uint32_t n = rd32(info + 0x10);
        if (n < 5) {
            wr32(info + 8, static_cast<std::uint32_t>(SNDI_getb(q, static_cast<std::int32_t>(n))));
            q = rd32(info);
            n = rd32(info + 0x10);
        }
        wr32(info, q + n);
    }
    return 1;
}

// SNDI_parsetimbre(void**, SNDIPATCHHEADER*) @ 0x005995fc: 1 when another timbre follows (0xfe), 0 at the end of the
// patch. The local tables (values and data pointers per tag) start with the original's defaults; a tag that is neither
// read nor defaulted keeps whatever the stack held in the original (zero here: the frame is cleared).
std::int32_t SNDI_parsetimbre(Addr cursor, Addr h) {
    Frame frame(0x2c8);
    const Addr lowValue = frame.at();             // -0xd4: tags 0x00..0x25
    const Addr lowData = frame.at() + 0x98;       // -0x16c
    const Addr highValue = frame.at() + 0x130;    // -0x20c: tags 0x80..0xa7
    const Addr highData = frame.at() + 0x1d0;     // -0x2ac
    const Addr info = frame.at() + 0x270;         // -0x3c SNDTAGINFO
    const Addr offsets = frame.at() + 0x284;      // -0x28: 4 per-channel offsets
    auto lowV = [&](std::uint32_t t) { return lowValue + t * 4; };
    auto lowD = [&](std::uint32_t t) { return lowData + t * 4; };
    auto highV = [&](std::uint32_t t) { return highValue + (t - 0x80) * 4; };
    auto highD = [&](std::uint32_t t) { return highData + (t - 0x80) * 4; };

    for (int i = 0; i < 4; ++i) wr32(offsets + static_cast<Addr>(i) * 4, 0);
    const Addr start = rd32(cursor);
    wr32(info, start);
    wr32(h + 0x9c, start);
    for (std::uint32_t t = 0; t < 0x26; ++t) wr32(lowD(t), 0);
    for (std::uint32_t t = 0x80; t < 0xa8; ++t) wr32(highD(t), 0);
    for (int i = 0; i < 4; ++i) {
        wr32(h + 0x7c + static_cast<Addr>(i) * 4, 0);
        wr16(h + 0x8c + static_cast<Addr>(i) * 2, 0);
    }
    static constexpr std::pair<std::uint32_t, std::uint32_t> kLowDefaults[] = {
        {0x01, 0}, {0x02, 0x7f}, {0x03, 0}, {0x04, 0x7f}, {0x06, 0}, {0x07, 0x3c}, {0x08, 0xffffffffu}, {0x09, 1},
        {0x0a, 0}, {0x0c, 0x40}, {0x0d, 0}, {0x0e, 0x7f}, {0x0f, 0}, {0x10, 0}, {0x11, 0}, {0x12, 0}, {0x13, 0},
        {0x17, 0}, {0x1a, 0xffffffffu}, {0x1c, 0x7f}, {0x1d, 0}, {0x1e, 0}, {0x1f, 0}, {0x20, 0}, {0x21, 0},
        {0x22, 0}, {0x23, 0}, {0x24, 0}, {0x25, 1}};
    for (const auto& [t, v] : kLowDefaults) wr32(lowV(t), v);
    wr32(lowV(0x19), g_snddefaultenvelope);
    wr8(h + 0x17, 0);
    static constexpr std::pair<std::uint32_t, std::uint32_t> kHighDefaults[] = {
        {0x80, 0}, {0x82, 1}, {0x84, 0x5622}, {0x85, 0}, {0x86, 0xffffffffu}, {0x87, 0xffffffffu}, {0x88, 0},
        {0x9c, 0}, {0x89, 0}, {0x9d, 0}, {0x94, 0}, {0x9e, 0}, {0x95, 0}, {0x9f, 0}, {0xa0, 10}, {0x8c, 0}, {0xa1, 0}};
    for (const auto& [t, v] : kHighDefaults) wr32(highV(t), v);

    std::int32_t result = 0;
    for (;;) {
        if (SNDI_gettag(info) == 0) {
            result = 0;
            break;
        }
        const std::uint32_t tag = rd32(info + 4);
        if (static_cast<std::int32_t>(tag) <= 0x25) {
            wr32(lowV(tag), rd32(info + 8));
            const std::uint32_t data = rd32(info + 0xc);
            wr32(lowD(tag), data);
            if (tag == 0x14) {
                const std::int32_t n = rds8(h + 0x17);
                wr32(h + 0x34 + static_cast<Addr>(n * 4), data);
                wr32(h + 0x44 + static_cast<Addr>(n * 4), rd32(info + 0x10));
                wr8(h + 0x17, static_cast<std::uint32_t>(rd8(h + 0x17) + 1));
            }
            continue;
        }
        if (tag - 0x80u <= 0x27u) {
            wr32(highV(tag), rd32(info + 8));
            const std::uint32_t data = rd32(info + 0xc);
            wr32(highD(tag), data);
            if (tag >= 0x98 && tag <= 0x9b) {
                const Addr k = tag - 0x98;
                wr32(h + 0x7c + k * 4, data);
                wr16(h + 0x8c + k * 2, rd32(info + 0x10));
            }
            continue;
        }
        if (tag == 0xfe) {
            result = 1;
            break;
        }
    }
    wr8(h + 0x8, rd32(lowV(0x01)));
    wr8(h + 0x9, rd32(lowV(0x02)));
    wr8(h + 0xa, rd32(lowV(0x03)));
    wr8(h + 0xb, rd32(lowV(0x04)));
    wr8(h + 0xc, rd32(lowV(0x06)));
    wr8(h + 0xd, rd32(lowV(0x07)));
    wr8(h + 0xe, rd32(lowV(0x08)));
    wr8(h + 0xf, rd32(lowV(0x09)));
    wr8(h + 0x10, rd32(lowV(0x0a)));
    wr8(h + 0x11, rd32(lowV(0x0c)));
    wr8(h + 0x12, rd32(lowV(0x0d)));
    wr8(h + 0x14, rd32(lowV(0x0e)));
    wr8(h + 0x15, rd32(lowV(0x0f)));
    wr16(h + 0x4, rd32(lowV(0x10)));
    wr16(h + 0x6, rd32(lowV(0x11)));
    wr32(h + 0x20, rd32(lowD(0x12)) + rd32(lowV(0x12)));
    wr8(h + 0x16, rd32(lowV(0x13)));
    wr32(h + 0x24, rd32(lowD(0x17)) + rd32(lowV(0x17)));
    wr32(h + 0x28, rd32(lowD(0x19)) + rd32(lowV(0x19)));
    wr32(h + 0x78, rd32(lowV(0x1a)));
    wr8(h + 0x1a, rd32(lowV(0x1c)));
    wr32(h + 0x2c, rd32(lowD(0x1d)) + rd32(lowV(0x1d)));
    wr8(h + 0x1b, rd32(lowV(0x1e)));
    wr8(h + 0x1c, rd32(lowV(0x1f)));
    wr32(h + 0x30, rd32(lowD(0x20)) + rd32(lowV(0x20)));
    wr8(h + 0x1d, rd32(lowV(0x21)));
    wr16(h + 0x54, rd32(lowV(0x22)));
    wr8(h + 0x1e, rd32(lowV(0x23)));
    wr16(h + 0x0, rd32(lowV(0x24)));
    wr8(h + 0x1f, rd32(lowV(0x25)));
    wr8(h + 0x2, rd32(highV(0x80)));
    const std::uint8_t channels = static_cast<std::uint8_t>(rd32(highV(0x82)));
    wr8(h + 0x3, channels);
    wr8(h + 0x13, rd32(highV(0xa0)));
    wr16(h + 0x56, rd32(highV(0x84)));
    wr32(h + 0x58, rd32(highV(0x85)));
    wr32(h + 0x5c, rd32(highV(0x86)));
    wr32(h + 0x60, rd32(highV(0x87)));
    wr16(h + 0x18, rd32(highV(0x8c)));
    const std::uint32_t renderBits = rd32(highV(0xa1));
    wr32(h + 0x64, rd32(highD(0x8a)));
    wr32(h + 0x68, rd32(highV(0x88)));
    wr32(offsets + 0, rd32(highV(0x9c)));
    wr32(h + 0x6c, rd32(highV(0x89)));
    wr32(offsets + 4, rd32(highV(0x9d)));
    wr32(h + 0x70, rd32(highV(0x94)));
    wr32(offsets + 8, rd32(highV(0x9e)));
    wr32(h + 0x74, rd32(highV(0x95)));
    wr32(offsets + 0xc, rd32(highV(0x9f)));
    const std::int32_t count = static_cast<std::int8_t>(channels);
    for (std::int32_t c = 0; c < count; ++c) {
        const Addr o = offsets + static_cast<Addr>(c) * 4;
        if (rd8(g_sndgs + 0x48) == 2 && channels == 2) wr32(o, 0);
        const std::uint16_t speaker = rd16(g_sndgs + 0x200 + static_cast<Addr>((count * 4 + c) * 2));
        wr16(h + 0x94 + static_cast<Addr>(c) * 2, static_cast<std::uint16_t>(speaker + rd16(o)));
    }
    if (renderBits != 0 && rd16(h + 0x18) == 0) {
        wr16(h + 0x18, 0);
        if (renderBits & 1) wr16(h + 0x18, 1);
        if (renderBits & 2) wr16(h + 0x18, rd16(h + 0x18) | 2u);
        if (static_cast<std::int8_t>(renderBits) < 0) wr16(h + 0x18, rd16(h + 0x18) | 0x20u);
        if (renderBits & 0x40) wr16(h + 0x18, rd16(h + 0x18) | 0x40u);
    }
    wr32(cursor, rd32(info));
    return result;
}

// SNDBANKI_alloc() @ 0x005973a8: the first free bank slot, -9 when all _sndgs+0x28 slots are taken.
std::int32_t SNDBANKI_alloc() {
    const std::int32_t slots = rd16(g_sndgs + 0x28);
    Addr entry = rd32(g_sndgs + gs::kBankTable);
    for (std::int32_t i = 0; i < slots; ++i, entry += 8) {
        if (rd32(entry) == 0) return i;
    }
    return -9;
}

// SNDBANKI_getppatch(BANKVER5*, int) @ 0x005973e2
Addr SNDBANKI_getppatch(Addr bank, std::int32_t index) {
    if (index < static_cast<std::int32_t>(rd16(bank + 6))) {
        const Addr slot = bank + static_cast<Addr>(index) * 4 + 0x14;
        if (rd32(slot) != 0) return slot + rd32(slot);
    }
    return 0;
}

// SNDBANKI_userdatacallback(SNDIPATCHHEADER*, int) @ 0x0059740c: every user-data block of the timbre (newest first) to
// every registered user callback. The game registers none.
void SNDBANKI_userdatacallback(Addr h, std::int32_t reason) {
    while (rds8(h + 0x17) > 0) {
        const std::int8_t n = static_cast<std::int8_t>(rds8(h + 0x17) - 1);
        wr8(h + 0x17, static_cast<std::uint8_t>(n));
        Frame args(0xc);
        wr32(args, static_cast<std::uint32_t>(reason));
        wr32(args + 4, rd32(h + 0x34 + static_cast<Addr>(n * 4)));
        wr32(args + 8, rd32(h + 0x44 + static_cast<Addr>(n * 4)));
        for (std::int32_t i = 0; i < rds8(g_sndgs + gs::kNumUserCallbacks); ++i) {
            static platform::UnwiredSite site{"sndsys: SNDBANKI_userdatacallback user callback", __FILE__, __LINE__};
            platform::ReportUnwired(site);
        }
    }
}

// SNDBANKI_valid(int) @ 0x0059a03c: 0 when the bank is present and not busy, -8 when absent, -0x12 while busy.
std::int32_t SNDBANKI_valid(std::int32_t bank) {
    if (bank < 0 || static_cast<std::int32_t>(rd16(g_sndgs + 0x28)) <= bank) return -8;
    const Addr entry = rd32(g_sndgs + gs::kBankTable) + static_cast<Addr>(bank) * 8;
    if (rd32(entry) == 0) return -8;
    return rd8(entry + 4) == 0 ? 0 : -0x12;
}

// _SNDbankadd @ 0x00597488: register the bank and resolve every timbre of every patch for the platform. 8 on success.
std::int32_t _SNDbankadd(Addr outHandle, Addr bank) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    wr32(g_sndgs + 0x1c4, code::SNDbankremove);
    const std::int32_t slot = SNDBANKI_alloc();
    wr32(outHandle, static_cast<std::uint32_t>(slot));
    const Addr entry = rd32(g_sndgs + gs::kBankTable) + static_cast<Addr>(slot) * 8;
    wr32(entry, bank);
    wr8(entry + 4, 1);
    Frame frame(0xa0 + 4);
    const Addr header = frame.at();
    const Addr cursor = frame.at() + 0xa0;
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(rd16(bank + 6)); ++i) {
        const Addr patch = SNDBANKI_getppatch(bank, i);
        wr32(cursor, patch);
        if (patch == 0) continue;
        wr32(cursor, patch + 4);
        std::int32_t more;
        do {
            more = SNDI_parsetimbre(cursor, header);
            SNDPLATFORM_resolvetimbre(header, bank);
            SNDBANKI_userdatacallback(header, 0);
        } while (more != 0);
    }
    wr8(entry + 4, 0);
    return 8;
}

// _SNDbankremove @ 0x00596480: -1 removes every bank. Voices still playing from the bank are stopped first.
std::int32_t _SNDbankremove(std::int32_t bank) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    if (bank == -1) {
        for (std::int32_t i = 0; i < static_cast<std::int32_t>(rd16(g_sndgs + 0x28)); ++i) _SNDbankremove(i);
        return 0;
    }
    if (SNDBANKI_valid(bank) != 0) return -8;
    _SNDSYS_entercritical();
    const Addr entry = rd32(g_sndgs + gs::kBankTable) + static_cast<Addr>(bank) * 8;
    const Addr b = rd32(entry);
    for (std::int32_t v = 0; v < rds16(g_sndgs + 0x170); ++v) {
        const Addr voice = static_cast<Addr>(v) * 0x80 + rd32(g_sndgs + 0x1d4);
        if (bank == rds16(voice + 0xe)) {
            static platform::UnwiredSite site{"sndsys: _SNDbankremove -> _SNDstop (voices not ported yet)", __FILE__, __LINE__};
            platform::ReportUnwired(site);
        }
    }
    Frame frame(0xa0 + 4);
    const Addr header = frame.at();
    const Addr cursor = frame.at() + 0xa0;
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(rd16(b + 6)); ++i) {
        const Addr patch = SNDBANKI_getppatch(b, i);
        wr32(cursor, patch);
        if (patch == 0) continue;
        wr32(cursor, patch + 4);
        std::int32_t more;
        do {
            more = SNDI_parsetimbre(cursor, header);
            SNDPLATFORM_removetimbre(header);
            SNDBANKI_userdatacallback(header, 2);
        } while (more != 0);
    }
    wr32(entry, 0);
    wr8(entry + 4, 0);
    _SNDSYS_leavecritical();
    return 0;
}

// _SNDbankheadersize @ 0x0059662c: the bank's header (+8) plus patch data (+0xc) sizes.
std::int32_t _SNDbankheadersize(std::int32_t bank) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    const Addr b = rd32(rd32(g_sndgs + gs::kBankTable) + static_cast<Addr>(bank) * 8);
    return rds32(b + 8) + rds32(b + 0xc);
}

// _SNDbankheadercopy @ 0x00596660: move the bank to `dst` and point its slot there.
std::int32_t _SNDbankheadercopy(Addr dst, std::int32_t bank) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    const std::int32_t size = _SNDbankheadersize(bank);
    if (size < 0) return size;
    const Addr entry = rd32(g_sndgs + gs::kBankTable) + static_cast<Addr>(bank) * 8;
    Memmove(dst, rd32(entry), static_cast<std::uint32_t>(size));
    wr32(entry, dst);
    return 0;
}

// SNDI_validrendermode(int*, SNDIPATCHHEADER*) @ 0x0059a10c: the next render mode (from *mode on, of the _sndgs+0x4d
// modes listed at _sndgs+0x50) the timbre's flags (+0x18) allow; *mode moves past it. 0 when none is left.
std::uint32_t SNDI_validrendermode(Addr mode, Addr h) {
    for (;;) {
        const std::int32_t i = rds32(mode);
        if (static_cast<std::int32_t>(rd8(g_sndgs + 0x4d)) <= i) return 0;
        const std::uint16_t m = rd16(g_sndgs + 0x50 + static_cast<Addr>(i) * 2);
        std::uint16_t bus = m & 0x71c;
        const std::uint16_t flags = rd16(h + 0x18);
        bool ok = false;
        if ((flags & 0x71c) == 0 || (bus = static_cast<std::uint16_t>(bus & flags)) != 0) {
            std::uint16_t kind = m & 0xe0;
            if ((flags & 0xe0) == 0 || (kind = static_cast<std::uint16_t>(kind & flags)) != 0) {
                std::uint16_t result = static_cast<std::uint16_t>(bus | kind);
                ok = true;
                if (m & 0x10) {
                    if ((flags & 3) == 0) {
                        result = static_cast<std::uint16_t>(result | (m & 3));
                    } else {
                        const std::uint16_t speakers = static_cast<std::uint16_t>(m & 3 & flags);
                        result = static_cast<std::uint16_t>(result | speakers);
                        if (speakers == 0) ok = false;
                    }
                }
                if (ok && (rd8(h + 3) == 1 || static_cast<std::int8_t>(result) >= 0) && result != 0) {
                    wr32(mode, static_cast<std::uint32_t>(i + 1));
                    return result;
                }
            }
        }
        wr32(mode, static_cast<std::uint32_t>(i + 1));
    }
}

// SNDPLATFORM_resolvetimbre(SNDIPATCHHEADER*, char*) @ 0x005983c0: a mono timbre allowed a hardware render mode (bit 1)
// gets a DirectSound buffer holding the decoded sample. Always 8.
std::int32_t SNDPLATFORM_resolvetimbre(Addr h, Addr bank) {
    Frame frame(0x14);
    const Addr data = frame.at();
    const Addr mode = frame.at() + 0x10;
    const std::int32_t channels = rds8(h + 3);
    for (std::int32_t c = 0; c < channels; ++c) wr32(data + static_cast<Addr>(c) * 4, bank + rd32(h + 0x68 + static_cast<Addr>(c) * 4));
    wr32(mode, 0);
    for (;;) {
        const std::uint32_t m = SNDI_validrendermode(mode, h);
        if (m == 0) break;
        if ((m & 1) && rd8(h + 3) == 1) {
            const Addr timbre = SNDDRV_addtimbre(rd32(h + 0x9c));
            const std::int32_t buffer = SNDDX_create3dbuf(rd8(h + 0x13), rd16(h + 0x56), rds32(h + 0x58), rds32(h + 0x5c),
                                                          rds32(h + 0x60), rd32(data));
            wr32(timbre + 4, static_cast<std::uint32_t>(buffer));
            if (buffer == 0) SNDDRV_removetimbre(rd32(h + 0x9c));
        }
    }
    return 8;
}

// SNDPLATFORM_removetimbre(SNDIPATCHHEADER*) @ 0x0059847a
std::int32_t SNDPLATFORM_removetimbre(Addr h) {
    const Addr timbre = SNDDRV_lookuptimbre(rd32(h + 0x9c));
    if (timbre == 0 || rd32(timbre + 4) == 0) return 0;
    SNDDRV_removetimbre(rd32(h + 0x9c));
    return SNDDX_removebuf(rds32(timbre + 4));
}

// SNDDRV_addtimbre(unsigned) @ 0x0058ffbe: the timbre table (_snddrv+0x24, _snddrv+0x20 entries of 8 bytes: key,
// hardware slot). Note the original indexes it through *_snddrv's slot pointer exactly like this.
Addr SNDDRV_addtimbre(std::uint32_t key) {
    Addr entry = rd32(g_snddrv + 0x24);
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(rd16(g_snddrv + 0x20)); ++i, entry += 8) {
        if (rd32(entry) == 0) {
            wr32(entry, key);
            return entry;
        }
    }
    return 0;
}

// SNDDRV_removetimbre(unsigned) @ 0x0059001e
void SNDDRV_removetimbre(std::uint32_t key) {
    Addr entry = rd32(g_snddrv + 0x24);
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(rd16(g_snddrv + 0x20)); ++i, entry += 8) {
        if (rd32(entry) == key) {
            wr32(entry, 0);
            return;
        }
    }
}

// SNDDRV_lookuptimbre(unsigned) @ 0x0059005a
Addr SNDDRV_lookuptimbre(std::uint32_t key) {
    Addr entry = rd32(g_snddrv + 0x24);
    if (entry == 0) return 0;
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(rd16(g_snddrv + 0x20)); ++i, entry += 8) {
        if (rd32(entry) == key) return entry;
    }
    return 0;
}

// SNDDRV_allochardwareslot() @ 0x0058fd26: the first free of the 255 hardware slots (24 bytes each at _sndds+0x68).
std::int32_t SNDDRV_allochardwareslot() {
    Addr slot = g_sndds;
    for (std::int32_t i = 1; i != 0x100; ++i, slot += 0x18) {
        if (rd32(slot + 0x70) == 0) return i;
    }
    return 0;
}

// SNDDX_create3dbuf(int, int, int, int, int, void*) @ 0x0058fd52
std::int32_t SNDDX_create3dbuf(std::int32_t codec, std::int32_t rate, std::int32_t samples, std::int32_t loopStart,
                               std::int32_t loopEnd, Addr data) {
    if (rd32(g_sndds) == 0) return 0;
    const std::int32_t slot = SNDDRV_allochardwareslot();
    if (slot < 1) return 0;
    const Addr s = g_sndds + 0x50 + static_cast<Addr>(slot) * 0x18;
    wr8(s + 0x1e, static_cast<std::uint32_t>(codec));
    wr8(s + 0x1f, 8);
    wr16(s + 0x1c, static_cast<std::uint32_t>(rate));
    wr32(s + 0x10, static_cast<std::uint32_t>(samples));
    wr32(s + 0x14, static_cast<std::uint32_t>(loopStart));
    wr32(s + 0x18, static_cast<std::uint32_t>(loopEnd));
    wr32(s + 8, data);
    const std::int32_t result = SNDDX_createslot(slot);
    if (result < 1) wr32(s + 8, 0);
    return result;
}

// SNDDX_createslot(int) @ 0x0058ed36 / SNDDX_removebuf(int) @ 0x0058fdce: the DirectSound buffer of a hardware slot.
// Reached only once SNDDX_start has a device (_sndds+0 non-zero); the DirectSound bridge is not ported yet.
std::int32_t SNDDX_createslot(std::int32_t) {
    static platform::UnwiredSite site{"sndsys: SNDDX_createslot (DirectSound bridge not ported)", __FILE__, __LINE__};
    platform::ReportUnwired(site);
    return 0;
}
std::int32_t SNDDX_removebuf(std::int32_t) {
    static platform::UnwiredSite site{"sndsys: SNDDX_removebuf (DirectSound bridge not ported)", __FILE__, __LINE__};
    platform::ReportUnwired(site);
    return 0;
}

// SNDDRV_convertsample(void*, int, int, int, int, void*, int) @ 0x0058e998: decode a whole timbre (codec 8 / 9 PCM,
// 10 EA-XA, 4 MicroTalk, 0xf through the mixer's table) into floats, then (bits 8 means 16-bit output) clamp and truncate
// to 16-bit samples in `out`. A looped timbre keeps only its loop (start .. end inclusive).
std::int32_t SNDDRV_convertsample(Addr data, std::int32_t codec, std::int32_t loopStart, std::int32_t loopEnd,
                                  std::int32_t samples, Addr out, std::int32_t bits) {
    Addr buffer = _VirtualAlloc(0, static_cast<std::uint32_t>(samples * 4 + 20000), 0x3000, 4);
    Frame frame(0x28);
    const Addr params = frame.at();   // local_44
    wr32(params, data);
    wr32(params + 0xc, static_cast<std::uint32_t>(samples));
    wr32(params + 0x20, rd8(g_sndgs + gs::kCpu));
    wr32(params + 8, 1);
    Addr state = 0;
    if (codec == 8 || codec == 9) {
        _SNDSYS_entercritical();
        state = _SNDMEMI_allocz(0x2c);
        wr32(params + 0x18, codec == 8 ? 1u : 0u);
        wr32(state + 4, 0);
        SFILTER_unpackfinit(state, params);
        _SNDSYS_leavecritical();
        CallFilterProcess(rd32(state), state, samples, 0, buffer, 0);
    } else if (codec == 10) {
        _SNDSYS_entercritical();
        state = _SNDMEMI_allocz(0x2c);
        buffer += 8;
        wr32(state + 4, 0);
        SFILTER_unpackxafinit(state, params);
        _SNDSYS_leavecritical();
        CallFilterProcess(rd32(state), state, samples, 0, buffer, 0);
    } else if (codec == 4) {
        static platform::UnwiredSite site{"sndsys: SNDDRV_convertsample MicroTalk (codec 4: no shipped timbre uses it)", __FILE__, __LINE__};
        platform::ReportUnwired(site);
    } else if (codec == 0xf) {
        _SNDSYS_entercritical();
        state = _SNDMEMI_allocz(0x2c);
        wr32(state + 4, 0);
        wr8(state + 0x1a, 0);
        CallFilterInit(rd32(g_sndmix + 0x54), state, params);
        _SNDSYS_leavecritical();
        Addr o = buffer;
        for (std::int32_t done = 0; done < samples; done += 0x480) {
            std::int32_t n = 0x480;
            if (done < 0x481) n = done;   // the original's clamp (it passes the running total for the first two chunks)
            CallFilterProcess(rd32(state), state, n, 0, o, 0);
            o += 0x1200;
        }
    }
    if (state != 0) {
        _SNDSYS_entercritical();
        CallFilterRestore(rd32(state + 4), state);
        _SNDMEMI_free(state);
        _SNDSYS_leavecritical();
    }
    if (loopEnd > 0) {
        buffer += static_cast<Addr>(loopStart) * 4;
        samples = (loopEnd - loopStart) + 1;
    }
    if (bits == 8) {
        for (std::int32_t i = 0; i < samples; ++i) {
            const float v = rdf(buffer + static_cast<Addr>(i) * 4);
            std::uint32_t s;
            if (v <= 32767.0f) {
                s = -32768.0f <= v ? static_cast<std::uint32_t>(static_cast<std::int32_t>(v)) : 0x8000u;
            } else {
                s = 0x7fff;
            }
            wr16(out + static_cast<Addr>(i) * 2, s);
        }
    }
    Addr base = buffer - 8;
    if (codec != 10) base = buffer;
    _VirtualFree(base, 0, 0x8000);
    return 0;
}

}  // namespace sndsys
