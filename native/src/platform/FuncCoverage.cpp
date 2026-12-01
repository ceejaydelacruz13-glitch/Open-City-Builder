// Function coverage of the port, for comparing with the original's (tools/cover). Linked only into the coverage build
// (scripts/build_linux_game.sh cover), whose objects are compiled with -finstrument-functions (before inlining, so an
// inlined copy reports as its own function; -after-inlining missed them, s117): every
// function entry calls __cyg_profile_func_enter, which records the function's address once. At exit the addresses go
// to the file SC4_FUNC_COVERAGE names (one hex address per line, relative to the executable's load address), which
// tools/names/port_cover.py turns into names with the executable's symbol table.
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
        std::atexit(&Dump);
    }
} gInit;

}  // namespace

extern "C" {

__attribute__((no_instrument_function)) void __cyg_profile_func_enter(void* fn, void*) {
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
