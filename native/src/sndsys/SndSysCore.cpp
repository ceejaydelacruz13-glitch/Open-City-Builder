// SNDSYS core: the critical section and the Mac build's VirtualAlloc emulation.
#include "sndsys/SndSys.h"

#include <map>
#include <mutex>

namespace sndsys {

namespace {
// The pthread recursive mutex SNDI_mutexalloc creates (its pointer at _sndmutex); the port keeps the host mutex here
// and stores a non-zero marker in _sndmutex so the original's "is there a mutex" tests read the same.
std::recursive_mutex gMutex;
std::mutex gVirtualLock;
std::map<Addr, std::uint32_t> gVirtualRegions;   // _sVARegionMap
}  // namespace

// SNDI_mutexalloc() @ 0x0058e2f8 (PTHREAD_MUTEX_RECURSIVE)
void SNDI_mutexalloc() { wr32(g_sndmutex, 1); }
// SNDI_mutexfree() @ 0x0058e34a
void SNDI_mutexfree() {
    if (rd32(g_sndmutex) != 0) wr32(g_sndmutex, 0);
}
// SNDI_mutexlock() @ 0x0058e382 / SNDI_mutexunlock() @ 0x0058e3a6: no mutex, no locking.
void SNDI_mutexlock() {
    if (rd32(g_sndmutex) != 0) gMutex.lock();
}
void SNDI_mutexunlock() {
    if (rd32(g_sndmutex) != 0) gMutex.unlock();
}

// _SNDSYS_entercritical @ 0x00589400 / _SNDSYS_leavecritical @ 0x0058942c: the mutex plus a nesting count at
// _sndgs+0x16b.
void _SNDSYS_entercritical() {
    SNDI_mutexlock();
    wr8(g_sndgs + 0x16b, rd8(g_sndgs + 0x16b) + 1u);
}
void _SNDSYS_leavecritical() {
    wr8(g_sndgs + 0x16b, rd8(g_sndgs + 0x16b) - 1u);
    SNDI_mutexunlock();
}

// _VirtualAlloc @ 0x005897ba: an anonymous mapping remembered in _sVARegionMap. Deviation: the Mac build follows its mmap
// with mprotect(PROT_NONE), so any write into the block would fault; its only caller (SNDDRV_convertsample, the hardware
// buffer path) is never reached in the game, whose output caps list no hardware render mode. The port's block is
// writable.
Addr _VirtualAlloc(Addr, std::uint32_t bytes, std::uint32_t, std::uint32_t) {
    const Addr a = MapBlock(bytes);
    if (a == 0) return 0;
    std::lock_guard<std::mutex> guard(gVirtualLock);
    gVirtualRegions[a] = bytes;
    return a;
}

// _VirtualFree @ 0x00589734: only an address _VirtualAlloc returned is released.
void _VirtualFree(Addr address, std::uint32_t, std::uint32_t) {
    std::lock_guard<std::mutex> guard(gVirtualLock);
    auto it = gVirtualRegions.find(address);
    if (it == gVirtualRegions.end()) return;
    UnmapBlock(address);
    gVirtualRegions.erase(it);
}

// SNDI_New(unsigned long) @ 0x00594ffa / SNDI_Delete(void*) @ 0x00595004
Addr SNDI_New(std::uint32_t bytes) { return _SNDMEMI_allocz(static_cast<std::int32_t>(bytes)); }
void SNDI_Delete(Addr p) { _SNDMEMI_free(p); }

}  // namespace sndsys
