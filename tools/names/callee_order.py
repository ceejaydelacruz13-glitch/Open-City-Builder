#!/usr/bin/env python3
# Phase 6h step 4, callee order: for every paired function (re/names/functions.tsv), the direct calls of the Windows
# function and of its Mac partner, in call-site order, are aligned on the callees already paired on both sides; where a
# gap between two aligned calls holds exactly one call on each side, to callees neither side has paired, the two
# callees pair; a gap with the same number (2-3) of distinct unpaired calls on each side pairs them in order. Unpaired Mac
# calls to cRZAutoRefCount<> and std:: members leave the Mac sequence first (MSVC inlines them). Rounds repeat until
# nothing new pairs. Appends the new pairs to functions.tsv (method O).
#   python3 -I tools/names/callee_order.py [--holdout N] [--dry]
# Only gaps between two aligned calls count (with gaps at the ends too, the first cut scored 6 wrong in 157).
# --holdout N: every Nth pair of the map is forgotten first and scored at the end (right / wrong / not found again).
# A callee that two different gaps pair differently is dropped, as is one whose sizes differ more than 4x (both > 40
# instructions); one gap alone pairs only callees that have one caller on each side. Local data (re/ is never committed).
import collections
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
N = os.path.join(ROOT, 're', 'names')
WX = os.path.join(ROOT, 'scratch', 'downloads', 'sc4-research-win', 'artifacts', 'code', 'SimCity4-deep')
MX = os.path.join(ROOT, 'scratch', 'downloads', 'sc4-research-mac', 'artifacts', 'code', 'Mac-RevA-x86-named')
args = sys.argv[1:]
holdout = int(args[args.index('--holdout') + 1]) if '--holdout' in args else 0
dry = '--dry' in args or holdout
PC_THUNKS = {0x005edba0, 0x0082f11e, 0x008304a0}


def calls(path, skip=()):
    out = collections.defaultdict(list)
    for line in open(path, encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) < 4 or c[3] != 'UNCONDITIONAL_CALL' or c[0] == 'caller':
            continue
        t = int(c[2], 16)
        if t in skip:
            continue
        out[int(c[0], 16)].append((int(c[1], 16), t))
    return {k: [t for _, t in sorted(v)] for k, v in out.items()}


def sizes(path):
    out = {}
    for line in open(path, encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3 and c[0] != 'address':
            try:
                out[int(c[0], 16)] = int(c[2])
            except ValueError:
                pass
    return out


wcalls = calls(os.path.join(WX, 'calls.tsv'))
mcalls = calls(os.path.join(MX, 'calls.tsv'), PC_THUNKS)
wcallers, mcallers = collections.defaultdict(set), collections.defaultdict(set)
for k, v in wcalls.items():
    for t in v:
        wcallers[t].add(k)
for k, v in mcalls.items():
    for t in v:
        mcallers[t].add(k)
wsize = sizes(os.path.join(WX, 'functions.tsv'))
mname, msize = {}, {}
for line in open(os.path.join(N, 'mac', 'funcs.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 3:
        mname[int(c[0], 16)] = c[2]
        msize[int(c[0], 16)] = int(c[1])

w2m, m2w = {}, {}
rows = []
for line in open(os.path.join(N, 'functions.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) < 4 or not c[3]:
        continue
    w, m = int(c[0], 16), int(c[3], 16)
    rows.append((w, m))
    w2m[w] = m
    m2w.setdefault(m, w)
truth = {}
if holdout:
    for k, (w, m) in enumerate(rows):
        if k % holdout == 0 and w2m.get(w) == m:
            truth[w] = m
            del w2m[w]
            if m2w.get(m) == w:
                del m2w[m]


def align(ws, ms):
    """Indices of aligned calls (callees paired to each other), longest common subsequence."""
    n, l = len(ws), len(ms)
    if n * l > 40000:
        return None
    dp = [[0] * (l + 1) for _ in range(n + 1)]
    for i in range(n - 1, -1, -1):
        for j in range(l - 1, -1, -1):
            if w2m.get(ws[i]) == ms[j]:
                dp[i][j] = dp[i + 1][j + 1] + 1
            else:
                dp[i][j] = max(dp[i + 1][j], dp[i][j + 1])
    out, i, j = [], 0, 0
    while i < n and j < l:
        if w2m.get(ws[i]) == ms[j]:
            out.append((i, j))
            i += 1
            j += 1
        elif dp[i + 1][j] >= dp[i][j + 1]:
            i += 1
        else:
            j += 1
    return out


MAXGAP = 3  # hold-out (s108): gaps of 1-3 all 0 wrong; 3 finds the most; a 48-byte size filter found fewer


def inlined(m):
    return mname.get(m, '').startswith(('cRZAutoRefCount<', 'std::'))


def plausible(w, m):
    a, b = wsize.get(w, 0), msize.get(m, 0)
    return not (a > 40 and b > 40 and 4 * min(a, b) < max(a, b))


added = {}
for rnd in range(30):
    votes = collections.defaultdict(set)
    voters = collections.defaultdict(set)
    for w, m in list(w2m.items()):
        ws = wcalls.get(w, [])
        # the Mac build calls small helpers MSVC inlines: unpaired ones leave the Mac sequence
        ms = [x for x in mcalls.get(m, []) if x in m2w or not inlined(x)]
        if not ws or not ms:
            continue
        al = align(ws, ms)
        if al is None:
            continue
        al = [(-1, -1)] + al + [(len(ws), len(ms))]
        for (i0, j0), (i1, j1) in zip(al, al[1:]):
            gw = [x for x in ws[i0 + 1:i1] if x not in w2m]
            gm = [x for x in ms[j0 + 1:j1] if x not in m2w]
            if i0 < 0 or i1 >= len(ws) or len(ws[i0 + 1:i1]) != len(ms[j0 + 1:j1]):
                continue
            # the same number of distinct unpaired calls on each side (up to MAXGAP): they pair in order
            if 1 <= len(gw) <= MAXGAP and len(gw) == len(gm) and len(set(gw)) == len(gw) and len(set(gm)) == len(gm):
                for a, b in zip(gw, gm):
                    votes[a].add(b)
                    voters[a].add(w)
    new = 0
    claimed = collections.Counter(next(iter(v)) for v in votes.values() if len(v) == 1)
    for w, ms in votes.items():
        if len(ms) != 1:
            continue
        m = next(iter(ms))
        if claimed[m] != 1 or m in m2w or w in w2m or not plausible(w, m):
            continue
        # one caller says so: enough only when each side has that one caller
        if len(voters[w]) < 2 and (len(wcallers.get(w, ())) != 1 or len(mcallers.get(m, ())) != 1):
            continue
        w2m[w], m2w[m] = m, w
        added[w] = m
        new += 1
    print('round %d: %d pairs by callee order' % (rnd + 1, new))
    if not new:
        break

if holdout:
    right = sum(1 for w, m in truth.items() if added.get(w) == m)
    wrong = [(w, m) for w, m in truth.items() if w in added and added[w] != m]
    for w, m in wrong[:15]:
        print('  WRONG %06x: order %s, map %s' % (w, mname.get(added[w], '?'), mname.get(m, '?')))
    print('hold-out: %d forgotten, %d found again right, %d wrong, %d not found' % (
        len(truth), right, len(wrong), len(truth) - right - len(wrong)))
print('callee order: %d new pairs' % (len(added) - sum(1 for w in added if w in truth)))
if not dry:
    with open(os.path.join(N, 'functions.tsv'), 'a', encoding='utf-8') as f:
        for w in sorted(added):
            f.write('%x\t%s\tO\t%08x\n' % (w, mname.get(added[w], '?'), added[w]))
