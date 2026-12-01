#!/usr/bin/env python3
# Phase 6l, coverage: which unnamed Windows (GOG 1.1.641) functions the retail program runs.
#   python3 -I tools/names/win_cover.py --list OUT       the open functions that are confirmed entry points (called
#                                                        directly, or a class table slot) -> OUT, one address per line
#   python3 -I tools/names/win_cover.py --import HITS NAME   adds a run's hits (tools/cover's ob-cover-hits.txt) to
#                                                        re/names/win-cover.tsv under the scenario NAME, writes them as
#                                                        evidence rows, and prints the open functions that ran
# The run: bash tools/cover/build.sh, then
#   OB_HOOK_DLL=build/cover/version.dll OB_COVER_LIST=<OUT> tools/run-original.sh --hook --plain --seconds N
# (with OB_ACTIONS for the scenario). A function that never runs in any scenario is not proven dead: the scenarios are
# the limit of what this says.
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

COVER = os.path.join(W.N, 'win-cover.tsv')


def ledger():
    return {c[0]: c for c in W.rows(W.LEDGER)}


def main():
    base, fn = W.base(), W.functions()
    callers, _ = W.calls()
    slots = W.slots()
    if '--list' in sys.argv:
        out = sys.argv[sys.argv.index('--list') + 1]
        led = ledger()
        keep = [a for a in sorted(base) if led[a][4] == 'open' and fn.get(a, 0) >= 1 and (callers.get(a) or a in slots)]
        with open(out, 'w', encoding='utf-8') as f:
            f.write('\n'.join(keep) + '\n')
        print('%d open functions with a confirmed entry (of %d open) -> %s' % (len(keep), sum(1 for a in base if led[a][4] == 'open'), out))
        return
    if '--import' in sys.argv:
        i = sys.argv.index('--import')
        hits, name = sys.argv[i + 1], sys.argv[i + 2]
        got = [W.a8(line.split()[0]) for line in open(hits, encoding='utf-8', errors='replace') if line.strip()]
        seen = collections.defaultdict(list)
        if os.path.exists(COVER):
            for c in W.rows(COVER):
                seen[c[0]] = c[1].split(',')
        for a in got:
            if a in base and name not in seen[a]:
                seen[a].append(name)
        with open(COVER, 'w', encoding='utf-8') as f:
            f.write('address\tscenarios that reach it\n')
            for a in sorted(seen):
                f.write('%s\t%s\n' % (a, ','.join(seen[a])))
        W.write_answers('win_cover.py', [dict(address=a, evidence='retail runs it: ' + ', '.join(s)) for a, s in seen.items()])
        led = ledger()
        ran = sorted(((int(led[a][1]), a, led[a][2]) for a in seen if led[a][4] == 'open'), reverse=True)
        print('%s: %d hits, %d of them unnamed functions of the phase; open functions retail runs so far: %d (%d bytes)' % (
            name, len(got), sum(1 for a in got if a in base), len(ran), sum(r[0] for r in ran)))
        for b, a, o in ran[:40]:
            print('  %s %6d B  %s' % (a, b, o))


if __name__ == '__main__':
    main()
