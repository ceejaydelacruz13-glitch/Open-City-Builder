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


def idiom(x):
    """why an integer the decompile shows is the compiler's arithmetic and not a value of the source ('' = it is one)"""
    if x[0] != 'i':
        return ''
    v = x[1]
    if v >= 0xff000000:
        return 'a small negative number'
    if v & 0x80000000 and ((v & 0x7fffffff) + 1) & (v & 0x7fffffff) == 0:
        return 'signed remainder mask'
    if v & 0xffffff00 == 0x40000000 or v in (0x3fffffff, 0x1fffffff, 0x7fffffff, 0x0fffffff, 0x7ffffffe, 0x3ffffffe):
        return 'container size limit'
    for k in range(24, 45):
        d = round((1 << k) / v) if v else 0
        if 3 <= d <= 4096 and abs(v * d - (1 << k)) <= d:
            return 'division by %d as a multiplication' % d
        if v & 0x80000000:
            d2 = round((1 << k) / (v | (1 << 32))) if k > 33 else 0
            if 3 <= d2 <= 4096 and abs((v | (1 << 32)) * d2 - (1 << k)) <= d2:
                return 'division by %d as a multiplication' % d2
    return ''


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
        gone = sorted(x for x in vals if not in_port(x) and not idiom(x))
        # a bool set in the low byte of a register that still holds an ID: the value differs from another one of the
        # function (or from one within 0x20 of it) only in its low byte, which is 0 or 1
        ints = {x[1] for x in vals if x[0] == 'i'}
        gone = [x for x in gone if not (x[0] == 'i' and (x[1] - 1) in ints)]      # a switch's bound: case N is tested as < N + 1
        gone = [x for x in gone if not (x[0] == 'i' and (x[1] & 0xff) in (0, 1) and any(
            u != x[1] and abs((u & 0xffffff00) - (x[1] & 0xffffff00)) <= 0x100 for u in ints))]
        if gone:
            stat['a value the port has nowhere'] += 1
            ids = [x for x in gone if x[0] == 'i']
            missing.append((len(ids), len(gone), base[a], a, owner.get(a, ''), gone, ss))
    for k, v in stat.most_common():
        print('%-40s %6d' % (k, v))
    # tier 1: an ID whose family (the top 24 bits) the port has nowhere; tier 2: only IDs next to ones the port has (a
    # range the port may test as base + count)
    fam = {x[1] >> 8 for x in cmp.all_consts if x[0] == 'i'}
    # IDs the port's sources spell anywhere, comments included: the porter knew the value (tier 3)
    spelled = set()
    for root, _, files in os.walk(os.path.join(W.ROOT, 'native', 'src')):
        for name in files:
            if name.endswith(('.h', '.cpp', '.inc')):
                for m in re.finditer(r'0x0*([0-9a-fA-F]{5,8})\b', open(os.path.join(root, name), encoding='utf-8', errors='replace').read()):
                    spelled.add(int(m.group(1), 16))
    tiered = []
    known = 0
    for nid, n, size, a, o, gone, ss in missing:
        gone = [x for x in gone if not (x[0] == 'i' and x[1] in spelled)]
        if not gone:
            known += 1
            continue
        lone = [x for x in gone if x[0] == 'i' and (x[1] >> 8) not in fam]
        tiered.append((len(lone), len(gone), size, a, o, gone, ss))
    missing = tiered
    missing.sort(key=lambda m: (-m[0], -m[1], -m[2]))
    print('tier 1 (an ID family the port has nowhere): %d functions; tier 2: %d; every value named in a port comment: %d' % (sum(1 for m in missing if m[0]), sum(1 for m in missing if not m[0]), known))
    with open(os.path.join(W.N, 'win-missing.tsv'), 'w', encoding='utf-8') as f:
        f.write('address\tbytes\towner\tvalues nowhere in the port\tstrings\tnamed callers\ttier\n')
        for nid, n, size, a, o, gone, ss in missing:
            cs = sorted({W.plain(named[c]) for c in callers.get(a, ()) if c in named})[:4]
            f.write('%s\t%d\t%s\t%s\t%s\t%s\t%d\n' % (a, size, o, ' '.join(cmp.fmt(x) for x in gone), ' | '.join(s[:40] for s in ss[:4]), ', '.join(cs), 1 if nid else 2))
    print('with an ID the port has nowhere: %d; floats only: %d' % (sum(1 for m in missing if m[0]), sum(1 for m in missing if not m[0])))
    for nid, n, size, a, o, gone, ss in missing[:45]:
        print('%s %6d B %-34s %s' % (a, size, o[:34], ' '.join(cmp.fmt(x) for x in gone)[:90]))


if __name__ == '__main__':
    main()
