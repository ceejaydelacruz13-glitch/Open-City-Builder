#!/usr/bin/env python3
# Phase 6k step 9, the Windows side: every function of the Windows build the map does not name gets a kind, so what is
# left is the code no port function answers for.
#   library      STLport / C runtime / Lua by fingerprint (re/map/libraries.tsv)
#   initializer  a global object's initializer or teardown          thunk        a jump or an adjustor thunk
#   compiler     exception funclets, deleting destructors, fragments, padding, undisassembled stubs
#   template     a copy of an STL-style template body               folded       a stub several methods share (ledger)
#   answered     a Windows caller the ledger lists for an inlined or split-out port function
#   unneeded     a rule of re/names/unnecessary.tsv (kind win, LOW-HIGH) covers it
#   open         real code with no name: listed with the class of its named neighbors (MSVC keeps a source file's
#                functions together, so the nearest named function before and after tell whose code it is) and whether
#                named code calls it
#   python3 -I tools/names/windows_side.py      writes re/names/windows-side.tsv and re/names/windows-open-classes.tsv
import bisect
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ledger as L  # noqa: E402

N, ROOT = L.N, L.ROOT
DEEP = os.path.join(ROOT, 'scratch/downloads/sc4-research-win/artifacts/code/SimCity4-deep')

named = L.locked_names()
lib = {}
for line in open(os.path.join(ROOT, 're/map/libraries.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 2:
        lib[c[0].zfill(8)] = c[1]
census = {}
for line in open(os.path.join(ROOT, 'scratch/s18/shapes512/classes.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 3:
        census[c[0].zfill(8)] = c[2]
folded, answered = set(), set()
for a in L.load_answers().values():
    ws = [w.zfill(8) for w in a['windows'].split(',') if w]
    (folded if a['answer'] == 'folded' else answered).update(ws)
ranges = []
for kind, pat, reason, _ in L.load_rules():
    if kind == 'win':
        lo, hi = pat.split('-')
        ranges.append((int(lo, 16), int(hi, 16)))
callers = collections.defaultdict(set)
for line in open(os.path.join(DEEP, 'calls.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 3 and c[0] != 'caller':
        callers[c[2].zfill(8)].add(c[0].zfill(8))
funcs = []
for line in open(os.path.join(DEEP, 'functions.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if c[0] != 'address' and len(c) > 3:
        funcs.append((c[0].zfill(8), int(c[2]) if c[2].isdigit() else 0, c[3] == 'true'))
funcs.sort()
addrs = [int(a, 16) for a, _, _ in funcs]
named_sorted = sorted(int(a, 16) for a in named if 'thunk to ' not in named[a])


def cls(name):
    return L.class_of(L.plain(name.partition('(')[0])) or '(free)'


def neighbors(a):
    i = bisect.bisect_left(named_sorted, a)
    before = named['%08x' % named_sorted[i - 1]] if i > 0 else ''
    after = named['%08x' % named_sorted[i]] if i < len(named_sorted) else ''
    gap = (a - named_sorted[i - 1] if i > 0 else 1 << 30, named_sorted[i] - a if i < len(named_sorted) else 1 << 30)
    return cls(before) if before else '?', cls(after) if after else '?', gap


COMPILER = {'funclet', 'deletingdtor', 'fragment', 'nodis', 'int3', 'truncated'}
tot, byt = collections.Counter(), collections.Counter()
open_by_class = collections.defaultdict(lambda: [0, 0, 0])
rows = []
for a, size, thunk in funcs:
    if a in named:
        continue
    ai = int(a, 16)
    k = census.get(a, '')
    if a in lib:
        kind = 'library'
    elif any(lo <= ai <= hi for lo, hi in ranges):
        kind = 'unneeded'
    elif thunk or k == 'thunk':
        kind = 'thunk'
    elif k == 'globalinit':
        kind = 'initializer'
    elif k in COMPILER:
        kind = 'compiler'
    elif k == 'stl-twin':
        kind = 'template'
    elif a in folded:
        kind = 'folded'
    elif a in answered:
        kind = 'answered'
    else:
        kind = 'open'
    tot[kind] += 1
    byt[kind] += size
    if kind == 'open':
        b, f, gap = neighbors(ai)
        guess = b if b == f else '%s | %s' % (b, f)
        reach = sum(1 for c in callers.get(a, ()) if c in named)
        rows.append((a, size, guess, reach, len(callers.get(a, ()))))
        o = open_by_class[guess]
        o[0] += 1
        o[1] += size
        o[2] += 1 if reach else 0
with open(os.path.join(N, 'windows-side.tsv'), 'w', encoding='utf-8') as f:
    f.write('address\tbytes\tbetween (class of the named neighbors)\tnamed callers\tcallers\n')
    for r in rows:
        f.write('%s\t%d\t%s\t%d\t%d\n' % r)
with open(os.path.join(N, 'windows-open-classes.tsv'), 'w', encoding='utf-8') as f:
    f.write('class of the named neighbors\tfunctions\tbytes\tcalled from named code\n')
    for g, (n, b, r) in sorted(open_by_class.items(), key=lambda kv: -kv[1][1]):
        f.write('%s\t%d\t%d\t%d\n' % (g, n, b, r))
print('%-12s %7s %9s' % ('kind', 'count', 'bytes'))
for k, v in tot.most_common():
    print('%-12s %7d %9d' % (k, v, byt[k]))
print('named %d; functions in all %d' % (len(named), len(funcs)))
big = [r for r in rows if r[1] > 150]
print('open over 150 bytes: %d (%d bytes); called from named code: %d' % (len(big), sum(r[1] for r in big), sum(1 for r in big if r[3])))
print('top classes by open bytes:')
for g, (n, b, r) in sorted(open_by_class.items(), key=lambda kv: -kv[1][1])[:25]:
    print('  %7d bytes %4d functions (%d called from named code)  %s' % (b, n, r, g))
