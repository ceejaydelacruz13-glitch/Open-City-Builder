// The 32-bit address space the sound library runs in.
//
// The game's sound engine is EA's SNDSYS/AEMS C library, statically linked into the original executable (i386
// 0x00588d98..0x0059ab8c, 374 functions). It was written for 32-bit machines and relies on that everywhere: the AEMS
// system blob and the sound banks are turned from file offsets into pointers in place (a 4-byte field gains the blob's
// address), runtime pointers are written into those same 4-byte fields, the engine's own allocator hands out blocks of
// the 200,000-byte memory the game gives it, state structures hold pointers and function pointers at fixed offsets, and
// callers pass stack structures by address. None of that fits a 64-bit process.
//
// The port therefore runs the library over an explicit 32-bit address space, the arena: every pointer the library stores
// or computes is an Addr (a 32-bit arena address), every load and store goes through rd*/wr*, and the code keeps the
// original's offsets and arithmetic unchanged. Layout of the arena (one reserved, lazily committed block):
//   kArenaBase + 0x1000      the data window: the original's __data/__bss/__common range 0x00ab7000..0x00c75000 at the
//                            same relative position, so a library global keeps its original layout (DataAddr(0x00c6f3e0)
//                            is _sndgs); the initialized tables are installed by InstallInitialData (SndData.cpp)
//   kStackBase               per-thread stacks for the structures the original keeps on its stack and passes by address
//   kHeapBase                blocks mapped for memory handed to the library from outside (the engine block, the system
//                            blob, the banks)
// A function pointer stored by the library keeps the ORIGINAL i386 address of the function (e.g. 0x0058c80a for
// _AEMSI_timerupdate); the callers dispatch on that value (see the Call* functions next to each family).
//
// An access outside the arena is a port defect: it is counted (Faults), logged once, reads 0 and writes nothing.
#pragma once
#include <cstdint>
#include <cstring>

namespace sndsys {

using Addr = std::uint32_t;

constexpr Addr kArenaBase = 0x10000000u;
constexpr std::uint32_t kArenaSize = 0x10000000u;          // 256 MiB reserved, committed on touch
constexpr std::uint32_t kDataOrigin = 0x00ab7000u;          // first original data address in the window
constexpr std::uint32_t kDataEnd = 0x00c75000u;
constexpr Addr kDataWindow = kArenaBase + 0x1000u;
constexpr Addr kStackBase = kArenaBase + 0x00200000u;
constexpr std::uint32_t kStackSize = 0x00040000u;           // 256 KiB per thread
constexpr int kStackCount = 8;
constexpr Addr kHeapBase = kArenaBase + 0x00400000u;

// The arena address of an original global (i386 data address).
constexpr Addr DataAddr(std::uint32_t original) { return kDataWindow + (original - kDataOrigin); }

namespace detail {
extern std::uint8_t* gArena;
void Fault(Addr a, std::uint32_t bytes, bool write);
inline std::uint8_t* At(Addr a, std::uint32_t bytes, bool write) {
    const std::uint32_t off = a - kArenaBase;
    if (off > kArenaSize - bytes || !gArena) {
        Fault(a, bytes, write);
        return nullptr;
    }
    return gArena + off;
}
}  // namespace detail

// Creates the arena on first use (idempotent). False when the block cannot be reserved.
bool ArenaInit();
// Faults seen so far (accesses outside the arena), for the tests.
std::uint32_t Faults();

// Host pointer for `bytes` bytes at `a` (null when outside the arena, which also counts a fault).
inline std::uint8_t* Host(Addr a, std::uint32_t bytes = 1) { return detail::At(a, bytes, false); }
inline float* HostF(Addr a, std::uint32_t count = 1) { return reinterpret_cast<float*>(detail::At(a, count * 4, false)); }

inline std::uint8_t rd8(Addr a) { const std::uint8_t* p = detail::At(a, 1, false); return p ? *p : 0; }
inline std::int8_t rds8(Addr a) { return static_cast<std::int8_t>(rd8(a)); }
inline std::uint16_t rd16(Addr a) {
    std::uint16_t v = 0;
    if (const std::uint8_t* p = detail::At(a, 2, false)) std::memcpy(&v, p, 2);
    return v;
}
inline std::int16_t rds16(Addr a) { return static_cast<std::int16_t>(rd16(a)); }
inline std::uint32_t rd32(Addr a) {
    std::uint32_t v = 0;
    if (const std::uint8_t* p = detail::At(a, 4, false)) std::memcpy(&v, p, 4);
    return v;
}
inline std::int32_t rds32(Addr a) { return static_cast<std::int32_t>(rd32(a)); }
inline float rdf(Addr a) {
    float v = 0;
    if (const std::uint8_t* p = detail::At(a, 4, false)) std::memcpy(&v, p, 4);
    return v;
}
inline std::uint64_t rd64(Addr a) {
    std::uint64_t v = 0;
    if (const std::uint8_t* p = detail::At(a, 8, false)) std::memcpy(&v, p, 8);
    return v;
}
inline void wr8(Addr a, std::uint32_t v) { if (std::uint8_t* p = detail::At(a, 1, true)) *p = static_cast<std::uint8_t>(v); }
inline void wr16(Addr a, std::uint32_t v) {
    const std::uint16_t x = static_cast<std::uint16_t>(v);
    if (std::uint8_t* p = detail::At(a, 2, true)) std::memcpy(p, &x, 2);
}
inline void wr32(Addr a, std::uint32_t v) { if (std::uint8_t* p = detail::At(a, 4, true)) std::memcpy(p, &v, 4); }
inline void wrf(Addr a, float v) { if (std::uint8_t* p = detail::At(a, 4, true)) std::memcpy(p, &v, 4); }
inline void wr64(Addr a, std::uint64_t v) { if (std::uint8_t* p = detail::At(a, 8, true)) std::memcpy(p, &v, 8); }

// _memcpy / _memmove / _memset / _strlen / _strcpy over arena addresses.
void Memcpy(Addr dst, Addr src, std::uint32_t bytes);
void Memmove(Addr dst, Addr src, std::uint32_t bytes);
void Memset(Addr dst, int value, std::uint32_t bytes);
std::uint32_t Strlen(Addr s);
void Strcpy(Addr dst, Addr src);
// Copies host bytes in / out.
void CopyIn(Addr dst, const void* src, std::uint32_t bytes);
void CopyOut(void* dst, Addr src, std::uint32_t bytes);

// Blocks of the arena heap for memory the library is handed from outside. Zero-filled; 16-byte aligned.
Addr MapBlock(std::uint32_t bytes);
void UnmapBlock(Addr a);
std::uint32_t MappedBytes();

// A stack frame on the calling thread's arena stack: the original's locals that are passed by address.
class Frame {
public:
    explicit Frame(std::uint32_t bytes);
    ~Frame();
    Frame(const Frame&) = delete;
    Frame& operator=(const Frame&) = delete;
    Addr at() const { return at_; }
    operator Addr() const { return at_; }

private:
    Addr at_ = 0;
    Addr saved_ = 0;
};

}  // namespace sndsys
