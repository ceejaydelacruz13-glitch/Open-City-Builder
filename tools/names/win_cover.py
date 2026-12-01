#!/usr/bin/env python3
# Phase 6l, coverage: which unnamed Windows (GOG 1.1.641) functions the retail program runs.
#   python3 -I tools/names/win_cover.py --list OUT [--new-only] [--paired]   the open functions that are confirmed entry points
#                                    (--paired: and the functions the map pairs with port code)
#                                    (called directly, or a class table slot) -> OUT; --new-only leaves out what an
#                                    earlier run already reached, so each run watches less
#   python3 -I tools/names/win_cover.py --import HITS NAME [HITS NAME ...]   adds stages of a run, in order, to
#                                    re/names/win-cover.tsv: a function belongs to the first stage that reached it
#   python3 -I tools/names/win_cover.py [--top N]                 the report: what retail runs among the open functions
# One command does a whole run: tools/cover/run.sh. A function that never runs in any scenario is not proven dead:
# the scenarios are the limit of what this says.
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

COVER = os.path.join(W.N, 'win-cover.tsv')


def ledger():
    return {c[0]: c for c in W.rows(W.LEDGER)}


def linear_starts():
    """the instruction starts of llvm-objdump's linear sweep of the exe (cached in scratch/cover/linear-starts.txt)"""
    import subprocess
    cache = os.path.join(W.ROOT, 'scratch', 'cover', 'linear-starts.txt')
    if not os.path.exists(cache) or os.path.getmtime(cache) < os.path.getmtime(W.EXE):
        dis = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', W.EXE], capture_output=True, text=True).stdout
        with open(cache, 'w') as f:
            for line in dis.splitlines():
                head = line.split(':', 1)[0].strip()
                if head and all(ch in '0123456789abcdef' for ch in head) and ':' in line:
                    f.write(head + '\n')
    return {int(line, 16) for line in open(cache) if line.strip()}


def patch_lengths(addrs):
    """per address the bytes of whole instructions (5 or more) that the coverage DLL moves to its stub; an address whose
    first 5 bytes hold a relative branch, a call, a return or a breakpoint, or another instruction some jump lands on,
    cannot be patched safely and is left out"""
    want = {int(a, 16) for a in addrs}
    ins = {}
    for line in open(os.path.join(W.DEEP, 'instructions.asm'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3 and len(c[0]) == 8:
            ins[int(c[0], 16)] = (c[1], c[2])
    # every address something can land on: jump and call targets, and code addresses held in data (class table slots,
    # handler tables, taken addresses); one landing inside the moved bytes would run the patch (s117: 0x00505555, a
    # table slot inside the decompiler's misread "function" 0x00505553)
    targets = set()
    for path in ('references.tsv', 'data-references.tsv'):
        for c in W.rows(os.path.join(W.DEEP, path)):
            if len(c) > 2 and len(c[1]) == 8 and ('JUMP' in c[2] or 'CALL' in c[2] or c[2] == 'DATA'):
                try:
                    targets.add(int(c[1], 16))
                except ValueError:
                    pass
    for sl in W.tables().values():
        targets.update(int(f, 16) for f in sl)
    # and every 32-bit value at any offset of the exe that points into its code: tables and immediates the decompiler
    # did not record as references (0x00505555 had four)
    import struct
    raw = open(W.EXE, 'rb').read()
    lo, hi = 0x00407000, 0x00a80000
    for shift in range(4):
        part = raw[shift:]
        for (v,) in struct.iter_unpack('<I', part[:len(part) // 4 * 4]):
            if lo <= v < hi:
                targets.add(v)
    # a second decoder: llvm-objdump's linear sweep of the code. An address it does not start an instruction at (nor any
    # of the instructions to move) lies inside a real instruction that the decompiler misread (s117: 0x00505553 is the
    # middle of `mov [eax+8], ecx` at 0x00505552)
    linear = linear_starts()
    out, unsafe = {}, 0
    for a in sorted(want):
        p, n, good = a, 0, True
        while n < 5:
            if p not in ins:
                good = False
                break
            hexb, asm = ins[p]
            b = bytes.fromhex(hexb)
            m = asm.split()[0] if asm.split() else ''
            if (p not in linear or m.startswith('J') or m in ('CALL', 'LOOP', 'LOOPZ', 'LOOPNZ', 'RET', 'RETF', 'INT3', 'INT') or
                    b[0] in (0xe8, 0xe9, 0xeb, 0xc3, 0xc2, 0xcc) or (p != a and p in targets)):
                good = False
                break
            n += len(b)
            p += len(b)
        if good and n < 32:
            out['%08x' % a] = n
        else:
            unsafe += 1
    return out, unsafe


def seen_so_far():
    seen = {}
    if os.path.exists(COVER):
        for c in W.rows(COVER):
            seen[c[0]] = c[1]
    return seen


def main():
    base, fn = W.base(), W.functions()
    callers, _ = W.calls()
    slots = W.slots()
    if '--list' in sys.argv:
        out = sys.argv[sys.argv.index('--list') + 1]
        led = ledger()
        seen = seen_so_far() if '--new-only' in sys.argv else {}
        keep = [a for a in sorted(base) if led[a][4] == 'open' and fn.get(a, 0) >= 1 and (callers.get(a) or a in slots) and a not in seen]
        if '--paired' in sys.argv:
            # also the functions the map pairs with port code: retail reaching one the port never runs is a gap
            paired = {w for f, l, n, w in W.port_defs() if w and w in W.names()}
            keep = sorted(set(keep) | {a for a in paired if fn.get(a, 0) >= 1 and a not in seen})
        lengths, unsafe = patch_lengths(keep)
        keep = [a for a in keep if a in lengths]
        with open(out, 'w', encoding='utf-8') as f:
            f.write(''.join('%s %d\n' % (a, lengths[a]) for a in keep))
        print('%d open functions to watch (%d open, %d already reached in earlier runs; %d left out: no safe 5-byte patch) -> %s' % (
            len(keep), sum(1 for a in base if led[a][4] == 'open'), len(seen), unsafe, out))
        return
    if '--rename' in sys.argv:
        # --rename OLD NEW: relabel a stage (a run whose stages were named wrongly)
        i = sys.argv.index('--rename')
        old, new = sys.argv[i + 1], sys.argv[i + 2]
        seen = seen_so_far()
        n = sum(1 for a in seen if seen[a] == old)
        with open(COVER, 'w', encoding='utf-8') as f:
            f.write('address\tfirst reached in\n')
            for a in sorted(seen):
                f.write('%s\t%s\n' % (a, new if seen[a] == old else seen[a]))
        W.write_answers('win_cover.py', [dict(address=a, evidence='retail runs it: first reached in ' + (new if s == old else s)) for a, s in seen.items()])
        print('%d functions relabeled %s -> %s' % (n, old, new))
        return
    if '--import' in sys.argv:
        # --import HITS NAME [HITS NAME ...]: stages in order; a function belongs to the first stage that reached it
        args = sys.argv[sys.argv.index('--import') + 1:]
        seen = seen_so_far()
        led = ledger()
        for hits, name in zip(args[0::2], args[1::2]):
            got = [W.a8(line.split()[0]) for line in open(hits, encoding='utf-8', errors='replace') if line.strip()]
            new = [a for a in got if a not in seen]   # paired functions too (--paired lists); answers stay with the base
            for a in new:
                seen[a] = name
            print('%-28s %5d new functions reached, %7d bytes' % (name, len(new), sum(fn.get(a, 0) for a in new)))
        with open(COVER, 'w', encoding='utf-8') as f:
            f.write('address\tfirst reached in\n')
            for a in sorted(seen):
                f.write('%s\t%s\n' % (a, seen[a]))
        W.write_answers('win_cover.py', [dict(address=a, evidence='retail runs it: first reached in ' + s) for a, s in seen.items() if a in base])
        return
    # the report: what retail runs among the open functions
    seen = seen_so_far()
    led = ledger()
    opn = [a for a in base if led[a][4] == 'open']
    watch = [a for a in opn if callers.get(a) or a in slots]
    ran = [a for a in opn if a in seen]
    print('open %d (%d bytes); with a confirmed entry %d; retail has run %d of them (%d bytes) so far' % (
        len(opn), sum(base[a] for a in opn), len(watch), len(ran), sum(base[a] for a in ran)))
    by = collections.Counter(seen[a] for a in ran)
    for k, v in sorted(by.items()):
        print('  first reached in %-24s %5d functions %8d bytes' % (k, v, sum(base[a] for a in ran if seen[a] == k)))
    g = collections.defaultdict(lambda: [0, 0])
    for a in ran:
        o = led[a][2] or '(no owner)'
        g[o][0] += 1
        g[o][1] += base[a]
    print('by owner (top 25 by bytes):')
    for o, (n, b) in sorted(g.items(), key=lambda kv: -kv[1][1])[:25]:
        print('  %7d bytes %4d functions  %s' % (b, n, o))
    top = int(sys.argv[sys.argv.index('--top') + 1]) if '--top' in sys.argv else 30
    print('largest open functions retail runs:')
    for a in sorted(ran, key=lambda a: -base[a])[:top]:
        print('  %s %6d B  %-34s %s' % (a, base[a], (led[a][2] or '')[:34], seen[a]))


if __name__ == '__main__':
    main()
