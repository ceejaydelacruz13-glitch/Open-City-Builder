#!/usr/bin/env python3
# Phase 6l: which open Windows (GOG 1.1.641) functions the port most likely already has, found anywhere in the port.
# The other passes look for a port function next to paired code (same gap, same class, same caller). This one searches
# every unpaired port function, through inverted indexes of the evidence, so a function far from any pair is found too:
#   values    the rare IDs / floats / strings W holds (winport.Content; a value held by over MAX_DF port functions
#             proposes nothing)
#   globals   W's globals mapped to port identifiers (winport.Globals), the port functions naming them
#   callees   port functions that call the port function of one of W's paired callees (at most MAX_DF callers)
#   callers   the port callees of the port function of one of W's paired callers
#   owner     the free port functions of W's owner class
# Each (W, y) that passes size and `ret N` (State.fits) is scored: shared paired callees +3 each, W calls paired functions
# y calls none of (-3), y called by a caller's port function +2, owner +2 / another known class -2, values and globals a
# third (capped +6 / -2..+4), virtual calls a quarter (-2..+6), machine-code shape 0..+3. Kinds = the evidence kinds
# besides shape and owner that scored above zero.
# Tiers (re/names/win-likely.tsv, every open non-library function), set from the control (s120 calibration, all 12,174
# pairs: y prefers W too = 93-100% right at margin >= 3; y prefers another function = 0-15% right):
#   match     W is y's best too, margin >= MARGIN, and >= 2 kinds at score >= MIN2 or 1 kind at >= MIN1: written as
#             answers when the control passes
#   likely    W is y's best too, below that: read these first (review.py on the queue below; ~50-90% top-1 right).
#             Each row carries its chance: the share right in the control among rows of the same evidence kinds, score
#             band and margin band; the queue is sorted by it. It is measured on functions already paired: the open
#             ones are the harder cases, so read it as an order, not a promise (s120: a 96% band read 1 right of 3)
#   taken     W's best y prefers another Windows function: W's own port function is probably unpaired elsewhere or absent
#   none      no port function offers any evidence. NOT "not ported": 44% of hidden paired functions land here too
#             (no values, globals or paired neighbours to search by)
#   python3 -I tools/names/win_likely.py [--dry]     WIN_LIKELY_CALIB=FILE writes the control rows for calibration
#   python3 -I tools/names/win_likely.py --queue      also writes re/names/likely-queue.tsv in review.py's format:
#                                                     REVIEW_QUEUE=re/names/likely-queue.tsv python3 -I tools/names/review.py --next 5
# Control: paired functions (non-library, one port definition) are hidden in batches of BATCH, both sides, and searched
# for against the whole free pool plus the hidden ones; answers are written only at >= 95% right with >= 50 tried.
# Windows data and the port's source and binary only.
import collections
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import winport  # noqa: E402

DRY = '--dry' in sys.argv
QUEUE = '--queue' in sys.argv
TOOL = 'win_likely.py'
MIN1 = float(os.environ.get('WIN_LIKELY_MIN1', '4'))    # one evidence kind
MIN2 = float(os.environ.get('WIN_LIKELY_MIN2', '2'))    # two or more
MARGIN = float(os.environ.get('WIN_LIKELY_MARGIN', '3'))
MAX_DF = int(os.environ.get('WIN_LIKELY_DF', '12'))
BATCH = int(os.environ.get('WIN_LIKELY_BATCH', '150'))
CONTROL_N = int(os.environ.get('WIN_LIKELY_CONTROL', '100000'))

S = winport.State(TOOL)
VS, CT, GL, SH = winport.VSlots(S), winport.Content(S), winport.Globals(S), winport.Shapes()

# inverted indexes over the port
val_holders = collections.defaultdict(set)
for y, xs in CT.holds.items():
    for x in xs:
        val_holders[x].add(y)
tok_holders = collections.defaultdict(set)
wanted_toks = {t for t, _ in GL.map.values()}
for y in S.loc:
    if S.port_candidate(y):
        for t in GL.ptokens(y) & wanted_toks:
            tok_holders[t].add(y)
by_class = collections.defaultdict(set)
for y in S.loc:
    if '::' in y and S.port_candidate(y):
        by_class[W.class_of(y)].add(y)


def candidates(w, pw, free):
    out = {}
    for x in CT.wvals(w):
        hs = val_holders.get(x, ())
        if len(hs) <= MAX_DF:
            out.update((y, 1) for y in hs if free(y))
    for g in GL.wglobals(w):
        if g in GL.map:
            hs = tok_holders.get(GL.map[g][0], ())
            if len(hs) <= MAX_DF * 4:
                out.update((y, 1) for y in hs if free(y))
    for c in S.wseq.get(w, ()):
        p = pw.get(c)
        if p:
            hs = S.pcallers.get(p, ())
            if len(hs) <= MAX_DF:
                out.update((y, 1) for y in hs if free(y))
    for c in S.callers_of.get(w, ()):
        p = pw.get(c)
        if p:
            out.update((y, 1) for y in S.pseq.get(p, ()) if free(y))
    o = S.owner(w)
    if o:
        out.update((y, 1) for y in by_class.get(o, ()) if free(y))
    return out


def score(w, y, pw):
    s, kinds, ev = 0.0, 0, []
    wc = {pw[x] for x in S.wseq.get(w, ()) if x in pw}
    if wc:
        n = len(wc & set(S.pseq.get(y, ())))
        if n:
            s += 3 * n
            kinds += 1
            ev.append('callees %d' % n)
        else:
            s -= 3
    if any(pw.get(c) and y in S.pseq.get(pw[c], ()) for c in S.callers_of.get(w, ())):
        s += 2
        kinds += 1
        ev.append('caller')
    o, yc = S.owner(w), W.class_of(y) if '::' in y else ''
    if o and o == yc:
        s += 2
        ev.append('owner')
    elif o and yc:
        s -= 2
    c = CT.score(w, y)
    if c:
        s += min(6.0, c / 3)
        kinds += 1
        ev.append('values %.0f' % c)
    g = GL.score(w, y)
    if g:
        s += max(-2.0, min(4.0, g / 3))
        if g > 0:
            kinds += 1
            ev.append('globals %.0f' % g)
    v = VS.score(w, y)
    if v is not None:
        s += max(-2.0, min(6.0, v / 4))
        if v > 0:
            kinds += 1
            ev.append('vcalls %.0f' % v)
    h = SH.score(w, y)
    if h:
        s += h
        ev.append('shape %.1f' % h)
    return s, kinds, ', '.join(ev)


def solve(targets, pw, free, extra_best=None):
    """targets -> sorted [(score, y, kinds, evidence)]; best_of_y over targets (and extra_best, scored elsewhere)"""
    scored = {}
    for w in targets:
        lst = []
        for y in candidates(w, pw, free):
            if S.fits(w, y):
                s, k, ev = score(w, y, pw)
                lst.append((s, y, k, ev))
        lst.sort(key=lambda t: (-t[0], t[1]))
        scored[w] = lst
    best_of_y = dict(extra_best or {})
    for w, lst in scored.items():
        for s, y, _, _ in lst:
            b = best_of_y.get(y)
            if b is None or s > b[0] + 1e-9:
                best_of_y[y] = (s, w)
            elif abs(s - b[0]) < 1e-9 and b[1] != w:
                best_of_y[y] = (s, None)
    return scored, best_of_y


def tier(w, lst, best_of_y):
    if not lst:
        return 'none'
    s, y, k, _ = lst[0]
    if best_of_y[y][1] != w:
        return 'taken'
    margin = s - lst[1][0] if len(lst) > 1 else 99.0
    if margin >= MARGIN and ((k >= 2 and s >= MIN2) or (k == 1 and s >= MIN1)):
        return 'match'
    return 'likely'


def best_map(scored):
    out = {}
    for w, lst in scored.items():
        for s, y, _, _ in lst:
            b = out.get(y)
            if b is None or s > b[0] + 1e-9:
                out[y] = (s, w)
            elif abs(s - b[0]) < 1e-9 and b[1] != w:
                out[y] = (s, None)
    return out


taken = set(S.port_of_win.values())
free_now = lambda y: y in S.loc and S.port_candidate(y) and y not in taken and not S.win_of_port.get(y)
targets = [w for w in S.ledger if S.is_open(w) and w not in S.port_of_win and int(w, 16) < winport.LIBRARY_START]
scored, best_of_y = solve(targets, S.port_of_win, free_now)

# control: hide paired functions in batches; competition = the hidden ones plus every open function's scores
pairs = [(w, y) for w, y in S.port_of_win.items()
         if int(w, 16) < winport.LIBRARY_START and S.def_count[y] == 1 and y in S.loc and S.port_candidate(y)]
random.Random(6).shuffle(pairs)
pairs = pairs[:CONTROL_N]
ok = bad = tried = 0
tally = collections.Counter()
bins = collections.defaultdict(lambda: [0, 0])     # (kinds, score band, margin band) -> [right, tried], mutual rows


def band(lst):
    s = lst[0][0]
    m = s - lst[1][0] if len(lst) > 1 else 99.0
    return (min(lst[0][2], 3), 0 if s < 2 else 1 if s < 4 else 2 if s < 6 else 3, 0 if m < 1 else 1 if m < 3 else 2)


CALIB = open(os.environ['WIN_LIKELY_CALIB'], 'w') if os.environ.get('WIN_LIKELY_CALIB') else None
for i in range(0, len(pairs), BATCH):
    hid = dict(pairs[i:i + BATCH])
    hy = set(hid.values())
    pw = {a: b for a, b in S.port_of_win.items() if a not in hid}
    tk = set(pw.values())
    free = lambda y, hy=hy, tk=tk: y in hy or (y in S.loc and S.port_candidate(y) and y not in tk
                                               and not (S.win_of_port.get(y, set()) - set(hid)))
    sc, _ = solve(list(hid), pw, free)
    merged = dict(best_of_y)
    for y, b in best_map(sc).items():
        o = merged.get(y)
        merged[y] = b if o is None or b[0] > o[0] + 1e-9 else ((b[0], None) if abs(b[0] - o[0]) < 1e-9 else o)
    for w, y in hid.items():
        t = tier(w, sc[w], merged)
        if CALIB is not None and sc[w]:
            l = sc[w]
            CALIB.write('%s\t%.2f\t%.2f\t%d\t%d\t%d\t%s\n' % (w, l[0][0], l[0][0] - l[1][0] if len(l) > 1 else 99,
                        l[0][2], merged[l[0][1]][1] == w, l[0][1] == y, l[0][3]))
        tally[t] += 1
        if t in ('match', 'likely'):
            b = bins[band(sc[w])]
            b[0] += sc[w][0][1] == y
            b[1] += 1
        if t == 'match':
            tried += 1
            if sc[w][0][1] == y:
                ok += 1
            else:
                bad += 1
                if bad <= 10:
                    print('control wrong: %s %s -> %s %.1f (%s)' % (w, y, sc[w][0][1], sc[w][0][0], sc[w][0][3]))
        if t != 'match' and sc[w]:
            tally[t + ' top1'] += sc[w][0][1] == y
            tally[t + ' top3'] += any(c[1] == y for c in sc[w][:3])
            tally[t + ' listed'] += any(c[1] == y for c in sc[w])

def chance(t, lst):
    """the control's share right among mutual rows of the same band (smoothed), '' outside match / likely"""
    if t not in ('match', 'likely'):
        return None
    r, n = bins[band(lst)]
    return (r + 1) / (n + 2)


rows = []
for w in targets:
    lst = scored[w]
    t = tier(w, lst, best_of_y)
    rows.append((w, t, lst, chance(t, lst)))
order = {'match': 0, 'likely': 1, 'taken': 2, 'none': 3}
rows.sort(key=lambda r: (order[r[1]], -(r[3] or 0), -(r[2][0][0] if r[2] else -99), -S.sizes.get(r[0], 0)))
with open(os.path.join(W.N, 'win-likely.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tbytes\towner\ttier\tchance\tscore\tmargin\tcandidate 1\tevidence 1\tcandidate 2\tcandidate 3\n')
    for w, t, lst, p in rows:
        s = lst[0][0] if lst else 0
        m = s - lst[1][0] if len(lst) > 1 else s
        c = [S.defs[x[1]] for x in lst[:3]] + [''] * 3
        fh.write('%s\t%d\t%s\t%s\t%s\t%.1f\t%.1f\t%s\t%s\t%s\t%s\n'
                 % (w, S.sizes.get(w, 0), S.owner(w), t, '' if p is None else '%.0f%%' % (100 * p), s, m, c[0],
                    lst[0][3] if lst else '', c[1], c[2]))
if QUEUE:
    with open(os.path.join(W.N, 'likely-queue.tsv'), 'w', encoding='utf-8') as fh:
        fh.write('address\tbytes\towner\tbest\tmargin\tcandidate 1\tevidence 1\tcandidate 2\tevidence 2\tcandidate 3\tevidence 3\n')
        for w, t, lst, p in rows:
            if t not in ('match', 'likely'):
                continue
            s = lst[0][0]
            m = s - lst[1][0] if len(lst) > 1 else s
            cells = []
            for x in lst[:3]:
                cells += [S.defs[x[1]], '%.1f: %s [%s, %.0f%% right in the control]' % (x[0], x[3], t, 100 * p)]
            cells += [''] * (6 - len(cells))
            fh.write('%s\t%d\t%s\t%.1f\t%.1f\t%s\n' % (w, S.sizes.get(w, 0), S.owner(w), s, m, '\t'.join(cells)))

count = collections.Counter(r[1] for r in rows)
nbytes = collections.Counter()
for w, t, _, _ in rows:
    nbytes[t] += S.sizes.get(w, 0)
print('open non-library Windows functions: %d' % len(rows))
for t in ('match', 'likely', 'taken', 'none'):
    print('  %-7s %5d  %8d bytes' % (t, count[t], nbytes[t]))
print('control (%d paired functions hidden %d at a time): tiers %s; match %d tried, %d right, %d wrong'
      % (len(pairs), BATCH, dict(tally), tried, ok, bad))
answers = [dict(address=w, answer='wired', port=S.defs[lst[0][1]],
                evidence='found in the whole port on %s (score %.1f, next %s)'
                         % (lst[0][3], lst[0][0], '%.1f' % lst[1][0] if len(lst) > 1 else '-'))
           for w, t, lst, _ in rows if t == 'match']
good = ok >= 50 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
W.write_answers(TOOL, answers if good else [])
print('written %d' % len(answers) if good else 'control below 95%: nothing written')
