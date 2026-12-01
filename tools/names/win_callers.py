#!/usr/bin/env python3
# Phase 6l: run-time callers of the unnamed Windows (GOG 1.1.641) functions, from coverage runs of the original
# (tools/cover: the stub keeps the return address of the first call; hits lines "ADDRESS ORDER CALLER").
#   python3 -I tools/names/win_callers.py --import HITS [HITS...]   adds the callers to re/names/win-callers.tsv
#   python3 -I tools/names/win_callers.py                           writes roles: "called at run time from F (CLASS)"
# s117 check on a city-load run: of 3,364 callers, 2,701 are a direct caller the export knows, 230 another caller of a
# function with known callers (calls through a table), 409 the only caller anyone knows, 24 in no known function.
# An open function without an owner gets the caller's class as a hint in its role (not an answer: "used by" is not
# membership, the structure pass measured that at 276 right / 102 wrong).
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

PATH = os.path.join(W.N, 'win-callers.tsv')


def load():
    out = collections.defaultdict(set)
    if os.path.exists(PATH):
        for c in W.rows(PATH):
            out[c[0]].update(x for x in c[1].split(',') if x)
    return out


def main():
    named, base = W.names(), W.base()
    have = load()
    if '--import' in sys.argv:
        n = 0
        for hits in sys.argv[sys.argv.index('--import') + 1:]:
            for line in open(hits, encoding='utf-8', errors='replace'):
                c = line.split()
                if len(c) >= 3 and int(c[2], 16):
                    f = W.owner_of(int(c[2], 16) - 1)
                    if f and f not in have[W.a8(c[0])]:
                        have[W.a8(c[0])].add(f)
                        n += 1
        with open(PATH, 'w', encoding='utf-8') as fo:
            fo.write('function\trun-time callers\n')
            for a in sorted(have):
                fo.write('%s\t%s\n' % (a, ','.join(sorted(have[a]))))
        print('%d new caller pairs; %d functions with a run-time caller' % (n, len(have)))
        return
    led = {c[0]: c for c in W.rows(W.LEDGER)}
    out = []
    for a, cs in sorted(have.items()):
        if a not in base:
            continue
        desc = []
        classes = set()
        for f in sorted(cs):
            nm = named.get(f, '')
            c = W.class_of(nm) if nm else (led[f][2] if f in led and led[f][2] else '')
            classes.add(c)
            desc.append('%s%s' % (f, ' ' + W.plain(nm)[:50] if nm else (' (' + c + ')' if c else '')))
        hint = next(iter(classes)) if len(classes) == 1 and next(iter(classes)) else ''
        out.append(dict(address=a, role='called at run time from ' + '; '.join(desc[:3]) + (' [class hint ' + hint + ']' if hint and not led.get(a, [''] * 3)[2] else '')))
    W.write_answers('win_callers.py', out)
    print('%d open functions with a run-time caller recorded' % len(out))


if __name__ == '__main__':
    main()
