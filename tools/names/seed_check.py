#!/usr/bin/env python3
# Phase 6k step 5: after tools/names/run.sh, every class seed is judged by what its table's slots now say against the
# locked map. A seed whose table gives a locked function another name (re/names/conflicts.tsv; twins of a class ID
# getter and bodies of at most 24 bytes aside) is wrong or misaligned somewhere: it is taken out of
# re/names/class-seeds.tsv (hand-confirmed seeds stay and are only reported) and listed in re/names/seeds-refused.tsv.
#   python3 -I tools/names/seed_check.py [--dry]      then run tools/names/run.sh again when it removed any
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ledger as L  # noqa: E402

N, ROOT = L.N, L.ROOT
SEEDS = os.path.join(N, 'class-seeds.tsv')
conf = {}
for line in open(os.path.join(N, 'conflicts.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 3 and not line.startswith('#'):
        conf[c[0].zfill(8)] = (c[1], c[2])
starts = L.function_starts()
wslot = {}
for line in open(os.path.join(ROOT, 'scratch/classes/slots.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 4:
        fn = c[4].split(',')[0] if c[3] == 'thunk' and len(c) > 4 and c[4] not in ('', '-') else c[2]
        wslot[(c[0].zfill(8), int(c[1]))] = (fn.zfill(8), c[3])
# the tables of a seeded class: the seed's own and the parts obname paired after it
cls_tables = collections.defaultdict(set)
for line in open(os.path.join(N, 'vtables.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 2:
        cls_tables[c[1]].add(c[0].zfill(8))
bad = collections.defaultdict(list)
seeds = []
for line in open(SEEDS, encoding='utf-8'):
    if line.startswith('#') or not line.strip():
        continue
    c = line.rstrip('\n').split('\t')
    seeds.append(c)
    tables = cls_tables.get(c[1], set()) | {c[0].zfill(8)}
    for (t, i), (fn, kind) in wslot.items():
        if t in tables and kind != 'inherited' and fn in conf and starts.get(fn, 99) > 24:
            lock, run = conf[fn]
            if 'CLSID' in lock or 'GetGZCLSID' in run:
                continue
            bad[c[0]].append('0x%s locked %s, the seed makes it %s' % (fn, lock.split('(')[0], run.split('(')[0]))
drop = [c for c in seeds if c[0] in bad and 'tools/names/' in (c[2] if len(c) > 2 else '')]
print('seeds %d; with a conflict %d; removed %d' % (len(seeds), len(bad), len(drop)))
for c in seeds:
    if c[0] in bad:
        print('  %s %s (%d): %s' % (c[0], c[1], len(bad[c[0]]), bad[c[0]][0][:150]))
if '--dry' in sys.argv or not drop:
    sys.exit(0)
gone = {c[0] for c in drop}
keep = [l for l in open(SEEDS, encoding='utf-8') if l.startswith('#') or l.split('\t')[0] not in gone]
with open(SEEDS, 'w', encoding='utf-8') as f:
    f.writelines(keep)
with open(os.path.join(N, 'seeds-refused.tsv'), 'a', encoding='utf-8') as f:
    for c in drop:
        f.write('%s\t%s\t%s\n' % (c[0], c[1], bad[c[0]][0]))
