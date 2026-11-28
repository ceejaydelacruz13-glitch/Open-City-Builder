// The sound library's globals, at their original addresses inside the arena's data window (see SndArena.h), and the
// original code addresses the library stores as function pointers.
#pragma once
#include "sndsys/SndArena.h"

namespace sndsys {

// --- zero-initialized state (__bss / __common) ---
constexpr Addr g_sndgs = DataAddr(0x00c6f3e0);            // 0x240: system state, options block at +0, see below
constexpr Addr g_SNDIrandseed = DataAddr(0x00c6f620);
constexpr Addr g_sndaztospkr = DataAddr(0x00c6f640);      // 0x400
constexpr Addr g_sndvoicereserved = DataAddr(0x00c6fa40);
constexpr Addr g_sndaems = DataAddr(0x00c6fa60);          // 0x60: AEMS state
constexpr Addr g_snddrv = DataAddr(0x00c6fac0);           // 0x40: driver state
constexpr Addr g_sndmutex = DataAddr(0x00c6fb00);
constexpr Addr g_conlist = DataAddr(0x00c6fb20);
constexpr Addr g_modlist = DataAddr(0x00c6fb24);
constexpr Addr g_filehead = DataAddr(0x00c6fb40);
constexpr Addr g_sndfxnummodules = DataAddr(0x00c6fb78);
constexpr Addr g_sndfb = DataAddr(0x00c6fba0);
constexpr Addr g_validstructoutputs = DataAddr(0x00c6fd40);
constexpr Addr g_lastoutputchannels = DataAddr(0x00c6fd44);
constexpr Addr g_pheaderinfo = DataAddr(0x00c6fd58);
constexpr Addr g_sndfx = DataAddr(0x00c6fd60);            // 0xc20
constexpr Addr g_sndmix = DataAddr(0x00c70980);           // 0x220: software mixer state
constexpr Addr g_sndss = DataAddr(0x00c70bc0);
constexpr Addr g_sndpps = DataAddr(0x00c70c40);           // 0x3a0: packet players
constexpr Addr g_sfdss = DataAddr(0x00c70fe0);
constexpr Addr g_s8toftable = DataAddr(0x00c71000);       // 256 floats: signed 8-bit sample -> float

// --- initialized data (__data), installed by InstallInitialData ---
constexpr Addr g_sndcents = DataAddr(0x00abe4c0);
constexpr Addr g_SNDIrandseedorig = DataAddr(0x00abe5c0);
constexpr Addr g_aemscompinfo = DataAddr(0x00abe660);     // 8 bytes per AEMS component type
constexpr Addr g_fxdefault = DataAddr(0x00abe780);
constexpr Addr g_dsvoltab = DataAddr(0x00abe7a0);
constexpr Addr g_sndds = DataAddr(0x00abe8a0);            // 0x18a0: DirectSound driver state (all zero at start)
constexpr Addr g_mapchannel = DataAddr(0x00ac0140);
constexpr Addr g_SNDMIXfxv2inited = DataAddr(0x00ac0218);
constexpr Addr g_filtersizetable = DataAddr(0x00ac0220);
constexpr Addr g_coeff_table = DataAddr(0x00ac0260);
constexpr Addr g_bitmask = DataAddr(0x00ac0360);
constexpr Addr g_decode_table = DataAddr(0x00ac03a0);
constexpr Addr g_index_table = DataAddr(0x00ac0500);
constexpr Addr g_filtermodsizetable = DataAddr(0x00ac0700);
constexpr Addr g_tablecopyto = DataAddr(0x00ac0740);
constexpr Addr g_xatablef = DataAddr(0x00ac0c60);         // SND::xatablef: 16 shifts x 16 nibbles (floats)
constexpr Addr g_xafilterf = DataAddr(0x00ac1060);        // SND::xafilterf: 4 + 4 predictor coefficients
constexpr Addr g_sndsintbl = DataAddr(0x00ac1080);
constexpr Addr g_snddefaultenvelope = DataAddr(0x00ac12a0);
constexpr Addr g_sndpantoazimuthtab = DataAddr(0x00ac12c0);

// _sndgs fields used across the library.
namespace gs {
constexpr std::uint32_t kInited = 0x168;        // u8: SNDSYSI_init succeeded
constexpr std::uint32_t kNumUserCallbacks = 0x16e;   // s8
constexpr std::uint32_t kCpu = 0x16f;           // u8: SNDI_detectcpu
constexpr std::uint32_t kUserCallbacks = 0x1a8; // code addresses
constexpr std::uint32_t kBankTable = 0x1d8;     // Addr: 8 bytes per bank (BANKVER5*, busy flag)
constexpr std::uint32_t kMemory = 0x204;        // Addr: the SNDMEMI header
}  // namespace gs

// Copies the original's initialized tables into the data window (idempotent; ArenaInit first).
void InstallInitialData();

}  // namespace sndsys
