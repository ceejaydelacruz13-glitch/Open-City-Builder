#!/usr/bin/env python3
# Phase 6l, audit of the locked name map: swapped pairs. Two Windows functions of the same port class (similar size, the
# same `ret N`) may carry each other's names, as 006ebf60 / 006ecc50 did (DoOccupantInserted / Removed, found s119). For
# such a sibling pair the GOG evidence (winport: shared paired callees, virtual calls in order, values, globals, code
# shape) is scored for the labels as they stand and for the labels exchanged; an exchange that fits better by GAIN or
# more, with each crossed pair positive on its own, is flagged.
#   python3 -I tools/names/map_audit.py --plant N   control: N sibling pairs of the map swapped on purpose (in memory);
#                                                   reports how many the detector flags and how many untouched pairs
#                                                   it flags (false alarms)
#   python3 -I tools/names/map_audit.py             flags in the real map -> re/names/map-audit.tsv (to read; nothing is
#                                                   changed: a correction goes through corrections.tsv and merge.py)
# Windows data and the port's source and binary only.
import collections
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import winport  # noqa: E402

GAIN = float(os.environ.get('AUDIT_GAIN', '2'))
S = winport.State('map_audit')
VS, CT, GL, SH = winport.VSlots(S), winport.Content(S), winport.Globals(S), winport.Shapes()
mapped = {win: name for _, _, name, win in W.port_defs() if win and S.def_count[name] == 1}


def E(w, y, pw):
    s = 0.0
    wc = {pw[x] for x in S.wseq.get(w, ()) if x in pw and x != w}
    if wc:
        pc = set(S.pseq.get(y, ()))
        s += 3 * len(wc & pc) - 1.0 * len(wc - pc)
    v = VS.score(w, y)
    if v is not None:
        s += max(-3.0, min(6.0, v / 4))
    c = CT.score(w, y)
    if c:
        s += min(4.0, c / 3)
    g = GL.score(w, y)
    if g is not None:
        s += max(-3.0, min(4.0, g / 3))
    h = SH.score(w, y)
    if h is not None:
        s += 2 * h - 2
    return s


def siblings(pw):
    byc = collections.defaultdict(list)
    for w, y in pw.items():
        if int(w, 16) < winport.LIBRARY_START and '::' in y:
            byc[W.class_of(y)].append(w)
    for k, ws in byc.items():
        ws.sort()
        for i, a in enumerate(ws):
            for b in ws[i + 1:]:
                sa, sb = S.sizes.get(a, 0), S.sizes.get(b, 0)
                if min(sa, sb) < 24 or max(sa, sb) > 1.5 * min(sa, sb):
                    continue
                if S.pops.get(a) != S.pops.get(b):
                    continue
                yield a, b


def flags(pw, pairs):
    out = []
    for a, b in pairs:
        ya, yb = pw[a], pw[b]
        now = E(a, ya, pw) + E(b, yb, pw)
        x1, x2 = E(a, yb, pw), E(b, ya, pw)
        if x1 > 0 and x2 > 0 and x1 + x2 - now >= GAIN:
            out.append((a, b, ya, yb, now, x1 + x2))
    return out


pw = dict(mapped)
pairs = list(siblings(pw))
if '--plant' in sys.argv:
    n = int(sys.argv[sys.argv.index('--plant') + 1])
    random.seed(119)
    planted = random.sample(pairs, min(n, len(pairs)))
    swapped = dict(pw)
    used = set()
    real = []
    for a, b in planted:
        if a in used or b in used:
            continue
        used |= {a, b}
        swapped[a], swapped[b] = pw[b], pw[a]
        real.append((a, b))
    f = flags(swapped, [p for p in pairs if p[0] in used or p[1] in used])
    hit = {(a, b) for a, b, *_ in f} & set(real)
    clean = [p for p in random.sample(pairs, min(3000, len(pairs))) if p[0] not in used and p[1] not in used]
    false = flags(pw, clean)
    print('sibling pairs %d; planted swaps %d, flagged %d (%.0f%%); untouched pairs tried %d, flagged %d'
          % (len(pairs), len(real), len(hit), 100.0 * len(hit) / max(1, len(real)), len(clean), len(false)))
    sys.exit(0)
f = flags(pw, pairs)
f.sort(key=lambda r: -(r[5] - r[4]))
with open(os.path.join(W.N, 'map-audit.tsv'), 'w') as fh:
    fh.write('windows a\twindows b\tmap name a\tmap name b\tevidence as mapped\tevidence exchanged\n')
    for a, b, ya, yb, now, ex in f:
        fh.write('%s\t%s\t%s\t%s\t%.1f\t%.1f\n' % (a, b, ya, yb, now, ex))
print('sibling pairs %d; flagged as possibly swapped %d -> re/names/map-audit.tsv' % (len(pairs), len(f)))
