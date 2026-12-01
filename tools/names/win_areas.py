#!/usr/bin/env python3
# Phase 6l step 2, areas: the address runs of the Windows build that hold no named function (MSVC links a source file's
# and a library's functions together, so a long unnamed run is one body of code). For each run: its open functions and
# bytes, how many named functions call into it, the functions outside it that it calls, its strings and its imports.
# Read by hand; each run then gets a rule in re/names/unnecessary.tsv (win-replaced / win-notneeded) or stays game code.
#   python3 -I tools/names/win_areas.py [MIN_FUNCTIONS=12] [MIN_BYTES=6000]   -> re/names/win-areas.tsv and a listing
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

MINF = int(sys.argv[1]) if len(sys.argv) > 1 else 12
MINB = int(sys.argv[2]) if len(sys.argv) > 2 else 6000
fn, named, base = W.functions(), W.names(), W.base()
callers, callees = W.calls()
strs = W.strings()
imports = collections.defaultdict(list)
ext = {}
for c in W.rows(os.path.join(W.DEEP, 'external-declarations.tsv')):
    ext[c[0]] = c[1]
for c in W.rows(os.path.join(W.DEEP, 'references.tsv')):
    if c[1].startswith('EXTERNAL:') or (len(c) > 1 and c[1] in ext):
        try:
            o = W.owner_of(int(c[0], 16))
        except ValueError:
            continue
        if o and ext.get(c[1]) and ext[c[1]] not in imports[o]:
            imports[o].append(ext[c[1]])
rules = W.load_rules()
runs, cur = [], []
for a in sorted(fn):
    if a in named and 'thunk to ' not in named[a]:
        if cur:
            runs.append(cur)
        cur = []
    else:
        cur.append(a)
if cur:
    runs.append(cur)
out = []
for r in runs:
    op = [a for a in r if a in base and not any(lo <= int(a, 16) <= hi for _, lo, hi, _ in rules)]
    ob = sum(base[a] for a in op)
    if len(op) < MINF or ob < MINB:
        continue
    inside = set(r)
    from_named = sorted({c for a in op for c in callers.get(a, ()) if c in named})
    entered = sorted({a for a in op if any(c not in inside for c in callers.get(a, ()))})
    out_named = collections.Counter(named[t].partition('(')[0] for a in op for _, t in callees.get(a, ()) if t in named and t not in inside)
    ss, im = [], []
    for a in r:
        for s in strs.get(a, []):
            if s not in ss:
                ss.append(s)
        for s in imports.get(a, []):
            if s not in im:
                im.append(s)
    out.append((ob, r[0], r[-1], len(op), len(r), len(from_named), len(entered), out_named, ss, im, from_named))
out.sort(reverse=True)
with open(os.path.join(W.N, 'win-areas.tsv'), 'w', encoding='utf-8') as f:
    f.write('low\thigh\topen bytes\topen functions\tfunctions\tnamed callers\tentered at\tcalls out to\tstrings\timports\n')
    for ob, lo, hi, n, nall, nc, ne, outn, ss, im, _ in out:
        f.write('%s\t%s\t%d\t%d\t%d\t%d\t%d\t%s\t%s\t%s\n' % (lo, hi, ob, n, nall, nc, ne, ', '.join('%s x%d' % kv for kv in outn.most_common(8)),
                                                          ' | '.join(s[:60] for s in ss[:12]), ' '.join(im[:16])))
print('runs %d: open functions %d, bytes %d' % (len(out), sum(o[3] for o in out), sum(o[0] for o in out)))
for ob, lo, hi, n, nall, nc, ne, outn, ss, im, fromn in out:
    print('\n%s-%s  %d bytes, %d open of %d; %d named callers, entered at %d functions' % (lo, hi, ob, n, nall, nc, ne))
    if fromn:
        print('   called by: ' + ', '.join(sorted({named[c].partition('(')[0] for c in fromn})[:8]))
    if outn:
        print('   calls out: ' + ', '.join('%s x%d' % kv for kv in outn.most_common(8)))
    if ss:
        print('   strings:   ' + ' | '.join(s[:50] for s in ss[:10]))
    if im:
        print('   imports:   ' + ' '.join(im[:14]))
