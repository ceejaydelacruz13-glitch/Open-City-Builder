#!/usr/bin/env python3
# Phase 6l, coverage: which unnamed Windows (GOG 1.1.641) functions the retail program runs.
#   python3 -I tools/names/win_cover.py --list OUT [--new-only]   the open functions that are confirmed entry points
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
        with open(out, 'w', encoding='utf-8') as f:
            f.write('\n'.join(keep) + '\n')
        print('%d open functions to watch (%d open, %d already reached in earlier runs) -> %s' % (
            len(keep), sum(1 for a in base if led[a][4] == 'open'), len(seen), out))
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
            new = [a for a in got if a in base and a not in seen]
            for a in new:
                seen[a] = name
            print('%-28s %5d new functions reached, %7d bytes' % (name, len(new), sum(base[a] for a in new)))
        with open(COVER, 'w', encoding='utf-8') as f:
            f.write('address\tfirst reached in\n')
            for a in sorted(seen):
                f.write('%s\t%s\n' % (a, seen[a]))
        W.write_answers('win_cover.py', [dict(address=a, evidence='retail runs it: first reached in ' + s) for a, s in seen.items()])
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
