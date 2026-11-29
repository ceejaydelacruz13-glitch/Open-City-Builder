// The AEMS interpreter, the bank player and the software mixer over the shipped data, through the engine host the game
// uses (SndEngineHost): SNDSYS is set up as cSC4AudioAEMSEventSystem::Init does (getopts / setopts, SNDSYSI_init on a
// 200,000-byte block, effect bus 0, master volume), the system blob {0, 0x8a5971c5, 0x6b955c37} and a vehicle engine
// bank (0x4c16c7bb; the U-Drive-It vehicles load theirs from exemplar property 0xcbbba52f) are added, then events are begun and the mixer (SNDDRV_mixaudio: the 100 Hz server plus MIX) renders
// 16-bit stereo PCM.
//
// Checks: before any event the output is silent; event 0 creates the engine module's instance (its idle state is
// silent) and event 8 (the blob's trigger for the module's first running state) makes voices and audible PCM;
// raising the throttle global changes the output; ending the event stops the voices; a second run after
// SNDSYS_restore and a fresh init renders the same samples (checksum); nothing left the arena. Control: the same render
// with the sound bank left out must be silent, so the audibility check can see a fault.
//
// Reverb: the bus the event system sets up (type 0x25 = the default room _fxdefault) gets the four delay lines at the
// output rate (prime lengths for 100 / 70 / 49 / 34 ms at 22,050 Hz, worked out here independently) and wet mixing in
// mode 2; an impulse placed on the wet bus rings on through the outputs for well past the longest delay. Control: the
// same impulse with the bus set to type 0 (no room) must leave the outputs silent.
//
// Filters: the voice high pass (nine-tap Hamming FIR, SFILTER_hpfFIR8) at a quarter of the output rate has the
// coefficients of a double-precision design worked out here, passes a Nyquist tone at unity and keeps under 5% of DC (its series sin leaks about 1.4%); the RC low
// pass (SFILTER_lpfRC) does the reverse. Control: the same signals through an empty pass-through keep both, so the
// attenuation checks can see a filter that does nothing.
//
// The DirectSound layer runs over a test audio queue that accepts buffers and never plays them (silent; no device), and
// the service thread is off (SetManualServe): the test drives the mixer itself. With SC4_TEST_OUT set the engine render
// is written there as a WAV.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>

#include "audio/DirectSoundMac.h"
#include "dbpf/DBPFReader.h"
#include "sndsys/SndEngineHost.h"
#include "sndsys/SndSys.h"

using namespace sndsys;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

// The original's leaks, kept by the port: SNDDX_caps never releases its primary probe buffer (orphaned when SNDDX_start
// creates the next device, which clears the slot table), and every new IDirectSound_Mac clears DirectSound's static
// buffer-byte stores without freeing them. The buffers still in the table are released after each run (PlayEngine).
extern "C" const char* __lsan_default_suppressions() {
    return "leak:IDirectSound_Mac::CreateSoundBuffer\nleak:IDirectSoundBuffer_Mac::AllocateBytes\n";
}

namespace {

std::filesystem::path GameDir() {
    if (const char* env = std::getenv("SC4_TEST_GAME_DIR")) return env;
    return std::filesystem::path(__FILE__).parent_path() / "../../../scratch/testbed/game";
}

// Accepts every queue call; nothing ever plays.
class SilentQueue final : public IAudioQueueApi {
public:
    ~SilentQueue() override {
        for (AudioQueueBuffer* b : headers_) delete b;
    }
    void* NewOutput(const AudioStreamBasicDescription&, IDirectSoundBuffer_Mac*) override { return &token_; }
    void EnableTimePitchBypass(void*) override {}
    bool Start(void*) override { return true; }
    bool AllocateBuffer(void*, std::uint32_t bytes, AudioQueueBuffer** out) override {
        buffers_.emplace_back(bytes);
        auto* b = new AudioQueueBuffer();
        b->capacity = bytes;
        b->data = buffers_.back().data();
        headers_.push_back(b);
        *out = b;
        return true;
    }
    bool Enqueue(void*, AudioQueueBuffer*) override { return true; }
    void SetParameter(void*, std::uint32_t, float) override {}
    void Dispose(void*) override {}

private:
    int token_ = 0;
    std::vector<std::vector<std::uint8_t>> buffers_;
    std::vector<AudioQueueBuffer*> headers_;
};

void WriteWav(const std::filesystem::path& path, const std::vector<std::int16_t>& pcm, int channels, int rate) {
    std::FILE* f = std::fopen(path.string().c_str(), "wb");
    if (!f) return;
    const std::uint32_t data = static_cast<std::uint32_t>(pcm.size() * 2);
    auto u32 = [&](std::uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](std::uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + data); std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(1); u16(static_cast<std::uint16_t>(channels)); u32(static_cast<std::uint32_t>(rate));
    u32(static_cast<std::uint32_t>(rate * channels * 2)); u16(static_cast<std::uint16_t>(channels * 2)); u16(16);
    std::fwrite("data", 1, 4, f); u32(data);
    std::fwrite(pcm.data(), 2, pcm.size(), f);
    std::fclose(f);
}

struct Pcm {
    std::vector<std::int16_t> samples;
    std::uint64_t nonZero = 0;
    std::int32_t peak = 0;
    std::uint32_t checksum = 0;
};

// `frames` frames of the mixer's interleaved stereo output, rendered in the 1024-frame pieces SNDDX_serve hands it.
Pcm Render(std::int32_t frames) {
    Pcm out;
    const Addr block = MapBlock(0x1000 * 4);
    Frame outputs(0x10);
    for (std::int32_t done = 0; done < frames; done += 0x400) {
        const std::int32_t n = frames - done < 0x400 ? frames - done : 0x400;
        wr32(outputs, block);
        _SNDSYS_entercritical();
        SNDDRV_mixaudio(outputs, n);
        _SNDSYS_leavecritical();
        const auto* s = reinterpret_cast<const std::int16_t*>(Host(block, static_cast<std::uint32_t>(n) * 4));
        if (s) out.samples.insert(out.samples.end(), s, s + n * 2);
    }
    UnmapBlock(block);
    for (std::int16_t s : out.samples) {
        if (s != 0) ++out.nonZero;
        const std::int32_t a = s < 0 ? -s : s;
        if (a > out.peak) out.peak = a;
        out.checksum = out.checksum * 31u + static_cast<std::uint16_t>(s);
    }
    return out;
}

std::int32_t PlayingVoices() {
    std::int32_t n = 0;
    for (std::int32_t v = 0; v < rds16(g_sndgs + 0x170); ++v) {
        const Addr p = static_cast<Addr>(v) * 0x80 + rd32(g_sndgs + 0x1d4);
        if (rd8(p + 0x5d) != 0) ++n;
    }
    return n;
}

struct Run {
    Pcm before, engine, throttle, after;
    std::int32_t handle = -1;
    std::int32_t forward = -1;
    std::int32_t voices = 0;
};

// One engine lifetime: init as the event system does, add the data, play event 0 with the globals the U-Drive-It code
// sets, end it, tear down.
Run PlayEngine(SC4Audio::IAemsEngineHost* host, std::vector<std::uint8_t>& system, std::vector<std::uint8_t>* bank) {
    Run run;
    std::uint8_t options[0x100] = {};
    CHECK(host->SndSysGetOpts(options) >= 0);
    CHECK(host->SndSysSetOpts(options) >= 0);
    CHECK(host->SndSysInit(nullptr, 200000, 0x72b00) >= 0);
    CHECK(host->SndFxInitBus(0, 1, 0x25, 0, 0) >= 0);
    host->SndMasterVol(127);
    host->SndSysEnterCritical();
    CHECK(host->SndAemsAddSystem(system.data(), system.size()) == 0);
    host->SndSysLeaveCritical();
    if (bank) CHECK(host->SndAemsAddModuleBank(bank->data(), bank->size(), 0, 0, nullptr) == 0);
    for (std::int32_t g = 0; g < 3; ++g) host->SndAemsSetGlobal(g, 0);
    run.before = Render(22050);
    const std::int32_t event = 0;
    host->SndSysEnterCritical();
    run.handle = host->SndAemsBeginEvent(&event);
    host->SndSysLeaveCritical();
    host->SndAemsSetGlobal(0, 20);   // velocity
    host->SndAemsSetGlobal(1, 20);   // throttle
    // Event 8: the system blob's trigger for the engine module's first state input (comp 1 -> state generator 41).
    const std::int32_t forward = 8;
    host->SndSysEnterCritical();
    run.forward = host->SndAemsBeginEvent(&forward);
    host->SndSysLeaveCritical();
    run.engine = Render(44100);
    run.voices = PlayingVoices();
    if (std::getenv("SC4_TEST_VOICES") && rd32(rd32(g_sndaems + 0xc)) != 0) {
        const Addr sys = rd32(g_sndaems + 8);
        for (std::int32_t e = 0; e < rds16(sys + 0xc); ++e) {
            const Addr ev = rd32(sys + 0x18) + static_cast<Addr>(e) * 0x20;
            std::printf("event %d params %d", e, rds16(ev));
            for (Addr kind = 8; kind <= 0x18; kind += 8) {
                std::printf(" [%u:", kind);
                for (std::int32_t i = 0; i < rds16(ev + kind + 4); ++i) {
                    const Addr t = rd32(sys + 0x14) + rd32(rd32(ev + kind) + static_cast<Addr>(i) * 4) * 0x10;
                    if (rds16(t + 8) != -1) std::printf(" b%d m%d k%d -> b%d m%u c%u", rds16(t), rds16(t + 2), rds32(t + 4), rds16(t + 8), rd16(t + 0xc), rd16(t + 0xe));
                }
                std::printf("]");
            }
            std::printf("\n");
        }
        for (std::int32_t g = 0; g < rds16(sys + 0xe); ++g) {
            const Addr list = rd32(sys + 0x1c) + static_cast<Addr>(g) * 8;
            std::printf("global %d:", g);
            for (std::int32_t i = 0; i < rds16(list + 4); ++i) {
                const Addr q = rd32(sys + 0x10) + rd32(rd32(list) + static_cast<Addr>(i) * 4) * 0x18;
                std::printf(" [%d..%d b%d m%d k%d -> b%d m%u c%u]", rds32(q), rds32(q + 4), rds16(q + 8), rds16(q + 10), rds32(q + 0xc), rds16(q + 0x10),
                            rd16(q + 0x14), rd16(q + 0x16));
            }
            std::printf("\n");
        }
        const Addr bankRec = rd32(rd32(g_sndaems + 0xc));
        const Addr module = rd32(bankRec + 0x10);
        const Addr instance = rd32(rd32(rd32(module + 0x10)));
        std::printf("module id %d slots %d comps %d group %d event %d; 100 Hz clients %d (%08x), tick %d, ticks %u\n", rds16(module), rds16(module + 2),
                    rds16(module + 4), rds16(module + 6), rds32(module + 8), rds8(g_sndgs + 0x16c), rd32(g_sndgs + 0x178), rds32(g_sndaems + 4),
                    rd32(g_sndgs + 0x174));
        if (instance) {
            Addr d = rd32(instance + 8);
            for (std::int32_t c = 0; c < rds16(module + 4); ++c) {
                const Addr st = rd32(d);
                const std::uint32_t type = rd8(st + 4);
                std::printf("comp %d key %d type %u inputs %u value %d in:", c, rds32(st), type, rd8(st + 5), rds32(d + 0x10));
                for (std::uint32_t i = 0; i < rd8(st + 5) && i < 12; ++i) std::printf(" %d", rds32(rd32(d + 0xc) + i * 4));
                std::printf(" | out");
                for (std::uint32_t l = 0; l < rd8(st + 6); ++l) {
                    const Addr list = rd32(st + 8) + l * 8;
                    for (std::int32_t k = 0; k < rds16(list + 4); ++k) {
                        const Addr link = rd32(list) + static_cast<Addr>(k) * 4;
                        std::printf(" %u:%u->%u.%u", c, l, rd16(link), rd16(link + 2));
                    }
                }
                std::printf(" | static %d %d %d %d\n", rds32(st + 0xc), rds32(st + 0x10), rds32(st + 0x14), rds32(st + 0x18));
                d += rd8(g_aemscompinfo + 5 + type * 8);
            }
        }
        for (std::int32_t v = 0; v < rds16(g_sndgs + 0x170); ++v) {
            const Addr p = static_cast<Addr>(v) * 0x80 + rd32(g_sndgs + 0x1d4);
            if (rd8(p + 0x5d) == 0) continue;
            const Addr m = static_cast<Addr>(v) * 0x50 + rd32(g_sndmix + 0x1f8);
            std::printf("voice %d: handle %08x mode %#x codec %u ch %u rate %u samples %d loop %d..%d vol %d/%d dry %d pitch %#x env %d "
                        "| mix state %u gains %g %g cur %g %g chain %08x | fx send %d level %d wet %d gain %g\n",
                        v, rd32(p), rd16(p + 0x20), rd8(p + 0x1e), rd8(p + 0x1f), rd16(p + 0x1c), rds32(p + 0x10), rds32(p + 0x14),
                        rds32(p + 0x14), rds8(p + 0x44), rds8(p + 0x45), rds8(p + 0x53), rd16(p + 0x7e), rds32(p + 0x3c), rd8(m),
                        rdf(m + 0x14), rdf(m + 0x18), rdf(m + 4), rdf(m + 8), rd32(m + 0x30), rds8(p + 0x54), rds8(p + 0x55), rds16(p + 0x56), rdf(m + 0x28));
        }
    }
    host->SndAemsSetGlobal(0, 120);
    host->SndAemsSetGlobal(1, 127);
    run.throttle = Render(44100);
    host->SndSysEnterCritical();
    host->SndAemsEndEvent(run.forward, &forward);
    host->SndAemsEndEvent(run.handle, &event);
    host->SndSysLeaveCritical();
    Render(44100);   // the release
    run.after = Render(22050);
    host->SndSysEnterCritical();
    host->SndAemsRemoveSystem();
    host->SndSysLeaveCritical();
    host->SndSysRestore();
    // Quirk of the original kept by the port: SNDDX_stop releases only the device, so the primary and streaming buffers
    // stay in DirectSound's slot table (the next device clears the table). The test releases them so the leak checker
    // sees only its own allocations.
    for (int i = 0; i < IDirectSound_Mac::MacGetSoundBufferMaxCount(); ++i) {
        if (IDirectSoundBuffer_Mac* buffer = IDirectSound_Mac::MacGetSoundBuffer(i)) buffer->Release();
    }
    return run;
}

struct ReverbRun {
    std::uint32_t mode = 0, post = 0;
    std::int32_t lengths[4] = {};
    std::int32_t lines = 0;
    Pcm ring;
    std::uint64_t late = 0;   // non-zero samples after the first 200 ms
    std::uint64_t slices = 0; // delay-line slices run (GetReverbStats, the counter SC4_AEMSDEBUG prints)
};

// The bus as the event system sets it up (type `type`), then one impulse on the wet bus and a second of output.
ReverbRun PlayReverb(SC4Audio::IAemsEngineHost* host, std::int32_t type) {
    ReverbRun run;
    std::uint8_t options[0x100] = {};
    CHECK(host->SndSysGetOpts(options) >= 0);
    CHECK(host->SndSysSetOpts(options) >= 0);
    CHECK(host->SndSysInit(nullptr, 200000, 0x72b00) >= 0);
    CHECK(host->SndFxInitBus(0, 1, type, 0, 0) >= 0);
    host->SndMasterVol(127);
    run.mode = rd8(g_sndmix + 0xf);
    run.post = rd32(g_sndmix + 0x14);
    run.lines = rds32(g_sndfxnummodules) + rds32(g_sndfxnummodules + 4) + rds32(g_sndfxnummodules + 8);
    for (Addr i = 0; i != 4; ++i) run.lengths[i] = rds32(g_sndfb + i * 0x24 + 8);
    _SNDSYS_entercritical();
    wrf(g_sndfx, 8000.0f);
    wr32(g_sndfx + 0xc00, 0);
    _SNDSYS_leavecritical();
    const std::uint64_t slicesBefore = GetReverbStats().slices;
    run.ring = Render(22050);
    run.slices = GetReverbStats().slices - slicesBefore;
    for (std::size_t i = 2 * 4410; i < run.ring.samples.size(); ++i) {
        if (run.ring.samples[i] != 0) ++run.late;
    }
    host->SndSysRestore();
    CHECK(rd32(g_sndfb + 0xc) == 0);   // the restore turned the bus off, which freed the lines
    for (int i = 0; i < IDirectSound_Mac::MacGetSoundBufferMaxCount(); ++i) {
        if (IDirectSoundBuffer_Mac* buffer = IDirectSound_Mac::MacGetSoundBuffer(i)) buffer->Release();
    }
    return run;
}

// Steady-state peak of `signal` (frames 64..255) after `process` (in -> out).
template <class F>
float SteadyPeak(Addr in, Addr out, float (*signal)(int), F process) {
    for (int i = 0; i < 256; ++i) wrf(in + static_cast<Addr>(i) * 4, signal(i));
    process();
    float peak = 0.0f;
    for (int i = 64; i < 256; ++i) peak = std::max(peak, std::fabs(rdf(out + static_cast<Addr>(i) * 4)));
    return peak;
}
float Dc(int) { return 1.0f; }
float Nyquist(int i) { return (i & 1) ? -1.0f : 1.0f; }

// SC4_TEST_FXCENSUS: every module bank in the package through the real engine: the system and the bank are added as the
// event system does, the bank's module events are begun with the U-Drive-It globals, then every event of the system blob,
// and the playing voices are sampled after 1,024 frames for their reverb send (patch +0x54), bus level (+0x55) and wet level
// (+0x56). Prints one line per bank; a bank whose voices reach a wet level above 0 sends to the reverb.
void FxCensus(SC4Audio::IAemsEngineHost* host, std::vector<std::uint8_t>& system, dbpf::Package& package) {
    for (const dbpf::Entry& e : package.Entries()) {
        if (e.id.type != 0 || e.id.group != 0x8a5971c5 || e.id.instance == 0x6b955c37) continue;
        std::vector<std::uint8_t> bank;
        if (!package.Read(e, bank) || bank.size() < 0x38 || bank[0] != 'A' || bank[1] != 'B') continue;
        std::uint8_t options[0x100] = {};
        host->SndSysGetOpts(options);
        host->SndSysSetOpts(options);
        if (host->SndSysInit(nullptr, 200000, 0x72b00) < 0) continue;
        host->SndFxInitBus(0, 1, 0x25, 0, 0);
        host->SndMasterVol(127);
        host->SndSysEnterCritical();
        host->SndAemsAddSystem(system.data(), system.size());
        host->SndSysLeaveCritical();
        const int added = host->SndAemsAddModuleBank(bank.data(), bank.size(), 0, 0, nullptr);
        int voices = 0, send = 0, level = 0, wet = 0;
        const std::uint64_t slices = GetReverbStats().slices;
        if (added == 0) {
            const std::int32_t events = rds16(rd32(g_sndaems + 8) + 0xc);
            for (std::int32_t g = 0; g < 3; ++g) host->SndAemsSetGlobal(g, 20);
            for (std::int32_t ev = 0; ev < events; ++ev) {
                host->SndSysEnterCritical();
                host->SndAemsBeginEvent(&ev);
                host->SndSysLeaveCritical();
                for (int k = 0; k < 1; ++k) {
                    Render(1024);
                    for (std::int32_t v = 0; v < rds16(g_sndgs + 0x170); ++v) {
                        const Addr q = static_cast<Addr>(v) * 0x80 + rd32(g_sndgs + 0x1d4);
                        if (rd8(q + 0x5d) == 0) continue;
                        ++voices;
                        send = std::max(send, static_cast<int>(rds8(q + 0x54)));
                        level = std::max(level, static_cast<int>(rds8(q + 0x55)));
                        wet = std::max(wet, static_cast<int>(rds16(q + 0x56)));
                    }
                }
            }
        }
        std::printf("fxcensus %08x %6zu bytes added %d voice samples %d max send %d level %d wet %d reverb slices %llu\n", e.id.instance,
                    bank.size(), added, voices, send, level, wet, static_cast<unsigned long long>(GetReverbStats().slices - slices));
        host->SndSysEnterCritical();
        host->SndAemsRemoveSystem();
        host->SndSysLeaveCritical();
        host->SndSysRestore();
        for (int i = 0; i < IDirectSound_Mac::MacGetSoundBufferMaxCount(); ++i) {
            if (IDirectSoundBuffer_Mac* buffer = IDirectSound_Mac::MacGetSoundBuffer(i)) buffer->Release();
        }
    }
}

void CheckFilters() {
    const Addr block = MapBlock(0x2000);
    const Addr hpf = block, lpf = block + 0x100, in = block + 0x400, out = block + 0x800;
    // High pass at 5,512 Hz of 22,050 (0.5 of Nyquist), as _MIX_sethighpass passes it.
    SFILTER_createHPFFIR8(hpf);
    SFILTER_modifyHPFFIR8(hpf, 5512 << 8, 22050 << 8);
    // The original's sin / cos are Taylor series to x^13 / x^12 (inexact near 2 pi): the same series in double.
    auto tsin = [](double x) { double r = 0, t = x; for (int k = 1; k <= 13; k += 2) { r += t; t *= -x * x / ((k + 1) * (k + 2)); } return r; };
    auto tcos = [](double x) { double r = 0, t = 1; for (int k = 0; k <= 12; k += 2) { r += t; t *= -x * x / ((k + 1) * (k + 2)); } return r; };
    const double w = (5512 * 2) / 22050.0, pi = 3.14159265358979;
    double c[5], sum = 0.0;
    for (int i = 1; i < 5; ++i) c[4 - i] = tsin(i * pi * w) / (i * pi);
    c[4] = w;
    for (int u = 0; u < 5; ++u) {
        c[u] *= -(0.54 - 0.46 * tcos(u * pi / 4));
        sum += (u & 1) ? -c[u] : c[u];
    }
    c[4] += 1.0;
    sum += 1.0;
    const double norm = std::fabs(2 * sum - c[4]);
    double worst = 0.0;
    for (int u = 0; u < 5; ++u) worst = std::max(worst, std::fabs(rdf(hpf + 0x3c + static_cast<Addr>(u) * 4) - c[u] / norm));
    std::printf("sndsys_aems: high pass coefficients %g %g %g %g %g (worst error %g)\n", rdf(hpf + 0x3c), rdf(hpf + 0x40), rdf(hpf + 0x44),
                rdf(hpf + 0x48), rdf(hpf + 0x4c), worst);
    CHECK(worst < 1e-5);
    const float hpDc = SteadyPeak(in, out, Dc, [&] { SFILTER_hpfFIR8(hpf, 256, in, out, 0); });
    SNDI_fir8init(hpf + 0x1c);
    const float hpNy = SteadyPeak(in, out, Nyquist, [&] { SFILTER_hpfFIR8(hpf, 256, in, out, 0); });
    SFILTER_createLPFRC(lpf);
    SFILTER_modifyLPFRC(lpf, static_cast<std::int32_t>(22050.0f * 0.1f) << 7, 22050 << 8, 0x100);
    const float lpDc = SteadyPeak(in, out, Dc, [&] { SFILTER_lpfRC(lpf, 256, in, out, 0); });
    wr32(lpf + 0x1c, 0);
    const float lpNy = SteadyPeak(in, out, Nyquist, [&] { SFILTER_lpfRC(lpf, 256, in, out, 0); });
    std::printf("sndsys_aems: high pass DC %g Nyquist %g; low pass DC %g Nyquist %g\n", hpDc, hpNy, lpDc, lpNy);
    CHECK(hpDc < 0.05f && std::fabs(hpNy - 1.0f) < 0.01f);
    CHECK(std::fabs(lpDc - 1.0f) < 0.01f && lpNy < 0.1f);
    // Control: a pass-through keeps both signals, so the attenuation checks above fail on a filter that does nothing.
    auto copy = [&] { for (Addr i = 0; i < 0x400; i += 4) wr32(out + i, rd32(in + i)); };
    const float ctDc = SteadyPeak(in, out, Dc, copy), ctNy = SteadyPeak(in, out, Nyquist, copy);
    CHECK(!(ctDc < 0.05f) && !(ctNy < 0.1f));
    UnmapBlock(block);
}

}  // namespace

int main() {
    const std::filesystem::path dat = GameDir() / "SimCity_1.dat";
    if (!std::filesystem::exists(dat)) {
        std::printf("PASS sndsys_aems (skipped: no %s)\n", dat.string().c_str());
        return 0;
    }
    dbpf::Package package;
    CHECK(package.Open(dat.string()));
    std::vector<std::uint8_t> system, bank;
    const dbpf::Entry* s = package.Find(0, 0x8a5971c5, 0x6b955c37);
    const dbpf::Entry* b = package.Find(0, 0x8a5971c5, 0x4c16c7bb);   // a vehicle engine bank (one module, event 0)
    CHECK(s && package.Read(*s, system));
    CHECK(b && package.Read(*b, bank));
    if (!s || !b) return 1;
    std::printf("sndsys_aems: system blob %zu bytes, bank %zu bytes\n", system.size(), bank.size());
    CHECK(system.size() > 0x20 && system[0] == 'A' && system[1] == 'E');

    // Census of the module banks: instance, size, id, version, modules and the events their modules answer.
    if (std::getenv("SC4_TEST_CENSUS")) {
        for (const dbpf::Entry& e : package.Entries()) {
            if (e.id.type != 0 || e.id.group != 0x8a5971c5) continue;
            std::vector<std::uint8_t> d;
            if (!package.Read(e, d) || d.size() < 0x38) continue;
            std::int16_t id = 0;
            std::int32_t modules = 0, offset = 0;
            std::memcpy(&id, &d[0x14], 2);
            std::memcpy(&modules, &d[0xc], 4);
            std::memcpy(&offset, &d[0x10], 4);
            std::printf("census %08x %6zu bytes %c%c v%d id %d modules %d events", e.id.instance, d.size(), d[0], d[1], d[2], id, modules);
            for (std::int32_t m = 0; m < modules && m < 64; ++m) {
                const std::size_t at = static_cast<std::size_t>(offset) + static_cast<std::size_t>(m) * (d[2] < 8 ? 0x14 : 0x1c);
                if (at + 0xc > d.size()) break;
                std::int32_t ev = 0;
                std::memcpy(&ev, &d[at + 8], 4);
                std::printf(" %d", ev);
            }
            std::printf("\n");
        }
    }
    SetManualServe(true);
    SilentQueue queue;
    SetAudioQueueApi(&queue);
    SC4Audio::IAemsEngineHost* host = AemsEngine();

    const Run first = PlayEngine(host, system, &bank);
    std::printf("sndsys_aems: handle %d, %d voices; before %llu non-zero; engine %llu non-zero, peak %d, checksum %08x; throttle peak %d, "
                "checksum %08x; after %llu non-zero\n",
                first.handle, first.voices, static_cast<unsigned long long>(first.before.nonZero),
                static_cast<unsigned long long>(first.engine.nonZero), first.engine.peak, first.engine.checksum, first.throttle.peak,
                first.throttle.checksum, static_cast<unsigned long long>(first.after.nonZero));
    CHECK(first.handle >= 0);
    CHECK(first.before.nonZero == 0);
    CHECK(first.voices > 0);
    CHECK(first.engine.nonZero > 44100);   // most of two seconds of stereo samples are not zero
    CHECK(first.engine.peak > 200);
    CHECK(first.throttle.checksum != first.engine.checksum);
    CHECK(first.after.nonZero == 0);
    if (const char* outDir = std::getenv("SC4_TEST_OUT")) {
        std::vector<std::int16_t> all = first.engine.samples;
        all.insert(all.end(), first.throttle.samples.begin(), first.throttle.samples.end());
        WriteWav(std::filesystem::path(outDir) / "aems_engine.wav", all, 2, 22050);
    }

    const Run second = PlayEngine(host, system, &bank);
    CHECK(second.engine.checksum == first.engine.checksum);
    CHECK(second.throttle.checksum == first.throttle.checksum);

    // Control: no sound bank, so event 0 finds no module and nothing may play; the audibility check must fail on it.
    const Run control = PlayEngine(host, system, nullptr);
    std::printf("sndsys_aems: control (no bank) engine %llu non-zero, peak %d\n", static_cast<unsigned long long>(control.engine.nonZero),
                control.engine.peak);
    CHECK(control.engine.nonZero == 0);
    CHECK(!(control.engine.nonZero > 44100 && control.engine.peak > 200));

    const ReverbRun room = PlayReverb(host, 0x25);
    std::printf("sndsys_aems: reverb mode %u, %d lines %d %d %d %d, ring %llu non-zero (%llu after 200 ms), peak %d\n", room.mode,
                room.lines, room.lengths[0], room.lengths[1], room.lengths[2], room.lengths[3],
                static_cast<unsigned long long>(room.ring.nonZero), static_cast<unsigned long long>(room.late), room.ring.peak);
    CHECK(room.mode == 2);
    CHECK(room.post == code::SNDMIXI_fxadd);
    CHECK(room.lines == 4);
    CHECK(room.lengths[0] == 2207 && room.lengths[1] == 1543 && room.lengths[2] == 1087 && room.lengths[3] == 751);
    CHECK(room.late > 4410);
    CHECK(room.ring.peak > 100);
    CHECK(room.slices > 80);   // ~86 slices of 256 frames in a second
    const ReverbRun dry = PlayReverb(host, 0);
    std::printf("sndsys_aems: reverb control (no room) mode %u, ring %llu non-zero\n", dry.mode,
                static_cast<unsigned long long>(dry.ring.nonZero));
    CHECK(dry.mode == 0 && dry.post == 0);
    CHECK(dry.ring.nonZero == 0);
    CHECK(dry.slices == 0);
    CHECK(!(dry.late > 4410 && dry.ring.peak > 100));

    CheckFilters();
    if (std::getenv("SC4_TEST_FXCENSUS")) FxCensus(host, system, package);

    CHECK(Faults() == 0);
    if (failures == 0) std::printf("PASS sndsys_aems\n");
    else std::printf("FAIL sndsys_aems (%d)\n", failures);
    return failures == 0 ? 0 : 1;
}
