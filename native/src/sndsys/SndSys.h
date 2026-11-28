// EA's SNDSYS/AEMS sound library, ported from the i386 build (0x00588d98..0x0059ab8c). The library runs over the 32-bit
// arena of SndArena.h: every pointer argument and result below is an arena address (Addr). Names are the original's.
//
// Map of the library (374 functions; the call graph from the AEMS event system down):
//   game  cSC4AudioAEMSEventSystem -> _SNDSYS_getopts/_setopts, _SNDSYSI_init, _SNDfxinitbus, _SNDmastervol,
//         _SNDSYS_entercritical/_leavecritical, _SNDSYS_restore, and the _SNDAEMS_* function pointers
//         (addsystem, addmodulebank, removemodulebank, removesystem, beginevent, endevent, setglobal)
//   SNDSYS    system: init / restore / options, the 100 Hz server (SNDSYSI_100hzserver: per-voice pitch, volume and
//             timing), voices (SNDVOICEI_*), effect buses (SNDCTRLI_*, _SNDfx*), pitch / volume math (iSNDcalc*),
//             random numbers, the pan law (SNDI_aztospkrvol), mutexes, 64-bit helpers
//   SNDMEMI   the allocator over the game's memory block (SndMem.cpp)
//   AEMS      the event interpreter: the system blob (events, layers, input parameters, triggers), module banks of
//             component graphs (_SNDAEMSI_resolvemodulebank), instances (_createinstance / _reordermodule*), event begin
//             and end (_stufftrigger / _stuffparam), the per-tick update of every component (_AEMSI_update*: oscillator,
//             envelope, random, counter, mux/demux, arithmetic, tables, delays, state generator, send, ramp, merge) and the
//             player components that start and steer bank patches (SNDAEMSI_updateplayerbank)
//   SNDBANK   sound banks (BANKVER5 inside the module bank file): _SNDbankadd / _SNDbankremove, patch lookup, the timbre
//             tag parser SNDI_parsetimbre (SndBank.cpp), and playback: _SNDBANK_play -> SNDBANKI_playpatch ->
//             SNDBANKI_playtimbre -> SNDPLATFORM_playtimbre -> SNDDRV_play
//   decoders  EA-XA (SND::CEAXABLKDecf, SND::decodexac; one-shot, looped and packet unpackers), MicroTalk (initmut /
//             decodemut and its bit reader, LPC filter and interpolator), PCM 8 / 16 bit (SndDecode.cpp)
//   SFILTER   the filter graph a software voice runs through: unpackers, the resampler (SFILTER_rsf), low / high / band
//             pass FIR8 and RC filters, resonator, splitter, amplifier, echo, the time stretcher, the mixer filter, the
//             "sarv" (software voice), "dsrv" (DirectSound hardware voice) and "dynrv" (streamed voice) drivers
//   MIX       the software mixer: voices (_MIX_playinit / _play / _stop), per-slice mixing with volume ramps
//             (_MIX_audioslice), reverb (_MIX_initreverb, SNDMIXI_fx*), interleaving into the output (_MIX_audio)
//   SNDDX / SNDDRV  the DirectSound driver: device caps, the streaming output buffer filled by SNDDX_serve from a timer
//             thread (SNDDRV_wintimer -> SNDDRV_directserver -> SNDDX_serve -> SNDDRV_mixaudio -> 100 Hz server + MIX),
//             hardware buffers for static timbres (SNDDX_create3dbuf -> SNDDX_createslot -> SNDDRV_convertsample)
//   SNDSTRM / SNDPKTPLAY  streams and packet players (AEMS stream records)
//
// What the shipped data uses: every one of the 904 timbres in the ~40 banks of SimCity_1.dat group 0x8a5971c5 is EA-XA
// (codec 10), mono or stereo, 22050 Hz. The output caps the Mac DirectSound layer reports give one render mode, 0x24 (the
// software mixer), so timbres play through MIX_playinit with the XA unpackers, never through hardware buffers.
#pragma once
#include <cstdint>

#include "sndsys/SndArena.h"
#include "sndsys/SndGlobals.h"

namespace sndsys {

// --- original code addresses stored as function pointers ---
namespace code {
constexpr std::uint32_t SFILTER_unpackxaf = 0x00593314;
constexpr std::uint32_t SFILTER_unpackgetframexaf = 0x0059338e;
constexpr std::uint32_t SFILTER_unpackxafrestore = 0x0059339a;
constexpr std::uint32_t SFILTER_unpackxafinit = 0x005933c6;
constexpr std::uint32_t SFILTER_unpackxalf = 0x00598a9c;
constexpr std::uint32_t SFILTER_unpackgetframexalf = 0x00598c98;
constexpr std::uint32_t SFILTER_unpackxalfrestore = 0x00598ca4;
constexpr std::uint32_t SFILTER_unpackxalfinit = 0x00598cd0;
constexpr std::uint32_t SFILTER_unpackf = 0x005948dc;
constexpr std::uint32_t SFILTER_unpackfgetframe = 0x005948d0;
constexpr std::uint32_t SFILTER_unpackfinit = 0x005949ce;
constexpr std::uint32_t decodexac = 0x00595b7c;
constexpr std::uint32_t decode16x87 = 0x00598d64;
constexpr std::uint32_t SNDI_New = 0x00594ffa;
constexpr std::uint32_t SNDI_Delete = 0x00595004;
constexpr std::uint32_t SNDbankremove = 0x00596480;
}  // namespace code

// Filter calls through the function pointers a filter state keeps (+0 process, +4 restore) or an init table holds.
std::int32_t CallFilterProcess(std::uint32_t fn, Addr state, std::int32_t frames, Addr in, Addr out, std::int32_t channel);
void CallFilterRestore(std::uint32_t fn, Addr state);
void CallFilterInit(std::uint32_t fn, Addr state, Addr params);
std::int32_t CallGetFrame(std::uint32_t fn, Addr state);

// --- system (SndSysCore.cpp) ---
void SNDI_mutexalloc();
void SNDI_mutexfree();
void SNDI_mutexlock();
void SNDI_mutexunlock();
void _SNDSYS_entercritical();
void _SNDSYS_leavecritical();
Addr _VirtualAlloc(Addr address, std::uint32_t bytes, std::uint32_t type, std::uint32_t protect);
void _VirtualFree(Addr address, std::uint32_t bytes, std::uint32_t type);

// --- SNDMEMI (SndMem.cpp) ---
void SNDMEMI_constrain(Addr offset, Addr gap);
void SNDMEMI_init(Addr block, std::int32_t size);
void SNDMEMI_restore();
Addr _SNDMEMI_allocz(std::int32_t bytes);
void _SNDMEMI_free(Addr p);
std::int32_t _SNDMEM_gethighwater();
Addr SNDI_New(std::uint32_t bytes);
void SNDI_Delete(Addr p);

// --- banks and timbres (SndBank.cpp) ---
std::int32_t SNDI_getb(Addr p, std::int32_t bytes);
std::int32_t SNDI_gettag(Addr info);                 // SNDTAGINFO: +0 cursor, +4 tag, +8 value, +0xc data, +0x10 length
std::int32_t SNDI_parsetimbre(Addr cursor, Addr header);   // cursor: Addr of the Addr; header: SNDIPATCHHEADER (0xa0)
std::int32_t SNDBANKI_alloc();
Addr SNDBANKI_getppatch(Addr bank, std::int32_t index);
void SNDBANKI_userdatacallback(Addr header, std::int32_t reason);
std::int32_t SNDBANKI_valid(std::int32_t bank);
std::int32_t _SNDbankadd(Addr outHandle, Addr bank);
std::int32_t _SNDbankremove(std::int32_t bank);
std::int32_t _SNDbankheadersize(std::int32_t bank);
std::int32_t _SNDbankheadercopy(Addr dst, std::int32_t bank);
std::uint32_t SNDI_validrendermode(Addr mode, Addr header);
std::int32_t SNDPLATFORM_resolvetimbre(Addr header, Addr bank);
std::int32_t SNDPLATFORM_removetimbre(Addr header);
Addr SNDDRV_addtimbre(std::uint32_t key);
void SNDDRV_removetimbre(std::uint32_t key);
Addr SNDDRV_lookuptimbre(std::uint32_t key);
std::int32_t SNDDRV_allochardwareslot();
std::int32_t SNDDX_create3dbuf(std::int32_t codec, std::int32_t rate, std::int32_t samples, std::int32_t loopStart,
                               std::int32_t loopEnd, Addr data);
std::int32_t SNDDX_createslot(std::int32_t slot);
std::int32_t SNDDX_removebuf(std::int32_t slot);
std::int32_t SNDDRV_convertsample(Addr data, std::int32_t codec, std::int32_t loopStart, std::int32_t loopEnd,
                                  std::int32_t samples, Addr out, std::int32_t bits);

// --- decoders (SndDecode.cpp) ---
namespace SND {
void CODASetNew(std::uint32_t fn);
void CODASetDelete(std::uint32_t fn);
void decodexac(Addr packet);                         // MXAPACKETF: +0 samples, +4/+8 history, +0xc source, +0x10 output
Addr CEAXABLKDecf_new();                             // operator new(0xa8) + the constructor
void CEAXABLKDecf_delete(Addr self);                 // the (empty) destructor + operator delete
std::int32_t CEAXABLKDecf_Feed(Addr self, Addr data, std::int32_t bytes, std::int32_t samples);
std::int32_t CEAXABLKDecf_Decode(Addr self, Addr outCursor, std::int32_t samples);
std::uint64_t CEAXABLKDecf_GetState(Addr self);
void CEAXABLKDecf_SetState(Addr self, Addr state);
}  // namespace SND
void _inits8toftable();
void _decode8x87(std::int32_t count, Addr in, Addr out);
void _decode16x87(std::int32_t count, Addr in, Addr out);
std::int32_t SFILTER_unpackxaf(Addr self, std::int32_t frames, Addr in, Addr out, std::int32_t channel);
std::int32_t SFILTER_unpackgetframexaf(Addr self);
void SFILTER_unpackxafrestore(Addr self);
void SFILTER_unpackxafinit(Addr self, Addr params);
std::int32_t SFILTER_unpackxalf(Addr self, std::int32_t frames, Addr in, Addr out, std::int32_t channel);
std::int32_t SFILTER_unpackgetframexalf(Addr self);
void SFILTER_unpackxalfrestore(Addr self);
void SFILTER_unpackxalfinit(Addr self, Addr params);
std::int32_t SFILTER_unpackf(Addr self, std::int32_t frames, Addr in, Addr out, std::int32_t channel);
std::int32_t SFILTER_unpackfgetframe(Addr self);
void SFILTER_unpackfinit(Addr self, Addr params);

}  // namespace sndsys
