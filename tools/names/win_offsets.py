#!/usr/bin/env python3
# Phase 6l: the sound library (native/src/sndsys, a translation that keeps the original's raw structure offsets:
# rd32(g_sndgs + 0x1d4)) against the open Windows functions of its block (AREA). Both sides' small hexadecimal constants
# (0x8..0xffff: field offsets, masks) form a set per function; a pair scores the rarity weight of the shared values minus
# half the weight only one side has, plus the code shape (winport.Shapes). W takes its best y when the score reaches MIN,
# beats the second by MARGIN and W is y's best too; size and `ret N` must agree. Windows data and the port's source only.
#   python3 -I tools/names/win_offsets.py [--dry]   proposals -> re/names/win-offsets.tsv; answers through write_answers
# Control: every sndsys function the locked map pairs inside AREA is hidden in turn (other passes' answers are not
# taken as truth here); answers are written only at >= 95% right (>= 20 tried: the library has only ~70 known pairs).
import collections
import math
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import winport  # noqa: E402

DRY = '--dry' in sys.argv
TOOL = 'win_offsets.py'
AREA = (0x0085c000, 0x0087a000)
MIN = float(os.environ.get('WIN_OFF_MIN', '4'))
MARGIN = float(os.environ.get('WIN_OFF_MARGIN', '2'))
S = winport.State(TOOL)
SH = winport.Shapes()
HEX = re.compile(r'\b0x([0-9a-fA-F]{1,4})\b')


def vals(text):
    return {int(x, 16) for x in HEX.findall(text) if 8 <= int(x, 16) <= 0xffff}


def body(y):
    f, line = S.loc[y]
    t = S.text(f)
    out, depth = [], 0
    for k in range(line - 1, min(len(t), line + 400)):
        out.append(t[k].split('//')[0])
        depth += t[k].count('{') - t[k].count('}')
        if depth <= 0 and '{' in ''.join(out):
            break
    return '\n'.join(out)


ports = [y for y, (f, _) in S.loc.items() if '/sndsys/' in f and S.def_count[y] == 1 and S.body_lines(y) > 2]
pv = {y: vals(body(y)) for y in ports}
wins = [w for w in S.sizes if AREA[0] <= int(w, 16) < AREA[1]]
wv = {w: vals(W.decompile(w)) for w in wins}
df = collections.Counter(x for v in pv.values() for x in v)
N = len(pv) + 1


def wt(x):
    return math.log(N / (1 + df.get(x, 0)))


def score(w, y):
    a, b = wv.get(w, set()), pv.get(y, set())
    if len(a & b) < 2:
        return None
    s = sum(wt(x) for x in a & b) - 0.5 * sum(wt(x) for x in a ^ b if x in df)
    h = SH.score(w, y)
    if h:
        s += h
    return s


def solve(targets, free):
    scored = {}
    for w in targets:
        lst = sorted(((sc, y) for y in free for sc in [score(w, y)] if sc is not None and S.fits(w, y)), reverse=True)
        if lst:
            scored[w] = lst
    best_of = {}
    for w, lst in scored.items():
        for sc, y in lst:
            if y not in best_of or sc > best_of[y][0] + 1e-9:
                best_of[y] = (sc, w)
            elif abs(sc - best_of[y][0]) < 1e-9:
                best_of[y] = (sc, None)
    out = {}
    for w, lst in scored.items():
        sc, y = lst[0]
        if sc >= MIN and (len(lst) == 1 or sc - lst[1][0] >= MARGIN) and best_of[y][1] == w:
            out[w] = (y, sc)
    return out


taken = set(S.port_of_win.values())
free = [y for y in ports if y not in taken and not S.win_of_port.get(y)]
mapped = {win: name for _, _, name, win in W.port_defs() if win}      # truth = the locked map, not other passes' answers
paired = [(w, y) for w, y in mapped.items() if w in wv and y in pv]
ok = bad = 0
for w, y in paired:
    got = solve([w], free + [y]).get(w)
    if got:
        ok += got[0] == y
        bad += got[0] != y
props = solve([w for w in wins if S.is_open(w)], free)
answers = [dict(address=w, answer='wired', port=S.defs[y],
                evidence='sound library: the same structure offsets / masks as the port translation (score %.1f)' % sc)
           for w, (y, sc) in sorted(props.items())]
with open(os.path.join(W.N, 'win-offsets.tsv'), 'w') as fh:
    for w, (y, sc) in sorted(props.items()):
        fh.write('%s\t%s\t%.1f\n' % (w, y, sc))
print('answers %d; control (paired sound functions hidden in turn): %d right, %d wrong' % (len(answers), ok, bad))
good = ok >= 20 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
W.write_answers(TOOL, answers if good else [])
print('written' if good else 'control below the bar: nothing written')
