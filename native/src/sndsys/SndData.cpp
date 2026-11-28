// The sound library's initialized data, copied into the arena's data window at the original addresses.
#include <cstdint>
#include <mutex>

#include "sndsys/SndGlobals.h"

namespace sndsys {

namespace {
#include "sndsys/SndDataTables.inc"
}  // namespace

void InstallInitialData() {
    static std::once_flag once;
    std::call_once(once, [] {
        if (!ArenaInit()) return;
#define SND_INSTALL(address, table) CopyIn(DataAddr(address), table, sizeof table);
        SND_DATA_TABLES(SND_INSTALL)
#undef SND_INSTALL
    });
}

}  // namespace sndsys
