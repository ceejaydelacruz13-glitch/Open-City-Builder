// Playing bank patches: _SNDBANK_play -> SNDBANKI_playpatch -> SNDBANKI_playtimbre -> SNDPLATFORM_playtimbre -> SNDDRV_play
// (i386 0x0059a080..0x0059abdc, 0x0058d7a8..0x0058e43c) and the platform voice controls over the software voice ("sarv",
// 0x0059775c..0x00597b2c, 0x005981fc..0x005983c0).
//
// The driver keeps one 0x104-byte record per voice at _snddrv+0x1c: +0..+7 the per-speaker gains (s16, SNDI_aztospkrvol),
// +0x1c the voice filter state (the sarv state for software voices: +0 channels, +4 the mixer voice of each channel,
// +0x10 their azimuths, +0x1c the pitch scale), +0x64 the dynamic (streamed) voice state, +0xac..+0xd0 the state each
// control function gets, and the controls themselves (original code addresses): +0xd8 stop, +0xdc set pitch, +0xe0 time
// multiplier, +0xe4 effect level, +0xe8 3D position, +0xec low pass, +0xf0 high pass, +0xf4 latency, +0xf8 bufferable,
// +0xfc current frame, +0x100 "is over".
#include "sndsys/SndSys.h"

#include <bit>

#include "platform/Unwired.h"

namespace sndsys {

namespace {
Addr Voices() { return rd32(g_sndgs + 0x1d4); }
Addr Voice(std::int32_t i) { return static_cast<Addr>(i) * 0x80 + Voices(); }
Addr Driver(std::int32_t i) { return static_cast<Addr>(i) * 0x104 + rd32(g_snddrv + 0x1c); }
constexpr Addr kFreeKey = DataAddr(0x00c1e200);   // SNDBANKI_findfreekey's last key
float F(std::uint32_t bits) { return std::bit_cast<float>(bits); }

void Unwired(const char* what) {
    static platform::UnwiredSite site{"sndsys: a hardware / streamed voice control (the game's render mode 0x24 is software only)", __FILE__, __LINE__};
    (void)what;
    platform::ReportUnwired(site);
}
}  // namespace

// The voice controls a driver record stores (original code addresses).
std::int32_t CallVoiceControl(std::uint32_t fn, Addr state, std::int32_t a, std::int32_t b) {
    switch (fn) {
    case code::SFILTER_sarvsetpitch: SFILTER_sarvsetpitch(state, a); return 0;
    case code::SFILTER_sarvset3dpos: SFILTER_sarvset3dpos(state, a, b); return 0;
    case code::SFILTER_sarvsetlowpass: SFILTER_sarvsetlowpass(state, a); return 0;
    case code::SFILTER_sarvsethighpass: SFILTER_sarvsethighpass(state, a); return 0;
    case code::SFILTER_sarvsettimemult: SFILTER_sarvsettimemult(state, a); return 0;
    case code::SFILTER_sarvgetframe: return SFILTER_sarvgetframe(state);
    case code::SFILTER_sarvstop: SFILTER_sarvstop(state); return 0;
    case code::SFILTER_sarvsetfx: SFILTER_sarvsetfx(state, a); return 0;
    default: Unwired("voice control"); return 0;
    }
}

// SNDI_clipint32(int, int, int) @ 0x0083036e
std::int32_t SNDI_clipint32(std::int32_t v, std::int32_t lo, std::int32_t hi) {
    if (lo <= v && (lo = hi, v <= hi)) lo = v;
    return lo;
}

// randrange(int) @ 0x0059aafc: a random value in about [-range, range).
std::int32_t randrange(std::int32_t range) {
    if (range > 0x10000) range = 0x10000;
    else if (range < 0) range = 0;
    const std::uint32_t r = static_cast<std::uint32_t>(_iSNDrandom());
    return (range * (static_cast<std::int32_t>(r & 0x7fff) - 0x4000)) >> 0xe;
}

// SNDI_pantoazimuth(int) @ 0x0059ab3c
std::uint32_t SNDI_pantoazimuth(std::int32_t pan) { return rd16(g_sndpantoazimuthtab + static_cast<Addr>(pan) * 2); }

// _SNDover(int) @ 0x0059ab54: 1 when the handle no longer plays.
std::int32_t _SNDover(std::int32_t handle) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(SNDVOICEI_get(handle)) >> 0x1f);
}

// _SNDplaysetdef(SNDPLAYOPTS*) @ 0x0059a1d4: +0 volume, +1 vibrato phase, +2 key, +3 velocity, +4 dry level, +5 effect
// level, +8 / +0xa azimuth / elevation, +0xc pitch, +0xe time multiplier, +0x10 / +0x12, +0x14 low pass, +0x16 high pass.
std::int32_t _SNDplaysetdef(Addr o) {
    wr8(o + 2, 0x3c);
    wr16(o + 0xc, 0x1000);
    wr16(o + 0xe, 0x1000);
    wr16(o + 0x10, 0x1000);
    wr16(o + 0x12, 0);
    wr16(o + 0x14, 0xffff);
    wr16(o + 0x16, 0);
    wr8(o + 3, 0x7f);
    wr8(o, 0x7f);
    wr8(o + 4, 0x7f);
    wr8(o + 1, 0x40);
    wr8(o + 5, 0x7f);
    wr16(o + 8, 0);
    wr16(o + 10, 0);
    return 0;
}

// SNDBANKI_findfreekey() @ 0x0059a420: the next group key (1..255) no playing voice uses.
std::uint32_t SNDBANKI_findfreekey() {
    std::uint8_t key = rd8(kFreeKey);
    for (;;) {
        key = static_cast<std::uint8_t>(key + 1);
        if (key == 0) key = 1;
        bool used = false;
        for (std::int32_t v = 0; v < rds16(g_sndgs + 0x170); ++v) {
            const Addr p = Voice(v);
            if (rd8(p + 0x5d) != 0 && rd8(p + 0x22) == key) {
                used = true;
                break;
            }
        }
        if (!used) {
            wr8(kFreeKey, key);
            return key;
        }
    }
}

// iSNDmulu64(unsigned, unsigned) @ 0x00599e5c / iSNDdivu64(SINT64, int) @ 0x00599ee6
std::uint64_t iSNDmulu64(std::uint32_t a, std::uint32_t b) {
    const std::uint32_t lo = (a & 0xffff) * (b & 0xffff);
    const std::uint32_t m1 = (a & 0xffff) * (b >> 0x10);
    const std::uint32_t m2 = (b & 0xffff) * (a >> 0x10);
    const std::uint32_t high = (((lo >> 0x10) + (m1 & 0xffff) + (m2 & 0xffff)) >> 0x10) + (m1 >> 0x10) + (m2 >> 0x10) + (b >> 0x10) * (a >> 0x10);
    return (static_cast<std::uint64_t>(high) << 32) | (lo + m1 * 0x10000 + m2 * 0x10000);
}
std::int32_t iSNDdivu64(std::uint64_t value, std::uint32_t divisor) {
    std::uint32_t lo = static_cast<std::uint32_t>(value);
    std::uint32_t hi = static_cast<std::uint32_t>(value >> 32);
    std::uint32_t q = 0;
    for (int i = 0; i != 0x20; ++i) {
        q *= 2;
        hi = hi * 2 + (lo >> 0x1f);
        lo *= 2;
        if (divisor <= hi) {
            hi -= divisor;
            q += 1;
        }
    }
    return static_cast<std::int32_t>(q);
}

// _SNDtimeremaining(int) @ 0x00599bdc: hundredths of a second left on the longest voice of the sound (one-shots only).
std::int32_t _SNDtimeremaining(std::int32_t handle) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    const std::int32_t voice = SNDVOICEI_get(handle);
    if (voice < 0) return -7;
    Frame frame(4);
    wr32(frame, 0xffffffffu);
    std::int32_t best = -7;
    while (iSNDpatchkey(voice, frame) != 0) {
        const Addr p = Voice(rds32(frame));
        if (rds32(p + 0x14) >= 1) continue;
        const std::int32_t at = SNDPLATFORM_getcurframe(rds32(frame));
        if (at < 0) continue;
        std::int32_t left;
        if (rd16(p + 0x7e) < 0x11) {
            left = 0x7fffffff;
        } else {
            left = ((((rds32(p + 0x10) - at) * 100) / static_cast<std::int32_t>(rd16(p + 0x1c)) << 0xc) / static_cast<std::int32_t>(rd16(p + 0x7e)) << 0xc) /
                   static_cast<std::int32_t>(rd16(p + 0x5e));
        }
        if (best < left) best = left;
    }
    return best;
}

// SNDI_calcfxlevel(int, int) @ 0x00596428: the voice's level on bus `bus` = dry level * bus level * the bus's master
// level >> 6.
void SNDI_calcfxlevel(std::int32_t bus, std::int32_t voice) {
    const Addr p = Voice(voice);
    const Addr b = SNDCTRLI_getfxbus(bus, rd16(p + 0x20));
    wr16(p + 0x56 + static_cast<Addr>(bus) * 2,
         static_cast<std::uint32_t>((rds8(static_cast<Addr>(bus) + 0x54 + p) * rds8(static_cast<Addr>(bus) + 0x55 + p) * rds8(b + 2)) >> 6));
}

// _SNDCTRL_drylevel(int, signed char) @ 0x00599fbc
std::int32_t _SNDCTRL_drylevel(std::int32_t handle, std::int32_t level) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    const std::int32_t voice = SNDVOICEI_get(handle);
    if (voice > -1) {
        Frame frame(4);
        wr32(frame, 0xffffffffu);
        while (iSNDpatchkey(voice, frame) != 0) {
            wr8(Voice(rds32(frame)) + 0x53, static_cast<std::uint32_t>(level));
            SNDPLATFORM_setdrylevel(rds32(frame));
        }
    }
    return voice;
}

// _SNDBANK_play(int, int, SNDPLAYOPTS*) @ 0x0059a080
std::int32_t _SNDBANK_play(std::int32_t bank, std::int32_t patch, Addr opts) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    if (SNDBANKI_valid(bank) < 0 || patch < 0) return -8;
    const Addr b = rd32(rd32(g_sndgs + 0x1d8) + static_cast<Addr>(bank) * 8);
    if (static_cast<std::int32_t>(rd16(b + 6)) <= patch) return -8;
    return SNDBANKI_playpatch(b, SNDBANKI_getppatch(b, patch), bank, patch, opts);
}

// SNDBANKI_playpatch(void*, TAGGEDPATCH*, int, int, SNDPLAYOPTS*) @ 0x0059a868: every timbre of the patch whose key and
// velocity ranges hold the options' key (+2) and velocity (+3) plays; a sound of several timbres becomes a voice group
// (a fresh key, the last voice its leader).
std::int32_t SNDBANKI_playpatch(Addr bank, Addr patch, std::int32_t bankIndex, std::int32_t patchIndex, Addr opts) {
    if (patch == 0) return -8;
    if (bank == 0) bank = patch;
    Frame frame(0x100);
    const Addr header = frame.at();          // -0xec SNDIPATCHHEADER (0xa0)
    const Addr cursor = frame.at() + 0xa0;   // the patch cursor (param_2)
    const Addr handles = frame.at() + 0xa4;  // -0x4c: up to 15 handles
    const std::int32_t key = rds8(opts + 2);
    const std::int32_t velocity = rds8(opts + 3);
    wr32(cursor, patch + 4);
    const std::uint32_t group = SNDBANKI_findfreekey();
    std::int32_t count = 0;
    bool first = true;
    std::int32_t detune = 0;
    std::int32_t result = -9;
    std::int32_t more;
    bool failed = false;
    do {
        more = SNDI_parsetimbre(cursor, header);
        if (first) {
            if (rds16(header) != 0) detune = randrange(rds16(header));
            first = false;
        }
        if (rds8(header + 8) <= velocity && velocity <= rds8(header + 9) && rds8(header + 0xa) <= key && key <= rds8(header + 0xb)) {
            result = SNDBANKI_playtimbre(bankIndex, patchIndex, bank, opts, header, key, velocity, detune);
            if (result < 0) {
                failed = true;
                break;
            }
            wr32(handles + static_cast<Addr>(count) * 4, static_cast<std::uint32_t>(result));
            ++count;
            SNDBANKI_userdatacallback(header, 1);
        }
    } while (more != 0);
    if (!failed) {
        std::int32_t live = 0;
        for (std::int32_t i = 0; i < count; ++i) {
            const std::int32_t h = rds32(handles + static_cast<Addr>(i) * 4);
            if (_SNDover(h) == 0) wr32(handles + static_cast<Addr>(live++) * 4, static_cast<std::uint32_t>(h));
        }
        if (live == 0) {
            count = 0;
            failed = true;
        } else if (live == 1) {
            const std::int32_t v = SNDVOICEI_get(rds32(handles));
            if (v > -1) {
                wr8(Voice(v) + 0x22, 0);
                wr8(Voice(v) + 0x23, 0);
            }
        } else {
            Addr last = 0;
            for (std::int32_t i = 0; i < live; ++i) {
                const std::int32_t v = SNDVOICEI_get(rds32(handles + static_cast<Addr>(i) * 4));
                if (v > -1) {
                    last = Voice(v);
                    wr8(last + 0x22, group);
                    wr8(last + 0x23, 0);
                }
            }
            wr8(last + 0x23, 1);
        }
    }
    if (failed) {
        for (std::int32_t i = 0; i < count; ++i) _SNDstop(rds32(handles + static_cast<Addr>(i) * 4));
    }
    return result;
}

// SNDBANKI_playtimbre(int, int, void*, SNDPLAYOPTS*, SNDIPATCHHEADER*, int key, int velocity, int detune) @ 0x0059a47a:
// for each render mode the timbre allows, allocate voices in that mode's range and fill the voice record from the timbre
// and the options; the first mode whose platform play succeeds wins.
std::int32_t SNDBANKI_playtimbre(std::int32_t bankIndex, std::int32_t patchIndex, Addr bank, Addr opts, Addr h,
                                 std::int32_t key, std::int32_t velocity, std::int32_t detune) {
    Frame frame(0x10);
    const Addr rangeStart = frame.at();
    const Addr mode = frame.at() + 4;
    const Addr rangeEnd = frame.at() + 8;
    const Addr handle = frame.at() + 0xc;
    wr32(handle, static_cast<std::uint32_t>(-9));
    const std::uint8_t volume = rd8(opts);
    const std::uint8_t vibrato = rd8(opts + 1);
    const std::uint8_t fx = rd8(opts + 5);
    wr32(mode, 0);
    for (;;) {
        std::uint32_t m;
        std::int32_t voice;
        do {
            m = SNDI_validrendermode(mode, h);
            if (m == 0) return rds32(handle);
            SNDPLATFORM_getvoicerange(static_cast<std::int32_t>(m), rangeStart, rangeEnd);
            voice = SNDVOICEI_alloc(rds8(h + 3), rds8(h + 0xc), handle, rds32(rangeStart), rds32(rangeEnd));
        } while (voice < 0);
        const Addr p = Voice(voice);
        std::int32_t pan = rds8(h + 0x11);
        if (rd8(h + 0x12) != 0) {
            pan += randrange(rds8(h + 0x12));
            if (pan < 0) pan = 0;
            else if (pan > 0x7f) pan = 0x7f;
        }
        wr16(p + 0x46, SNDI_pantoazimuth(pan));
        std::int16_t cents = rds16(h + 4);
        cents = static_cast<std::int16_t>(cents + (static_cast<std::int16_t>(rds8(h + 0xd)) - static_cast<std::int16_t>(key)) * -100);
        wr16(p + 0x78, static_cast<std::uint16_t>(cents));
        if (detune != 0) wr16(p + 0x78, static_cast<std::uint16_t>(cents + static_cast<std::int16_t>(detune)));
        if (rds16(h + 6) != 0) wr16(p + 0x78, static_cast<std::uint16_t>(rds16(p + 0x78) + static_cast<std::int16_t>(randrange(rds16(h + 6)))));
        wr32(p + 100, rd32(h + 0x20));
        wr32(p + 0x68, rd32(h + 0x24));
        wr32(p + 0x2c, 0);
        wr32(p + 0x34, static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(volume)) << 0x10));
        std::int32_t level = rds8(h + 0x14);
        if (rd8(h + 0x15) != 0) level += randrange(rds8(h + 0x15));
        if (level < 0x80) level = level < 0 ? 0 : velocity * level;
        else level = velocity * 0x7f;
        wr8(p + 0x44, static_cast<std::uint32_t>(level / 0x7f));
        wr16(p + 0x76, static_cast<std::uint32_t>(rds8(h + 0x10) * 100));
        wr8(p + 0x58, vibrato);
        const Addr envelope = rd32(h + 0x28);
        wr32(p + 0x60, envelope);
        const std::int8_t start = rds8(h + 0x1a);
        wr32(p + 0x3c, static_cast<std::uint32_t>(start * 0x10000));
        wr8(p + 0x51, 0);
        wr8(p + 0x50, rd8(h + 0xf));
        wr8(p + 0x52, rd8(h + 0xe));
        const std::int32_t ticks = rds32(envelope);
        wr32(p + 0x40, static_cast<std::uint32_t>(ticks > -1 ? ticks : 0x7fffffff));
        wr32(p + 0x38, static_cast<std::uint32_t>((rds32(envelope + 4) * 0x10000 + start * -0x10000) / rds32(p + 0x40)));
        wr32(p + 0x6c, rd32(h + 0x2c));
        wr32(p + 0x70, rd32(h + 0x30));
        wr8(p + 0x59, rd8(h + 0x1b));
        wr8(p + 0x5a, rd8(h + 0x1d));
        wr16(p + 0x74, rd16(h + 0x54));
        if (rd8(h + 0x1c) == 0) wr8(p + 0x5b, 0);
        else wr8(p + 0x5b, static_cast<std::uint32_t>(_iSNDrandom()) % static_cast<std::uint32_t>(static_cast<std::int32_t>(rds8(h + 0x1c))));
        // Quirk kept: the pitch-table start phase is drawn modulo the table length byte +0x1d, gated by +0x1e.
        if (rd8(h + 0x1e) == 0) wr8(p + 0x5c, 0);
        else wr8(p + 0x5c, static_cast<std::uint32_t>(_iSNDrandom()) % rd8(h + 0x1d));
        wr16(p + 0x5e, rd16(opts + 0xe));
        wr16(p + 0x7c, rd16(opts + 0xc));
        wr16(p + 0x7a, 0);
        iSNDcalcpitch(voice);
        wr16(p + 0xe, static_cast<std::uint32_t>(bankIndex));
        wr16(p + 0xc, static_cast<std::uint32_t>(patchIndex));
        wr16(p + 0x18, rd16(p + 0x46) + rd16(opts + 8));
        wr16(p + 0x1a, rd16(opts + 10));
        wr32(p + 0x14, rd32(h + 0x60));
        wr32(p + 0x10, rd32(h + 0x58));
        wr16(p + 0x1c, rd16(h + 0x56));
        wr8(p + 0x1e, rd8(h + 0x13));
        wr8(p + 0x1f, rd8(h + 3));
        wr16(p + 0x20, m);
        for (std::int32_t c = 0; c < rds8(h + 3); ++c) wr16(p + 0x48 + static_cast<Addr>(c) * 2, rd16(h + 0x94 + static_cast<Addr>(c) * 2));
        wr8(p + 0x53, rd8(opts + 4));
        wr8(p + 0x54, rd8(h + 0x16));
        wr8(p + 0x55, fx);
        SNDI_calcfxlevel(0, voice);
        iSNDcalcvol(voice);
        const std::int32_t r = SNDPLATFORM_playtimbre(h, bank, voice, rd16(opts + 0xe), rd16(opts + 0x12), rd16(opts + 0x14), rd16(opts + 0x16));
        if (r > -1) return rds32(handle);
        for (std::int32_t c = 0; c < rds8(h + 3); ++c) SNDVOICEI_free(rds16(Voice(voice) + 4 + static_cast<Addr>(c) * 2));
        wr32(handle, static_cast<std::uint32_t>(-9));
    }
}

// SNDPLATFORM_playtimbre(SNDIPATCHHEADER*, void*, int, int, int, int, int) @ 0x0059ab8c: the channel data pointers, then
// SNDDRV_play with the loop points, the low / high pass, the per-channel extras and the timbre key. Quirk kept: the
// return value is SNDDRV_play's, left in EAX by the void function.
std::int32_t SNDPLATFORM_playtimbre(Addr h, Addr bank, std::int32_t voice, std::int32_t, std::int32_t, std::int32_t lowpass,
                                    std::int32_t highpass) {
    Frame frame(0x10);
    for (std::int32_t c = 0; c < rds8(h + 3); ++c) wr32(frame + static_cast<Addr>(c) * 4, bank + rd32(h + 0x68 + static_cast<Addr>(c) * 4));
    return SNDDRV_play(voice, rds32(h + 0x5c), rds32(h + 0x60), 0, 0, lowpass, highpass, frame, rds32(h + 0x78), h + 0x7c,
                       rd32(h + 0x9c));
}

// SNDDRV_play(int voice, int loopStart, int loopEnd, void**, void**, int lowpass, int highpass, void** data, int,
// void** extras, void* key) @ 0x0058d7fc. The software path (render mode bit 4): a sarv voice over the mixer.
std::int32_t SNDDRV_play(std::int32_t voice, std::int32_t loopStart, std::int32_t loopEnd, Addr, Addr, std::int32_t lowpass,
                         std::int32_t highpass, Addr data, std::int32_t extra, Addr extras, std::uint32_t key) {
    (void)key;
    const Addr p = Voice(voice);
    const Addr d = Driver(voice);
    wr32(d + 0x100, 0);
    const Addr state = d + 0x1c;
    for (Addr o = 0xac; o <= 0xd0; o += 4) wr32(d + o, state);
    const std::uint16_t mode = rd16(p + 0x20);
    if (mode & 0x10) {
        Unwired("SNDDRV_play hardware / dynamic voice");
        return -9;
    }
    if (mode & 4) {
        Frame params(0x5c);
        wr16(params, rd16(p + 0x1c));
        wr16(params + 2, static_cast<std::uint32_t>(voice));
        wr8(params + 4, rd8(p + 0x1f));
        wr8(params + 5, rd8(p + 0x1e));
        wr32(params + 0xc, static_cast<std::uint32_t>(loopStart));
        wr32(params + 0x10, static_cast<std::uint32_t>(loopEnd));
        wr32(params + 0x14, rd32(p + 0x10));
        wr32(d + 0xdc, code::SFILTER_sarvsetpitch);
        wr32(d + 0xe8, code::SFILTER_sarvset3dpos);
        wr32(d + 0xec, code::SFILTER_sarvsetlowpass);
        wr32(d + 0xf0, code::SFILTER_sarvsethighpass);
        wr32(d + 0xe0, code::SFILTER_sarvsettimemult);
        wr32(d + 0xfc, code::SFILTER_sarvgetframe);
        wr32(d + 0xf4, 0);
        wr32(d + 0xf8, 0);
        wr32(d + 0xd8, code::SFILTER_sarvstop);
        wr32(d + 0xe4, code::SFILTER_sarvsetfx);
        wr32(params + 0x30, static_cast<std::uint32_t>(extra));
        for (std::int32_t c = 0; c < static_cast<std::int32_t>(rd8(p + 0x1f)); ++c) {
            wr32(params + 0x18 + static_cast<Addr>(c) * 4, rd32(data + static_cast<Addr>(c) * 4));
            wr32(params + 0x34 + static_cast<Addr>(c) * 4, rd32(extras + static_cast<Addr>(c) * 4));
            wr16(params + 0x4c + static_cast<Addr>(c) * 2, rd16(p + 0x48 + static_cast<Addr>(c) * 2));
        }
        SFILTER_sarvinit(state, params);
    }
    CallVoiceControl(rd32(d + 0xdc), rd32(d + 0xb8), rd16(p + 0x7e), 0);
    SNDPLATFORM_setvol(voice);
    CallVoiceControl(rd32(d + 0xe8), rd32(d + 0xac), rd16(p + 0x18), 0);
    if (rd32(d + 0xec) != 0) CallVoiceControl(rd32(d + 0xec), rd32(d + 0xc0), lowpass, 0);
    if (rd32(d + 0xf0) != 0) CallVoiceControl(rd32(d + 0xf0), rd32(d + 0xc0), highpass, 0);
    if (rd32(d + 0xe0) != 0) CallVoiceControl(rd32(d + 0xe0), rd32(d + 0xbc), rd16(Voice(voice) + 0x5e), 0);
    if (rd32(d + 0xf4) != 0) CallVoiceControl(rd32(d + 0xf4), rd32(d + 0xd0), 100, 0);
    const std::int32_t r = SFILTER_sarvplay(state);
    if (r < 0) {
        if (rd8(p + 0x20) & 2) Unwired("SFILTER_dynrvstop");
        return r;
    }
    CallVoiceControl(rd32(d + 0xe4), rd32(d + 0xb4), rds16(p + 0x56), 0);
    if (rd8(p + 0x20) & 1) Unwired("SFILTER_dsrvover");
    return 0;
}

// SNDPLATFORM_getvoicerange(int, int*, int*) @ 0x0058dd84: software voices are [0, _sndgs+0x2e), hardware ones the rest.
void SNDPLATFORM_getvoicerange(std::int32_t mode, Addr first, Addr end) {
    if (mode & 4) {
        wr32(first, 0);
        wr32(end, rd8(g_sndgs + 0x2e));
    } else if (mode & 0x10) {
        wr32(first, rd8(g_sndgs + 0x2e));
        wr32(end, static_cast<std::uint32_t>(static_cast<std::int32_t>(rds16(g_sndgs + 0x170))));
    }
}

// SNDPLATFORM_setfxlevel(int, int) @ 0x0058d7a8
void SNDPLATFORM_setfxlevel(std::int32_t voice, std::int32_t bus) {
    const Addr d = Driver(voice);
    CallVoiceControl(rd32(d + 0xe4), rd32(d + 0xb4), rds16(Voice(voice) + static_cast<Addr>(bus) * 2 + 0x56), 0);
}

// SNDPLATFORM_stop(int) @ 0x0058e180
std::int32_t SNDPLATFORM_stop(std::int32_t voice) {
    const Addr p = Voice(voice);
    const Addr d = Driver(voice);
    CallVoiceControl(rd32(d + 0xd8), d + 0x1c, 0, 0);
    const std::uint16_t mode = rd16(p + 0x20);
    if ((mode & 1) == 0) {
        if (mode & 2) Unwired("SFILTER_dynrvstop");
    } else {
        wr32(d + 0x100, 0);
    }
    if (rd8(p + 0x20) & 0x10) SNDVOICEI_free(voice);
    return 0;
}

// SNDPLATFORM_setdrylevel(int) @ 0x0058e1fc
void SNDPLATFORM_setdrylevel(std::int32_t voice) {
    if (rd8(Voice(voice) + 0x20) & 4) SNDPLATFORM_setvol(voice);
}

// iSNDserve() @ 0x0058e22c: nothing on this platform.
void iSNDserve() {}

// SNDPLATFORM_setpitch(int) @ 0x0058e3cc: dynamic voices are capped at twice the rate.
std::int32_t SNDPLATFORM_setpitch(std::int32_t voice) {
    const Addr p = Voice(voice);
    const Addr d = Driver(voice);
    std::uint16_t pitch = rd16(p + 0x7e);
    if ((rd8(p + 0x20) & 2) && pitch > 0x2000) pitch = 0x2000;
    CallVoiceControl(rd32(d + 0xdc), rd32(d + 0xb8), pitch, 0);
    return 0;
}

// SNDI_detectcpu() @ 0x0058e432: no SIMD paths on this platform.
std::uint32_t SNDI_detectcpu() { return 0; }

// SNDPLATFORM_setvol(int) @ 0x0058e43c: a software voice's dry gain per channel and speaker = the speaker gain (s16) *
// volume * dry level * 1.89215e-09 (1 / (0x7f * 0x102 * 0x7f * 0x7f)); a hardware voice gets a DirectSound volume.
void SNDPLATFORM_setvol(std::int32_t voice) {
    const Addr p = Voice(voice);
    if ((rd8(p + 0x20) & 4) == 0) {
        Unwired("SNDPLATFORM_setvol hardware voice");
        return;
    }
    const std::int8_t volume = rds8(p + 0x45);
    const std::int8_t dry = rds8(p + 0x53);
    const float scale = F(0x31020714);
    Addr channel = p;
    for (std::uint32_t c = 0; c < rd8(p + 0x1f); ++c, channel += 2) {
        const std::int16_t v = rds16(channel + 4);
        Addr gain = static_cast<Addr>(v) * 0x104 + rd32(g_snddrv + 0x1c);
        for (std::uint32_t s = 0; s < rd8(g_sndgs + 0x48); ++s, gain += 2) {
            _SNDMIX_setdrygain(v, static_cast<std::int32_t>(s),
                               static_cast<float>(rds16(gain)) * static_cast<float>(volume) * static_cast<float>(dry) * scale);
        }
    }
}

// SNDPLATFORM_lowpass / _highpass / _timemult / _set3dpos / _getcurframe (@ 0x005981fc / 0x00598340 / 0x0059837c /
// 0x00598238 / 0x00598290): through the voice's driver controls.
void SNDPLATFORM_lowpass(std::int32_t voice, std::int32_t value) {
    const Addr d = Driver(voice);
    if (rd32(d + 0xec) != 0) CallVoiceControl(rd32(d + 0xec), rd32(d + 0xc0), value, 0);
}
void SNDPLATFORM_highpass(std::int32_t voice, std::int32_t value) {
    const Addr d = Driver(voice);
    if (rd32(d + 0xf0) != 0) CallVoiceControl(rd32(d + 0xf0), rd32(d + 0xc4), value, 0);
}
std::int32_t SNDPLATFORM_timemult(std::int32_t voice, std::int32_t value) {
    const Addr d = Driver(voice);
    if (rd32(d + 0xe0) != 0) CallVoiceControl(rd32(d + 0xe0), rd32(d + 0xbc), value, 0);
    return 0;
}
void SNDPLATFORM_set3dpos(std::int32_t voice) {
    const Addr p = Voice(voice);
    const Addr d = Driver(voice);
    CallVoiceControl(rd32(d + 0xe8), rd32(d + 0xac), rd16(p + 0x18), rds16(p + 0x1a));
}
std::int32_t SNDPLATFORM_getcurframe(std::int32_t voice) {
    const Addr d = Driver(voice);
    return CallVoiceControl(rd32(d + 0xfc), rd32(d + 0xc8), 0, 0);
}

// SFILTER_sarvset3dpos(void*, int, int) @ 0x0059775c: a mono voice takes the azimuth; a multichannel one keeps each
// channel's own azimuth (+0x10).
void SFILTER_sarvset3dpos(Addr s, std::int32_t azimuth, std::int32_t) {
    const std::uint32_t channels = rd8(s);
    for (std::uint32_t c = 0; c < channels; ++c) {
        const std::uint32_t az = channels == 1 ? static_cast<std::uint32_t>(azimuth) : rd16(s + 0x10 + c * 2);
        SNDI_aztospkrvol(static_cast<std::int32_t>(az), static_cast<Addr>(rds16(s + 4 + c * 2)) * 0x104 + rd32(g_snddrv + 0x1c));
    }
    SNDPLATFORM_setvol(rds16(s + 4));
}

// SFILTER_sarvsetfx(void*, int) @ 0x005977d6: the wet gain = volume * bus-0 level * 2.40303e-07 (1 / (0x7f * 0x7fff)).
void SFILTER_sarvsetfx(Addr s, std::int32_t) {
    const Addr p = Voice(rds16(s + 4));
    const std::int8_t volume = rds8(p + 0x45);
    const std::int16_t level = rds16(p + 0x56);
    for (std::uint32_t c = 0; c < rd8(p + 0x1f); ++c) {
        _SNDMIX_setwetgain(rds16(p + 4 + c * 2), 0, static_cast<float>(volume) * static_cast<float>(level) * F(0x34810306));
    }
}

// SFILTER_sarvsetpitch(void*, int) @ 0x0059785e: 4.12 pitch * (rate * 16 / output rate) -> the mixer's 16.16 step.
void SFILTER_sarvsetpitch(Addr s, std::int32_t pitch) {
    const float scale = rdf(s + 0x1c);
    for (std::uint32_t c = 0; c < rd8(s); ++c) _MIX_setpitch(rds16(s + 4 + c * 2), static_cast<std::int32_t>(static_cast<float>(pitch) * scale));
}

// SFILTER_sarvsettimemult(void*, int) @ 0x005978aa / SFILTER_sarvsethighpass @ 0x00597956
void SFILTER_sarvsettimemult(Addr s, std::int32_t value) {
    for (std::uint32_t c = 0; c < rd8(s); ++c) _MIX_settimemult(rds16(s + 4 + c * 2), value);
}
void SFILTER_sarvsethighpass(Addr s, std::int32_t value) {
    for (std::uint32_t c = 0; c < rd8(s); ++c) _MIX_sethighpass(rds16(s + 4 + c * 2), value);
}

// SFILTER_sarvsetlowpass(void*, int) @ 0x005978e4: the cutoff as a fraction of the output's Nyquist frequency.
void SFILTER_sarvsetlowpass(Addr s, std::int32_t value) {
    const float nyquist = static_cast<float>(rd16(g_sndgs + 0x2a)) * 0.5f;
    for (std::uint32_t c = 0; c < rd8(s); ++c) _MIX_setlowpass(rds16(s + 4 + c * 2), static_cast<float>(value) / nyquist);
}

// SFILTER_sarvgetframe(void*) @ 0x00597990: tail call into _MIX_getframe with the first channel's mixer voice.
std::int32_t SFILTER_sarvgetframe(Addr s) { return _MIX_getframe(rds16(s + 4)); }

// SFILTER_sarvinit(void*, void*) @ 0x005979a4: one mixer voice per channel (the voices the sound reserved).
std::int32_t SFILTER_sarvinit(Addr s, Addr params) {
    wr8(s, rd8(params + 4));
    wr32(s + 0x1c, std::bit_cast<std::uint32_t>((static_cast<float>(rd16(params)) * 16.0f) / static_cast<float>(rd16(g_sndgs + 0x2a))));
    for (std::uint32_t c = 0; c < rd8(s); ++c) {
        wr16(s + 0x10 + c * 2, rd16(params + 0x4c + c * 2));
        const std::int16_t v = rds16(static_cast<Addr>(rds16(params + 2)) * 0x80 + c * 2 + 4 + Voices());
        wr16(s + 4 + c * 2, static_cast<std::uint16_t>(v));
        _MIX_playinit(v, rd8(params + 5), rds32(params + 0x14) != 0 ? 1 : 0, rd32(params + 0x18 + c * 4), rd32(params + 0x30),
                      rd32(params + 0x34 + c * 4), rd8(params + 4), rds32(params + 0x14), rds32(params + 0xc), rds32(params + 0x10), 0, 0,
                      static_cast<std::int32_t>(c));
    }
    return 0;
}

// SFILTER_sarvplay(void*) @ 0x00597aba / SFILTER_sarvstop(void*) @ 0x00597aee
std::int32_t SFILTER_sarvplay(Addr s) {
    for (std::uint32_t c = 0; c < rd8(s); ++c) _MIX_play(rds16(s + 4 + c * 2));
    return 0;
}
void SFILTER_sarvstop(Addr s) {
    for (std::uint32_t c = 0; c < rd8(s); ++c) {
        _MIX_stop(rds16(s + 4 + c * 2));
        SNDVOICEI_free(rds16(s + 4 + c * 2));
    }
}

// SNDDRV_getmastervoice(int) @ 0x005982c0 / SNDDRV_getsamplechan(int) @ 0x005982f0
std::int32_t SNDDRV_getmastervoice(std::int32_t voice) {
    const std::int16_t lead = rds16(Voice(voice) + 0x24);
    return lead != -1 ? lead : voice;
}
std::int32_t SNDDRV_getsamplechan(std::int32_t voice) {
    const std::int16_t lead = rds16(Voice(voice) + 0x24);
    if (lead == -1) return 0;
    Addr p = Voice(lead);
    for (std::int32_t c = 1; c != 4; ++c, p += 2) {
        if (voice == rds16(p + 6)) return c;
    }
    return 0;
}

}  // namespace sndsys
