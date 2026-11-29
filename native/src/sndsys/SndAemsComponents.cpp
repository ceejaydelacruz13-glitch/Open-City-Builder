// AEMS component updates (_aemscompinfo[type].update, i386 0x0058b764..0x0058c694) and the bank player
// (SNDAEMSI_updateplayerbank, 0x00596d52).
//
// Every update gets the component's dynamic block d: +0 its static component, +4 u8 run state, +0xc its inputs, +0x10
// its value (the output the links copy on), then per type. Component types (index into _aemscompinfo): 1 input
// parameter, 2 / 3 trigger, 4 player, 5 range trigger, 6 envelope, 7 counter, 8 random, 9 mux, 10 demux, 11 add, 12
// subtract, 13 scale, 14 multiply, 15 divide, 16 modulo, 17 table, 18 delay trigger, 19 delay line, 20 constant, 21
// oscillator, 22 warp, 23 max, 24 min, 25 state generator, 28 destroy, 29 send, 30 table2, 31 ramp, 32 merge.
#include "sndsys/SndSys.h"

#include "platform/Unwired.h"

namespace sndsys {

namespace {
std::int32_t Tick() { return rds32(g_sndaems + 4); }
std::int32_t In(Addr d, std::uint32_t i) { return rds32(rd32(d + 0xc) + i * 4); }
}  // namespace

// _AEMSI_updateinparam / _AEMSI_updatestatic @ 0x0058b764 / 0x0058b798: nothing to do.
void _AEMSI_updateinparam(Addr) {}
void _AEMSI_updatestatic(Addr) {}

// _AEMSI_updatetrigger @ 0x0058b76a: a trigger stays high for one more tick, then drops.
void _AEMSI_updatetrigger(Addr d) {
    if (rds32(d + 0x10) > 0) {
        if (rds32(d + 0x14) == 0) {
            wr32(d + 0x14, 1);
        } else {
            wr32(d + 0x14, 0);
            wr32(d + 0x10, 0);
        }
    }
}

// _AEMSI_updateoscillator @ 0x0058b79e: phase += rate (16 bits per turn); waveform (+0xc) 0 sine, 1 square, 2 saw, 3
// triangle, bipolar or (+0xe == 1) unipolar; input 0 the period in ms (read while the run state is 2), input 1 the
// amplitude.
void _AEMSI_updateoscillator(Addr d) {
    const Addr s = rd32(d);
    if (rd8(d + 4) == 2) {
        std::int32_t period = In(d, 0);
        if (period < 1) period = 1;
        const std::int32_t rate = (Tick() << 0x10) / period;
        wr16(d + 0x14, static_cast<std::uint32_t>(rate < 0x10000 ? rate : -1));
    }
    std::uint32_t phase = rd16(d + 0x14) + rd32(d + 0x18);
    wr32(d + 0x18, phase);
    if (phase > 0xffff) {
        phase -= 0x10000;
        wr32(d + 0x18, phase);
    }
    const std::int32_t amp = In(d, 1);
    const std::uint32_t uamp = static_cast<std::uint32_t>(amp);
    const std::int16_t wave = rds16(s + 0xc);
    std::uint32_t out;
    if (wave == 0) {
        const std::int32_t v = (_iSNDsin(phase >> 6) * amp) >> 0x10;
        wr32(d + 0x10, static_cast<std::uint32_t>(v));
        if (rds16(s + 0xe) != 1) return;
        out = static_cast<std::uint32_t>((v + amp) >> 1);
    } else if (wave == 1) {
        if (phase < 0x8000) {
            if (rds16(s + 0xe) == 1) {
                wr32(d + 0x10, 0);
                return;
            }
            out = static_cast<std::uint32_t>(-amp);
        } else {
            out = uamp;
        }
    } else if (rd32(s + 0xc) == 0x10002) {   // unipolar saw
        out = (phase * uamp) >> 0x10;
    } else {
        if (wave == 2) {
            out = (phase * uamp) >> 0xf;
            wr32(d + 0x10, out);
        } else {
            if (rd32(s + 0xc) != 3) {           // not the bipolar triangle
                if (wave != 3) return;
                if (phase < 0x8000) {
                    wr32(d + 0x10, (phase * uamp) >> 0xf);
                    return;
                }
                wr32(d + 0x10, ((0x10000 - phase) * uamp) >> 0xf);
                return;
            }
            if (phase < 0x8000) wr32(d + 0x10, (phase * uamp) >> 0xe);
            else wr32(d + 0x10, ((0x10000 - phase) * uamp) >> 0xe);
            out = rd32(d + 0x10);
        }
        out -= uamp;
    }
    wr32(d + 0x10, out);
}

// _SNDAEMSI_updateplayer @ 0x0058b91e: clamp the pitch (input 0) and volume (input 2), pick the patch when the play input
// (7) goes 0 -> 1, then the patch value picks the player: 0x4000.. bank patches (_sndaems+0x20), 0x8000.. MIDI (+0x18),
// 0xc000.. streams (+0x24); below 0x4000 nothing plays. The original tail-jumps to the handler with the same argument.
void _SNDAEMSI_updateplayer(Addr d) {
    const Addr s = rd32(d);
    Addr in = rd32(d + 0xc);
    if (rds32(in) >= 0x10000) wr32(in, 0xffff);
    else if (rds32(in) < 0) wr32(in, 0);
    in = rd32(d + 0xc);
    if (rds32(in + 8) >= 0x8000) wr32(in + 8, 0x7fff);
    else if (rds32(in + 8) < 0) wr32(in + 8, 0);
    in = rd32(d + 0xc);
    if (rd8(d + 0x2e) != rd32(in + 0x1c) && rd32(in + 0x1c) == 1 && rd8(d + 0x2e) == 0) {
        const std::int32_t count = rds16(rd32(s + 0xc) + 4);
        std::int32_t pick = rds32(in + 0x18);
        if (count <= pick) pick = count - 1;
        wr16(d + 0x2c, rd32(rd32(rd32(s + 0xc)) + static_cast<Addr>(pick) * 4));
    }
    const std::uint16_t patch = rd16(d + 0x2c);
    std::uint32_t fn;
    if (patch >= 0xc000) fn = rd32(g_sndaems + 0x24);
    else if (static_cast<std::int16_t>(patch) < 0) fn = rd32(g_sndaems + 0x18);
    else if (patch >= 0x4000) fn = rd32(g_sndaems + 0x20);
    else return;
    CallPlayerHandler(fn, d);
}

// _AEMSI_updaterangetrig @ 0x0058b9f8: a one-tick pulse when input 0 enters [+0xc, +0x10]; it re-arms once the input is
// back in [+0x14, +0x18].
void _AEMSI_updaterangetrig(Addr d) {
    const Addr s = rd32(d);
    const std::int32_t v = In(d, 0);
    if (v < rds32(s + 0xc) || rds32(s + 0x10) < v || rds32(d + 0x18) != 0) {
        if (rds32(d + 0x14) < 1) {
            if (v < rds32(s + 0x14) || rds32(s + 0x18) < v || rds32(d + 0x18) != 1) wr32(d + 0x10, 0);
            else wr32(d + 0x18, 0);
        } else {
            wr32(d + 0x14, rd32(d + 0x14) - 1u);
        }
    } else {
        wr32(d + 0x18, 1);
        wr32(d + 0x14, 1);
        wr32(d + 0x10, 1);
    }
}

// _AEMSI_updateenvelope @ 0x0058ba60: input 0 is the gate (1 attack, 2 hold, 3 release); the static envelope (+0xc, +0x10
// segments of {ms, level}, +0x12 the release segment, +0x14 the start level) is walked by elapsed time (+0x14) with a
// linear interpolation from the previous level (+0x1c).
void _AEMSI_updateenvelope(Addr d) {
    const Addr s = rd32(d);
    const Addr in = rd32(d + 0xc);
    const std::int32_t gate = rds32(in);
    bool walk = false;
    if (gate == 1) {
        if (rds16(d + 0x1a) == 0) {
            wr32(d + 0x14, 0);
            wr16(d + 0x18, 0);
            wr32(d + 0x10, rd32(s + 0x14));
            wr32(d + 0x1c, rd32(s + 0x14));
        } else {
            walk = true;
        }
    } else if (gate == 3) {
        if (rds16(d + 0x1a) != 3 && static_cast<std::int32_t>(rds16(d + 0x18)) < rds16(s + 0x12) - 1) {
            wr32(d + 0x14, 0);
            const std::int16_t segment = static_cast<std::int16_t>(rds16(s + 0x12) - 1);
            wr16(d + 0x18, static_cast<std::uint16_t>(segment));
            const std::int32_t level = rds32(rd32(s + 0xc) - 4 + static_cast<Addr>(static_cast<std::int32_t>(segment) * 8));
            wr32(d + 0x1c, static_cast<std::uint32_t>(level));
            wr32(d + 0x10, static_cast<std::uint32_t>(level));
        } else {
            walk = true;
        }
    } else if (gate != 2) {
        wr32(d + 0x10, 0);
    }
    if (walk) {
        const std::int16_t segment = rds16(d + 0x18);
        if (segment < rds16(s + 0x10)) {
            const std::int32_t elapsed = rds32(d + 0x14) + Tick();
            wr32(d + 0x14, static_cast<std::uint32_t>(elapsed));
            const Addr seg = rd32(s + 0xc) + static_cast<Addr>(static_cast<std::int32_t>(segment) * 8);
            const std::int32_t length = rds32(seg);
            if (elapsed < length) {
                // ___divdi3(elapsed << 32, length): a 32.32 fraction; the level is the previous one plus the high word
                // of fraction * delta.
                const std::int64_t fraction = static_cast<std::int64_t>(static_cast<std::uint64_t>(static_cast<std::uint32_t>(elapsed)) << 32) / length;
                const std::int32_t delta = rds32(seg + 4) - rds32(d + 0x1c);
                const __int128 product = static_cast<__int128>(fraction) * delta;
                const std::int32_t high = static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(product >> 32)));
                wr32(d + 0x10, static_cast<std::uint32_t>(rds32(d + 0x1c) + high));
            } else {
                wr32(d + 0x14, 0);
                const std::int32_t level = rds32(seg + 4);
                wr32(d + 0x1c, static_cast<std::uint32_t>(level));
                const std::int16_t next = static_cast<std::int16_t>(segment + 1);
                wr16(d + 0x18, static_cast<std::uint16_t>(next));
                wr32(d + 0x10, static_cast<std::uint32_t>(next < rds16(s + 0x10) ? level : 0));
            }
        } else if (gate != 2) {
            wr32(d + 0x10, 0);
        }
    }
    wr16(d + 0x1a, rd32(in));
}

// _AEMSI_updatecounter @ 0x0058bbe2: input 1 outside [+0xc, +0x10] loads it; otherwise a rising input 0 counts down (or up
// when +0x14) and wraps.
void _AEMSI_updatecounter(Addr d) {
    const Addr s = rd32(d);
    const Addr in = rd32(d + 0xc);
    std::int32_t v = rds32(in + 4);
    if (v < rds32(s + 0xc) || rds32(s + 0x10) < v) {
        wr32(d + 0x10, static_cast<std::uint32_t>(v));
    } else if (rds32(in) > 0 && rds32(d + 0x14) == 0) {
        if (rd8(s + 0x14) == 0) {
            v = rds32(d + 0x10) - 1;
            wr32(d + 0x10, static_cast<std::uint32_t>(v));
            if (v < rds32(s + 0xc)) wr32(d + 0x10, rd32(s + 0x10));
        } else {
            v = rds32(d + 0x10) + 1;
            wr32(d + 0x10, static_cast<std::uint32_t>(v));
            if (rds32(s + 0x10) < v) wr32(d + 0x10, rd32(s + 0xc));
        }
    }
    wr32(d + 0x14, rd32(in));
}

// _AEMSI_updaterandom @ 0x0058bc3e: on a rising input 0, a value in [+0xc, +0x10]: mode (+0x18) 0 weighted (percent
// weights at +0x14), 1 uniform, 2 shuffled (every value once per round: counts at d+0x14, the round at d+0x18).
void _AEMSI_updaterandom(Addr d) {
    const Addr s = rd32(d);
    if (rds32(rd32(d + 0xc)) > 0 && rds32(d + 0x1c) == 0) {
        const std::int8_t mode = rds8(s + 0x18);
        if (mode == 2) {
            std::int32_t lo = rds32(s + 0xc);
            std::int32_t hi = rds32(s + 0x10);
            std::uint32_t start = static_cast<std::uint32_t>(_iSNDrandom()) % static_cast<std::uint32_t>((hi - lo) + 1);
            for (;;) {
                bool done = false;
                Addr cell = start * 2;
                for (std::uint32_t i = start; static_cast<std::int32_t>(i) <= hi - lo && !done; ++i, cell += 2) {
                    const std::uint16_t c = rd16(cell + rd32(d + 0x14));
                    if (static_cast<std::int32_t>(c) != rds16(d + 0x18)) {
                        wr16(cell + rd32(d + 0x14), c + 1u);
                        wr32(d + 0x10, i + rd32(s + 0xc));
                        done = true;
                        lo = rds32(s + 0xc);
                        hi = rds32(s + 0x10);
                    }
                }
                for (std::int32_t i = 0; i < static_cast<std::int32_t>(start); ++i) {
                    if (done) break;
                    const Addr c = rd32(d + 0x14) + static_cast<Addr>(i) * 2;
                    const std::uint16_t n = rd16(c);
                    if (static_cast<std::int32_t>(n) != rds16(d + 0x18)) {
                        wr16(c, n + 1u);
                        wr32(d + 0x10, static_cast<std::uint32_t>(i) + rd32(s + 0xc));
                        done = true;
                    }
                }
                if (done) break;
                std::uint32_t next = start + 1;
                if (rd32(d + 0x10) != rd32(s + 0xc) + start) next = start;
                start = rd32(s + 0xc);
                if (static_cast<std::int32_t>(next) <= rds32(s + 0x10)) start = next;
                wr16(d + 0x18, rd16(d + 0x18) + 1u);
                lo = rds32(s + 0xc);
                hi = rds32(s + 0x10);
            }
        } else if (mode == 0) {
            const std::uint32_t r = static_cast<std::uint32_t>(_iSNDrandom());
            std::int32_t sum = 0;
            for (std::int32_t i = 0; i <= rds32(s + 0x10) - rds32(s + 0xc); ++i) {
                sum += rd8(rd32(s + 0x14) + static_cast<Addr>(i));
                if (static_cast<std::int32_t>(r % 100) < sum) {
                    wr32(d + 0x10, static_cast<std::uint32_t>(rds32(s + 0xc) + i));
                    break;
                }
            }
        } else if (mode == 1) {
            const std::uint32_t r = static_cast<std::uint32_t>(_iSNDrandom());
            wr32(d + 0x10, r % static_cast<std::uint32_t>((rds32(s + 0x10) - rds32(s + 0xc)) + 1) + rd32(s + 0xc));
        }
    }
    wr32(d + 0x1c, rd32(rd32(d + 0xc)));
}

// _AEMSI_updatemux @ 0x0058be42: output = input[input 0] (0 when input 0 < 1).
void _AEMSI_updatemux(Addr d) {
    const std::int32_t sel = In(d, 0);
    wr32(d + 0x10, sel < 1 ? 0u : rd32(rd32(d + 0xc) + static_cast<Addr>(sel) * 4));
}

// _AEMSI_updatedemux @ 0x0058be62: output (input 0 - 1) = input 1, every other output 0.
void _AEMSI_updatedemux(Addr d) {
    const Addr s = rd32(d);
    for (std::int32_t i = 0; i < rds32(s + 0xc); ++i) {
        const Addr o = rd32(d + 0x10) + static_cast<Addr>(i) * 4;
        wr32(o, i == In(d, 0) - 1 ? static_cast<std::uint32_t>(In(d, 1)) : 0u);
    }
}

// _AEMSI_updateadd @ 0x0058beb4 (capped at +0x10) / _AEMSI_updatesubtract @ 0x0058bef0 (floored at +0xc)
void _AEMSI_updateadd(Addr d) {
    const Addr s = rd32(d);
    std::uint32_t sum = 0;
    for (std::int32_t i = 0; i < rds32(s + 0xc); ++i) sum += static_cast<std::uint32_t>(In(d, static_cast<std::uint32_t>(i)));
    const std::int32_t v = static_cast<std::int32_t>(sum);
    wr32(d + 0x10, static_cast<std::uint32_t>(v <= rds32(s + 0x10) ? v : rds32(s + 0x10)));
}
void _AEMSI_updatesubtract(Addr d) {
    const Addr s = rd32(d);
    const std::int32_t v = static_cast<std::int32_t>(static_cast<std::uint32_t>(In(d, 0)) - static_cast<std::uint32_t>(In(d, 1)));
    wr32(d + 0x10, static_cast<std::uint32_t>(rds32(s + 0xc) <= v ? v : rds32(s + 0xc)));
}

// _AEMSI_updatescale @ 0x0058bf0e: input 0 times each further input over the scale (+0xc), in 64 bits.
void _AEMSI_updatescale(Addr d) {
    const Addr s = rd32(d);
    wr32(d + 0x10, static_cast<std::uint32_t>(In(d, 0)));
    for (std::int32_t i = 1; i < rds32(s + 0x10); ++i) {
        const std::int64_t product = static_cast<std::int64_t>(rds32(d + 0x10)) * In(d, static_cast<std::uint32_t>(i));
        wr32(d + 0x10, static_cast<std::uint32_t>(static_cast<std::int32_t>(product / rds32(s + 0xc))));
    }
}

// _AEMSI_updatemultiply @ 0x0058bf78 (capped at +0xc) / _AEMSI_updatedivide @ 0x0058bf96 / _AEMSI_updatemodulo @ 0x0058bfbe
void _AEMSI_updatemultiply(Addr d) {
    const Addr s = rd32(d);
    const std::int32_t v = static_cast<std::int32_t>(static_cast<std::uint32_t>(In(d, 0)) * static_cast<std::uint32_t>(In(d, 1)));
    wr32(d + 0x10, static_cast<std::uint32_t>(v <= rds32(s + 0xc) ? v : rds32(s + 0xc)));
}
void _AEMSI_updatedivide(Addr d) {
    const std::int32_t b = In(d, 1);
    wr32(d + 0x10, b < 1 ? 0u : static_cast<std::uint32_t>(In(d, 0) / b));
}
void _AEMSI_updatemodulo(Addr d) {
    const std::int32_t b = In(d, 1);
    // Deviation: the original divides unchecked (a zero divisor traps); the port leaves the output as it was.
    if (b == 0) return;
    wr32(d + 0x10, static_cast<std::uint32_t>(In(d, 0) % b));
}

// _AEMSI_updatetable @ 0x0058bfd4: input 0 clamped to [+0x12, +0x14] indexes the +0x10 s16 values at +0xc.
void _AEMSI_updatetable(Addr d) {
    const Addr s = rd32(d);
    std::int32_t v = In(d, 0);
    const std::int32_t lo = rds16(s + 0x12);
    const std::int32_t hi = rds16(s + 0x14);
    if (v < lo) v = lo;
    else if (hi < v) v = hi;
    const std::int32_t i = ((rds16(s + 0x10) - 1) * (v - lo)) / (hi - lo);
    wr32(d + 0x10, static_cast<std::uint32_t>(static_cast<std::int32_t>(rds16(rd32(s + 0xc) + static_cast<Addr>(i) * 2))));
}

// _AEMSI_updatetable2 @ 0x0058c048: the same over [+0x14, +0x18] with +0x10 entries of +0x1c bytes (4, 2 or 1).
void _AEMSI_updatetable2(Addr d) {
    const Addr s = rd32(d);
    std::int32_t v = In(d, 0);
    const std::int32_t lo = rds32(s + 0x14);
    const std::int32_t hi = rds32(s + 0x18);
    if (v < lo) v = lo;
    else if (hi < v) v = hi;
    const std::int32_t i = ((v - lo) * rds32(s + 0x10)) / ((hi - lo) + 1);
    std::int32_t out;
    if (rds32(s + 0x1c) == 4) out = rds32(rd32(s + 0xc) + static_cast<Addr>(i) * 4);
    else if (rds32(s + 0x1c) == 2) out = rds16(rd32(s + 0xc) + static_cast<Addr>(i) * 2);
    else out = rds8(rd32(s + 0xc) + static_cast<Addr>(i));
    wr32(d + 0x10, static_cast<std::uint32_t>(out));
}

// _AEMSI_updatedelaytrig @ 0x0058c0d0: a rising input 0 restarts the timer (+0x14); the output pulses once it passes
// input 1 (ms), limited to the static maximum (+0xc).
void _AEMSI_updatedelaytrig(Addr d) {
    const Addr s = rd32(d);
    const Addr in = rd32(d + 0xc);
    if (rds32(in) > 0 && rds32(d + 0x18) == 0) wr32(d + 0x14, 0);
    std::int32_t t = rds32(d + 0x14);
    if ((t < rds32(in + 4) && t <= rds32(s + 0xc)) || rds32(d + 0x10) != 0) {
        if (rds32(in + 4) < t || rds32(s + 0xc) < t) {
            wr32(d + 0x10, 0);
            t = -1;
            wr32(d + 0x14, 0xffffffffu);
        } else {
            wr32(d + 0x10, 0);
        }
    } else {
        wr32(d + 0x10, 1);
    }
    wr32(d + 0x18, rd32(in));
    if (t > -1) wr32(d + 0x14, static_cast<std::uint32_t>(t + Tick()));
}

// _AEMSI_updatedelayline @ 0x0058c152: a ring of s16 samples (one per tick, +0xc ms long); the output is input 0 delayed
// by input 1 ms.
void _AEMSI_updatedelayline(Addr d) {
    const Addr s = rd32(d);
    Addr w = rd32(d + 0x18) + 2;
    wr32(d + 0x18, w);
    const Addr ring = rd32(d + 0x14);
    if (ring + static_cast<Addr>(rds32(s + 0xc) / Tick()) * 2 <= w) {
        wr32(d + 0x18, ring);
        w = ring;
    }
    wr16(w, static_cast<std::uint32_t>(In(d, 0)));
    const std::int32_t delay = In(d, 1) / Tick();
    const std::int32_t length = rds32(s + 0xc) / Tick();
    if (length - 1 < delay) wr32(d + 0x1c, rd32(d + 0x18) + static_cast<Addr>(length * -2 + 2));
    else wr32(d + 0x1c, rd32(d + 0x18) + static_cast<Addr>(delay * -2));
    Addr r = rd32(d + 0x1c);
    if (r < rd32(d + 0x14)) {
        r += static_cast<Addr>(rds32(s + 0xc) / Tick()) * 2;
        wr32(d + 0x1c, r);
    }
    wr32(d + 0x10, static_cast<std::uint32_t>(static_cast<std::int32_t>(rds16(r))));
}

// _AEMSI_updatewarp @ 0x0058c20e / _AEMSI_updatemax @ 0x0058c21e (from 0) / _AEMSI_updatemin @ 0x0058c24a (from INT_MAX)
void _AEMSI_updatewarp(Addr d) { wr32(d + 0x10, rd32(rd32(d + 0xc))); }
void _AEMSI_updatemax(Addr d) {
    std::int32_t m = 0;
    for (std::int32_t i = 0; i < rds32(rd32(d) + 0xc); ++i) {
        const std::int32_t v = In(d, static_cast<std::uint32_t>(i));
        if (m < v) m = v;
    }
    wr32(d + 0x10, static_cast<std::uint32_t>(m));
}
void _AEMSI_updatemin(Addr d) {
    std::int32_t m = 0x7fffffff;
    for (std::int32_t i = 0; i < rds32(rd32(d) + 0xc); ++i) {
        const std::int32_t v = In(d, static_cast<std::uint32_t>(i));
        if (v < m) m = v;
    }
    wr32(d + 0x10, static_cast<std::uint32_t>(m));
}

// _AEMSI_updatestategen @ 0x0058c27a: a rising input i sets the output to state value i (+0x10 s16 table).
void _AEMSI_updatestategen(Addr d) {
    const Addr s = rd32(d);
    for (std::int32_t i = 0; i < rds32(s + 0xc); ++i) {
        const Addr last = rd32(d + 0x14) + static_cast<Addr>(i) * 2;
        if (rds16(last) < 1 && In(d, static_cast<std::uint32_t>(i)) > 0) {
            wr32(d + 0x10, static_cast<std::uint32_t>(static_cast<std::int32_t>(rds16(rd32(s + 0x10) + static_cast<Addr>(i) * 2))));
        }
        wr16(last, static_cast<std::uint32_t>(In(d, static_cast<std::uint32_t>(i))));
    }
}

// _SNDAEMSI_updatesend @ 0x0058c2f6: when any input changed, begin event +0x10 with the inputs as its parameters (through
// the _SNDAEMS_beginevent entry point) and tell the send callbacks (_sndaems+0x2b of them at +0x2c).
void _SNDAEMSI_updatesend(Addr d) {
    const Addr s = rd32(d);
    bool changed = false;
    for (std::int32_t i = 0; i < rds32(s + 0xc); ++i) {
        const Addr last = rd32(d + 0x18) + static_cast<Addr>(i) * 4;
        const std::uint32_t v = static_cast<std::uint32_t>(In(d, static_cast<std::uint32_t>(i)));
        if (rd32(last) != v) changed = true;
        wr32(last, v);
    }
    if (!changed) return;
    Frame frame(0x4c);
    wr32(frame, rd32(s + 0x10));
    for (std::int32_t i = 0; i < rds32(s + 0xc); ++i) wr32(frame + 4 + static_cast<Addr>(i) * 4, static_cast<std::uint32_t>(In(d, static_cast<std::uint32_t>(i))));
    _SNDAEMSI_beginevent(frame);   // through *_SNDAEMS_beginevent
    if (rd8(g_sndaems + 0x2b) != 0) {
        static platform::UnwiredSite site{"sndsys: _SNDAEMSI_updatesend callbacks (the game registers none)", __FILE__, __LINE__};
        platform::ReportUnwired(site);
    }
}

// _SNDAEMSI_updateramp @ 0x0058c3b2: input 2 is the target, input 0 the ramp time (ms), input 1 the step multiplier; a
// 64-bit accumulator (+0x38, value << 36) steps by the rate (+0x34) toward the target and stops on it.
void _SNDAEMSI_updateramp(Addr d) {
    const Addr in = rd32(d + 0xc);
    const std::int32_t target = rds32(in + 8);
    const std::int32_t value = rds32(d + 0x10);
    if (target == value) return;
    if (target == rds32(d + 0x1c) && rds32(in) == rds32(d + 0x14)) {
        const std::uint64_t step = rd64(rd32(d + 0x34)) * static_cast<std::uint64_t>(static_cast<std::int64_t>(rds32(in + 4)));
        const Addr acc = rd32(d + 0x38);
        wr64(acc, rd64(acc) + step);
        const std::int32_t v = rds32(acc + 4) >> 4;
        wr32(d + 0x10, static_cast<std::uint32_t>(v));
        if (value < target) {
            if (v <= rds32(d + 0x1c)) return;
        } else if (rds32(d + 0x1c) <= v) {
            return;
        }
        wr32(d + 0x10, rd32(d + 0x1c));
    } else {
        wr32(d + 0x18, static_cast<std::uint32_t>(value));
        const Addr acc = rd32(d + 0x38);
        wr32(acc, 0);
        wr32(acc + 4, static_cast<std::uint32_t>(value) << 4);
        const std::int32_t t = rds32(rd32(d + 0xc) + 8);
        wr32(d + 0x1c, static_cast<std::uint32_t>(t));
        const std::int32_t time = rds32(rd32(d + 0xc));
        wr32(d + 0x14, static_cast<std::uint32_t>(time));
        if (time < 1) {
            wr32(d + 0x10, static_cast<std::uint32_t>(t));
        } else {
            const std::int64_t span = static_cast<std::int64_t>(t - rds32(d + 0x18)) * Tick();
            const Addr rate = rd32(d + 0x34);
            wr64(rate, static_cast<std::uint64_t>(span) << 24);
            wr64(rate, static_cast<std::uint64_t>(static_cast<std::int64_t>(rd64(rate)) / rds32(d + 0x14)));
        }
    }
}

// _SNDAEMSI_updatemerge @ 0x0058c4e0: a one-tick pulse when any input is positive.
void _SNDAEMSI_updatemerge(Addr d) {
    if (rds32(d + 0x10) == 1) {
        wr32(d + 0x10, 0);
        return;
    }
    for (std::uint32_t i = 0; i < rd8(rd32(d) + 5); ++i) {
        if (In(d, i) > 0) {
            wr32(d + 0x10, 1);
            return;
        }
    }
}

// _SNDAEMSI_updatedestroy @ 0x0058c66e: a positive input destroys the instance of the event handle kept at +0x14.
void _SNDAEMSI_updatedestroy(Addr d, Addr module) {
    if (In(d, 0) > 0) _SNDAEMSI_destroyinstance(module, rds32(d + 0x14));
}

// SNDAEMSI_getpatchnumber(int) @ 0x00596d44
std::uint32_t SNDAEMSI_getpatchnumber(std::uint32_t patch) { return patch & 0x3fff; }

// SNDAEMSI_updateplayerbank(AEMSCOMPDYNAMICPLAYER*) @ 0x00596d52: the bank player. Inputs: 0 pitch, 1 time multiplier,
// 2 volume, 3 / 4 azimuth / elevation, 5 effect level, 6 patch pick, 7 play (1 start, 2 hold, 0 stop), 8 / 9 low / high
// pass, 10 dry level (module banks after version 8). The dynamic block keeps the values last sent (+0x30..+0x40), the
// sound's handle (+0x1c) and the outputs +0x10 playing, +0x14 time left (ms), +0x18 position (ms).
void SNDAEMSI_updateplayerbank(Addr d) {
    const Addr s = rd32(d);
    const std::uint8_t state = rd8(d + 0x2e);
    Addr in = rd32(d + 0xc);
    const std::uint32_t play = rd32(in + 0x1c);
    if (state != play) {
        bool stopped = false;
        if (play == 1) {
            if (state == 0) {
                const std::int32_t count = rds16(rd32(s + 0xc) + 4);
                std::int32_t pick = rds32(in + 0x18);
                if (count <= pick) pick = count - 1;
                wr16(d + 0x2c, rd32(rd32(rd32(s + 0xc)) + static_cast<Addr>(pick) * 4));
                Frame opts(0x18);   // SNDPLAYOPTS
                _SNDplaysetdef(opts);
                const std::int32_t pitch = SNDI_clipint32(rds32(rd32(d + 0xc)), 0, 0xffff);
                wr16(opts + 0xc, static_cast<std::uint32_t>(pitch));
                wr16(d + 0x30, static_cast<std::uint32_t>(pitch));
                const std::int32_t volume = SNDI_clipint32(rds32(rd32(d + 0xc) + 8), 0, 0x7fff);
                wr16(d + 0x38, static_cast<std::uint32_t>(volume));
                wr8(opts, static_cast<std::uint32_t>(volume >> 8));
                wr16(opts + 8, rd32(rd32(d + 0xc) + 0xc));
                wr16(d + 0x34, rd16(opts + 8));
                const std::int32_t elevation = SNDI_clipint32(rds32(rd32(d + 0xc) + 0x10), -0x4000, 0x3fff);
                wr16(opts + 0xa, static_cast<std::uint32_t>(elevation));
                wr16(d + 0x36, static_cast<std::uint32_t>(elevation));
                const std::int32_t fx = SNDI_clipint32(rds32(rd32(d + 0xc) + 0x14), 0, 0x7fff);
                wr16(d + 0x3a, static_cast<std::uint32_t>(fx));
                wr8(opts + 5, static_cast<std::uint32_t>(fx >> 8));
                const std::int32_t lowpass = SNDI_clipint32(rds32(rd32(d + 0xc) + 0x20), 0, 0xffff);
                wr16(opts + 0x14, static_cast<std::uint32_t>(lowpass));
                wr16(d + 0x3c, static_cast<std::uint32_t>(lowpass));
                const std::int32_t highpass = SNDI_clipint32(rds32(rd32(d + 0xc) + 0x24), 0, 0xffff);
                wr16(opts + 0x16, static_cast<std::uint32_t>(highpass));
                wr16(d + 0x3e, static_cast<std::uint32_t>(highpass));
                const std::int32_t timemult = SNDI_clipint32(rds32(rd32(d + 0xc) + 4), 0, 0xffff);
                wr16(opts + 0xe, static_cast<std::uint32_t>(timemult));
                wr16(d + 0x32, static_cast<std::uint32_t>(timemult));
                if (rds8(rd32(s + 0x10) + 2) > 8) {
                    const std::int32_t dry = SNDI_clipint32(rds32(rd32(d + 0xc) + 0x28), 0, 0x7fff);
                    wr16(d + 0x40, static_cast<std::uint32_t>(dry));
                    wr8(opts + 4, static_cast<std::uint32_t>(dry >> 8));
                }
                const std::int32_t handle = _SNDBANK_play(rds32(rd32(rd32(s + 0x10) + 0x30)),
                                                          static_cast<std::int32_t>(SNDAEMSI_getpatchnumber(rd16(d + 0x2c))), opts);
                wr32(d + 0x1c, static_cast<std::uint32_t>(handle));
                if (handle < 0) {
                    stopped = true;
                } else {
                    wr32(d + 0x10, 1);
                    wr32(d + 0x14, 0x7fffffff);
                    wr32(d + 0x18, 0);
                }
            }
        } else if (play == 2) {
            if (state != 1) wr32(in + 0x1c, 0);
        } else if (play == 0) {
            _SNDstop(rds32(d + 0x1c));
            wr32(d + 0x1c, 0xffffffffu);
            stopped = true;
        }
        if (stopped) {
            wr32(d + 0x10, 0);
            wr32(d + 0x14, 0);
            wr32(d + 0x18, 0);
        }
        wr8(d + 0x2e, rd32(rd32(d + 0xc) + 0x1c));
    }
    if (rd8(d + 0x2e) != 1) return;
    const std::int32_t voice = SNDVOICEI_get(rds32(d + 0x1c));
    if (voice < 0) {
        wr32(d + 0x10, 0);
        wr32(d + 0x14, 0);
        wr32(d + 0x18, 0);
        return;
    }
    const Addr v = static_cast<Addr>(voice) * 0x80 + rd32(g_sndgs + 0x1d4);
    if (rds16(rd32(s + 8) + 0xc) > 0) {
        const std::int32_t left = _SNDtimeremaining(rds32(d + 0x1c));
        wr32(d + 0x14, static_cast<std::uint32_t>(left * 10));
        if (left * 10 < 0) wr32(d + 0x14, 0x7fffffff);
    }
    if (rds16(rd32(s + 8) + 0x14) > 0) {
        const std::uint32_t frame = static_cast<std::uint32_t>(SNDPLATFORM_getcurframe(voice));
        wr32(d + 0x18, frame);
        if (static_cast<std::int32_t>(frame) < 0x1e8481) {
            if (static_cast<std::int32_t>(frame) < 0) wr32(d + 0x18, 0);
            else wr32(d + 0x18, static_cast<std::uint32_t>(static_cast<std::int32_t>(frame * 1000) / static_cast<std::int32_t>(rd16(v + 0x1c))));
        } else {
            wr32(d + 0x18, static_cast<std::uint32_t>(iSNDdivu64(iSNDmulu64(frame, 1000), rd16(v + 0x1c))));
        }
    }
    in = rd32(d + 0xc);
    if (rd32(in) != rd16(d + 0x30)) {
        const std::int32_t pitch = SNDI_clipint32(rds32(in), 0, 0xffff);
        wr16(d + 0x30, static_cast<std::uint32_t>(pitch));
        wr16(v + 0x7e, static_cast<std::uint32_t>(pitch));
        SNDPLATFORM_setpitch(voice);
        in = rd32(d + 0xc);
    }
    if (rd32(in + 8) != rd16(d + 0x38)) {
        const std::uint16_t volume = static_cast<std::uint16_t>(SNDI_clipint32(rds32(in + 8), 0, 0x7fff));
        wr16(d + 0x38, volume);
        wr32(v + 0x34, static_cast<std::uint32_t>(volume) << 8);
        wr8(v + 0x45, static_cast<std::uint32_t>(static_cast<std::int32_t>(rd16(d + 0x38) * rds8(g_sndgs + 0x169)) / 0x7fff));
        SNDPLATFORM_setvol(voice);
        in = rd32(d + 0xc);
    }
    if (rd32(in + 0xc) != rd16(d + 0x34) || rds32(in + 0x10) != rds16(d + 0x36)) {
        wr16(d + 0x34, rd32(in + 0xc));
        wr16(d + 0x36, static_cast<std::uint32_t>(SNDI_clipint32(rds32(in + 0x10), -0x4000, 0x3fff)));
        wr16(v + 0x18, rd16(d + 0x34));
        wr16(v + 0x1a, rd16(d + 0x36));
        SNDPLATFORM_set3dpos(voice);
        in = rd32(d + 0xc);
    }
    if (rd32(in + 0x14) != rd16(d + 0x3a)) {
        const std::int32_t fx = SNDI_clipint32(rds32(in + 0x14), 0, 0x7fff);
        wr16(d + 0x3a, static_cast<std::uint32_t>(fx));
        wr8(v + 0x55, static_cast<std::uint32_t>(fx >> 8));
        SNDI_calcfxlevel(0, voice);
        SNDPLATFORM_setfxlevel(voice, 0);
        in = rd32(d + 0xc);
    }
    if (rd32(in + 0x20) != rd16(d + 0x3c)) {
        const std::uint16_t lowpass = static_cast<std::uint16_t>(SNDI_clipint32(rds32(in + 0x20), 0, 0xffff));
        wr16(d + 0x3c, lowpass);
        SNDPLATFORM_lowpass(voice, lowpass);
        in = rd32(d + 0xc);
    }
    if (rd32(in + 0x24) != rd16(d + 0x3e)) {
        const std::uint16_t highpass = static_cast<std::uint16_t>(SNDI_clipint32(rds32(in + 0x24), 0, 0xffff));
        wr16(d + 0x3e, highpass);
        SNDPLATFORM_highpass(voice, highpass);
        in = rd32(d + 0xc);
    }
    if (rd32(in + 4) != rd16(d + 0x32)) {
        const std::int32_t timemult = SNDI_clipint32(rds32(in + 4), 0, 0xffff);
        wr16(d + 0x32, static_cast<std::uint32_t>(timemult));
        wr16(v + 0x5e, static_cast<std::uint32_t>(timemult));
        SNDPLATFORM_timemult(voice, rd16(d + 0x32));
    }
    if (rds8(rd32(s + 0x10) + 2) > 8 && rd32(rd32(d + 0xc) + 0x28) != rd16(d + 0x40)) {
        const std::int32_t dry = SNDI_clipint32(rds32(rd32(d + 0xc) + 0x28), 0, 0x7fff);
        wr16(d + 0x40, static_cast<std::uint32_t>(dry));
        _SNDCTRL_drylevel(rds32(d + 0x1c), static_cast<std::int8_t>(dry >> 8));
    }
}

// The update function pointers of _aemscompinfo (original code addresses).
void CallComponentUpdate(std::uint32_t fn, Addr d, Addr module) {
    switch (fn) {
    case 0x0058b764: _AEMSI_updateinparam(d); return;
    case 0x0058b76a: _AEMSI_updatetrigger(d); return;
    case 0x0058b91e: _SNDAEMSI_updateplayer(d); return;
    case 0x0058b9f8: _AEMSI_updaterangetrig(d); return;
    case 0x0058ba60: _AEMSI_updateenvelope(d); return;
    case 0x0058bbe2: _AEMSI_updatecounter(d); return;
    case 0x0058bc3e: _AEMSI_updaterandom(d); return;
    case 0x0058be42: _AEMSI_updatemux(d); return;
    case 0x0058be62: _AEMSI_updatedemux(d); return;
    case 0x0058beb4: _AEMSI_updateadd(d); return;
    case 0x0058bef0: _AEMSI_updatesubtract(d); return;
    case 0x0058bf0e: _AEMSI_updatescale(d); return;
    case 0x0058bf78: _AEMSI_updatemultiply(d); return;
    case 0x0058bf96: _AEMSI_updatedivide(d); return;
    case 0x0058bfbe: _AEMSI_updatemodulo(d); return;
    case 0x0058bfd4: _AEMSI_updatetable(d); return;
    case 0x0058c0d0: _AEMSI_updatedelaytrig(d); return;
    case 0x0058c152: _AEMSI_updatedelayline(d); return;
    case 0x0058b798: _AEMSI_updatestatic(d); return;
    case 0x0058b79e: _AEMSI_updateoscillator(d); return;
    case 0x0058c20e: _AEMSI_updatewarp(d); return;
    case 0x0058c21e: _AEMSI_updatemax(d); return;
    case 0x0058c24a: _AEMSI_updatemin(d); return;
    case 0x0058c27a: _AEMSI_updatestategen(d); return;
    case 0x0058c66e: _SNDAEMSI_updatedestroy(d, module); return;
    case 0x0058c2f6: _SNDAEMSI_updatesend(d); return;
    case 0x0058c048: _AEMSI_updatetable2(d); return;
    case 0x0058c3b2: _SNDAEMSI_updateramp(d); return;
    case 0x0058c4e0: _SNDAEMSI_updatemerge(d); return;
    default: {
        // Types 0, 26 and 27 have no update function: the original calls through null.
        static platform::UnwiredSite site{"sndsys: AEMS component without an update function", __FILE__, __LINE__};
        platform::ReportUnwired(site);
        return;
    }
    }
}

// The player handlers at _sndaems+0x18..+0x24: only the bank player is linked in the game (_SNDAEMS_linkbank); the MIDI
// and stream players are never linked, so a patch value in their range calls through null in the original.
void CallPlayerHandler(std::uint32_t fn, Addr d) {
    if (fn == code::SNDAEMSI_updateplayerbank) {
        SNDAEMSI_updateplayerbank(d);
        return;
    }
    static platform::UnwiredSite site{"sndsys: AEMS MIDI / stream player (never linked in the game)", __FILE__, __LINE__};
    platform::ReportUnwired(site);
}

}  // namespace sndsys
