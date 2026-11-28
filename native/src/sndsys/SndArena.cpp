#include "sndsys/SndArena.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#endif

namespace sndsys {

namespace detail {
std::uint8_t* gArena = nullptr;

namespace {
std::atomic<std::uint32_t> gFaults{0};
}

void Fault(Addr a, std::uint32_t bytes, bool write) {
    if (gFaults.fetch_add(1) < 8) {
        std::fprintf(stderr, "sndsys: %s of %u bytes outside the arena at %08x\n", write ? "write" : "read", bytes, a);
    }
}
}  // namespace detail

namespace {

std::mutex gHeapLock;
std::map<Addr, std::uint32_t> gUsed;   // block start -> size (rounded)
std::uint32_t gMapped = 0;

std::mutex gStackLock;
bool gStackTaken[kStackCount] = {};

struct ThreadStack {
    int slot = -1;
    Addr top = 0;   // grows downward from the slot's end
    ~ThreadStack() {
        if (slot < 0) return;
        std::lock_guard<std::mutex> guard(gStackLock);
        gStackTaken[slot] = false;
    }
};
thread_local ThreadStack tStack;

ThreadStack& Stack() {
    if (tStack.slot < 0) {
        std::lock_guard<std::mutex> guard(gStackLock);
        for (int i = 0; i < kStackCount; ++i) {
            if (!gStackTaken[i]) {
                gStackTaken[i] = true;
                tStack.slot = i;
                tStack.top = kStackBase + static_cast<Addr>(i + 1) * kStackSize;
                break;
            }
        }
    }
    return tStack;
}

}  // namespace

bool ArenaInit() {
    static std::once_flag once;
    std::call_once(once, [] {
#if defined(__unix__) || defined(__APPLE__)
        void* p = mmap(nullptr, kArenaSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        detail::gArena = p == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(p);
#else
        detail::gArena = static_cast<std::uint8_t*>(std::calloc(kArenaSize, 1));
#endif
    });
    return detail::gArena != nullptr;
}

std::uint32_t Faults() { return detail::gFaults.load(); }

void Memcpy(Addr dst, Addr src, std::uint32_t bytes) {
    if (bytes == 0) return;
    std::uint8_t* d = detail::At(dst, bytes, true);
    const std::uint8_t* s = detail::At(src, bytes, false);
    if (d && s) std::memcpy(d, s, bytes);
}
void Memmove(Addr dst, Addr src, std::uint32_t bytes) {
    if (bytes == 0) return;
    std::uint8_t* d = detail::At(dst, bytes, true);
    const std::uint8_t* s = detail::At(src, bytes, false);
    if (d && s) std::memmove(d, s, bytes);
}
void Memset(Addr dst, int value, std::uint32_t bytes) {
    if (bytes == 0) return;
    if (std::uint8_t* d = detail::At(dst, bytes, true)) std::memset(d, value, bytes);
}
std::uint32_t Strlen(Addr s) {
    std::uint32_t n = 0;
    while (rd8(s + n) != 0) {
        if (++n > 0x100000) break;
    }
    return n;
}
void Strcpy(Addr dst, Addr src) { Memcpy(dst, src, Strlen(src) + 1); }
void CopyIn(Addr dst, const void* src, std::uint32_t bytes) {
    if (bytes == 0) return;
    if (std::uint8_t* d = detail::At(dst, bytes, true)) std::memcpy(d, src, bytes);
}
void CopyOut(void* dst, Addr src, std::uint32_t bytes) {
    if (bytes == 0) return;
    if (const std::uint8_t* s = detail::At(src, bytes, false)) std::memcpy(dst, s, bytes);
}

// First fit over the heap; blocks are 16-byte aligned and zero-filled when handed out.
Addr MapBlock(std::uint32_t bytes) {
    if (!ArenaInit()) return 0;
    const std::uint32_t size = (bytes + 15u) & ~15u;
    if (size == 0) return 0;
    std::lock_guard<std::mutex> guard(gHeapLock);
    Addr cursor = kHeapBase;
    const Addr end = kArenaBase + (kArenaSize - 0x10u);
    for (const auto& [start, used] : gUsed) {
        if (start - cursor >= size) break;
        cursor = start + used;
    }
    if (cursor < kHeapBase || end - cursor < size) return 0;
    gUsed.emplace(cursor, size);
    gMapped += size;
    std::memset(detail::gArena + (cursor - kArenaBase), 0, size);
    return cursor;
}

void UnmapBlock(Addr a) {
    std::lock_guard<std::mutex> guard(gHeapLock);
    auto it = gUsed.find(a);
    if (it == gUsed.end()) return;
    gMapped -= it->second;
    gUsed.erase(it);
}

std::uint32_t MappedBytes() {
    std::lock_guard<std::mutex> guard(gHeapLock);
    return gMapped;
}

Frame::Frame(std::uint32_t bytes) {
    ArenaInit();
    ThreadStack& s = Stack();
    saved_ = s.top;
    if (s.slot < 0) return;   // more threads than stacks: at_ stays 0 (every access faults)
    const Addr floor = kStackBase + static_cast<Addr>(s.slot) * kStackSize;
    const std::uint32_t size = (bytes + 15u) & ~15u;
    if (s.top - floor < size) return;
    s.top -= size;
    at_ = s.top;
    std::memset(detail::gArena + (at_ - kArenaBase), 0, size);
}

Frame::~Frame() {
    ThreadStack& s = Stack();
    if (s.slot >= 0) s.top = saved_;
}

}  // namespace sndsys
