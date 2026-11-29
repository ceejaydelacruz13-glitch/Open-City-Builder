// AEMS, the audio event interpreter (i386 0x0058a6c4..0x0058d7a8 and 0x00596d44..0x00597308).
//
// The SYSTEM blob ("AE", resource 0x6b955c37) lists input parameters, triggers, events and globals; the MODULE BANKS
// ("AB" files) hold modules, each a graph of components, plus the sound banks the player components play from. The game
// begins an event: its begin triggers create an instance of the target module (or poke an input of running instances),
// its parameters are clamped and written into component inputs; every 10 ms tick (the 100 Hz server) each active
// instance runs its components in order, copies outputs along its links and is destroyed when its last component's
// input goes positive. Ending an event fires its end triggers the same way.
//
// Layouts (offsets as the original's; every pointer is an arena address after the in-place fix-up):
//   _sndaems  +0 next event handle, +4 tick length in ms (10), +8 the system, +0xc module bank table (16), +0x14 global
//             values, +0x18 / +0x1c / +0x20 / +0x24 player handlers (+0x20 = SNDAEMSI_updateplayerbank, set by
//             _SNDAEMS_linkbank), +0x2b send callback count, +0x2c send callbacks
//   system    +8 s16 input parameters (0x18 each at +0x10: min, max, +0x10 s16 module bank id, +0x14 u16 module,
//             +0x16 u16 component), +0xa s16 triggers (0x10 each at +0x14: +0 s16 bank id, +2 s16 module id, +4 key,
//             +8 s16 bank id (resolved), +0xc u16 module, +0xe u16 component, 0 = create an instance), +0xc s16 events
//             (0x20 each at +0x18: +0 s16 parameter count, +4 parameter lists, +8 / +0x10 / +0x18 begin / poke / end
//             trigger lists, each {Addr indices, s16 count}), +0xe s16 globals (8 each at +0x1c)
//   module bank  +2 version, +0xc module count, +0x10 modules (0x14 each before version 8, 0x1c from 8), +0x14 s16 id,
//             +0x18 s16 MIDI sequences, +0x1a s16 streams, +0x1c / +0x24 the two sound banks, +0x2c / +0x34 their
//             records, +0x30 runtime block {bank handle, bank handle, name, user value}
//   module    +0 s16 id, +2 s16 instance slots, +4 s16 components, +6 s16 update group (0 timer, 1 immediate), +8 event,
//             +0xc static components, +0x10 runtime {+0 instance slots, +4 s16 live instances, +8 component offsets},
//             +0x14 link count, +0x18 update count
//   component (static)   +4 u8 type, +5 u8 inputs, +6 u8 output lists, +8 output lists {Addr links, s16 count}, then
//             per type; _aemscompinfo[type] = {update function, u8 static size, u8 dynamic size, s16 value kind}
//   component (instance) +0 its static component, +4 u8 runs, +5 u8 linked, +6 u16 links, +8 links {from, to},
//             +0xc inputs, +0x10 the value, then per type
//   instance  +0 event handle, +4 u8 active, +8 first component, +0xc update count, +0x10 update list, +0x14 links,
//             +0x18 the last component (its input ends the instance)
#include "sndsys/SndSys.h"

#include <cstdio>

#include "platform/Unwired.h"

namespace sndsys {

namespace {

Addr System() { return rd32(g_sndaems + 8); }
Addr ModuleBanks() { return rd32(g_sndaems + 0xc); }

// The module record of module `index` in module bank `bank` (0x14 bytes before version 8, 0x1c from it on).
Addr ModuleAt(Addr bank, std::uint32_t index) {
    if (rds8(bank + 2) < 8) return rd32(bank + 0x10) + index * 0x14;
    return index * 0x1c + rd32(bank + 0x10);
}

// The module bank whose id (+0x14) is `id`, 0 when none is loaded.
Addr FindModuleBank(std::int16_t id) {
    Addr slot = ModuleBanks();
    for (int i = 0; i < 0x10; ++i, slot += 4) {
        const Addr bank = rd32(slot);
        if (bank != 0 && rds16(bank + 0x14) == id) return bank;
    }
    return 0;
}

std::uint32_t StaticSize(std::uint32_t type) { return rd8(g_aemscompinfo + 4 + type * 8); }
std::uint32_t DynamicSize(std::uint32_t type) { return rd8(g_aemscompinfo + 5 + type * 8); }

// Writes `value` into input `component` of every instance of `module` (optionally only those of event `handle`) and marks
// them to run. Returns whether any instance took it.
bool PokeInstances(Addr module, std::uint32_t component, std::int32_t value, bool onlyHandle, std::int32_t handle) {
    bool any = false;
    std::int32_t count = rds16(module + 2);
    for (std::int32_t i = 0; i < count; ++i) {
        const Addr instance = rd32(rd32(rd32(module + 0x10)) + static_cast<Addr>(i) * 4);
        if (instance == 0) continue;
        if (onlyHandle && rds32(instance) != handle) continue;
        const Addr offset = rd32(rd32(rd32(module + 0x10) + 8) + component * 4);
        wr32(rd32(instance + 8) + 0x10 + offset, static_cast<std::uint32_t>(value));
        wr8(instance + 4, 1);
        any = true;
        count = rds16(module + 2);
    }
    return any;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// system and module banks
// ---------------------------------------------------------------------------------------------------------------

// _SNDAEMS_linkbank @ 0x005972ec: bank patches (player values 0x4000..0x7fff) play through SNDAEMSI_updateplayerbank.
void _SNDAEMS_linkbank() { wr32(g_sndaems + 0x20, code::SNDAEMSI_updateplayerbank); }

// _SNDAEMSI_addsystem @ 0x0058a8a8: fix the system blob's offsets up into pointers and start the 10 ms tick.
std::int32_t _SNDAEMSI_addsystem(Addr system) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    _SNDAEMS_linkbank();
    _SNDSYS_entercritical();
    wr32(g_sndaems + 8, system);
    wr32(g_sndgs + 0x1b8, code::SNDAEMSI_restore);
    wr32(g_sndaems, 0);
    wr32(g_sndaems + 4, 10);
    _SNDSYS_add100hzclient(code::AEMSI_timerupdate);
    wr8(g_sndaems + 0x2b, 0);
    wr32(g_sndaems + 8, system);
    wr32(system + 0x10, rd32(system + 0x10) + system);
    wr32(System() + 0x14, rd32(System() + 0x14) + system);
    wr32(System() + 0x18, rd32(System() + 0x18) + system);
    wr32(System() + 0x1c, rd32(System() + 0x1c) + system);
    Addr s = System();
    for (std::int32_t e = 0; e < rds16(s + 0xc); ++e) {
        const Addr event = static_cast<Addr>(e) * 0x20 + rd32(s + 0x18);
        wr32(event + 4, rd32(event + 4) + system);
        for (std::int32_t p = 0; p < rds16(event); ++p) {
            const Addr list = static_cast<Addr>(p) * 8 + rd32(event + 4);
            wr32(list, rd32(list) + system);
        }
        wr32(event + 8, rd32(event + 8) + system);
        wr32(event + 0x10, rd32(event + 0x10) + system);
        wr32(event + 0x18, rd32(event + 0x18) + system);
        s = System();
    }
    for (std::int32_t g = 0; g < rds16(s + 0xe); ++g) {
        const Addr list = static_cast<Addr>(g) * 8 + rd32(System() + 0x1c);
        wr32(list, rd32(list) + system);
        s = System();
    }
    if (rds16(s + 0xe) > 0) {
        const Addr values = _SNDMEMI_allocz(rds16(s + 0xe) << 2);
        wr32(g_sndaems + 0x14, values);
        Memset(values, 0, static_cast<std::uint32_t>(rds16(System() + 0xe) << 2));
    }
    const Addr banks = _SNDMEMI_allocz(0x40);
    wr32(g_sndaems + 0xc, banks);
    Memset(banks, 0, 0x40);
    _SNDSYS_leavecritical();
    return 0;
}

// _SNDAEMSI_removesystem @ 0x0058ab2c: stop the tick and drop every module bank.
std::int32_t _SNDAEMSI_removesystem() {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    _SNDSYS_entercritical();
    wr8(g_sndaems + 0x2b, 0);
    if (System() != 0) {
        _SNDSYS_remove100hzclient(code::AEMSI_timerupdate);
        for (std::int32_t i = 0; i < 0x10; ++i) {
            if (rd32(ModuleBanks() + static_cast<Addr>(i) * 4) != 0) _SNDAEMSI_removemodulebank(i);   // via _SNDAEMS_removemodulebank
        }
        _SNDMEMI_free(ModuleBanks());
        wr32(g_sndaems + 0xc, 0);
        if (rds16(System() + 0xe) > 0) _SNDMEMI_free(rd32(g_sndaems + 0x14));
        wr32(g_sndaems + 0x14, 0);
        wr32(g_sndaems + 8, 0);
    }
    _SNDSYS_leavecritical();
    return 0;
}

// _SNDAEMSI_restore @ 0x0058a890: through _SNDAEMS_removesystem.
void _SNDAEMSI_restore() { _SNDAEMSI_removesystem(); }

// SNDAEMSI_addmodulebank(void*, char*, int, void* (*)(void*, int, int)) @ 0x0058a6c4: register the module bank's sound
// banks, let the caller place the bank (the game's allocator answers the same memory), resolve the modules and take a
// free slot of the 16. Returns the slot.
std::int32_t SNDAEMSI_addmodulebank(Addr bank, Addr name, std::int32_t user, std::uint32_t allocator) {
    Frame frame(8);
    const Addr handle1 = frame.at();
    const Addr handle2 = frame.at() + 4;
    wr32(handle1, 0xffffffffu);
    wr32(handle2, 0xffffffffu);
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    const std::uint32_t total = rd32(bank + 4);
    const std::uint32_t head = (total - rd32(bank + 0x28)) - rd32(bank + 0x20);
    std::int32_t slot = 0;
    for (Addr p = ModuleBanks(); slot != 0x10 && rd32(p) != 0; p += 4) ++slot;
    std::int32_t first = 0;
    if (rd32(bank + 0x1c) != 0) {
        first = _SNDbankadd(handle1, rd32(bank + 0x1c) + bank);
        if (first < 0) return first;
    }
    std::int32_t second = 0;
    if (rd32(bank + 0x24) != 0) {
        second = _SNDbankadd(handle2, rd32(bank + 0x24) + bank);
        if (second < 0) return second;
    }
    // The size asked of the allocator: the whole file, or (when one of the two banks answered 7) the module part plus
    // that bank's header.
    std::uint32_t size = total;
    if (first == 0 || second == 0) {
        if (first == 7) size = static_cast<std::uint32_t>(_SNDbankheadersize(rds32(handle1))) + head;
        else if (second == 7) size = static_cast<std::uint32_t>(_SNDbankheadersize(rds32(handle2))) + head;
    }
    const Addr placed = CallModuleBankMalloc(allocator, bank, size, total);
    if (placed != bank) {   // the game's allocator returns the bank itself, so this copy never runs in the game
        Memcpy(placed, bank, head);
        if (rd32(placed + 0x1c) != 0) _SNDbankheadercopy(placed + head, rds32(handle1));
        bank = placed;
        if (rd32(placed + 0x24) != 0 && second >= 0) {
            _SNDbankheadercopy(static_cast<Addr>(_SNDbankheadersize(rds32(handle2))) + placed + head, rds32(handle2));
        }
    }
    _SNDAEMSI_resolvemodulebank(bank, name, user);
    wr32(rd32(bank + 0x30), rd32(handle1));
    wr32(rd32(bank + 0x30) + 4, rd32(handle2));
    wr32(ModuleBanks() + static_cast<Addr>(slot) * 4, bank);
    return slot;
}

// _SNDAEMSI_resolvemodulebank @ 0x0058abec: fix the module bank's offsets up into pointers, give every module its
// runtime block (instance slots, component offsets) and link the system's input parameters and triggers that address
// this bank to its modules and components.
void _SNDAEMSI_resolvemodulebank(Addr b, Addr name, std::int32_t user) {
    _SNDSYS_entercritical();
    const Addr runtime = _SNDMEMI_allocz(0x10);
    wr32(b + 0x30, runtime);
    for (Addr i = 0; i < 0x10; i += 4) wr32(runtime + i, 0);
    if (rd32(b + 0x2c) != 0) {
        wr32(b + 0x2c, rd32(b + 0x2c) + b);
        for (std::int32_t i = 0; i < rds16(b + 0x18); ++i) {
            const Addr record = static_cast<Addr>(i) * 0xc + rd32(b + 0x2c);
            wr32(record + 8, rd32(record + 8) + b);
            wr32(record, 0);
        }
    }
    if (rds8(b + 2) > 4 && rd32(b + 0x34) != 0) wr32(b + 0x34, rd32(b + 0x34) + b);
    wr32(b + 0x10, rd32(b + 0x10) + b);
    for (std::int32_t m = 0; m < rds32(b + 0xc); ++m) {
        const Addr module = ModuleAt(b, static_cast<std::uint32_t>(m));
        const Addr dyn = _SNDMEMI_allocz(0xc);
        wr32(module + 0x10, dyn);
        wr16(dyn + 4, 0);
        const Addr slots = _SNDMEMI_allocz(rds16(module + 2) << 2);
        wr32(rd32(module + 0x10), slots);
        for (std::int32_t i = 0; i < rds16(module + 2); ++i) wr32(rd32(rd32(module + 0x10)) + static_cast<Addr>(i) * 4, 0);
        wr32(rd32(module + 0x10) + 8, _SNDMEMI_allocz(rds16(module + 4) << 2));
        Addr comp = b + rd32(module + 0xc);
        wr32(module + 0xc, comp);
        std::uint32_t offset = 0;
        for (std::int32_t c = 0; c < rds16(module + 4); ++c) {
            const Addr lists = b + rd32(comp + 8);
            wr32(comp + 8, lists);
            for (std::uint32_t l = 0; l < rd8(comp + 6); ++l) {
                const Addr list = l * 8 + rd32(comp + 8);
                wr32(list, rd32(list) + b);
            }
            const std::uint8_t type = rd8(comp + 4);
            if (type == 4) {          // player: its patch list, shared lists are fixed up once
                const Addr list = b + rd32(comp + 0xc);
                wr32(comp + 0xc, list);
                const std::uint32_t entries = rd32(list);
                if (entries < b) wr32(list, entries + b);
                wr32(comp + 0x10, b);
            } else if (type == 6) {   // envelope
                wr32(comp + 0xc, rd32(comp + 0xc) + b);
            } else if (type == 8) {   // random with weights
                if (rd32(comp + 0x14) != 0) wr32(comp + 0x14, rd32(comp + 0x14) + b);
            } else if (type == 0x11) {   // table
                wr32(comp + 0xc, rd32(comp + 0xc) + b);
            } else if (type == 0x1e) {   // table2
                wr32(comp + 0xc, b + rd32(comp + 0xc));
            } else if (type == 0x19) {   // state generator
                wr32(comp + 0x10, rd32(comp + 0x10) + b);
            }
            // types 5..0x20: the original's jump table only byte-swaps (no-ops on little-endian builds)
            wr32(rd32(rd32(module + 0x10) + 8) + static_cast<Addr>(c) * 4, offset);
            offset += DynamicSize(rd8(comp + 4));
            comp += StaticSize(rd8(comp + 4));
        }
    }
    Addr s = System();
    for (std::int32_t p = 0; p < rds16(s + 8); ++p) {
        const Addr param = static_cast<Addr>(p) * 0x18 + rd32(s + 0x10);
        if (rds16(param + 8) != rds16(b + 0x14)) continue;
        for (std::int32_t m = 0; m < rds32(b + 0xc); ++m) {
            const Addr module = ModuleAt(b, static_cast<std::uint32_t>(m));
            if (rds16(module) != rds16(param + 10)) continue;
            Addr comp = rd32(module + 0xc);
            for (std::int32_t c = 0; c < rds16(module + 4); ++c) {
                if (rd32(comp) == rd32(param + 0xc)) {
                    wr16(param + 0x10, rd16(param + 8));
                    wr16(param + 0x14, static_cast<std::uint32_t>(m));
                    wr16(param + 0x16, static_cast<std::uint32_t>(c));
                    m = rds32(b + 0xc);
                    break;
                }
                comp += StaticSize(rd8(comp + 4));
            }
        }
        s = System();
    }
    for (std::int32_t t = 0; t < rds16(s + 10); ++t) {
        const Addr trigger = static_cast<Addr>(t) * 0x10 + rd32(s + 0x14);
        if (rds16(trigger) != rds16(b + 0x14)) continue;
        for (std::int32_t m = 0; m < rds32(b + 0xc); ++m) {
            const Addr module = ModuleAt(b, static_cast<std::uint32_t>(m));
            if (rds16(module) != rds16(trigger + 2)) continue;
            Addr comp = rd32(module + 0xc);
            for (std::int32_t c = 0; c < rds16(module + 4); ++c) {
                if (rd32(comp) == rd32(trigger + 4)) {
                    wr16(trigger + 8, rd16(trigger));
                    wr16(trigger + 0xc, static_cast<std::uint32_t>(m));
                    wr16(trigger + 0xe, static_cast<std::uint32_t>(c));
                    m = rds32(b + 0xc);
                    break;
                }
                comp += StaticSize(rd8(comp + 4));
            }
        }
        s = System();
    }
    if (name == 0 || rd8(name) == 0) {
        wr32(rd32(b + 0x30) + 8, 0);
    } else {
        const Addr copy = _SNDMEMI_allocz(static_cast<std::int32_t>(Strlen(name) + 1));
        wr32(rd32(b + 0x30) + 8, copy);
        Strcpy(copy, name);
    }
    wr32(rd32(b + 0x30) + 0xc, static_cast<std::uint32_t>(user));
    _SNDSYS_leavecritical();
}

// _SNDAEMSI_removemodulebank @ 0x0058c81e: unlink the system from the bank, destroy every instance, free the runtime
// blocks and remove its sound banks.
std::int32_t _SNDAEMSI_removemodulebank(std::int32_t slot) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    _SNDSYS_entercritical();
    const Addr b = rd32(ModuleBanks() + static_cast<Addr>(slot) * 4);
    if (rd32(rd32(b + 0x30) + 8) != 0) _SNDMEMI_free(rd32(rd32(b + 0x30) + 8));
    Addr s = System();
    for (std::int32_t p = 0; p < rds16(s + 8); ++p) {
        const Addr param = rd32(s + 0x10) + static_cast<Addr>(p) * 0x18;
        if (rds16(param + 8) == rds16(b + 0x14)) {
            wr16(param + 0x10, 0xffff);
            s = System();
        }
    }
    for (std::int32_t t = 0; t < rds16(s + 10); ++t) {
        const Addr trigger = static_cast<Addr>(t) * 0x10 + rd32(s + 0x14);
        if (rds16(trigger) == rds16(b + 0x14)) {
            wr16(trigger + 8, 0xffff);
            s = System();
        }
    }
    for (std::int32_t m = 0; m < rds32(b + 0xc); ++m) {
        const Addr module = ModuleAt(b, static_cast<std::uint32_t>(m));
        Addr dyn = rd32(module + 0x10);
        std::int32_t count = rds16(module + 2);
        for (std::int32_t i = 0; i < count; ++i) {
            const Addr instance = rd32(rd32(dyn) + static_cast<Addr>(i) * 4);
            if (instance == 0) continue;
            _SNDAEMSI_destroyinstance(module, rds32(instance));
            dyn = rd32(module + 0x10);
            count = rds16(module + 2);
        }
        _SNDMEMI_free(rd32(dyn + 8));
        _SNDMEMI_free(rd32(rd32(module + 0x10)));
        _SNDMEMI_free(rd32(module + 0x10));
    }
    Addr runtime = rd32(b + 0x30);
    if (rds32(runtime) > -1) {
        _SNDbankremove(rds32(runtime));
        runtime = rd32(b + 0x30);
    }
    if (rds32(runtime + 4) > -1) {
        _SNDbankremove(rds32(runtime + 4));
        runtime = rd32(b + 0x30);
    }
    _SNDMEMI_free(runtime);
    wr32(ModuleBanks() + static_cast<Addr>(slot) * 4, 0);
    _SNDSYS_leavecritical();
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// events, parameters, globals
// ---------------------------------------------------------------------------------------------------------------

// _SNDAEMSI_stuffparam @ 0x0058b3e2: parameter `index` of `event`: each input parameter it feeds clamps the value (the
// clamped value carries on to the next one) and writes it into the target component input of the instances of event
// handle `handle` (or every instance when the module does not belong to this event). 0 when any instance took it.
std::int32_t _SNDAEMSI_stuffparam(std::int32_t value, std::int32_t event, std::int32_t index, std::int32_t handle) {
    const Addr list = rd32(static_cast<Addr>(event) * 0x20 + 4 + rd32(System() + 0x18)) + static_cast<Addr>(index) * 8;
    std::int32_t result = -8;
    for (std::int32_t i = 0; i < rds16(list + 4); ++i) {
        const Addr param = rd32(System() + 0x10) + rd32(rd32(list) + static_cast<Addr>(i) * 4) * 0x18;
        std::int32_t v = rds32(param + 4);
        if (value <= rds32(param + 4) && (v = rds32(param), rds32(param) <= value)) v = value;
        const Addr bank = FindModuleBank(rds16(param + 0x10));
        if (bank != 0) {
            const Addr module = ModuleAt(bank, rd16(param + 0x14));
            if (PokeInstances(module, rd16(param + 0x16), v, event == rds32(module + 8), handle)) result = 0;
        }
        value = v;
    }
    return result;
}

// _SNDAEMSI_setglobal @ 0x0058b58e: the same for global `index` on every instance; the last clamped value is stored.
std::int32_t _SNDAEMSI_setglobal(std::int32_t index, std::int32_t value) {
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    if (!(index < rds16(System() + 0xe))) return -8;
    const Addr list = rd32(System() + 0x1c) + static_cast<Addr>(index) * 8;
    for (std::int32_t i = 0; i < rds16(list + 4); ++i) {
        const Addr param = rd32(System() + 0x10) + rd32(rd32(list) + static_cast<Addr>(i) * 4) * 0x18;
        std::int32_t v = rds32(param + 4);
        if (value <= rds32(param + 4) && (v = rds32(param), rds32(param) <= value)) v = value;
        const Addr bank = FindModuleBank(rds16(param + 0x10));
        if (bank != 0) PokeInstances(ModuleAt(bank, rd16(param + 0x14)), rd16(param + 0x16), v, false, 0);
        value = v;
    }
    wr32(rd32(g_sndaems + 0x14) + static_cast<Addr>(index) * 4, static_cast<std::uint32_t>(value));
    return 0;
}

// _SNDAEMSI_stufftrigger @ 0x0058d37e: fire the begin (kind 0), poke (1) or end (2) triggers of `event`. A begin trigger
// on component 0 creates an instance; other triggers set their component's input to 1 in the matching instances.
std::int32_t _SNDAEMSI_stufftrigger(std::int32_t event, std::int32_t kind, std::int32_t handle) {
    const Addr e = static_cast<Addr>(event) * 0x20 + rd32(System() + 0x18);
    const Addr list = kind == 0 ? e + 8 : (kind == 1 ? e + 0x10 : e + 0x18);
    std::int32_t result = -8;
    std::int32_t created = 0;
    for (std::int32_t i = 0; i < rds16(list + 4); ++i) {
        const Addr trigger = rd32(rd32(list) + static_cast<Addr>(i) * 4) * 0x10 + rd32(System() + 0x14);
        const Addr bank = FindModuleBank(rds16(trigger + 8));
        if (bank == 0) continue;
        const Addr module = ModuleAt(bank, rd16(trigger + 0xc));
        const std::uint32_t component = rd16(trigger + 0xe);
        if (event == rds32(module + 8)) {
            if (component == 0) {
                if (kind == 0) {
                    created = _SNDAEMSI_createinstance(bank, module, handle);
                    if (created > -1) {
                        PokeInstances(module, 0, 1, true, handle);
                        result = created;
                    }
                }
                continue;
            }
            if (PokeInstances(module, component, 1, true, handle)) result = 0;
        } else {
            if (PokeInstances(module, component, 1, false, 0)) result = 0;
        }
    }
    if (result < 0) {
        if (created > -1) created = result;
        result = created;
    }
    return result;
}

// _SNDAEMSI_beginevent @ 0x0058d694: event = {index, parameters...}. Returns the new handle (or the error).
std::int32_t _SNDAEMSI_beginevent(Addr event) {
    const std::int32_t index = rds32(event);
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    std::int32_t handle = rds32(g_sndaems);
    wr32(g_sndaems, static_cast<std::uint32_t>(handle + 1 > -1 ? handle + 1 : 0));
    std::int32_t triggered = _SNDAEMSI_stufftrigger(index, 0, handle);
    std::int32_t params = -8;
    for (std::int32_t i = 0; i < rds16(rd32(System() + 0x18) + static_cast<Addr>(index) * 0x20); ++i) {
        if (_SNDAEMSI_stuffparam(rds32(event + static_cast<Addr>(i + 1) * 4), index, i, handle) == 0) params = 0;
    }
    if (triggered < 0) {
        if (params > -1) triggered = handle;
        handle = triggered;
    } else {
        for (std::int32_t g = 0; g < rds16(System() + 0xe); ++g) {
            _SNDAEMSI_setglobal(g, rds32(rd32(g_sndaems + 0x14) + static_cast<Addr>(g) * 4));
        }
    }
    _SNDAEMSI_updatemodules(1);
    return handle;
}

// _SNDAEMSI_endevent @ 0x0058d5f6
std::int32_t _SNDAEMSI_endevent(std::int32_t handle, Addr event) {
    const std::int32_t index = rds32(event);
    if (rd8(g_sndgs + gs::kInited) == 0) return -10;
    for (std::int32_t i = 0; i < rds16(static_cast<Addr>(index) * 0x20 + rd32(System() + 0x18)); ++i) {
        _SNDAEMSI_stuffparam(rds32(event + static_cast<Addr>(i + 1) * 4), index, i, handle);
    }
    _SNDAEMSI_stufftrigger(index, 2, handle);
    _SNDAEMSI_updatemodules(1);
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// instances
// ---------------------------------------------------------------------------------------------------------------

// _SNDAEMSI_createinstance @ 0x0058d0a4: one block holds the instance header, every component's dynamic state, inputs
// and per-type buffers; the components are then linked (reordermodule / reordermodule2).
std::int32_t _SNDAEMSI_createinstance(Addr bank, Addr module, std::int32_t handle) {
    const Addr dyn = rd32(module + 0x10);
    if (!(rds16(dyn + 4) < rds16(module + 2))) return -9;
    std::int32_t slot = 0;
    while (slot < rds16(module + 2) && rd32(rd32(dyn) + static_cast<Addr>(slot) * 4) != 0) ++slot;
    const std::int32_t tick = rds32(g_sndaems + 4);
    Addr comp = rd32(module + 0xc);
    std::uint32_t dynamicTotal = 0;
    std::uint32_t size = 0x1c;
    for (std::int32_t c = 0; c < rds16(module + 4); ++c) {
        const std::uint8_t type = rd8(comp + 4);
        const std::uint32_t d = DynamicSize(type);
        dynamicTotal += d;
        size += d + static_cast<std::uint32_t>(rd8(comp + 5)) * 4;
        if (type == 10 || type == 0x1d) {
            size += rd32(comp + 0xc) * 4;
        } else if (type == 0x13) {
            size += 4 + static_cast<std::uint32_t>(rds32(comp + 0xc) / tick) * 2;
        } else if (type == 8) {
            if (rd32(comp + 0x14) == 0 && rd8(comp + 0x18) == 2) size += 4 + static_cast<std::uint32_t>(rds32(comp + 0x10) - rds32(comp + 0xc)) * 2;
        } else if (type == 0x19) {
            size += 2 + rd32(comp + 0xc) * 2;
        }
        comp += StaticSize(type);
    }
    const Addr block = _SNDMEMI_allocz(static_cast<std::int32_t>(size));
    wr32(rd32(dyn) + static_cast<Addr>(slot) * 4, block);
    const Addr instance = rd32(static_cast<Addr>(slot) * 4 + rd32(rd32(module + 0x10)));
    Memset(block, 0, size);
    wr8(instance + 4, 0);
    wr32(instance, static_cast<std::uint32_t>(handle));
    Addr d = block + 0x1c;
    wr32(instance + 8, d);
    Addr extra = d + dynamicTotal;
    comp = rd32(module + 0xc);
    for (std::int32_t c = 0; c < rds16(module + 4); ++c) {
        wr32(d, comp);
        wr32(d + 0xc, extra);
        extra += static_cast<Addr>(rd8(comp + 5)) * 4;
        const std::uint8_t type = rd8(comp + 4);
        if (type == 10) {
            wr32(d + 0x10, extra);
            extra += rd32(comp + 0xc) * 4;
        } else if (type == 0x13) {
            wr32(d + 0x14, extra);
            const Addr end = extra + static_cast<Addr>(rds32(comp + 0xc) / tick) * 2;
            Addr next = end + 2;
            if (next & 2) next = end + 4;
            wr32(d + 0x18, extra);
            wr32(d + 0x1c, extra);
            extra = next;
        } else if (type == 8) {
            if (rd32(comp + 0x14) == 0 && rd8(comp + 0x18) == 2) {
                wr32(d + 0x14, extra);
                extra += 2 + static_cast<Addr>(rds32(comp + 0x10) - rds32(comp + 0xc)) * 2;
                if (extra & 2) extra += 2;
            }
        } else if (type == 0x19) {
            wr32(d + 0x14, extra);
            extra += rd32(comp + 0xc) * 2;
            if (extra & 2) extra += 2;
        } else if (type == 0x12) {
            wr32(d + 0x14, 0xffffffffu);
        } else if (type == 0x1c) {
            wr32(d + 0x14, static_cast<std::uint32_t>(handle));
        } else if (type == 0x1d) {
            wr32(d + 0x14, static_cast<std::uint32_t>(handle));
            wr32(d + 0x18, extra);
            extra += rd32(comp + 0xc) * 4;
        } else if (type == 0x1f) {
            const Addr aligned = (d + 0x27u) & 0xfffffff8u;
            wr32(d + 0x34, aligned);
            wr32(d + 0x38, aligned + 8);
        } else if (type == 7) {
            wr32(d + 0x10, rd8(comp + 0x14) == 0 ? rd32(comp + 0x10) : rd32(comp + 0xc));
        }
        d += DynamicSize(rd8(comp + 4));
        comp += StaticSize(rd8(comp + 4));
    }
    wr8(instance + 4, 1);
    wr16(rd32(module + 0x10) + 4, rd16(rd32(module + 0x10) + 4) + 1u);
    if (rds8(bank + 2) < 8) _SNDAEMSI_reordermodule(module, instance);
    else _SNDAEMSI_reordermodule2(module, instance);
    return 0;
}

// _SNDAEMSI_reordermodule2 @ 0x0058ca1a (module banks from version 8 on): build the instance's update list (components
// with inputs or outputs, except type 0x14 constants, in order) and its link table; a constant's value is written straight
// into the inputs it feeds.
void _SNDAEMSI_reordermodule2(Addr module, Addr instance) {
    wr32(instance + 0xc, rd32(module + 0x18));
    Addr update = _SNDMEMI_allocz((rds32(module + 0x18) + rds32(module + 0x14) * 2) * 4);
    wr32(instance + 0x10, update);
    if (rd32(module + 0x14) == 0) wr32(instance + 0x14, 0);
    else wr32(instance + 0x14, update + rd32(module + 0x18) * 4);
    Addr d = rd32(instance + 8);
    const Addr offsets = rd32(rd32(module + 0x10) + 8);
    wr32(instance + 0x18, d + rd32(offsets - 4 + static_cast<Addr>(rds16(module + 4)) * 4));
    std::int32_t links = 0;
    for (std::int32_t c = 0; c < rds16(module + 4); ++c) {
        const Addr comp = rd32(d);
        wr16(d + 6, 0);
        if (rd8(comp + 5) == 0) {
            if (rd8(comp + 4) != 0x14) {
                wr32(update, d);
                update += 4;
            }
            wr32(d + 8, rd32(instance + 0x14) + static_cast<Addr>(links) * 8);
            for (std::uint32_t l = 0; l < rd8(comp + 6); ++l) {
                const Addr list = rd32(comp + 8) + l * 8;
                for (std::int32_t k = 0; k < rds16(list + 4); ++k) {
                    const Addr link = rd32(list) + static_cast<Addr>(k) * 4;
                    const Addr target = rd32(instance + 8) + rd32(offsets + static_cast<Addr>(rd16(link)) * 4);
                    if (rd8(comp + 4) == 0x14) {
                        const std::uint32_t input = rd16(link + 2);
                        const Addr inputs = rd32(target + 0xc);
                        wr32(inputs + input * 4, static_cast<std::uint32_t>(_AEMSI_getcomponentvalue(d, static_cast<std::int32_t>(l))));
                    } else {
                        ++links;
                        wr32(rd32(d + 8) + 4 + static_cast<Addr>(rd16(d + 6)) * 8, rd32(target + 0xc) + static_cast<Addr>(rd16(link + 2)) * 4);
                        const std::uint32_t n = rd16(d + 6);
                        wr32(rd32(d + 8) + n * 8, _AEMSI_getcomponentvaladdr(d, static_cast<std::int32_t>(l)));
                        wr16(d + 6, n + 1);
                    }
                }
            }
        } else {
            wr32(update, d);
            update += 4;
            wr32(d + 8, rd32(instance + 0x14) + static_cast<Addr>(links) * 8);
            for (std::uint32_t l = 0; l < rd8(comp + 6); ++l) {
                const Addr list = rd32(comp + 8) + l * 8;
                for (std::int32_t k = 0; k < rds16(list + 4); ++k) {
                    const Addr link = rd32(list) + static_cast<Addr>(k) * 4;
                    ++links;
                    const Addr target = rd32(instance + 8) + rd32(offsets + static_cast<Addr>(rd16(link)) * 4);
                    wr32(rd32(d + 8) + 4 + static_cast<Addr>(rd16(d + 6)) * 8, rd32(target + 0xc) + static_cast<Addr>(rd16(link + 2)) * 4);
                    const std::uint32_t n = rd16(d + 6);
                    wr32(rd32(d + 8) + n * 8, _AEMSI_getcomponentvaladdr(d, static_cast<std::int32_t>(l)));
                    wr16(d + 6, n + 1);
                }
            }
        }
        wr8(d + 5, 1);
        wr8(d + 4, rd8(comp + 5));
        d += DynamicSize(rd8(comp + 4));
    }
}

// _SNDAEMSI_reordermodule @ 0x0058cce4 (module banks before version 8): not ported yet; every shipped module bank is
// version 9.
void _SNDAEMSI_reordermodule(Addr, Addr) {
    static platform::UnwiredSite site{"sndsys: _SNDAEMSI_reordermodule (module banks before version 8)", __FILE__, __LINE__};
    platform::ReportUnwired(site);
}

// _AEMSI_getcomponentvalue @ 0x0058b6f8 / _AEMSI_getcomponentvaladdr @ 0x0058c9c8: output `index` of a component by its
// value kind (_aemscompinfo +6): 1 = the dynamic value words from +0x10, 0 = the static constant at +0xc, 2 = the
// array the dynamic +0x10 points at.
std::int32_t _AEMSI_getcomponentvalue(Addr d, std::int32_t index) {
    const std::int16_t kind = rds16(g_aemscompinfo + 6 + static_cast<Addr>(rd8(rd32(d) + 4)) * 8);
    if (kind == 1) return rds32(d + 0x10 + static_cast<Addr>(index > 0 ? index : 0) * 4);
    if (kind == 0) return rds32(rd32(d) + 0xc);
    if (kind == 2) return rds32(static_cast<Addr>(index) * 4 + rd32(d + 0x10));
    return rds32(0);   // the original dereferences null here
}
Addr _AEMSI_getcomponentvaladdr(Addr d, std::int32_t index) {
    const std::int16_t kind = rds16(g_aemscompinfo + 6 + static_cast<Addr>(rd8(rd32(d) + 4)) * 8);
    if (kind == 1) return d + 0x10 + static_cast<Addr>(index > 0 ? index : 0) * 4;
    if (kind == 0) return rd32(d) + 0xc;
    if (kind == 2) return static_cast<Addr>(index) * 4 + rd32(d + 0x10);
    return 0;
}

// _SNDAEMSI_destroyinstance @ 0x0058c51e: free the instance of event `handle`; its playing players are stopped first
// (bank patches through _SNDstop, MIDI through _sndaems+0x1c, streams purged through _sndaems+0x24).
std::int32_t _SNDAEMSI_destroyinstance(Addr module, std::int32_t handle) {
    if (rds16(rd32(module + 0x10) + 4) == 0) return -1;
    for (std::int32_t i = 0; i < rds16(module + 2); ++i) {
        const Addr slot = rd32(rd32(module + 0x10)) + static_cast<Addr>(i) * 4;
        const Addr instance = rd32(slot);
        if (instance == 0 || rds32(instance) != handle) continue;
        wr32(slot, 0);
        wr16(rd32(module + 0x10) + 4, rd16(rd32(module + 0x10) + 4) - 1u);
        Addr d = rd32(instance + 8);
        for (std::int32_t c = 0; c < rds16(module + 4); ++c) {
            const Addr comp = rd32(d);
            if (rd8(comp + 4) == 4 && rd32(d + 0x10) != 0) {
                const std::uint16_t patch = rd16(d + 0x2c);
                if (patch >= 0xc000) {
                    wr32(rd32(d + 0xc) + 0x1c, 0);
                    if (rds32(d + 0x24) > -1) {
                        static platform::UnwiredSite site{"sndsys: _SNDAEMSI_destroyinstance stream player (_SNDSTRM_purge)", __FILE__, __LINE__};
                        platform::ReportUnwired(site);
                        wr32(d + 0x1c, 0x7fffffff);
                    }
                    wr8(d + 0x2e, 0);
                    CallPlayerHandler(rd32(g_sndaems + 0x24), d);
                } else if (static_cast<std::int16_t>(patch) < 0) {
                    CallPlayerHandler(rd32(g_sndaems + 0x1c), d);
                } else if (patch >= 0x4000) {
                    _SNDstop(rds32(d + 0x1c));
                }
            }
            d += DynamicSize(rd8(comp + 4));
        }
        _SNDMEMI_free(rd32(instance + 0x10));
        _SNDMEMI_free(instance);
        return 0;
    }
    return -0xd;
}

// _SNDAEMSI_updatemodule @ 0x0058c694: run every active instance of module `index` of bank slot `bank` whose update group
// is `group`: each listed component updates, then its links copy values on; an instance whose last component has a
// positive input is destroyed.
void _SNDAEMSI_updatemodule(std::int32_t bank, std::int32_t index, std::int32_t group) {
    const Addr b = rd32(ModuleBanks() + static_cast<Addr>(bank) * 4);
    const Addr module = ModuleAt(b, static_cast<std::uint32_t>(index));
    if (rds16(module + 6) != group) return;
    std::int32_t count = rds16(module + 2);
    for (std::int32_t i = 0; i < count; ++i) {
        const Addr instance = rd32(rd32(rd32(module + 0x10)) + static_cast<Addr>(i) * 4);
        if (instance == 0 || rd8(instance + 4) == 0) continue;
        for (std::int32_t u = 0; u < rds32(instance + 0xc); ++u) {
            const Addr d = rd32(rd32(instance + 0x10) + static_cast<Addr>(u) * 4);
            CallComponentUpdate(rd32(g_aemscompinfo + static_cast<Addr>(rd8(rd32(d) + 4)) * 8), d, module);
            for (std::int32_t l = 0; l < static_cast<std::int32_t>(rd16(d + 6)); ++l) {
                const Addr link = rd32(d + 8) + static_cast<Addr>(l) * 8;
                wr32(rd32(link + 4), rd32(rd32(link)));
            }
        }
        if (rds32(rd32(rd32(instance + 0x18) + 0xc)) >= 1) _SNDAEMSI_destroyinstance(module, rds32(instance));
        count = rds16(module + 2);
    }
}

// _SNDAEMSI_updatemodules @ 0x0058c7b4
void _SNDAEMSI_updatemodules(std::int32_t group) {
    for (std::int32_t bank = 0; bank != 0x10; ++bank) {
        const Addr b = rd32(ModuleBanks() + static_cast<Addr>(bank) * 4);
        if (b == 0) continue;
        for (std::int32_t m = 0; m < rds32(b + 0xc); ++m) {
            _SNDAEMSI_updatemodule(bank, m, group);
        }
    }
}

// _AEMSI_timerupdate @ 0x0058c80a: the 100 Hz client.
void _AEMSI_timerupdate() { _SNDAEMSI_updatemodules(0); }

// The module bank allocator _SNDAEMS_addmodulebank calls (bank, size wanted, file size). The game passes
// cSC4AudioAEMSSoundBank::modulebankmalloc, which answers the bank's own memory; the engine host hands the library that
// allocator as HostModuleBankMalloc (the bank is already in the arena).
Addr CallModuleBankMalloc(std::uint32_t fn, Addr bank, std::uint32_t, std::uint32_t) {
    if (fn == code::HostModuleBankMalloc) return bank;
    static platform::UnwiredSite site{"sndsys: a module bank allocator other than the game's", __FILE__, __LINE__};
    platform::ReportUnwired(site);
    return bank;
}

}  // namespace sndsys
