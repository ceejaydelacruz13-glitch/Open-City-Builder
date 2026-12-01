// Function coverage of the port, for comparing with the original's (tools/cover). Linked only into the coverage build
// (scripts/build_linux_game.sh cover), whose objects are compiled with -finstrument-functions (before inlining, so an
// inlined copy reports as its own function; -after-inlining missed them, s117): every
// function entry calls __cyg_profile_func_enter, which records the function's address once. At exit the addresses go
// to the file SC4_FUNC_COVERAGE names (one hex address per line, relative to the executable's load address), which
// tools/names/port_cover.py turns into names with the executable's symbol table.
// With SC4_FUNC_EDGES set, every distinct (function, call site) pair is recorded too and written to that file at exit
// ("function call-site", both relative to the load address): who calls whom, virtual calls included
// (tools/names/run_edges.py). A table of 2M pairs; a pair that finds no free slot in 64 probes is dropped.
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include <dlfcn.h>
#include <link.h>

namespace {

constexpr std::size_t kSlots = 1u << 20;   // open addressing; the game has about 40,000 functions
// plain words with compiler builtins: std::atomic's member functions would be instrumented too (the hook calling itself)
std::uintptr_t gSeen[kSlots];
std::uintptr_t gBase = 0;
constexpr std::size_t kEdgeSlots = 1u << 21;
std::uintptr_t gEdgeFn[kEdgeSlots];
std::uintptr_t gEdgeSite[kEdgeSlots];
bool gEdges = false;

__attribute__((no_instrument_function)) void Dump() {
    const char* path = std::getenv("SC4_FUNC_COVERAGE");
    if (!path || !*path) return;
    std::FILE* f = std::fopen(path, "w");
    if (!f) return;
    for (std::size_t i = 0; i < kSlots; ++i) {
        const std::uintptr_t a = __atomic_load_n(&gSeen[i], __ATOMIC_RELAXED);
        if (a) std::fprintf(f, "%zx\n", static_cast<std::size_t>(a - gBase));
    }
    std::fclose(f);
    const char* epath = std::getenv("SC4_FUNC_EDGES");
    if (!gEdges || !epath || !*epath) return;
    std::FILE* e = std::fopen(epath, "w");
    if (!e) return;
    for (std::size_t i = 0; i < kEdgeSlots; ++i) {
        const std::uintptr_t fn = __atomic_load_n(&gEdgeFn[i], __ATOMIC_RELAXED);
        const std::uintptr_t site = __atomic_load_n(&gEdgeSite[i], __ATOMIC_RELAXED);
        if (fn && site) std::fprintf(e, "%zx %zx\n", static_cast<std::size_t>(fn - gBase), static_cast<std::size_t>(site - gBase));
    }
    std::fclose(e);
}

__attribute__((no_instrument_function)) int FindBase(dl_phdr_info* info, std::size_t, void*) {
    if (!info->dlpi_name || !info->dlpi_name[0]) {   // the executable itself
        gBase = info->dlpi_addr;
        return 1;
    }
    return 0;
}

struct Init {
    __attribute__((no_instrument_function)) Init() {
        dl_iterate_phdr(&FindBase, nullptr);
        const char* e = std::getenv("SC4_FUNC_EDGES");
        gEdges = e && *e;
        std::atexit(&Dump);
    }
} gInit;

}  // namespace

extern "C" {

__attribute__((no_instrument_function)) static void RecordEdge(std::uintptr_t fn, std::uintptr_t site) {
    std::size_t i = ((fn >> 4) * 0x9e3779b97f4a7c15ull ^ (site * 0xc2b2ae3d27d4eb4full)) >> 43;
    for (std::size_t probe = 0; probe < 64; ++probe, i = (i + 1) & (kEdgeSlots - 1)) {
        std::uintptr_t cur = __atomic_load_n(&gEdgeFn[i], __ATOMIC_RELAXED);
        if (cur == fn && __atomic_load_n(&gEdgeSite[i], __ATOMIC_RELAXED) == site) return;
        if (cur == 0) {
            if (__atomic_compare_exchange_n(&gEdgeFn[i], &cur, fn, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
                __atomic_store_n(&gEdgeSite[i], site, __ATOMIC_RELAXED);
                return;
            }
        }
    }
}

__attribute__((no_instrument_function)) void __cyg_profile_func_enter(void* fn, void* site) {
    if (gEdges) RecordEdge(reinterpret_cast<std::uintptr_t>(fn), reinterpret_cast<std::uintptr_t>(site));
    const std::uintptr_t a = reinterpret_cast<std::uintptr_t>(fn);
    std::size_t i = (a >> 4) * 0x9e3779b97f4a7c15ull >> 44;
    for (;;) {
        std::uintptr_t cur = __atomic_load_n(&gSeen[i], __ATOMIC_RELAXED);
        if (cur == a) return;
        if (cur == 0) {
            if (__atomic_compare_exchange_n(&gSeen[i], &cur, a, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) return;
            if (cur == a) return;
        }
        i = (i + 1) & (kSlots - 1);
    }
}

__attribute__((no_instrument_function)) void __cyg_profile_func_exit(void*, void*) {}

}
