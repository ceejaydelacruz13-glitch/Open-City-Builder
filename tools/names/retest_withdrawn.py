#!/usr/bin/env python3
# Phase 6k: a pair the call-graph pass made on thin evidence and that was withdrawn (re/names/pairs-withdrawn.tsv) comes
# back when an independent check supports it: the port's definition of that name and the Windows function share at
# least MIN distinctive constants (IDs, float values; tools/names/compare.py's notion) and the Windows function holds
# no distinctive ID the port's sources have nowhere. Such a pair is written to re/names/port-aliases.tsv (the port
# definition, the Windows address) and to re/names/additions.tsv (method R) for the map.
#   python3 -I tools/names/retest_withdrawn.py [--dry]
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.argv, argv = sys.argv[:1], sys.argv[1:]
import compare as cmp  # noqa: E402  (runs the report as a side effect; its functions are what is used here)
import ledger as L  # noqa: E402

N, ROOT = L.N, L.ROOT
MIN = 2
dry = '--dry' in argv
withdrawn = {}
for line in open(os.path.join(N, 'pairs-withdrawn.tsv'), encoding='utf-8'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 2:
        withdrawn[c[0].zfill(8)] = c[1]
lock = L.locked_names()
mac_addr = {}
for line in open(os.path.join(N, 'mac', 'funcs.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 3:
        mac_addr.setdefault(c[2], c[0].zfill(8))
by_name = collections.defaultdict(list)
for r in L.port_rows():
    if not r['windows']:
        by_name[L.plain(r['name'])].append(r)
blob = []
for base, _, names in os.walk(os.path.join(ROOT, 'native', 'src')):
    for fn in names:
        if fn.endswith(('.h', '.cpp', '.inl')):
            blob.append(open(os.path.join(base, fn), encoding='utf-8', errors='replace').read().lower())
blob = '\n'.join(blob)
back, stats = [], collections.Counter()
for w, name in sorted(withdrawn.items()):
    if w in lock:
        stats['named again since'] += 1
        continue
    rows = by_name.get(L.plain(name.partition('(')[0]), [])
    if len(rows) != 1:
        stats['no single port definition of the name'] += 1
        continue
    r = rows[0]
    path = os.path.join(cmp.NAMED, w + '.c')
    if not os.path.exists(path):
        path = os.path.join(cmp.WX, w + '.c')
    if not os.path.exists(path):
        stats['no Windows decompile'] += 1
        continue
    wc = {x for x in cmp.norm(cmp.win_consts(open(path, encoding='utf-8', errors='replace').read())) if cmp.distinctive(x)}
    pc = {x for x in cmp.norm(cmp.port_consts(cmp.body_at(os.path.join(ROOT, r['file']), r['line']))) if cmp.distinctive(x)}
    shared = wc & pc
    alien = [x for x in wc - pc if x[0] == 'i' and x[1] > 0xffff and ('%x' % x[1]) not in blob and (x[1] >> 8) != 0xffffff]
    if len(shared) >= MIN and not alien:
        back.append((r, w, name, len(shared)))
        stats['back: %d+ shared constants, nothing foreign' % MIN] += 1
    elif alien:
        stats['Windows holds an ID the port has nowhere'] += 1
    else:
        stats['fewer than %d shared constants' % MIN] += 1
for k, v in stats.most_common():
    print('%5d  %s' % (v, k))
if dry or not back:
    sys.exit(0)
with open(os.path.join(N, 'additions.tsv'), 'a', encoding='utf-8') as f:
    for r, w, name, n in back:
        f.write('%s\t%s\tR\t%s\twithdrawn call-graph pair, back on %d distinctive constants shared with the port definition\n' % (w, name, mac_addr.get(name, '00000000'), n))
