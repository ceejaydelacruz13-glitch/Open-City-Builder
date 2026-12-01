#!/usr/bin/env python3
# Messages, Windows (GOG 1.1.641) against the port: every message handler the map pairs (Class::DoMessage, and the
# other names that take a message: DoMessage2, HandleMessage, ...) gets the message IDs its Windows body tests (compares
# and switch cases with a value of 0x10000 or more, the decompiler's negative spelling turned back into the ID) and the
# IDs the paired port body holds. A Windows ID the port body lacks is listed as:
#   elsewhere   the port has it in another function (the handling may have moved)
#   nowhere     no port source holds it: a message the original handles and the port drops
#   python3 -I tools/names/msg_diff.py [--all]     -> re/names/msg-diff.tsv and a summary
import collections
import importlib.util
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

OUT = os.path.join(W.ROOT, 'scratch', 'win-compare')
argv = sys.argv
sys.argv = [argv[0], os.path.join(OUT, 'msgdiff-tmp')]
spec = importlib.util.spec_from_file_location('compare', os.path.join(W.ROOT, 'tools', 'names', 'compare.py'))
cmp = importlib.util.module_from_spec(spec)
_stdout = sys.stdout
sys.stdout = open(os.devnull, 'w')
spec.loader.exec_module(cmp)
sys.stdout = _stdout
sys.argv = argv

HANDLER = re.compile(r'::(DoMessage\w*|HandleMessage\w*|ProcessMessage\w*|OnMessage\w*|DoWinProcMessage|DoWinMsg)$')
# only an equality test or a case names a message; < and > are the bounds of a range or of a bisected switch
TEST = re.compile(r'(?:==|!=|case)\s*\(?(?:\([a-z ]+\*?\))?\s*(-?0x[0-9a-f]{5,8})\b')


def win_ids(text):
    out = set()
    body = text.split('{', 1)[1] if '{' in text else text
    for m in TEST.finditer(body):
        v = int(m.group(1), 16) & 0xffffffff
        if v >= 0x10000 and not (0x400000 <= v < 0xc00000):
            out.add(v)
    # a bisected switch tests "x < case + 1": a bound whose predecessor the body also tests is not a message
    bounds = {int(m.group(1), 16) & 0xffffffff for m in re.finditer(r'<\s*\(?(?:\([a-z ]+\*?\))?\s*(-?0x[0-9a-f]{5,8})\b', body)}
    return {v for v in out if not (v in bounds and (v - 1) in out)}


def main():
    named = W.names()
    rows, summary = [], collections.Counter()
    all_port = {x[1] for x in cmp.all_consts if x[0] == 'i'}
    for f, line, name, win in W.port_defs():
        if not win or win not in named or not HANDLER.search(name):
            continue
        wtext = W.decompile(win)
        if not wtext:
            continue
        wids = win_ids(wtext)
        try:
            body = cmp.body_at(os.path.join(W.ROOT, f), line)
        except OSError:
            continue
        pids = {x[1] for x in cmp.norm(cmp.port_consts(body)) if x[0] == 'i'}
        missing = sorted(v for v in wids if v not in pids and not any(v + k in pids for k in (-1, 1)))
        summary['handlers'] += 1
        if not missing:
            summary['all present'] += 1
            continue
        nowhere = [v for v in missing if v not in all_port]
        summary['some elsewhere' if not nowhere else 'some nowhere'] += 1
        rows.append((len(nowhere), len(missing), name, win, '%s:%d' % (f, line), nowhere, [v for v in missing if v not in nowhere]))
    rows.sort(key=lambda r: (-r[0], -r[1]))
    with open(os.path.join(W.N, 'msg-diff.tsv'), 'w', encoding='utf-8') as fo:
        fo.write('port handler\twindows\tport at\tids the port has nowhere\tids in another port function\n')
        for nz, nm, name, win, at, nowhere, elsewhere in rows:
            fo.write('%s\t%s\t%s\t%s\t%s\n' % (name, win, at, ' '.join('0x%08x' % v for v in nowhere), ' '.join('0x%08x' % v for v in elsewhere)))
    print(', '.join('%s %d' % kv for kv in summary.most_common()))
    for nz, nm, name, win, at, nowhere, elsewhere in rows[:40]:
        if nz:
            print('  %-50s %s  nowhere: %s' % (name[:50], win, ' '.join('0x%08x' % v for v in nowhere)[:80]))


if __name__ == '__main__':
    main()
