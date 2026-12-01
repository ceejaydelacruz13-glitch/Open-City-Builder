#!/usr/bin/env python3
# The locked name map (phase 6h step 4, s108): passes add, they never rewrite. re/names/locked.tsv holds the reviewed
# pairs; a new run's functions (obname's re/names/run/functions.tsv) join it only where both sides are new: the Windows
# function not in the lock and its Mac function (by name, a thunk counting as its body) not named in the lock. Where a
# run names a locked function differently, the lock stands and the pair goes to re/names/conflicts.tsv with the key
# check's verdict (keys: the run / keys: the lock / -), to be settled by hand: a correction goes in
# re/names/corrections.tsv (windows, name, mac i386, reason) and is applied over the lock; the name "-" takes a wrong
# pair out of the lock (the Windows function goes back to unnamed, its Mac name free for a later pass).
#   python3 -I tools/names/merge.py            writes re/names/functions.tsv and conflicts.tsv
#   python3 -I tools/names/merge.py --lock     after a reviewed pass: functions.tsv becomes the new lock
import collections
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
N = os.path.join(ROOT, 're', 'names')
LOCK, RUN = os.path.join(N, 'locked.tsv'), os.path.join(N, 'run', 'functions.tsv')
ADD = os.path.join(N, 'additions.tsv')  # phase 6k passes (windows, name, method, mac i386, why): joined like a run
OUT, CONF, CORR = os.path.join(N, 'functions.tsv'), os.path.join(N, 'conflicts.tsv'), os.path.join(N, 'corrections.tsv')

if sys.argv[1:] == ['--lock']:
    shutil.copyfile(OUT, LOCK)
    print('locked', sum(1 for _ in open(LOCK, encoding='latin-1')), 'pairs')
    sys.exit(0)


def bare(n):
    i = n.find('thunk to ')
    return n[i + 9:] if i >= 0 else n


def load(path):
    out = collections.OrderedDict()
    if not os.path.exists(path):
        return out
    for line in open(path, encoding='latin-1'):
        if line.startswith('#'):
            continue
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3:
            out[int(c[0], 16)] = (c + ['', ''])[1:4]
    return out


def key_pairs():
    """windows function -> the Mac name its unique keys give (one name only)."""
    def keys(path):
        d = collections.defaultdict(set)
        for line in open(path, encoding='latin-1'):
            c = line.rstrip('\n').split('\t')
            if len(c) >= 3 and c[1] in ('k', 's', 'r') and not (c[1] == 'k' and c[2].endswith('0000')):
                d[(c[1], c[2])].add(int(c[0], 16))
        return d
    mname = {}
    for line in open(os.path.join(N, 'mac', 'funcs.tsv'), encoding='latin-1'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3:
            mname[int(c[0], 16)] = c[2]
    w, m = keys(os.path.join(N, 'win', 'feat.tsv')), keys(os.path.join(N, 'mac', 'feat.tsv'))
    got = collections.defaultdict(set)
    for k, ws in w.items():
        ms = m.get(k)
        if len(ws) == 1 and ms and len(ms) == 1:
            got[next(iter(ws))].add(bare(mname.get(next(iter(ms)), '?')))
    return {a: next(iter(n)) for a, n in got.items() if len(n) == 1}


lock, run, corr = load(LOCK), load(RUN), load(CORR)
for a, row in load(ADD).items():  # after the run's own pairs: a pass of 6k never outvotes obname
    run.setdefault(a, row)
if not lock:
    sys.exit('merge.py: no lock (%s); make one with --lock from a reviewed functions.tsv' % LOCK)
removed = set()
for a, row in corr.items():
    if row[0] == '-':
        lock.pop(a, None)
        removed.add(a)
    else:
        lock[a] = [row[0], 'H', row[1]]  # H: corrected by hand (corrections.tsv says why)
taken = {bare(r[0]) for r in lock.values()}
keyed = key_pairs()
added, conflicts = 0, []
out = collections.OrderedDict(lock)
for a, (name, how, mac) in run.items():
    if a in removed:
        continue
    if a in lock:
        if bare(lock[a][0]) != bare(name):
            k = keyed.get(a)
            verdict = 'keys: the run' if k == bare(name) else 'keys: the lock' if k == bare(lock[a][0]) else '-'
            conflicts.append((a, lock[a][0], name, how, verdict))
        continue
    if bare(name) in taken:
        continue
    out[a] = [name, how, mac]
    taken.add(bare(name))
    added += 1
with open(OUT, 'w', encoding='latin-1') as f:
    for a, (name, how, mac) in sorted(out.items()):
        f.write('%x\t%s\t%s\t%s\n' % (a, name, how, mac))
with open(CONF, 'w', encoding='latin-1') as f:
    f.write('# windows\tlocked name\trun name\trun method\tkey check\n')
    for a, ln, rn, how, v in sorted(conflicts, key=lambda c: (c[4] != 'keys: the run', c[0])):
        f.write('%06x\t%s\t%s\t%s\t%s\n' % (a, ln, rn, how, v))
by = collections.Counter(c[4] for c in conflicts)
print('merge: lock %d (+%d hand corrections), run %d; added %d; conflicts %d (keys back the run %d, the lock %d)' % (
    len(lock) - len(corr) + len(removed), len(corr), len(run), added, len(conflicts), by['keys: the run'], by['keys: the lock']))
