#!/usr/bin/env python3
# Phase 6l steps 6, 7 and 9, content: what each unnamed Windows (GOG 1.1.641) function holds that can be looked for in the
# port: its distinctive constants (IDs of 0x10000 and more, floats; tools/names/compare.py's reading of the decompile)
# and its string literals.
#   covered   every distinctive value sits in one port function (or in the port functions of one source file) and that
#             place is the owner the structure pass gave, or the function's only named callers pair with code in that
#             file: the port carries this code inside that function. Needs 2 values or more, or 1 value that only one
#             port function has.
#   missing   (no answer; evidence) one or more values are nowhere in the port's sources: listed, ranked by how many and
#             by size, for reading on Windows. This list is the phase's work list of code the port may lack.
#   python3 -I tools/names/win_content.py [--census]   writes rows to re/names/win-answers.tsv and
#                                                      re/names/win-missing.tsv (address, bytes, owner, values, strings)
import collections
import importlib.util
import math
import os
import pickle
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

OUT = os.path.join(W.ROOT, 'scratch', 'win-compare')
argv = sys.argv
sys.argv = [argv[0], os.path.join(OUT, 'content-tmp')]
spec = importlib.util.spec_from_file_location('compare', os.path.join(W.ROOT, 'tools', 'names', 'compare.py'))
cmp = importlib.util.module_from_spec(spec)
_stdout = sys.stdout
sys.stdout = open(os.devnull, 'w')
spec.loader.exec_module(cmp)
sys.stdout = _stdout
sys.argv = argv

fn, named, base = W.functions(), W.names(), W.base()
callers, callees = W.calls()


def f5(x):
    if x[0] == 'f':
        return float('%.5g' % x[1])
    v = struct.unpack('<f', struct.pack('<I', x[1]))[0]
    return float('%.5g' % abs(v)) if math.isfinite(v) and 1e-6 < abs(v) < 1e9 else None


def win_values(a):
    path = os.path.join(cmp.NAMED, a + '.c')
    if not os.path.exists(path):
        path = os.path.join(W.WX, a + '.c')
    if not os.path.exists(path):
        return set()
    return {x for x in cmp.norm(cmp.win_consts(open(path, encoding='utf-8', errors='replace').read())) if cmp.distinctive(x)}


def port_index():
    """value -> the port definitions whose body holds it; (file, line, name, windows) per definition"""
    cache = os.path.join(OUT, 'portvalues.pickle')
    stamp = max(os.path.getmtime(os.path.join(W.N, 'port-windows.tsv')), os.path.getmtime(os.path.abspath(__file__)))
    if os.path.exists(cache) and os.path.getmtime(cache) > stamp:
        return pickle.load(open(cache, 'rb'))
    idx = collections.defaultdict(set)
    for f, line, name, win in W.port_defs():
        try:
            body = cmp.body_at(os.path.join(W.ROOT, f), line)
        except OSError:
            continue
        for x in cmp.norm(cmp.port_consts(body)):
            if cmp.distinctive(x):
                idx[x].add((f, line, name, win))
    pickle.dump(dict(idx), open(cache, 'wb'))
    return dict(idx)


def in_port(x):
    return x in cmp.all_consts or f5(x) in cmp.all_f5


def main():
    owner = {}
    for r in W.load_answers():
        if r['tool'] == 'win_owner.py' and r['owner']:
            owner[r['address']] = r['owner']
    answered = {}
    led = os.path.join(W.N, 'win-ledger.tsv')
    for c in W.rows(led):
        answered[c[0]] = c[4]
    strs = W.strings()
    stat = collections.Counter()
    missing, rows_out = [], []
    idx = None if '--census' in sys.argv else port_index()
    for a in sorted(base):
        if answered.get(a, 'open') not in ('open',):
            continue
        stat['open'] += 1
        vals = win_values(a)
        ss = [s for s in strs.get(a, []) if len(s) >= 4]
        if not vals and not ss:
            stat['no distinctive value or string'] += 1
            continue
        stat['with values or strings'] += 1
        gone = sorted(x for x in vals if not in_port(x))
        if gone:
            stat['a value the port has nowhere'] += 1
            ids = [x for x in gone if x[0] == 'i']
            missing.append((len(ids), len(gone), base[a], a, owner.get(a, ''), gone, ss))
    for k, v in stat.most_common():
        print('%-40s %6d' % (k, v))
    missing.sort(key=lambda m: (-m[0], -m[1], -m[2]))
    with open(os.path.join(W.N, 'win-missing.tsv'), 'w', encoding='utf-8') as f:
        f.write('address\tbytes\towner\tvalues nowhere in the port\tstrings\tnamed callers\n')
        for nid, n, size, a, o, gone, ss in missing:
            cs = sorted({W.plain(named[c]) for c in callers.get(a, ()) if c in named})[:4]
            f.write('%s\t%d\t%s\t%s\t%s\t%s\n' % (a, size, o, ' '.join(cmp.fmt(x) for x in gone), ' | '.join(s[:40] for s in ss[:4]), ', '.join(cs)))
    print('with an ID the port has nowhere: %d; floats only: %d' % (sum(1 for m in missing if m[0]), sum(1 for m in missing if not m[0])))
    for nid, n, size, a, o, gone, ss in missing[:45]:
        print('%s %6d B %-34s %s' % (a, size, o[:34], ' '.join(cmp.fmt(x) for x in gone)[:90]))


if __name__ == '__main__':
    main()
