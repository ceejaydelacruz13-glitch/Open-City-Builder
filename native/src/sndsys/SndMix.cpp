// The software mixer (MIX, i386 0x00594a0c..0x005959c0, 0x005988fc..0x00599558) and the filters every software voice
// runs through: the unpacker (SndDecode.cpp), the resampler (SFILTER_rsf) and, per output, the float -> 16-bit filter
// (SFILTER_ft16).
//
// _sndmix (0x220 bytes at 0x00c70980): +0 output rate, +4 u8 voices, +5 u8 outputs, +6 u8 interleaved output, +8 the
// voice-stopped callback (SNDVOICEI_free), +0xc u16 the output stride per 256-frame slice (bytes), +0xe resample quality,
// +0xf wet (effect) mixing on, +0x14 the post-mix callback, +0x18.. unpacker init functions and +0x9c.. their state
// sizes (index 3 * codec class + 0 one-shot / 1 looped / 2 streamed), +0x120 / +0x124 two work blocks and +0x128 / +0x12c
// their 64-byte aligned buffers, +0x130.. per-output accumulator blocks and +0x140.. their aligned buffers, +0x150 the
// interleave scratch, +0x154.. per-output click residuals, +0x164 the wet residual, +0x168.. per-output filter chains,
// +0x178.. per-output master low pass, +0x188.. the ft16 states (0x1c each), +0x1f8 the voices (0x50 each), +0x1fc the
// mix function (_mixc), +0x200 the 16-bit decoder.
//
// Mixer voice (0x50): +0 u8 state (1 set up, 2 playing), +1 u8 gains changed, +4.. the current dry gain per output,
// +0x14.. the target dry gains, +0x24 / +0x28 current / target wet gain, +0x2c the last sample, +0x30 the filter chain,
// +0x34 / +0x38 the unpacker's current-frame function and state, +0x3c time stretch, +0x40 resampler, +0x48 low pass,
// +0x4c high pass.
//
// Filters: +0 process(self, frames, scratch, out, channel), +4 restore, +8 the next (upstream) filter, +0x10 the previous
// one, +0x18 u16 the chain order, +0x1a u8 the channel it feeds.
#include "sndsys/SndSys.h"

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "platform/Unwired.h"

namespace sndsys {

namespace {
float F(std::uint32_t bits) { return std::bit_cast<float>(bits); }
std::uint32_t Outputs() { return rd8(g_sndmix + 5); }
Addr MixVoice(std::int32_t v) { return static_cast<Addr>(v) * 0x50 + rd32(g_sndmix + 0x1f8); }
}  // namespace

// _MIX_reset @ 0x0059500e
void _MIX_reset() {
    wr32(g_sndmix + 0x1fc, code::mixc);
    wr32(g_sndmix + 0x200, code::decode16x87);
    wr16(g_sndmix + 0xc, 0x200);
    if (rd8(g_sndmix + 6) != 0) wr16(g_sndmix + 0xc, static_cast<std::uint32_t>(rd8(g_sndmix + 5)) << 9);
}

// _MIXI_initunpack8 / 16 / xa / mt (@ 0x005984c8 / 0x00599094 / 0x00595ac0 / 0x005988c4): the unpacker table.
void _MIXI_initunpack8() {
    _inits8toftable();
    wr32(g_sndmix + 0x18, code::SFILTER_unpackfinit);
    wr32(g_sndmix + 0x9c, 0x2c);
    wr32(g_sndmix + 0x1c, code::SFILTER_unpacklfinit);
    wr32(g_sndmix + 0xa0, 0x30);
    wr32(g_sndmix + 0x20, code::SFILTER_unpackpfinit);
    wr32(g_sndmix + 0xa4, 0x34);
}
void _MIXI_initunpack16() {
    wr32(g_sndmix + 0x24, code::SFILTER_unpackfinit);
    wr32(g_sndmix + 0xa8, 0x2c);
    wr32(g_sndmix + 0x28, code::SFILTER_unpacklfinit);
    wr32(g_sndmix + 0xac, 0x30);
    wr32(g_sndmix + 0x2c, code::SFILTER_unpackpfinit);
    wr32(g_sndmix + 0xb0, 0x34);
}
void _MIXI_initunpackxa() {
    wr32(g_sndmix + 0x30, code::SFILTER_unpackxafinit);
    wr32(g_sndmix + 0xb4, 0x2c);
    wr32(g_sndmix + 0xb8, 0x44);
    wr32(g_sndmix + 0x34, code::SFILTER_unpackxalfinit);
    wr32(g_sndmix + 0x38, code::SFILTER_unpackxapfinit);
    wr32(g_sndmix + 0xbc, 0x38);
}
void _MIXI_initunpackmt() {
    wr32(g_sndmix + 0x3c, code::SFILTER_unpackmtfinit);
    wr32(g_sndmix + 0xc0, 0xd68);
    wr32(g_sndmix + 0x44, code::SFILTER_unpackmtpfinit);
    wr32(g_sndmix + 200, 0xd74);
}

// _SFILTER_add(SNDLINKLIST*, SNDLINKNODE*) @ 0x00591528: insert by the order key (+0x18), ascending.
void _SFILTER_add(Addr list, Addr node) {
    Addr prev = 0;
    Addr cur = rd32(list);
    while (cur != 0 && rd16(cur + 0x18) < rd16(node + 0x18)) {
        prev = cur;
        cur = rd32(cur + 8);
    }
    wr32(node + 8, cur);
    if (cur != 0) wr32(cur + 0x10, node);
    if (prev == 0) {
        wr32(list, node);
    } else {
        wr32(prev + 8, node);
        wr32(node + 0x10, prev);
    }
}

// _SFILTER_remove @ 0x00591568
void _SFILTER_remove(Addr list, Addr node) {
    Addr cur = rd32(list);
    if (cur == node) {
        wr32(list, rd32(node + 8));
        return;
    }
    for (Addr next; (next = rd32(cur + 8)) != 0; cur = next) {
        if (node == next) {
            if (rd32(node + 8) != 0) wr32(rd32(node + 8) + 0x10, cur);
            wr32(cur + 8, rd32(next + 8));
            return;
        }
    }
}

// _MIX_create(void*) @ 0x00595054: opts = {output rate, u8 voices, u8 outputs, u8 interleaved, stop callback}.
void _MIX_create(Addr opts) {
    SND::CODASetNew(code::SNDI_New);
    SND::CODASetDelete(code::SNDI_Delete);
    wr8(g_sndmix + 0xf, 0);
    wr32(g_sndmix, rd32(opts));
    wr32(g_sndmix + 4, rd32(opts + 4));
    wr32(g_sndmix + 8, rd32(opts + 8));
    _SNDSYS_entercritical();
    for (Addr i = 0; i != 8; i += 4) {
        const Addr block = _SNDMEMI_allocz(0x20bc);
        wr32(g_sndmix + 0x120 + i, block);
        Addr aligned = block + 8;
        while (aligned & 0x3f) aligned += 4;
        wr32(g_sndmix + 0x128 + i, aligned);
    }
    if (rd8(g_sndmix + 6) != 0) wr32(g_sndmix + 0x150, _SNDMEMI_allocz(0x400));
    for (std::uint32_t c = 0; c < Outputs(); ++c) {
        Addr block = _SNDMEMI_allocz(0x440);
        wr32(g_sndmix + 0x130 + c * 4, block);
        while (block & 0x3f) block += 4;
        wr32(g_sndmix + 0x140 + c * 4, block);
    }
    if (rd8(g_sndmix + 4) != 0) {
        const Addr voices = _SNDMEMI_allocz(static_cast<std::int32_t>(rd8(g_sndmix + 4)) * 0x50);
        wr32(g_sndmix + 0x1f8, voices);
        Memset(voices, 0, static_cast<std::uint32_t>(rd8(g_sndmix + 4)) * 0x50);
    }
    _SNDSYS_leavecritical();
    _MIXI_initunpack8();
    _MIXI_initunpack16();
    _MIXI_initunpackxa();
    _MIXI_initunpackmt();
    _MIX_reset();
    for (std::uint32_t c = 0; c < Outputs(); ++c) {
        const Addr ft = g_sndmix + 0x188 + c * 0x1c;
        wr32(g_sndmix + 0x168 + c * 4, 0);
        SFILTER_ft16init(ft);
        wr16(ft + 0x18, 0);
        _SFILTER_add(g_sndmix + 0x168 + c * 4, ft);
        Memset(rd32(g_sndmix + 0x140 + c * 4), 0, 0x400);
    }
}

// _MIX_destroy @ 0x00595236
void _MIX_destroy() {
    _SNDSYS_entercritical();
    if (rd32(g_sndmix + 0x150) != 0) {
        _SNDMEMI_free(rd32(g_sndmix + 0x150));
        wr32(g_sndmix + 0x150, 0);
    }
    if (rd32(g_sndmix + 0x1f8) != 0) {
        _SNDMEMI_free(rd32(g_sndmix + 0x1f8));
        wr32(g_sndmix + 0x1f8, 0);
    }
    for (Addr i = 0; i != 8; i += 4) {
        if (rd32(g_sndmix + 0x120 + i) != 0) {
            _SNDMEMI_free(rd32(g_sndmix + 0x120 + i));
            wr32(g_sndmix + 0x120 + i, 0);
        }
    }
    for (std::uint32_t c = 0; c < Outputs(); ++c) {
        if (rd32(g_sndmix + 0x130 + c * 4) != 0) {
            _SNDMEMI_free(rd32(g_sndmix + 0x130 + c * 4));
            wr32(g_sndmix + 0x130 + c * 4, 0);
        }
    }
    _SNDMIX_setmasterlowpass(2.0f);   // 0x40000000: above Nyquist, removes the master low pass
    _SNDSYS_leavecritical();
}

// _MIX_setresamplequality(unsigned char) @ 0x00595300
void _MIX_setresamplequality(std::uint32_t quality) { wr8(g_sndmix + 0xe, quality); }

// _MIX_playinit(int voice, int codec, int whole, void* data, int, uchar* stretch, int channels, int samples, int loopStart,
// int loopEnd, int, int, uchar channel) @ 0x00595314: the voice's unpacker (by codec class: 8 / 7 8-bit PCM, 9 16-bit PCM,
// 10 EA-XA, 4 MicroTalk, ...; one-shot, looped when the loop end is positive, or streamed when not whole) and its time
// stretch.
void _MIX_playinit(std::int32_t voice, std::int32_t codec, std::int32_t whole, Addr data, Addr extra, Addr stretch,
                   std::int32_t channels, std::int32_t samples, std::int32_t loopStart, std::int32_t loopEnd, std::int32_t,
                   std::int32_t, std::int32_t channel) {
    const Addr v = MixVoice(voice);
    wr32(v + 0x30, 0);
    wr32(v + 0x38, 0);
    wr32(v + 0x40, 0);
    wr32(v + 0x48, 0);
    wr32(v + 0x4c, 0);
    wr32(v + 0x3c, 0);
    std::uint32_t eight = 1;
    std::int32_t index;
    if (codec == 8 || codec == 7) index = 3;
    else if (codec == 9) {
        eight = 0;
        index = 0;
    } else if (codec == 10) index = 6;
    else if (codec == 4) index = 9;
    else if (codec == 0xe) index = 0xc;
    else if (codec == 0xf) index = 0xf;
    else if (codec == 0x10) index = 0x12;
    else if (codec == 0x40) index = 0x15;
    else index = codec == 0x14 ? 0x18 : 0;
    if (whole == 1) {
        if (loopEnd > 0) index += 1;
    } else if (whole == 0) {
        index += 2;
    }
    const std::uint32_t init = rd32(g_sndmix + 0x18 + static_cast<Addr>(index) * 4);
    if (init != 0) {
        const Addr state = _SNDMEMI_allocz(rds32(g_sndmix + 0x9c + static_cast<Addr>(index) * 4));
        wr32(v + 0x38, state);
        Frame params(0x28);
        wr32(params, data);
        wr32(params + 4, extra);
        wr32(params + 8, static_cast<std::uint32_t>(channels));
        wr32(params + 0xc, static_cast<std::uint32_t>(samples));
        wr32(params + 0x10, static_cast<std::uint32_t>(loopStart));
        wr32(params + 0x14, static_cast<std::uint32_t>(loopEnd));
        wr32(params + 0x18, eight);
        wr32(params + 0x1c, static_cast<std::uint32_t>(voice));
        wr32(params + 0x20, rd8(g_sndgs + gs::kCpu));
        wr32(params + 0x24, 0);
        wr32(state + 4, 0);
        wr16(state + 0x18, 0xf0);
        wr8(state + 0x1a, static_cast<std::uint32_t>(channel));
        CallFilterInit(init, state, params);
        wr32(v + 0x34, rd32(params + 0x24));
        _SFILTER_add(v + 0x30, state);
    }
    if (stretch != 0) SC4_UNWIRED("sndsys: _MIX_playinit time stretch (SFILTER_timestretchinit)");
    wr8(v, 1);
}

// _MIX_play(int) @ 0x0059551a: start from the target gains.
void _MIX_play(std::int32_t voice) {
    const Addr v = MixVoice(voice);
    wr32(v + 0x2c, 0);
    wr8(v + 1, 0);
    wr32(v + 0x24, rd32(v + 0x28));
    for (std::uint32_t c = 0; c < Outputs(); ++c) wr32(v + 4 + c * 4, rd32(v + 0x14 + c * 4));
    wr8(v, 2);
}

// _MIX_stop(int) @ 0x00595568: the last sample times the current gains goes to the click residuals (faded out over the
// next 16 frames), then the filter chain is restored and freed.
void _MIX_stop(std::int32_t voice) {
    const Addr v = MixVoice(voice);
    wrf(g_sndmix + 0x164, rdf(v + 0x24) * rdf(v + 0x2c) + rdf(g_sndmix + 0x164));
    for (std::uint32_t c = 0; c < Outputs(); ++c) {
        const Addr r = g_sndmix + 0x154 + c * 4;
        wrf(r, rdf(v + 4 + c * 4) * rdf(v + 0x2c) + rdf(r));
    }
    Addr f;
    do {
        f = rd32(v + 0x30);
        if (rd32(f + 4) != 0) {
            CallFilterRestore(rd32(f + 4), f);
            f = rd32(v + 0x30);
        }
        const Addr next = rd32(f + 8);
        _SNDMEMI_free(f);
        wr32(v + 0x30, next);
        f = next;
    } while (f != 0);
    wr8(v, 0);
}

// MIXI_stop(int) @ 0x00595602: _MIX_stop, then the stop callback (_sndmix+8) with the voice.
void MIXI_stop(std::int32_t voice) {
    _MIX_stop(voice);
    if (rd32(g_sndmix + 8) == code::SNDVOICEI_free) SNDVOICEI_free(voice);
    else SC4_UNWIRED("sndsys: MIXI_stop callback");
}

// _SNDMIX_setdrygain(int, int, float) @ 0x0059562c / _SNDMIX_setwetgain @ 0x00595660 (an output in mode 2 gets 1.5x)
void _SNDMIX_setdrygain(std::int32_t voice, std::int32_t output, float gain) {
    wrf(static_cast<Addr>(output) * 4 + rd32(g_sndmix + 0x1f8) + 0x14 + static_cast<Addr>(voice) * 0x50, gain);
    wr8(static_cast<Addr>(voice) * 0x50 + 1 + rd32(g_sndmix + 0x1f8), 1);
}
void _SNDMIX_setwetgain(std::int32_t voice, std::int32_t bus, float gain) {
    if (rd8(g_sndmix + 0xf + static_cast<Addr>(bus)) == 2) gain *= 1.5f;
    wrf(static_cast<Addr>(bus) * 4 + rd32(g_sndmix + 0x1f8) + 0x28 + static_cast<Addr>(voice) * 0x50, gain);
    wr8(static_cast<Addr>(voice) * 0x50 + 1 + rd32(g_sndmix + 0x1f8), 1);
}

// _MIX_getframe(int) @ 0x0059920c: the unpacker's position, -1 without one.
std::int32_t _MIX_getframe(std::int32_t voice) {
    const Addr v = MixVoice(voice);
    if (rd32(v + 0x34) == 0) return -1;
    return CallGetFrame(rd32(v + 0x34), rd32(v + 0x38));
}

// _MIX_setpitch(int, int) @ 0x005988fc: the resampler is created on first use (order 0xa0, cubic when the quality is
// above 0x31), the step capped at 4x.
void _MIX_setpitch(std::int32_t voice, std::int32_t step) {
    const Addr v = MixVoice(voice);
    if (step > 0x40000) step = 0x40000;
    if (rd32(v + 0x40) == 0) {
        const Addr rsf = _SNDMEMI_allocz(0x3c);
        wr32(v + 0x40, rsf);
        const std::uint8_t quality = rd8(g_sndmix + 0xe);
        wr32(rsf + 4, 0);
        wr16(rsf + 0x18, 0xa0);
        SFILTER_rsfinit(rsf, rd8(g_sndgs + gs::kCpu), quality > 0x31 ? 1 : 0);
        _SFILTER_add(v + 0x30, rsf);
    }
    SFILTER_rsfsetpitch(rd32(v + 0x40), step);
}

// _MIX_settimemult(int, int) @ 0x00599524
void _MIX_settimemult(std::int32_t voice, std::int32_t) {
    if (rd32(MixVoice(voice) + 0x3c) == 0) return;
    SC4_UNWIRED("sndsys: SFILTER_timestretchsetratio");
}

// --- Voice and master filters (i386 0x00592a84..0x00592bab, 0x00593a44..0x00593f3c, 0x0059425c..0x00594332,
// 0x00596aa0 / 0x00596c9c) ---
//
// LPFRCSTATE (0x28): the filter header, +0x1c the last output, +0x20 its weight, +0x24 the input's weight.
// HPFSTATE (0x58): the header, +0x1c SNDFIRSTATE: +0 .. +0x1c the last eight inputs (newest first), +0x20 .. +0x30 the
// five coefficients (outer tap first, +0x30 the centre), +0x34 / +0x38 the band edges (fractions of Nyquist).

// SNDI_sin(float) @ 0x00596aa0 / SNDI_cos(float) @ 0x00596c9c: Taylor series after taking 2 pi off while above it.
float SNDI_sin(float x) {
    const float twoPi = F(0x40c90fdb);
    while (x > twoPi) x -= twoPi;
    const float x2 = x * x;
    const float x3 = x2 * x;
    const float x5 = x2 * x3;
    const float x7 = x2 * x5;
    const float x9 = x2 * x7;
    const float x11 = x2 * x9;
    float r = x3 * F(0xbe2aaaab) + x;
    r += x5 * F(0x3c088885);
    r += x7 * F(0xb9500d01);
    r += x9 * F(0x3638ef1d);
    r += x11 * F(0xb2d7322b);
    r += x2 * x11 * F(0x2f309211);
    return r;
}
float SNDI_cos(float x) {
    const float twoPi = F(0x40c90fdb);
    while (x > twoPi) x -= twoPi;
    const float y = x * x;
    const float y2 = y * y;
    const float y3 = y * y2;
    const float y4 = y2 * y2;
    float r = y * F(0xbf000000) + F(0x3f800000);
    r += y2 * F(0x3d2aaaab);
    r += y3 * F(0xbab60b61);
    r += y4 * F(0x37d00d01);
    r += y * y4 * F(0xb493f27e);
    r += y3 * y3 * F(0x310f76c8);
    return r;
}

// SFILTER_createLPFRC(LPFRCSTATE*) @ 0x00592b00
std::int32_t SFILTER_createLPFRC(Addr f) {
    wr32(f + 8, 0);
    wr32(f + 0xc, 0);
    wr32(f + 0x10, 0);
    wr32(f + 0x14, 0);
    wr8(f + 0x1b, 0);
    wr32(f + 4, 0);
    wr32(f, code::SFILTER_lpfRC);
    wr32(f + 0x1c, 0);
    return 0;
}

// SFILTER_modifyLPFRC(LPFRCSTATE*, int* {cutoff << 8, rate << 8, gain << 8}) @ 0x00592b46
void SFILTER_modifyLPFRC(Addr f, std::int32_t cutoff, std::int32_t rate, std::int32_t gain) {
    const float k = (static_cast<float>(cutoff) + static_cast<float>(cutoff)) / static_cast<float>(rate);
    wrf(f + 0x24, k);
    wrf(f + 0x20, F(0x3f800000) - k);
    const float g = static_cast<float>(gain) * F(0x3b800000);   // 1 / 256
    wrf(f + 0x24, g * rdf(f + 0x24));
    wrf(f + 0x20, g * rdf(f + 0x20));
}

// SFILTER_lpfRC(void*, int, void*, void*, int) @ 0x00592a84: the upstream filter (if any) fills `in`, then a one-pole low
// pass over all the frames asked for.
std::int32_t SFILTER_lpfRC(Addr self, std::int32_t frames, Addr in, Addr out, std::int32_t) {
    const Addr up = rd32(self + 8);
    if (up != 0) {
        const std::int32_t got = CallFilterProcess(rd32(up), up, frames, out, in, rd8(self + 0x1a));
        if (got < 1) return got;
    }
    for (std::int32_t i = 0; i < frames; ++i) {
        const float y = rdf(self + 0x1c) * rdf(self + 0x20) + rdf(self + 0x24) * rdf(in + static_cast<Addr>(i) * 4);
        wrf(self + 0x1c, y);
        wrf(out + static_cast<Addr>(i) * 4, y);
    }
    return frames;
}

// SNDI_fir8init(SNDFIRSTATE*) @ 0x0059425c
void SNDI_fir8init(Addr fir) {
    for (Addr i = 0; i != 0x20; i += 4) wr32(fir + i, 0);
}

// calcFIRCoeffs(SNDFIRSTATE*, int kind) @ 0x00593a44: a nine-tap symmetric windowed-sinc (Hamming) filter; kind 2 low
// pass (edge +0x38), 3 high pass (edge +0x34, at most 0.8), 4 band pass (+0x34 .. +0x38). Normalized to unity gain at
// DC (low / band) or Nyquist (high).
void calcFIRCoeffs(Addr fir, std::int32_t kind) {
    const float pi = F(0x40490fdb);
    if (static_cast<std::uint32_t>(kind - 3) < 2 && rdf(fir + 0x34) > F(0x3f4ccccd)) wrf(fir + 0x34, F(0x3f4ccccd));
    if (kind == 3 || kind == 2) {
        const Addr edge = kind == 3 ? fir + 0x34 : fir + 0x38;
        wr32(fir + 0x30, rd32(edge));
        for (std::int32_t i = 1; i != 5; ++i) {
            const float t = static_cast<float>(i) * pi;
            const float s = SNDI_sin(t * rdf(edge));
            wrf(fir + 0x2c - static_cast<Addr>(i - 1) * 4, s / t);
        }
    } else if (kind == 4) {
        wrf(fir + 0x30, rdf(fir + 0x38) - rdf(fir + 0x34));
        for (std::int32_t i = 1; i != 5; ++i) {
            const float t = static_cast<float>(i) * pi;
            const float s = SNDI_sin((rdf(fir + 0x38) - rdf(fir + 0x34)) * F(0x3f000000) * t);
            const float c = SNDI_cos((rdf(fir + 0x38) + rdf(fir + 0x34)) * F(0x3f000000) * t);
            wrf(fir + 0x2c - static_cast<Addr>(i - 1) * 4, ((s + s) * c) / t);
        }
    }
    float sum = 0.0f;
    for (std::uint32_t u = 0; u != 5; ++u) {
        const Addr c = fir + 0x20 + u * 4;
        if (kind == 2 || kind == 4) {
            const float v = rdf(c);
            const float w = (SNDI_cos(static_cast<float>(static_cast<std::int32_t>(u)) * F(0x3f490fdb)) * F(0xbeeb851f) + F(0x3f0a3d71)) * v;
            wrf(c, w);
            sum += w;
        } else if (kind == 3) {
            const float v = rdf(c);
            const float w = -(SNDI_cos(static_cast<float>(static_cast<std::int32_t>(u)) * F(0x3f490fdb)) * F(0xbeeb851f) + F(0x3f0a3d71)) * v;
            wrf(c, w);
            if ((u & 1) == 0) sum += w;
            else sum -= w;
        }
    }
    if (kind == 3) {
        wrf(fir + 0x30, rdf(fir + 0x30) + F(0x3f800000));
        sum += F(0x3f800000);
    }
    float norm = (sum + sum) - rdf(fir + 0x30);
    if (norm < 0.0f) norm = -norm;
    for (Addr i = 0; i != 0x14; i += 4) wrf(fir + 0x20 + i, rdf(fir + 0x20 + i) / norm);
}

// SNDI_fir8(SNDFIRSTATE*, int, void*, void*) @ 0x0059427e
void SNDI_fir8(Addr fir, std::int32_t frames, Addr in, Addr out) {
    for (std::int32_t i = 0; i < frames; ++i) {
        const float x = rdf(in + static_cast<Addr>(i) * 4);
        float y = (x + rdf(fir + 0x1c)) * rdf(fir + 0x20);
        y += (rdf(fir) + rdf(fir + 0x18)) * rdf(fir + 0x24);
        y += (rdf(fir + 4) + rdf(fir + 0x14)) * rdf(fir + 0x28);
        y += (rdf(fir + 8) + rdf(fir + 0x10)) * rdf(fir + 0x2c);
        y += rdf(fir + 0x30) * rdf(fir + 0xc);
        wrf(out + static_cast<Addr>(i) * 4, y);
        for (Addr k = 0x1c; k != 0; k -= 4) wr32(fir + k, rd32(fir + k - 4));
        wrf(fir, x);
    }
}

// SFILTER_createHPFFIR8(HPFSTATE*) @ 0x00593eb2 / SFILTER_modifyHPFFIR8(HPFSTATE*, int* {cutoff << 8, rate << 8})
// @ 0x00593f04 / SFILTER_hpfFIR8(void*, int, void*, void*, int) @ 0x00593e4c
std::int32_t SFILTER_createHPFFIR8(Addr f) {
    wr32(f + 8, 0);
    wr32(f + 0xc, 0);
    wr32(f + 0x10, 0);
    wr32(f + 0x14, 0);
    wr8(f + 0x1b, 0);
    wr32(f + 4, 0);
    wr32(f, code::SFILTER_hpfFIR8);
    SNDI_fir8init(f + 0x1c);
    return 0;
}
void SFILTER_modifyHPFFIR8(Addr f, std::int32_t cutoff, std::int32_t rate) {
    wrf(f + 0x50, static_cast<float>(cutoff >> 7) / static_cast<float>(rate >> 8));
    calcFIRCoeffs(f + 0x1c, 3);
}
std::int32_t SFILTER_hpfFIR8(Addr self, std::int32_t frames, Addr in, Addr out, std::int32_t) {
    const Addr up = rd32(self + 8);
    if (up != 0) {
        frames = CallFilterProcess(rd32(up), up, frames, out, in, rd8(self + 0x1a));
        if (frames < 1) return frames;
    }
    SNDI_fir8(self + 0x1c, frames, in, out);
    return frames;
}

// _MIX_setlowpass(int, float) @ 0x005989b0: a cutoff at or above Nyquist removes the filter.
void _MIX_setlowpass(std::int32_t voice, float cutoff) {
    const Addr v = MixVoice(voice);
    if (!(cutoff < 1.0f)) {
        if (rd32(v + 0x48) != 0) {
            _SFILTER_remove(v + 0x30, rd32(v + 0x48));
            _SNDMEMI_free(rd32(v + 0x48));
            wr32(v + 0x48, 0);
        }
        return;
    }
    if (rd32(v + 0x48) == 0) {
        const Addr f = _SNDMEMI_allocz(0x28);
        wr32(v + 0x48, f);
        wr32(f + 4, 0);
        wr16(rd32(v + 0x48) + 0x18, 0x28);
        SFILTER_createLPFRC(rd32(v + 0x48));
        _SFILTER_add(v + 0x30, rd32(v + 0x48));
    }
    const std::uint32_t rate = rd16(g_sndgs + 0x2a);
    SFILTER_modifyLPFRC(rd32(v + 0x48), static_cast<std::int32_t>(static_cast<float>(rate) * cutoff) << 7,
                        static_cast<std::int32_t>(rate << 8), 0x100);
}

// _MIX_sethighpass(int, int) @ 0x00599244: 0 removes the filter.
void _MIX_sethighpass(std::int32_t voice, std::int32_t cutoff) {
    const Addr v = MixVoice(voice);
    if (cutoff < 1) {
        if (rd32(v + 0x4c) != 0) {
            _SFILTER_remove(v + 0x30, rd32(v + 0x4c));
            _SNDMEMI_free(rd32(v + 0x4c));
            wr32(v + 0x4c, 0);
        }
        return;
    }
    if (rd32(v + 0x4c) == 0) {
        const Addr f = _SNDMEMI_allocz(0x58);
        wr32(v + 0x4c, f);
        wr32(f + 4, 0);
        wr16(rd32(v + 0x4c) + 0x18, 0x50);
        SFILTER_createHPFFIR8(rd32(v + 0x4c));
        _SFILTER_add(v + 0x30, rd32(v + 0x4c));
    }
    SFILTER_modifyHPFFIR8(rd32(v + 0x4c), cutoff << 8, static_cast<std::int32_t>(static_cast<std::uint32_t>(rd16(g_sndgs + 0x2a)) << 8));
}

// _SNDMIX_setmasterlowpass(float) @ 0x00594d74
void _SNDMIX_setmasterlowpass(float cutoff) {
    for (std::uint32_t c = 0; c < Outputs(); ++c) {
        const Addr slot = g_sndmix + 0x178 + c * 4;
        if (!(cutoff < 1.0f)) {
            if (rd32(slot) != 0) {
                _SNDMEMI_free(rd32(slot));
                wr32(slot, 0);
            }
        } else {
            if (rd32(slot) == 0) {
                wr32(slot, _SNDMEMI_allocz(0x28));
                SFILTER_createLPFRC(rd32(slot));
                wr32(rd32(slot) + 8, 0);
            }
            const std::uint32_t rate = rd16(g_sndgs + 0x2a);
            SFILTER_modifyLPFRC(rd32(slot), static_cast<std::int32_t>(static_cast<float>(rate) * cutoff) << 7,
                                static_cast<std::int32_t>(rate << 8), 0x100);
        }
    }
}

// _mixc(int, float, float*, float*) @ 0x00595b0c: out += gain * in.
void _mixc(std::int32_t frames, float gain, Addr in, Addr out) {
    float* src = HostF(in, static_cast<std::uint32_t>(frames));
    float* dst = HostF(out, static_cast<std::uint32_t>(frames));
    if (!src || !dst) return;
    for (std::int32_t i = 0; i < frames; ++i) dst[i] = gain * src[i] + dst[i];
}

// MIXI_interpolateto0(float*, float*) @ 0x00594a0c: the residual fades out over 16 frames ((16 - i) / 17).
void MIXI_interpolateto0(Addr residual, Addr out) {
    static constexpr std::uint32_t k[16] = {0x3f70f0f1, 0x3f61e1e2, 0x3f52d2d3, 0x3f43c3c4, 0x3f34b4b5, 0x3f25a5a6,
                                            0x3f169697, 0x3f078788, 0x3ef0f0f1, 0x3ed2d2d3, 0x3eb4b4b5, 0x3e969697,
                                            0x3e70f0f1, 0x3e34b4b5, 0x3df0f0f1, 0x3d70f0f1};
    const float r = rdf(residual);
    for (Addr i = 0; i < 16; ++i) wrf(out + i * 4, F(k[i]) * r + rdf(out + i * 4));
    wrf(residual, 0.0f);
}

// MIXI_interpolatemix(float from, float to, float* in, float* out) @ 0x00594b80: a 16-frame gain ramp, step (to - from) / 17.
void MIXI_interpolatemix(float from, float to, Addr in, Addr out) {
    const float step = (to - from) * F(0x3d70f0f1);
    // Frame 0 and 1 are written as from + step and step + step + from, the rest as step * k + from (the original's order).
    wrf(out, (from + step) * rdf(in) + rdf(out));
    wrf(out + 4, (step + step + from) * rdf(in + 4) + rdf(out + 4));
    for (Addr i = 2; i < 15; ++i) wrf(out + i * 4, (step * static_cast<float>(i + 1) + from) * rdf(in + i * 4) + rdf(out + i * 4));
    wrf(out + 0x3c, (from + step * 16.0f) * rdf(in + 0x3c) + rdf(out + 0x3c));
}

// SNDMIXI_volramp(SNDMIXVOICE*) @ 0x00594e62: the first 16 frames after a gain change ramp from the current to the target
// gains. Returns the frames done (0 when the chain had nothing).
std::int32_t SNDMIXI_volramp(Addr v) {
    const Addr scratch = rd32(g_sndmix + 0x128);
    const Addr out = rd32(g_sndmix + 0x12c);
    const Addr head = rd32(v + 0x30);
    const std::int32_t n = CallFilterProcess(rd32(head), head, 0x10, scratch, out, 0);
    if (n < 1) {
        wr32(v + 0x24, rd32(v + 0x28));
        for (std::uint32_t c = 0; c < Outputs(); ++c) wr32(v + 4 + c * 4, rd32(v + 0x14 + c * 4));
        return 0;
    }
    wr32(v + 0x2c, rd32(out + 0x3c));
    if (rd8(g_sndmix + 0xf) != 0) {
        const float wet = rdf(v + 0x28);
        if (rdf(v + 0x24) == wet) {
            if (wet != 0.0f) CallMix(rd32(g_sndmix + 0x1fc), 0x10, wet, out, g_sndfx);
        } else {
            MIXI_interpolatemix(rdf(v + 0x24), wet, out, g_sndfx);
            wr32(v + 0x24, rd32(v + 0x28));
        }
    }
    for (std::uint32_t c = 0; c < Outputs(); ++c) {
        const float gain = rdf(v + 0x14 + c * 4);
        const Addr acc = rd32(g_sndmix + 0x140 + c * 4);
        if (rdf(v + 4 + c * 4) == gain) {
            if (gain != 0.0f) CallMix(rd32(g_sndmix + 0x1fc), 0x10, gain, out, acc);
        } else {
            MIXI_interpolatemix(rdf(v + 4 + c * 4), gain, out, acc);
            wr32(v + 4 + c * 4, rd32(v + 0x14 + c * 4));
        }
    }
    return 0x10;
}

// The mix function at _sndmix+0x1fc.
void CallMix(std::uint32_t fn, std::int32_t frames, float gain, Addr in, Addr out) {
    if (fn == code::mixc) {
        _mixc(frames, gain, in, out);
        return;
    }
    SC4_UNWIRED("sndsys: mix function");
}

// _MIX_audioslice(void** out, int frames) @ 0x005956b8: up to 256 frames: clear the accumulators (adding any click
// residual), run every playing voice's filter chain into the work buffer and mix it into each output with its gain (the
// first 16 frames after a gain change ramp), run the post-mix callback, then each output's filter chain (the master low
// pass, then ft16 into the caller's 16-bit buffer).
void _MIX_audioslice(Addr outputs, std::int32_t frames) {
    const Addr fx = g_sndfx;
    if (rd8(g_sndmix + 0xf) != 0 && rdf(g_sndmix + 0x164) != 0.0f) MIXI_interpolateto0(g_sndmix + 0x164, fx);
    for (std::uint32_t c = 0; c < Outputs(); ++c) {
        Memset(rd32(g_sndmix + 0x140 + c * 4), 0, static_cast<std::uint32_t>(frames) << 2);
        if (rdf(g_sndmix + 0x154 + c * 4) != 0.0f) MIXI_interpolateto0(g_sndmix + 0x154 + c * 4, rd32(g_sndmix + 0x140 + c * 4));
    }
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(rd8(g_sndmix + 4)); ++i) {
        const Addr v = static_cast<Addr>(i) * 0x50 + rd32(g_sndmix + 0x1f8);
        if (rd8(v) != 2) continue;
        std::int32_t ramp;
        std::int32_t n;
        if (rd8(v + 1) == 0) {
            ramp = 0;
            n = frames;
        } else {
            ramp = SNDMIXI_volramp(v);
            n = frames - ramp;
            wr8(v + 1, 0);
        }
        if (n == 0) continue;
        const Addr head = rd32(v + 0x30);
        n = CallFilterProcess(rd32(head), head, n, rd32(g_sndmix + 0x128), rd32(g_sndmix + 0x12c), 0);
        if (n < 0) {
            MIXI_stop(i);
        } else if (n != 0) {
            const Addr out = rd32(g_sndmix + 0x12c);
            wr32(v + 0x2c, rd32(out - 4 + static_cast<Addr>(n) * 4));
            for (std::uint32_t c = 0; c < Outputs(); ++c) {
                const float gain = rdf(v + 0x14 + c * 4);
                if (gain != 0.0f) CallMix(rd32(g_sndmix + 0x1fc), n, gain, out, static_cast<Addr>(ramp) * 4 + rd32(g_sndmix + 0x140 + c * 4));
            }
            if (rd8(g_sndmix + 0xf) != 0 && rdf(v + 0x28) != 0.0f) {
                CallMix(rd32(g_sndmix + 0x1fc), n, rdf(v + 0x28), out, fx + static_cast<Addr>(ramp) * 4);
                wr32(fx + 0xc00, 0);
            }
        }
    }
    if (const std::uint32_t post = rd32(g_sndmix + 0x14); post != 0) {
        if (post == code::SNDMIXI_fxadd) _SNDMIXI_fxadd(frames);
        else SC4_UNWIRED("sndsys: _MIX_audioslice post-mix callback (the modular effects of a type 10 room)");
    }
    for (std::uint32_t c = 0; c < Outputs(); ++c) {
        const Addr chain = rd32(g_sndmix + 0x168 + c * 4);
        const Addr lowpass = rd32(g_sndmix + 0x178 + c * 4);
        if (lowpass == 0) {
            CallFilterProcess(rd32(chain), chain, frames, rd32(g_sndmix + 0x140 + c * 4), rd32(outputs + c * 4), 0);
        } else {
            CallFilterProcess(rd32(lowpass), lowpass, frames, rd32(g_sndmix + 0x140 + c * 4), rd32(g_sndmix + 0x128), 0);
            CallFilterProcess(rd32(chain), chain, frames, rd32(g_sndmix + 0x128), rd32(outputs + c * 4), 0);
        }
    }
}

// _MIX_audio(void** out, int frames) @ 0x005959c0: 256-frame slices into the per-output buffers, or (interleaved output)
// through the scratch buffer into one stereo buffer.
void _MIX_audio(Addr outputs, std::int32_t frames) {
    Frame frame(0x18);
    const Addr cursors = frame.at();       // local_34
    const Addr scratch = frame.at() + 0x10;  // local_24 / local_20
    for (std::uint32_t c = 0; c < Outputs(); ++c) wr32(cursors + c * 4, rd32(outputs + c * 4));
    if (rd8(g_sndmix + 6) == 0) {
        for (; frames > 0; frames -= 0x100) {
            _MIX_audioslice(cursors, frames < 0x101 ? frames : 0x100);
            for (std::uint32_t c = 0; c < Outputs(); ++c) wr32(cursors + c * 4, rd32(cursors + c * 4) + rd16(g_sndmix + 0xc));
        }
    } else {
        wr32(scratch, rd32(g_sndmix + 0x150));
        for (; frames > 0; frames -= 0x100) {
            const std::int32_t n = frames < 0x101 ? frames : 0x100;
            wr32(scratch + 4, rd32(g_sndmix + 0x150) + static_cast<Addr>(n) * 2);
            _MIX_audioslice(scratch, n);
            _MIXI_interleave(n, rd32(scratch), rd32(cursors));
            wr32(cursors, rd32(cursors) + (static_cast<std::uint32_t>(n) << (rd8(g_sndmix + 5) & 0x1f)));
        }
    }
}

// _MIXI_interleave(int, short*, short*) @ 0x00598d90. Quirk kept: the second output's samples come first in each pair.
void _MIXI_interleave(std::int32_t frames, Addr in, Addr out) {
    for (std::int32_t i = 0; i < frames; ++i) {
        wr16(out, rd16(in + static_cast<Addr>(frames) * 2 + static_cast<Addr>(i) * 2));
        wr16(out + 2, rd16(in + static_cast<Addr>(i) * 2));
        out += 4;
    }
}

// SFILTER_ft16(void*, int, void*, void*, int) @ 0x00593fcc: floats (on the 16-bit scale) -> s16 with the 1.5 * 2^23
// rounding trick: the low 20 mantissa bits of x + 12582912 hold the rounded value, out-of-range values saturate.
std::int32_t SFILTER_ft16(Addr self, std::int32_t frames, Addr in, Addr out, std::int32_t) {
    const Addr next = rd32(self + 8);
    if (next != 0) {
        const std::int32_t n = CallFilterProcess(rd32(next), next, frames, out, in, rd8(self + 0x1a));
        if (n < 1) return n;
    }
    const float bias = F(0x4b400000);
    for (std::int32_t i = 0; i < frames; ++i) {
        const float x = rdf(in) + bias;
        wrf(in, x);
        const std::uint32_t m = std::bit_cast<std::uint32_t>(x) & 0xfffff;
        in += 4;
        if (m - 0x8000 < 0xf0000) wr16(out, static_cast<std::uint32_t>(0x8000 - (m < 0x80000 ? 1 : 0)));
        else wr16(out, m);
        out += 2;
    }
    return frames;
}

// SFILTER_ft16init(FT16STATE*) @ 0x0059406c
void SFILTER_ft16init(Addr self) {
    wr32(self, code::SFILTER_ft16);
    wr32(self + 4, 0);
}

// SFILTER_rsfinit(RSFSTATE*, int cpu, int cubic) @ 0x00599012: +0x1c the 16.16 step, +0x20 the phase, +0x24 the
// interpolator (linear _rsflc, or cubic _rsfcc when the quality asks), +0x28 primed, +0x2a the history offset (1 for
// cubic), +0x2c.. four history samples.
void SFILTER_rsfinit(Addr self, std::uint32_t cpu, std::int32_t cubic) {
    wr32(self, code::SFILTER_rsf);
    wr32(self + 4, 0);
    wr32(self + 0x20, 0);
    wr16(self + 0x28, 0);
    wr16(self + 0x2a, 0);
    std::uint32_t interp;
    if (cubic == 0) {
        interp = code::rsflc;
    } else {
        wr16(self + 0x2a, 1);
        interp = (cpu & 2) ? code::rsfcsse : ((cpu & 4) ? code::rsfc3dn : code::rsfcc);
    }
    wr32(self + 0x24, interp);
    for (Addr i = 0; i < 0x10; i += 4) wr32(self + 0x2c + i, 0);
}

// SFILTER_rsfsetpitch(RSFSTATE*, int) @ 0x00598dd6
void SFILTER_rsfsetpitch(Addr self, std::int32_t step) { wr32(self + 0x1c, static_cast<std::uint32_t>(step)); }

// _rsflc(int, float*, float*, int*, unsigned*, int, unsigned) @ 0x00599558: linear interpolation.
void _rsflc(std::int32_t frames, Addr in, Addr out, Addr index, Addr fraction, std::int32_t stepHigh, std::uint32_t stepLow) {
    std::uint32_t f = rd32(fraction) >> 0x10;
    wr32(fraction, f);
    const float scale = F(0x377ffc9c);
    for (std::int32_t i = 0; i < frames; ++i) {
        const Addr p = in + rd32(index) * 4;
        const float a = rdf(p);
        wrf(out + static_cast<Addr>(i) * 4, a + static_cast<float>(f) * scale * (rdf(p + 4) - a));
        f = ((static_cast<std::uint32_t>(stepHigh) << 0x10) | (stepLow >> 0x10)) + rd32(fraction);
        wr32(fraction, f);
        wr32(index, rd32(index) + (f >> 0x10));
        f = f & 0xffff;
        wr32(fraction, f);
    }
    wr32(fraction, f << 0x10);
}

// _rsfcc(...) @ 0x005990e0: cubic interpolation over four samples.
void _rsfcc(std::int32_t frames, Addr in, Addr out, Addr index, Addr fraction, std::int32_t stepHigh, std::uint32_t stepLow) {
    std::uint32_t f = rd32(fraction) >> 0x10;
    wr32(fraction, f);
    for (std::int32_t i = 0; i < frames; ++i) {
        const float t = static_cast<float>(f) * F(0x377ffc9c);
        const Addr p = rd32(index) * 4 + in;
        const float y0 = rdf(p);
        const float y1 = rdf(p + 4);
        const float ym = rdf(p - 4);
        const float y2 = rdf(p + 8);
        wrf(out + static_cast<Addr>(i) * 4,
            y0 + (((y0 - y1) * 3.0f - ym) + y2) * 0.5f * t * t * t + (y1 + y1 + ym + (y2 + y0 * 5.0f) * -0.5f) * t * t +
                (y1 - ym) * 0.5f * t);
        f = ((static_cast<std::uint32_t>(stepHigh) << 0x10) | (stepLow >> 0x10)) + rd32(fraction);
        wr32(fraction, f);
        wr32(index, rd32(index) + (f >> 0x10));
        f = f & 0xffff;
        wr32(fraction, f);
    }
    wr32(fraction, f << 0x10);
}

// SFILTER_rsf(void*, int, void*, void*, int) @ 0x00598de4: pull step * frames source frames from upstream (keeping four
// history frames across calls) and interpolate them to `frames` output frames. A step of exactly 1.0 passes through.
std::int32_t SFILTER_rsf(Addr self, std::int32_t frames, Addr scratch, Addr out, std::int32_t) {
    const Addr next = rd32(self + 8);
    const std::int16_t offset = rds16(self + 0x2a);
    if (rd32(self + 0x1c) == 0x10000) {
        Addr o = out;
        std::int32_t want;
        if (rds16(self + 0x28) == 0) {
            want = (frames - offset) + 4;
        } else {
            for (std::int32_t i = 0; i < 4 - offset; ++i) {
                wr32(o, rd32(self + static_cast<Addr>(i + offset) * 4 + 0x2c));
                o += 4;
            }
            want = frames;
        }
        std::int32_t n = next == 0 ? frames : CallFilterProcess(rd32(next), next, want, scratch, o, rd8(self + 0x1a));
        if (n < 1) {
            if (rds16(self + 0x28) == 0) wr16(self + 0x28, 1);
            for (Addr i = 0; i < 0x10; i += 4) wr32(self + 0x2c + i, 0);
            return n;
        }
        std::int32_t skip;
        if (rds16(self + 0x28) == 0) {
            wr16(self + 0x28, 1);
            skip = frames - offset;
        } else {
            skip = frames - 4;
        }
        o += static_cast<Addr>(skip) * 4;
        for (Addr i = 0; i < 0x10; i += 4) wr32(self + 0x2c + i, rd32(o + i));
        return n;
    }
    std::uint32_t need = (static_cast<std::uint32_t>(frames) * rd32(self + 0x1c) + rd32(self + 0x20)) >> 0x10;
    Addr s = scratch;
    if (rds16(self + 0x28) == 0) {
        need = (need - static_cast<std::uint32_t>(offset)) + 4;
        for (std::int32_t i = 0; i < rds16(self + 0x2a); ++i) {
            wr32(s, 0);
            s += 4;
        }
    } else {
        for (Addr i = 0; i < 0x10; i += 4) wr32(s + i, rd32(self + 0x2c + i));
        s += 0x10;
    }
    if (static_cast<std::int32_t>(need) > 0 && next != 0) {
        const std::int32_t n = CallFilterProcess(rd32(next), next, static_cast<std::int32_t>(need), out, s, rd8(self + 0x1a));
        if (n < 1) {
            if (rds16(self + 0x28) == 0) wr16(self + 0x28, 1);
            for (Addr i = 0; i < 0x10; i += 4) wr32(self + 0x2c + i, 0);
            return n;
        }
    }
    if (rds16(self + 0x28) == 0) wr16(self + 0x28, 1);
    else s -= static_cast<Addr>(4 - rds16(self + 0x2a)) * 4;
    Frame locals(8);
    const Addr index = locals.at();
    const Addr fraction = locals.at() + 4;
    wr32(fraction, rd32(self + 0x20) << 0x10);
    wr32(index, 0);
    const std::uint32_t step = rd32(self + 0x1c);
    const std::uint32_t interp = rd32(self + 0x24);
    if (interp == code::rsflc) _rsflc(frames, s, out, index, fraction, static_cast<std::int32_t>(step >> 0x10), step << 0x10);
    else if (interp == code::rsfcc) _rsfcc(frames, s, out, index, fraction, static_cast<std::int32_t>(step >> 0x10), step << 0x10);
    else SC4_UNWIRED("sndsys: SIMD resampler (_rsfcsse / _rsfc3dn are empty in this build)");
    wr32(self + 0x20, (rd32(index) << 0x10) | (rd32(fraction) >> 0x10));
    const Addr h = s + ((rd32(index) & 0xffff) - static_cast<Addr>(static_cast<std::int32_t>(rds16(self + 0x2a)))) * 4;
    for (Addr i = 0; i < 0x10; i += 4) wr32(self + 0x2c + i, rd32(h + i));
    wr32(self + 0x20, rd32(fraction) >> 0x10);
    return frames;
}

// --- The software reverb (i386 0x0059122c..0x00591528, 0x00594460, 0x005946b6, 0x00599340) ---
//
// A room (MIXFXFILTHEADER) is the 32-byte _fxdefault or the caller's block: +2 u8 type (0 the delay-line room, 10 the
// modular effects of SNDMIXI_initfx2), +4..+6 u8 the delay lines in each of three groups, +7 u8 the output level
// ((level + 100) / 350), +8.. four bytes per line: u16 big-endian delay in ms, s8 feedback / 127, s8 damping / 127.
// _sndfb (0x00c6fba0) holds eleven lines of 0x24 bytes: +0 / +4 write and read countdowns, +8 length (a prime number of
// frames), +0xc the float buffer, +0x10 feedback, +0x14 -feedback, +0x18 the damping state, +0x1c damping * level,
// +0x20 (1 - damping) * level. _sndfxnummodules (0x00c6fb78) the three group counts. _sndfx (0x00c6fd60): three 256-float
// wet buses, +0xc00 the slices since a voice last sent to them (3000 = idle; _MIX_audioslice clears it on each send).
namespace {
constexpr Addr kLine = 0x24;
constexpr std::uint32_t kLines = 11;
std::atomic<std::uint64_t> gReverbSlices{0};
std::atomic<float> gReverbWetPeak{0.0f};
std::atomic<float> gReverbOutPeak{0.0f};
float PeakOf(Addr buffer, std::int32_t frames) {
    float peak = 0.0f;
    for (std::int32_t i = 0; i < frames; ++i) peak = std::fmax(peak, std::fabs(rdf(buffer + static_cast<Addr>(i) * 4)));
    return peak;
}
void KeepPeak(std::atomic<float>& slot, float v) {
    float old = slot.load();
    while (v > old && !slot.compare_exchange_weak(old, v)) {}
}
}  // namespace

ReverbStats GetReverbStats() {
    return ReverbStats{gReverbSlices.load(), gReverbWetPeak.load(), gReverbOutPeak.load()};
}

// cheapsqrt(int) @ 0x0059122c
static std::int32_t cheapsqrt(std::int32_t v) {
    std::int32_t i = 0;
    for (;;) {
        const std::int32_t r = i;
        if (r * r - v == 0) return r;
        i = r + 1;
        if (!(r * r < v)) return r - 1;
    }
}

// findprime(int, int) @ 0x0059124c: the first prime at or above rate * ms / 1000 (at least 3).
std::int32_t findprime(std::int32_t rate, std::int32_t ms) {
    std::int32_t n = (ms * rate) / 1000;
    if (n < 3) n = 3;
    for (;;) {
        const std::int32_t root = cheapsqrt(n);
        for (std::int32_t d = 2; d <= root + 1; ++d) {
            if (n % d == 0) {
                ++n;
                break;
            }
            if (d == root + 1) return n;
        }
    }
}

// _MIX_restorereverb() @ 0x005912b0: no post-mix effect, free the delay lines, wet mixing off.
void _MIX_restorereverb() {
    wr32(g_sndmix + 0x10, 0);
    wr32(g_sndmix + 0x14, 0);
    if (rd32(g_SNDMIXfxv2inited) != 0) SC4_UNWIRED("sndsys: SNDMIXI_restorefx2 (the modular effects of a type 10 room)");
    for (Addr line = g_sndfb; line != g_sndfb + kLines * kLine; line += kLine) {
        if (rd32(line + 0xc) != 0) {
            _SNDMEMI_free(rd32(line + 0xc));
            wr32(line + 0xc, 0);
        }
    }
    wr8(g_sndmix + 0xf, 0);
}

// _MIX_initreverb(int rate, MIXFXFILTHEADER*) @ 0x0059131c: the room's delay lines at the output rate, then wet mixing
// on in mode 2 (which gives every wet send 1.5x in _SNDMIX_setwetgain).
void _MIX_initreverb(std::int32_t rate, Addr room) {
    _MIX_restorereverb();
    wr32(g_sndmix + 0x10, code::SNDMIXI_fxinit);
    const std::uint8_t type = rd8(room + 2);
    if (type == 0) {
        wr32(g_sndmix + 0x14, code::SNDMIXI_fxadd);
    } else if (type == 10) {
        SC4_UNWIRED("sndsys: SNDMIXI_initfx2 (the modular effects of a type 10 room)");
        return;
    }
    const float level = static_cast<float>(rd8(room + 7) + 100) / F(0x43af0000);   // 350.0f @ 0x00a70c08
    std::int32_t first = 0;
    for (Addr g = 0; g != 3; ++g) {
        const std::int32_t count = rd8(room + 4 + g);
        wr32(g_sndfxnummodules + g * 4, static_cast<std::uint32_t>(count));
        std::int32_t j = 0;
        for (; j < count; ++j) {
            const Addr params = room + 8 + static_cast<Addr>(first + j) * 4;
            const Addr line = g_sndfb + static_cast<Addr>(first + j) * kLine;
            const float damp = static_cast<float>(static_cast<std::int8_t>(rd8(params + 3))) / F(0x42fe0000);  // 127.0f @ 0x00a70c10
            wrf(line + 0x1c, damp);
            wrf(line + 0x20, F(0x3f800000) - damp);
            wrf(line + 0x1c, level * rdf(line + 0x1c));
            wrf(line + 0x20, level * rdf(line + 0x20));
            const float feedback = static_cast<float>(static_cast<std::int8_t>(rd8(params + 2))) / F(0x42fe0000);
            wrf(line + 0x10, feedback);
            wrf(line + 0x14, -feedback);
            const std::uint32_t ms = static_cast<std::uint32_t>(SNDI_getb(params, 2)) & 0xffff;
            const std::int32_t len = findprime(rate, static_cast<std::int32_t>(((ms & 0xff) << 8) | (ms >> 8)));
            const Addr buffer = _SNDMEMI_allocz(len * 4);
            wr32(line + 0xc, buffer);
            Memset(buffer, 0, static_cast<std::uint32_t>(len) * 4);
            wr32(line + 8, static_cast<std::uint32_t>(len));
            wr32(line + 4, static_cast<std::uint32_t>(len));
            wr32(line + 0, 0);
            wr32(line + 0x18, 0);
        }
        first += j;
    }
    _SNDMIXI_fxinit(room);
    wr8(g_sndmix + 0xf, 2);
    if (std::getenv("SC4_AEMSDEBUG")) {
        std::fprintf(stderr, "aems: reverb room type %u at %d Hz, groups %d %d %d, lines", type, rate, rds32(g_sndfxnummodules),
                     rds32(g_sndfxnummodules + 4), rds32(g_sndfxnummodules + 8));
        for (std::int32_t i = 0; i < first; ++i) std::fprintf(stderr, " %d", rds32(g_sndfb + static_cast<Addr>(i) * kLine + 8));
        std::fprintf(stderr, ", level %.3f\n", static_cast<double>(level));
    }
}

// _SNDMIXI_fxinit(MIXFXFILTHEADER*) @ 0x00594460: the buses idle (3000 slices) and cleared.
void _SNDMIXI_fxinit(Addr room) {
    wr32(g_sndfx + 0xc00, 3000);
    Memset(g_sndfx, 0, 0x400);
    if (rd8(room + 2) == 10) SC4_UNWIRED("sndsys: _SNDMIXI_fxinit module count (the modular effects of a type 10 room)");
}

// _MIXI_reverbblock(line, frames, in, out) @ 0x00599340: an allpass delay with a damped (one-pole low pass) store.
// The write and read positions count down through the buffer.
void _MIXI_reverbblock(Addr line, std::int32_t frames, Addr in, Addr out) {
    const Addr buffer = rd32(line + 0xc);
    Addr write = buffer + rd32(line) * 4;
    Addr read = buffer + rd32(line + 4) * 4;
    const float denormal = F(0x0da24260);   // 1e-30f @ 0x00a70d84
    for (std::int32_t i = 0; i < frames; ++i) {
        const float x = rdf(in + static_cast<Addr>(i) * 4) + denormal;
        const float y = x * rdf(line + 0x14) + rdf(read - 4);
        wrf(write - 4, y * rdf(line + 0x10) + x);
        wrf(out + static_cast<Addr>(i) * 4, y);
        const float s = rdf(line + 0x20) * rdf(write - 4) + rdf(line + 0x18) * rdf(line + 0x1c);
        wrf(line + 0x18, s);
        wrf(write - 4, s);
        write -= 4;
        read -= 4;
    }
}

// _SNDMIXI_fxadd(int frames) @ 0x005946b6, the post-mix callback of a type 0 room: while a voice sent in the last 3000
// slices, run each group's delay lines (group 0 in place on bus 0, group 1 bus 0 -> bus 1, group 2 bus 0 -> bus 2, the
// later lines of a group in place on its bus), add a bus to every output but the sixth, then clear bus 0.
void _SNDMIXI_fxadd(std::int32_t frames) {
    const Addr bus0 = g_sndfx;
    const std::int32_t idle = rds32(g_sndfx + 0xc00) + 1;
    wr32(g_sndfx + 0xc00, static_cast<std::uint32_t>(idle));
    if (idle > 2999) return;
    gReverbSlices.fetch_add(1);
    KeepPeak(gReverbWetPeak, PeakOf(bus0, frames));
    Addr in = bus0;
    Addr out = bus0;
    Addr line = g_sndfb;
    for (Addr g = 0; g != 3; ++g) {
        const std::int32_t count = rds32(g_sndfxnummodules + g * 4);
        for (std::int32_t j = 0; j < count; ++j, line += kLine) {
            if (g == 1) {
                if (j == 0) out = bus0 + 0x400;
                else if (j == 1) in = bus0 + 0x400;
            } else if (g == 2) {
                if (j == 0) {
                    in = bus0;
                    out = bus0 + 0x800;
                } else if (j == 1) {
                    in = bus0 + 0x800;
                }
            }
            std::int32_t left = frames;
            while (left > 0) {
                if (rds32(line) < 1) wr32(line, rd32(line + 8));
                if (rds32(line + 4) < 1) wr32(line + 4, rd32(line + 8));
                std::int32_t n = rds32(line);
                if (left <= n) n = left;
                if (rds32(line + 4) < n) n = rds32(line + 4);
                const Addr at = static_cast<Addr>(frames - left) * 4;
                _MIXI_reverbblock(line, n, in + at, out + at);
                left -= n;
                wr32(line, static_cast<std::uint32_t>(rds32(line) - n));
                wr32(line + 4, static_cast<std::uint32_t>(rds32(line + 4) - n));
            }
        }
    }
    for (std::uint32_t c = 0; c < Outputs(); ++c) {
        if (c == 5) continue;
        Addr src = bus0;
        if ((c & 1) != 0 && rd32(g_sndfxnummodules + 4) != 0) src = bus0 + 0x800;
        else if (rd32(g_sndfxnummodules + 8) != 0) src = bus0 + 0x400;
        KeepPeak(gReverbOutPeak, PeakOf(src, frames));
        CallMix(rd32(g_sndmix + 0x1fc), frames, 1.0f, src, rd32(g_sndmix + 0x140 + c * 4));
    }
    Memset(bus0, 0, static_cast<std::uint32_t>(frames) << 2);
}

}  // namespace sndsys
