// SNDSYS: options, init / restore, the 100 Hz server, voices, pitch / volume math, the pan law and the effect buses
// (i386 0x00588d98..0x0058a6c4, plus the small helpers at 0x00596268..0x00596428).
//
// Voice records: _sndgs+0x1d4 holds _sndgs+0x170 records of 0x80 bytes. Fields used here: +0 handle (-1 on the extra
// voices of a multi-voice sound), +4 the voice list of the sound, +0x18 / +0x1a azimuth / elevation, +0x1c rate, +0x20
// render mode, +0x22 / +0x23 group and its leader flag, +0x24 the first voice of the sound, +0x26 priority, +0x28 the
// tick it was started, +0x2c..+0x40 the volume ramp and envelope (+0x2c step, +0x30 target, +0x34 value, +0x38 envelope
// step, +0x3c envelope value, +0x40 ticks left), +0x44 / +0x45 volume and the effective volume, +0x50 / +0x51 envelope
// segment count / segment, +0x55.. per-bus effect levels, +0x58 / +0x5a vibrato phase / length, +0x59 / +0x5b tremolo
// length / phase, +0x5c / +0x5d pitch-table phase / state (0 free, 1 playing, 2 releasing), +0x5e time multiplier,
// +0x60 envelope segments, +0x64 volume curve, +0x68 vibrato table, +0x6c tremolo table, +0x70 pitch table, +0x74 its
// depth, +0x76 vibrato depth, +0x78 detune (cents), +0x7a the linear detune (0 = recompute), +0x7c base pitch, +0x7e pitch.
#include "sndsys/SndSys.h"

#include <cstdio>

#include "platform/Unwired.h"

namespace sndsys {

namespace {
Addr Voices() { return rd32(g_sndgs + 0x1d4); }
Addr Voice(std::int32_t i) { return static_cast<Addr>(i) * 0x80 + Voices(); }
std::int32_t VoiceCount() { return rds16(g_sndgs + 0x170); }
constexpr Addr kGotCaps = DataAddr(0x00c1e104);    // SNDSYS_getopts::gotcaps
constexpr Addr kCapsResult = DataAddr(0x00c1e100); // SNDSYS_getopts::ret
constexpr Addr kLastHandle = DataAddr(0x00c1e120); // SNDVOICEI_alloc::lasthandle
constexpr Addr kLibAuthor = DataAddr(0x00abe600);  // _sndlibauthor
}  // namespace

// The restore hooks other modules register at _sndgs+0x1b8..0x1d0 and the 100 Hz clients at _sndgs+0x178.
void CallVoidHook(std::uint32_t fn, std::int32_t arg, bool withArg) {
    (void)withArg;
    switch (fn) {
    case 0: return;
    case code::SNDAEMSI_restore: _SNDAEMSI_restore(); return;
    case code::AEMSI_timerupdate: _AEMSI_timerupdate(); return;
    case code::SNDbankremove: _SNDbankremove(arg); return;   // _sndgs+0x1c4, called with -1 by _SNDSYS_restore
    default: {
        static platform::UnwiredSite site{"sndsys: a stored hook / 100 Hz client the port does not know", __FILE__, __LINE__};
        if (site.hits.load() == 0) std::fprintf(stderr, "sndsys: hook %08x\n", fn);
        platform::ReportUnwired(site);
        return;
    }
    }
}

// _SNDSYS_getopts(void*) @ 0x00588d98: the first call asks the platform for the output caps and sets the defaults
// (0x10 sample channels, 90% headroom, stereo on); every call copies the 0xd0-byte options block out.
std::int32_t _SNDSYS_getopts(Addr options) {
    if (rds32(kGotCaps) == 0) {
        wr32(kCapsResult, static_cast<std::uint32_t>(SNDPLATFORM_outputcaps()));
        wr32(kGotCaps, 1);
        wr16(g_sndgs + 0x28, 0x10);
        wr8(g_sndgs + 0x4c, 0x5a);
        wr8(g_sndgs + 0x3c, 1);
        Memcpy(g_sndgs + 0xd0, g_sndgs + 0x20, 0x98);
    }
    Memcpy(options, g_sndgs, 0xd0);
    return rds32(kCapsResult);
}

// _SNDSYS_setopts(void*) @ 0x00588e1e: the caller's settings (+0x20..+0xb8 and the six words at +0xb8..+0xcc) are taken
// and the platform clamps them (SNDPLATFORM_outputset); the result is kept as the reset copy at +0xd0.
std::int32_t _SNDSYS_setopts(Addr options) {
    Memcpy(g_sndgs + 0x20, options + 0x20, 0x98);
    for (Addr o = 0xb8; o <= 0xcc; o += 4) wr32(g_sndgs + o, rd32(options + o));
    SNDPLATFORM_outputset();
    Memcpy(g_sndgs + 0xd0, g_sndgs + 0x20, 0x98);
    return 0;
}

// _SNDSYSI_init(void*, unsigned long) @ 0x00588eca. Quirk kept: the first byte of _sndlibauthor is overwritten with 'S'.
std::int32_t _SNDSYSI_init(Addr memory, std::uint32_t size) {
    wr8(kLibAuthor, 0x53);
    if (rd8(g_sndgs + gs::kInited) != 0) return 0;
    Memset(memory, 0, size);
    SNDMEMI_init(memory, static_cast<std::int32_t>(size));
    if (rds16(g_sndgs + 0x170) == 0) {
        const std::int32_t r = _SNDSYS_getopts(g_sndgs);
        if (r < 0) return r;
        _SNDSYS_setopts(g_sndgs);
    }
    SNDI_randomseed(rd32(g_sndgs + 0x24));
    SNDI_mutexalloc();
    _SNDSYS_entercritical();
    wr32(g_sndgs + 0x1d4, _SNDMEMI_allocz(static_cast<std::int32_t>(rds16(g_sndgs + 0x170)) << 7));
    wr32(g_sndgs + 0x1d8, _SNDMEMI_allocz(static_cast<std::int32_t>(rd16(g_sndgs + 0x28)) << 3));
    _SNDSYS_leavecritical();
    wr32(g_sndgs + 0x174, 0);
    wr8(g_sndgs + 0x169, 0x7f);
    wr8(g_sndgs + 0x16e, 0);
    wr8(g_sndgs + 0x16c, 0);
    wr8(g_sndgs + 0x16d, 0);
    const std::int32_t r = SNDPLATFORM_init();
    if (r < 0) {
        SNDPLATFORM_restore();
        SNDI_mutexfree();
        return r;
    }
    wr8(g_sndgs + gs::kInited, 1);
    if (rd8(g_sndgs + 0x48) == 2) {
        wr16(g_sndgs + 0x210, 0xc000);
        wr16(g_sndgs + 0x212, 0x4000);
    } else {
        wr16(g_sndgs + 0x210, 0xe000);
        wr16(g_sndgs + 0x212, 0x2000);
    }
    wr16(g_sndgs + 0x218, rd16(g_sndgs + 0x8c));
    wr16(g_sndgs + 0x21a, rd16(g_sndgs + 0x88));
    wr16(g_sndgs + 0x21c, rd16(g_sndgs + 0x8a));
    wr16(g_sndgs + 0x220, 0xe000);
    wr16(g_sndgs + 0x222, 0x2000);
    wr16(g_sndgs + 0x224, 0xa000);
    wr16(g_sndgs + 0x226, 0x6000);
    SNDI_precalcaztospkrvol();
    return 0;
}

// _SNDSYS_inited @ 0x00589064
std::int32_t _SNDSYS_inited() { return rds8(g_sndgs + gs::kInited); }

// _SNDSYS_restore @ 0x0058907c: bus 0 off, the registered restore hooks, every voice stopped, the platform restored and
// the voice / sample tables freed.
std::int32_t _SNDSYS_restore() {
    if (_SNDSYS_inited() == 0) return -14;
    _SNDfxinitbus(0, 0, 0, -1, -1);
    CallVoidHook(rd32(g_sndgs + 0x1b8), 0, false);
    CallVoidHook(rd32(g_sndgs + 0x1bc), 0, false);
    CallVoidHook(rd32(g_sndgs + 0x1c0), 0, false);
    CallVoidHook(rd32(g_sndgs + 0x1cc), 0, false);
    CallVoidHook(rd32(g_sndgs + 0x1d0), 0, false);
    CallVoidHook(rd32(g_sndgs + 0x1c8), 0, false);
    _SNDstopall();
    CallVoidHook(rd32(g_sndgs + 0x1c4), -1, true);
    SNDPLATFORM_restore();
    _SNDSYS_entercritical();
    _SNDMEMI_free(rd32(g_sndgs + 0x1d4));
    _SNDMEMI_free(rd32(g_sndgs + 0x1d8));
    _SNDSYS_leavecritical();
    SNDMEMI_restore();
    // Quirk kept: the result is SNDMEMI_restore's, which returns nothing (EAX then holds the high-water mark its
    // _SNDMEM_gethighwater call left); the port answers that value.
    const std::int32_t result = _SNDMEM_gethighwater();
    wr8(g_sndgs + gs::kInited, 0);
    SNDI_mutexfree();
    return result;
}

// _SNDstopall @ 0x00589178
void _SNDstopall() {
    _SNDSYS_entercritical();
    for (std::int32_t i = 0; i < VoiceCount(); ++i) _SNDstop(rds32(Voice(i)));
    _SNDSYS_leavecritical();
}

// _SNDstop(int) @ 0x005891c8: every voice of the sound's group.
std::int32_t _SNDstop(std::int32_t handle) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    const std::int32_t voice = SNDVOICEI_get(handle);
    if (voice > -1) {
        Frame frame(4);
        wr32(frame, 0xffffffffu);
        while (iSNDpatchkey(voice, frame) != 0) SNDPLATFORM_stop(rds32(frame));
    }
    return voice;
}

// SNDSYSI_100hzserver() @ 0x00589230: the tick (+0x174), the 100 Hz clients, then per playing voice the vibrato /
// pitch-table step, the tremolo step, the volume ramp and the envelope segments; a voice whose ramp or envelope ends
// below zero is stopped.
void SNDSYSI_100hzserver() {
    wr8(g_sndgs + 0x16a, rd8(g_sndgs + 0x16a) + 1u);
    wr32(g_sndgs + 0x174, rd32(g_sndgs + 0x174) + 1u);
    iSNDserve();
    for (std::int32_t i = 0; i < rds8(g_sndgs + 0x16c); ++i) CallVoidHook(rd32(g_sndgs + 0x178 + static_cast<Addr>(i) * 4), 0, false);
    for (std::int32_t v = 0; v < VoiceCount(); ++v) {
        const Addr p = Voice(v);
        if (rd8(p + 0x5d) != 1 || rds32(p) < 0) continue;
        if (rd32(p + 0x70) != 0) {
            std::uint8_t phase = static_cast<std::uint8_t>(rd8(p + 0x5c) + 1);
            wr8(p + 0x5c, phase);
            if (rd8(p + 0x5a) <= phase) wr8(p + 0x5c, 0);
            wr16(p + 0x7a, 0);
            iSNDcalcpitch(v);
            SNDPLATFORM_setpitch(v);
        }
        bool changed;
        if (rd32(p + 0x6c) == 0) {
            changed = false;
        } else {
            const std::uint8_t phase = static_cast<std::uint8_t>(rd8(p + 0x5b) + 1);
            wr8(p + 0x5b, phase);
            if (rd8(p + 0x59) <= phase) wr8(p + 0x5b, 0);
            changed = true;
        }
        bool stop = false;
        if (rds32(p + 0x2c) != 0) {
            const std::int32_t value = rds32(p + 0x2c) + rds32(p + 0x34);
            wr32(p + 0x34, static_cast<std::uint32_t>(value));
            if (rds32(p + 0x2c) < 0 ? value <= rds32(p + 0x30) : rds32(p + 0x30) <= value) {
                wr32(p + 0x34, rd32(p + 0x30));
                wr32(p + 0x2c, 0);
            }
            if (rds32(p + 0x34) < 0) stop = true;
            else changed = true;
        }
        if (!stop) {
            wr32(p + 0x40, rd32(p + 0x40) - 1u);
            if (rds32(p + 0x38) != 0) {
                wr32(p + 0x3c, static_cast<std::uint32_t>(rds32(p + 0x3c) + rds32(p + 0x38)));
                changed = true;
            }
            if (rds32(p + 0x40) == 0) {
                const std::int8_t segment = static_cast<std::int8_t>(rds8(p + 0x51) + 1);
                wr8(p + 0x51, static_cast<std::uint32_t>(segment));
                if (rds8(p + 0x50) <= segment) {
                    stop = true;
                } else {
                    const Addr s = rd32(p + 0x60) + static_cast<Addr>(segment) * 8;
                    const std::int32_t ticks = rds32(s);
                    wr32(p + 0x40, static_cast<std::uint32_t>(ticks > -1 ? ticks : 0x7fffffff));
                    wr32(p + 0x38, static_cast<std::uint32_t>((rds32(s + 4) * 0x10000 - rds32(p + 0x3c)) / rds32(p + 0x40)));
                }
            }
            if (!stop && changed) {
                iSNDcalcvol(v);
                if (rds32(p) > -1) SNDPLATFORM_setvol(v);
            }
        }
        if (stop) _SNDstop(rds32(p));
    }
    wr8(g_sndgs + 0x16a, rd8(g_sndgs + 0x16a) - 1u);
}

// _SNDmastervol(signed char) @ 0x005898b0
std::int32_t _SNDmastervol(std::int32_t volume) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    _SNDSYS_entercritical();
    wr8(g_sndgs + 0x169, static_cast<std::uint32_t>(volume));
    for (std::int32_t v = 0; v < VoiceCount(); ++v) {
        const Addr p = Voice(v);
        if (rd8(p + 0x5d) == 1 && rds32(p) > -1) {
            iSNDcalcvol(v);
            SNDPLATFORM_setvol(v);
        }
    }
    _SNDSYS_leavecritical();
    return 0;
}

// iSNDdetunetolinear(int) @ 0x00589930: cents -> 4.12 fixed-point ratio through the 64-step cents table.
std::int32_t iSNDdetunetolinear(std::int32_t cents) {
    std::int32_t scale = 0x1000;
    for (; cents > 0x4af; cents -= 0x4b0) scale *= 2;
    for (; cents < -0x4af; cents += 0x4b0) scale >>= 1;
    std::int32_t i = (cents * 0x369d) >> 0x10;
    if (i < -0xff) {
        i = 1;
    } else {
        if (i > -1) return static_cast<std::int32_t>((rd8(g_sndcents + static_cast<Addr>(i)) + 0x100) * scale) >> 8;
        i += 0x100;
    }
    return static_cast<std::int32_t>((rd8(g_sndcents + static_cast<Addr>(i)) + 0x100) * scale) >> 9;
}

// iSNDcalcpitch(int) @ 0x005899c6
void iSNDcalcpitch(std::int32_t voice) {
    const Addr p = Voice(voice);
    if (rd16(p + 0x7a) == 0) {
        std::int32_t cents = rds16(p + 0x78);
        if (rds16(p + 0x76) != 0) {
            const std::int8_t depth = rd32(p + 0x68) == 0 ? rds8(p + 0x58) : rds8(rd32(p + 0x68) + static_cast<Addr>(static_cast<std::int32_t>(rds8(p + 0x58))));
            cents += ((depth - 0x40) * rds16(p + 0x76)) >> 6;
        }
        if (rd32(p + 0x70) != 0) {
            cents += ((rds8(rd32(p + 0x70) + rd8(p + 0x5c)) - 0x40) * rds16(p + 0x74)) >> 6;
        }
        wr16(p + 0x7a, static_cast<std::uint32_t>(iSNDdetunetolinear(cents)));
    }
    wr16(p + 0x7e, static_cast<std::uint32_t>(static_cast<std::int32_t>(rd16(p + 0x7a) * rd16(p + 0x7c)) >> 0xc));
}

// iSNDcalcvol(int) @ 0x00589a64
void iSNDcalcvol(std::int32_t voice) {
    const Addr p = Voice(voice);
    const std::int8_t v = static_cast<std::int8_t>((rds8(p + 0x44) * rds16(p + 0x36) * rds16(p + 0x3e) * rds8(g_sndgs + 0x169)) / 0x1f417f);
    wr8(p + 0x45, static_cast<std::uint8_t>(v));
    if (rd32(p + 0x6c) != 0) {
        wr8(p + 0x45, static_cast<std::uint8_t>(static_cast<std::int8_t>((v * rds8(rd32(p + 0x6c) + rd8(p + 0x5b))) / 0x7f)));
    }
    if (rd32(p + 100) != 0) wr8(p + 0x45, rd8(rd32(p + 100) + static_cast<Addr>(static_cast<std::int32_t>(rds8(p + 0x45)))));
}

// SNDI_randomseed(unsigned) @ 0x00589af8: the six seed words = the original seeds + `seed`.
void SNDI_randomseed(std::uint32_t seed) {
    for (Addr i = 0; i < 0x18; i += 4) wr32(g_SNDIrandseed + i, seed + rd32(g_SNDIrandseedorig + i));
}

// _iSNDrandom @ 0x00589b2a: a 192-bit add-with-carry generator (word 5 is the counter); returns word 0.
std::int32_t _iSNDrandom() {
    const Addr r = g_SNDIrandseed;
    const std::uint32_t s5 = rd32(r + 0x14);
    const std::uint32_t t4 = s5 + rd32(r + 0x10);
    const std::uint32_t c1 = (t4 < s5 || t4 < rd32(r + 0x10)) ? 1u : 0u;
    wr32(r + 0x10, t4);
    const std::uint32_t s3 = rd32(r + 0xc);
    const std::uint32_t t3 = t4 + s3 + c1;
    wr32(r + 0xc, t3);
    const std::uint32_t s2 = rd32(r + 8);
    const std::uint32_t t2 = (t3 < s3 ? 1u : 0u) + t3 + s2;
    wr32(r + 8, t2);
    const std::uint32_t s1 = rd32(r + 4);
    const std::uint32_t t1 = (t2 < s2 ? 1u : 0u) + t2 + s1;
    wr32(r + 4, t1);
    std::uint32_t t0 = (t1 < s1 ? 1u : 0u) + t1 + rd32(r);
    wr32(r, t0);
    wr32(r + 0x14, s5 + 1);
    if (s5 + 1 == 0) {
        wr32(r + 0x10, t4 + 1);
        if (t4 + 1 == 0) {
            wr32(r + 0xc, t3 + 1);
            if (t3 + 1 == 0) {
                wr32(r + 8, t2 + 1);
                if (t2 + 1 == 0) {
                    wr32(r + 4, t1 + 1);
                    if (t1 + 1 == 0) {
                        t0 += 1;
                        wr32(r, t0);
                    }
                }
            }
        }
    }
    return static_cast<std::int32_t>(t0);
}

// iSNDpatchkey(int, int*) @ 0x00589c2c: iterates the voices of a voice's group (*cursor starts at -1).
std::int32_t iSNDpatchkey(std::int32_t voice, Addr cursor) {
    const std::int8_t group = rds8(Voice(voice) + 0x22);
    if (group == 0) {
        if (rds32(cursor) > -1) return 0;
        wr32(cursor, static_cast<std::uint32_t>(voice));
        return 1;
    }
    for (;;) {
        const std::int32_t i = rds32(cursor) + 1;
        wr32(cursor, static_cast<std::uint32_t>(i));
        if (VoiceCount() <= i) return 0;
        const Addr p = Voice(i);
        if (group == rds8(p + 0x22) && rd8(p + 0x5d) == 1 && rds32(p) > -1) return 1;
    }
}

// SNDI_equalpower(int) @ 0x00589ca4
std::int32_t SNDI_equalpower(std::int32_t x) { return x * 2 - (x * x) / 0x7f; }

// SNDI_precalcaztospkrvol() @ 0x00589cce: per 256 azimuth steps, the equal-power gain of each speaker (4 bytes a step at
// _sndaztospkr) from the speaker azimuth tables of the speaker layout (_sndgs+0x70 + (speakers-1)*8: +8 the azimuth of
// each speaker in order, wrapping from the last to the first).
void SNDI_precalcaztospkrvol() {
    const std::uint32_t speakers = rd8(g_sndgs + 0x48);
    const Addr table = g_sndaztospkr;
    const std::int32_t last = static_cast<std::int32_t>(speakers) - 1;
    for (std::int32_t step = 0; step != 0x100; ++step) {
        const Addr row = table + static_cast<Addr>(step) * 4;
        const std::int32_t az = step * 0x100;
        if (speakers == 1) {
            wr8(row, 0x7f);
            continue;
        }
        for (std::uint32_t s = 0; s < speakers; ++s) wr8(row + s, 0);
        const Addr layout = g_sndgs + 0x70 + static_cast<Addr>(last) * 8;
        const std::int32_t first = rd16(layout + 8);
        if (first < az) {
            const std::int32_t lastAz = rd16(layout + 6 + speakers * 2);
            if (az < lastAz) {
                std::int32_t s = 0;
                while (s < static_cast<std::int32_t>(speakers)) {
                    const std::int32_t lo = rd16(layout + 8 + static_cast<Addr>(s) * 2);
                    std::int32_t hi;
                    if (az < lo || (hi = rd16(layout + 10 + static_cast<Addr>(s) * 2), hi < az)) {
                        ++s;
                    } else {
                        const std::int32_t a = az - lo;
                        const std::int32_t b = hi - step * 0x100;
                        const std::int32_t total = a + b;
                        wr8(row + static_cast<Addr>(s), static_cast<std::uint32_t>(SNDI_equalpower((b * 0x7f) / total)));
                        ++s;
                        wr8(row + static_cast<Addr>(s), static_cast<std::uint32_t>(SNDI_equalpower((a * 0x7f) / total)));
                    }
                }
            } else {
                const std::int32_t b = first - step * 0x100 + 0x10000;
                const std::int32_t a = az - lastAz;
                const std::int32_t total = b + a;
                wr8(row, static_cast<std::uint32_t>(SNDI_equalpower((a * 0x7f) / total)));
                wr8(row + static_cast<Addr>(last), static_cast<std::uint32_t>(SNDI_equalpower((b * 0x7f) / total)));
            }
        } else {
            const std::int32_t b = first - step * 0x100;
            const std::int32_t a = (az - static_cast<std::int32_t>(rd16(layout + 6 + speakers * 2))) + 0x10000;
            const std::int32_t total = b + a;
            wr8(row, static_cast<std::uint32_t>(SNDI_equalpower((a * 0x7f) / total)));
            wr8(row + static_cast<Addr>(last), static_cast<std::uint32_t>(SNDI_equalpower((b * 0x7f) / total)));
        }
    }
}

// SNDI_aztospkrvol(int, short*) @ 0x00589ed6
void SNDI_aztospkrvol(std::int32_t azimuth, Addr out) {
    const Addr row = g_sndaztospkr + ((static_cast<std::uint32_t>(azimuth) >> 8) & 0xff) * 4;
    for (std::uint32_t s = 0; s < rd8(g_sndgs + 0x48); ++s) wr16(out + s * 2, static_cast<std::uint32_t>(rds8(row + s) * 0x102));
}

// SNDVOICEI_isreserved(int, int) @ 0x00589f1c
std::int32_t SNDVOICEI_isreserved(std::int32_t voice, std::int32_t count) {
    for (std::int32_t i = 0; i < count; ++i) {
        if (rds16(g_sndvoicereserved + static_cast<Addr>(i) * 2) == voice) return 1;
    }
    return 0;
}

// SNDVOICEI_alloc(int, int, int*, int, int) @ 0x00589f56: `count` voices of the range [first, end) for a sound of
// priority `priority`: free voices first (the oldest), then the lowest-priority (then oldest) playing ones, which are
// stopped. The new handle (a rolling counter in the high bits, the first voice in the low byte) goes to *handle.
std::int32_t SNDVOICEI_alloc(std::int32_t count, std::int32_t priority, Addr handle, std::int32_t first, std::int32_t end) {
    const Addr reserved = g_sndvoicereserved;
    for (std::int32_t i = 0; i < count; ++i) wr16(reserved + static_cast<Addr>(i) * 2, 0xffff);
    const std::int32_t next = rds32(kLastHandle) + 0x100;
    wr32(kLastHandle, static_cast<std::uint32_t>(next > -1 ? next : 0));
    std::int32_t found = 0;
    for (std::int32_t n = 0; n < count; ++n) {
        std::int32_t best = -1;
        std::uint32_t oldest = 0xffffffffu;
        for (std::int32_t v = first; v < end; ++v) {
            const Addr p = Voice(v);
            if (rd8(p + 0x5d) == 0 && SNDVOICEI_isreserved(v, found) == 0 && rd32(p + 0x28) < oldest) {
                best = v;
                oldest = rd32(p + 0x28);
            }
        }
        if (best > -1) wr16(reserved + static_cast<Addr>(found++) * 2, static_cast<std::uint32_t>(best));
    }
    for (std::int32_t n = found; n < count; ++n) {
        std::uint32_t lowest = rd8(g_sndgs + 0x3c) == 0 ? static_cast<std::uint32_t>(priority - 1) : static_cast<std::uint32_t>(priority);
        std::int32_t best = -1;
        std::uint32_t oldest = 0xffffffffu;
        for (std::int32_t v = first; v < end; ++v) {
            if (SNDVOICEI_isreserved(v, found) != 0) continue;
            const Addr p = Voice(v);
            const std::uint32_t pr = rd8(p + 0x26);
            if (pr >= 0x65) continue;
            if (static_cast<std::int32_t>(pr) < static_cast<std::int32_t>(lowest)) {
                lowest = pr;
                oldest = rd32(p + 0x28);
                best = v;
            } else if (lowest == pr && rd32(p + 0x28) < oldest) {
                oldest = rd32(p + 0x28);
                best = v;
            }
        }
        if (best > -1) {
            wr16(reserved + static_cast<Addr>(found++) * 2, static_cast<std::uint32_t>(best));
            if (count <= found) break;
        }
    }
    if (found != count) return -9;
    bool sorted;
    do {
        sorted = true;
        for (std::int32_t i = 0; i < found - 1; ++i) {
            const std::int16_t a = rds16(reserved + static_cast<Addr>(i) * 2);
            const std::int16_t b = rds16(reserved + static_cast<Addr>(i + 1) * 2);
            if (b < a) {
                wr16(reserved + static_cast<Addr>(i) * 2, static_cast<std::uint16_t>(b));
                wr16(reserved + static_cast<Addr>(i + 1) * 2, static_cast<std::uint16_t>(a));
                sorted = false;
            }
        }
    } while (!sorted);
    const std::int32_t lead = rds16(reserved);
    wr32(handle, static_cast<std::uint32_t>(lead) | rd32(kLastHandle));
    for (std::int32_t i = 0; i < found; ++i) {
        const Addr p = Voice(rds16(reserved + static_cast<Addr>(i) * 2));
        std::int32_t h = rds32(p);
        if (rd8(p + 0x5d) != 0) {
            if (h < 0) h = rds32(Voice(rds16(p + 0x24)));
            _SNDstop(h);
        }
        wr8(p + 0x5d, 1);
        wr32(p + 0x28, rd32(g_sndgs + 0x174));
        wr8(p + 0x26, static_cast<std::uint32_t>(priority));
    }
    const Addr leadVoice = Voice(lead);
    wr32(leadVoice, rd32(handle));
    wr16(leadVoice + 4, static_cast<std::uint32_t>(lead));
    wr16(leadVoice + 0x24, 0xffff);
    for (std::int32_t i = 1; i < found; ++i) {
        const std::int16_t v = rds16(reserved + static_cast<Addr>(i) * 2);
        wr16(Voice(rds16(reserved)) + static_cast<Addr>(i) * 2 + 4, static_cast<std::uint16_t>(v));
        wr32(Voice(v), 0xffffffffu);
        wr16(Voice(v) + 0x24, rd16(reserved));
    }
    return lead;
}

// SNDVOICEI_free(int) @ 0x0058a2aa: a grouped voice; the leader of a group (+0x23) is only marked releasing (2) while
// other voices of the group play, and the last two go together.
void SNDVOICEI_free(std::int32_t voice) {
    const Addr voices = Voices();
    const Addr p = voices + static_cast<Addr>(voice) * 0x80;
    const std::int8_t group = rds8(p + 0x22);
    auto clear = [&](Addr q) {
        wr8(q + 0x5d, 0);
        wr8(q + 0x22, 0);
        wr8(q + 0x23, 0);
    };
    if (group != 0) {
        std::int32_t members = 0;
        std::int32_t leader = -1;
        for (std::int32_t v = 0; v < VoiceCount(); ++v) {
            const Addr q = voices + static_cast<Addr>(v) * 0x80;
            if (group == rds8(q + 0x22) && rds32(q) > -1 && rd8(q + 0x5d) != 0) {
                ++members;
                if (rd8(q + 0x23) != 0) leader = v;
            }
        }
        if (members != 1) {
            const Addr l = voices + static_cast<Addr>(leader) * 0x80;
            const std::uint8_t state = rd8(l + 0x5d);
            if (state == 2) {
                if (voice != leader && members == 2) {
                    clear(p);
                    wr32(p + 0x28, rd32(g_sndgs + 0x174));
                    const Addr l2 = Voices() + static_cast<Addr>(leader) * 0x80;
                    clear(l2);
                    wr32(l2 + 0x28, rd32(g_sndgs + 0x174));
                    return;
                }
            } else if (state == 1 && voice == leader) {
                wr8(p + 0x5d, 2);
                return;
            }
        }
    }
    clear(p);
    wr32(p + 0x28, rd32(g_sndgs + 0x174));
}

// SNDVOICEI_get(int) @ 0x0058a3e6: the voice of a live handle, -8 otherwise.
std::int32_t SNDVOICEI_get(std::int32_t handle) {
    if (handle > -1) {
        const std::int32_t v = handle & 0xff;
        if (v < VoiceCount()) {
            const Addr p = Voice(v);
            if (rd8(p + 0x5d) != 0 && handle == rds32(p)) return v;
        }
    }
    return -8;
}

// SNDCTRLI_getfxbus(int, int) @ 0x0058a42c / SNDCTRLI_fxbustoplayloc(int) @ 0x0058a474
Addr SNDCTRLI_getfxbus(std::int32_t bus, std::int32_t location) {
    if ((location & 0x71c) == 4) return g_sndgs + 0x1dc + static_cast<Addr>(bus) * 0x14;
    if ((location & 0x71c) == 0x10) return g_sndgs + 0x1f0 + static_cast<Addr>(bus) * 0x14;
    return 0;
}
std::uint32_t SNDCTRLI_fxbustoplayloc(std::int32_t bus) {
    std::uint32_t r = (bus & 0x10) != 0 ? 4u : 0u;
    if (static_cast<std::int8_t>(bus) < 0) r |= 0x10;
    return r;
}

// _SNDfxmasterlevel(int, signed char) @ 0x0058a496
std::int32_t _SNDfxmasterlevel(std::uint32_t bus, std::int32_t level) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    const std::uint32_t index = bus & 0xfffffe07u;
    if ((bus & 0x1f8) == 0) bus |= 0x1f8;
    if (bus & 0x10) wr8(g_sndgs + 0x1de + index * 0x14, static_cast<std::uint32_t>(level));
    if (bus & 0x180) wr8(g_sndgs + 0x1f2 + index * 0x14, static_cast<std::uint32_t>(level));
    _SNDSYS_entercritical();
    for (std::int32_t v = 0; v < VoiceCount(); ++v) {
        const Addr p = Voice(v);
        _SNDfxlevel(rds32(p), static_cast<std::int32_t>(index), rds8(index + 0x55 + p));
    }
    _SNDSYS_leavecritical();
    return 0;
}

// _SNDfxinitbus(int, signed char, int, int, int) @ 0x0058a564: each play location of the bus gets its type and the two
// parameters, the platform rebuilds it, and the master level is the volume (0 when the type is 0).
std::int32_t _SNDfxinitbus(std::uint32_t bus, std::int32_t volume, std::int32_t type, std::int32_t a, std::int32_t b) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    const std::uint32_t full = (bus & 0x1f8) != 0 ? bus : (bus | 0x1f8);
    std::uint32_t locations = SNDCTRLI_fxbustoplayloc(static_cast<std::int32_t>(full));
    for (std::uint32_t loc = 4; locations != 0; loc *= 2) {
        if ((loc & locations) == 0) continue;
        const Addr p = SNDCTRLI_getfxbus(static_cast<std::int32_t>(full & 0xfffffe07u), static_cast<std::int32_t>(loc));
        wr16(p, static_cast<std::uint32_t>(type));
        wr32(p + 4, static_cast<std::uint32_t>(a));
        wr32(p + 8, static_cast<std::uint32_t>(b));
        SNDPLATFORM_fxinit(static_cast<std::int32_t>(full & 0xfffffe07u), static_cast<std::int32_t>(loc));
        locations &= ~loc;
    }
    _SNDfxmasterlevel(full, type != 0 ? volume : 0);
    return 0;
}

// _SNDfxlevel(int, int, signed char) @ 0x0058a620
std::int32_t _SNDfxlevel(std::int32_t handle, std::int32_t bus, std::int32_t level) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    const std::int32_t voice = SNDVOICEI_get(handle);
    if (voice > -1) {
        Frame frame(4);
        wr32(frame, 0xffffffffu);
        while (iSNDpatchkey(voice, frame) != 0) {
            const std::int32_t v = rds32(frame);
            wr8(static_cast<Addr>(v) * 0x80 + static_cast<Addr>(bus) + Voices() + 0x55, static_cast<std::uint32_t>(level));
            SNDI_calcfxlevel(bus, v);
            SNDPLATFORM_setfxlevel(v, bus);
        }
    }
    return voice;
}

// _iSNDsin(unsigned) @ 0x00596268: a quarter-wave table, 1024 steps per turn, +-0x10000 scale.
std::int32_t _iSNDsin(std::uint32_t phase) {
    const std::uint32_t i = phase & 0xff;
    const std::uint32_t quadrant = (static_cast<std::int32_t>(phase) >> 8) & 3;
    if (quadrant == 0) return rd16(g_sndsintbl + i * 2);
    if (quadrant == 1) return rd16(g_sndsintbl + (0x100 - i) * 2);
    if (quadrant == 2) return -static_cast<std::int32_t>(rd16(g_sndsintbl + i * 2));
    return -static_cast<std::int32_t>(rd16(g_sndsintbl + (0x100 - i) * 2));
}

// _SNDSYS_add100hzclient @ 0x0059632c
void _SNDSYS_add100hzclient(std::uint32_t fn) {
    if (rd8(g_sndgs + gs::kInited) == 0) return;
    const std::int8_t n = rds8(g_sndgs + 0x16c);
    wr32(g_sndgs + 0x178 + static_cast<Addr>(n) * 4, fn);
    wr8(g_sndgs + 0x16c, static_cast<std::uint32_t>(n + 1));
}

// _SNDSYS_remove100hzclient @ 0x00596360
void _SNDSYS_remove100hzclient(std::uint32_t fn) {
    if (rd8(g_sndgs + gs::kInited) == 0) return;
    _SNDSYS_entercritical();
    const std::int8_t count = rds8(g_sndgs + 0x16c);
    for (std::int32_t i = 0; i < count; ++i) {
        if (rd32(g_sndgs + 0x178 + static_cast<Addr>(i) * 4) != fn) continue;
        const std::int8_t last = static_cast<std::int8_t>(count - 1);
        wr8(g_sndgs + 0x16c, static_cast<std::uint8_t>(last));
        for (std::int32_t j = i; j < last; ++j) {
            wr32(g_sndgs + 0x178 + static_cast<Addr>(j) * 4, rd32(g_sndgs + 0x178 + static_cast<Addr>(j + 1) * 4));
        }
        break;
    }
    _SNDSYS_leavecritical();
}

}  // namespace sndsys
