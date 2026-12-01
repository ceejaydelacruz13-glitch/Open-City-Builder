#!/usr/bin/env python3
# Phase 6l: open Windows functions the port already has, found from what they call.
# An open Windows function W that calls functions already paired is compared with every unpaired port function y that
# calls at least one of their port functions. Score: the paired callees both call, in the same order (longest common
# call that callee); minus half the paired callees only one side calls; +2 when the structure pass's owner of W is y's
# class; another known class excludes y; one shared call alone needs the owner to agree. Size and `ret N` must agree,
# and the Windows bytes per port source line must lie in 4..128 (2% to 98% of the paired functions).
# Bonuses (capped): the virtual calls in order (winport.VSlots), the values both hold (winport.Content).
# W takes its best y when the score reaches MIN, beats the second
# by MARGIN, and W is y's best too. Windows data and the port's source only.
#   python3 -I tools/names/win_up.py [--dry]   proposals -> re/names/win-up.tsv; answers through write_answers
# Control: each paired function with paired callees is hidden in turn (both sides) and scored again; answers are written
# only at >= 95% right with >= 50 tried.
import collections
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import winport  # noqa: E402

DRY = '--dry' in sys.argv
TOOL = 'win_up.py'
MIN = float(os.environ.get('WIN_UP_MIN', '4'))
MARGIN = float(os.environ.get('WIN_UP_MARGIN', '2'))
S = winport.State(TOOL)
VS = winport.VSlots(S)
CT = winport.Content(S)
GL = winport.Globals(S)
SH = winport.Shapes()
npfuncs = len(S.pseq) + 1


def weight(p):
    return math.log(npfuncs / (1 + len(S.pcallers.get(p, ()))))


def lcs(a, b):
    if not a or not b:
        return []
    m = [[0] * (len(b) + 1) for _ in range(len(a) + 1)]
    for i in range(len(a) - 1, -1, -1):
        for j in range(len(b) - 1, -1, -1):
            m[i][j] = m[i + 1][j + 1] + 1 if a[i] == b[j] else max(m[i + 1][j], m[i][j + 1])
    out, i, j = [], 0, 0
    while i < len(a) and j < len(b):
        if a[i] == b[j]:
            out.append(a[i]); i += 1; j += 1
        elif m[i + 1][j] >= m[i][j + 1]:
            i += 1
        else:
            j += 1
    return out


def wcalls(w, pw):
    return [pw[x] for x in S.wseq.get(w, ()) if x in pw]


def score(w, y, pw, taken):
    a = wcalls(w, pw)
    b = [x for x in S.pseq.get(y, ()) if x in taken]
    common = lcs(a, b)
    if not common:
        return None
    s = sum(weight(x) for x in common)
    s -= 0.5 * sum(weight(x) for x in set(a) - set(common))
    s -= 0.5 * sum(weight(x) for x in set(b) - set(common))
    o, yc = S.owner(w), W.class_of(y)
    if o and yc and o != yc:
        return None                       # another known class
    same = bool(o) and o == yc
    if len(common) < 2 and not same:
        return None                       # one shared call alone needs the owner to agree
    v = VS.score(w, y)
    if v is not None:
        s += max(0.0, min(6.0, v / 4))    # the virtual calls in order: a bonus, capped
    c = CT.score(w, y)
    if c:
        s += min(4.0, c / 3)              # the IDs / floats / strings both hold: a bonus, capped
    g = GL.score(w, y) if GL else None
    if g:
        s += max(0.0, min(4.0, g / 3))    # the globals both use (winport.Globals): a bonus, capped
    h = SH.score(w, y)
    if h:
        s += h                            # the machine-code shape (winport.Shapes): 0..+3
    return s + (2 if same else 0)


def solve(pw, only=None, hidden_p=None):
    taken = set(pw.values())
    free = lambda y: (y == hidden_p or (not S.win_of_port.get(y) and y not in taken)) and S.port_candidate(y)
    targets = [only] if only else [w for w in S.ledger if S.is_open(w) and w not in pw
                                   and int(w, 16) < winport.LIBRARY_START]
    scored = {}
    for w in targets:
        cs = set(wcalls(w, pw))
        if not cs:
            continue
        cands = set()
        for c in cs:
            cands |= {y for y in S.pcallers.get(c, ()) if y in S.defs and free(y)}
        lst = []
        for y in cands:
            if not S.fits(w, y):
                continue
            ratio = S.sizes.get(w, 0) / max(1, S.body_lines(y))
            if S.sizes.get(w, 0) >= 16 and not 4 <= ratio <= 128:
                continue                  # outside 2-98% of the paired functions' bytes per port line
            s = score(w, y, pw, taken)
            if s is not None:
                lst.append((s, y))
        lst.sort(reverse=True)
        if lst:
            scored[w] = lst
    best_of_y = {}
    for w, lst in scored.items():
        for s, y in lst:
            if y not in best_of_y or s > best_of_y[y][0] + 1e-9:
                best_of_y[y] = (s, w)
            elif abs(s - best_of_y[y][0]) < 1e-9:
                best_of_y[y] = (s, None)
    out = {}
    for w, lst in scored.items():
        s, y = lst[0]
        if s < MIN or (len(lst) > 1 and s - lst[1][0] < MARGIN):
            continue
        if only is None and best_of_y[y][1] != w:
            continue
        out[w] = (y, s, lst[1][0] if len(lst) > 1 else None)
    return out


ok = bad = tried = 0
pw0 = dict(S.port_of_win)
for w, y in sorted(pw0.items()):
    if int(w, 16) >= winport.LIBRARY_START or S.def_count[y] != 1 or not S.pseq.get(y):
        continue
    if not any(x in pw0 for x in S.wseq.get(w, ())):
        continue
    if hash(w) % 3:
        continue               # a third of them, for time
    pw = dict(pw0)
    del pw[w]
    got = solve(pw, only=w, hidden_p=y)
    if w in got:
        tried += 1
        if got[w][0] == y:
            ok += 1
        else:
            bad += 1
            if bad <= 12:
                print('control wrong: %s %s -> %s %.1f %s' % (w, y, got[w][0], got[w][1], got[w][2]))
    else:
        tried += 1

props, rounds = {}, 0
while True:
    rounds += 1
    found = solve(S.port_of_win)
    new = 0
    for w, (y, s, s2) in found.items():
        if w in props or w in S.port_of_win or S.win_of_port.get(y):
            continue
        props[w] = (y, s, s2)
        S.port_of_win[w] = y
        S.win_of_port[y].add(w)
        S.ledger[w][4] = 'wired'
        new += 1
    if not new or rounds > 10:
        break

answers = []
with open(os.path.join(W.N, 'win-up.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tbytes\tport function\tscore\tsecond\n')
    for w, (y, s, s2) in sorted(props.items()):
        fh.write('%s\t%d\t%s\t%.1f\t%s\n' % (w, S.sizes.get(w, 0), y, s, '' if s2 is None else '%.1f' % s2))
        answers.append(dict(address=w, answer='wired', port=S.defs[y],
                            evidence='calls the same paired functions in the same order (score %.1f, next %s)'
                                     % (s, '-' if s2 is None else '%.1f' % s2)))
print('rounds %d; answers %d' % (rounds, len(answers)))
print('control (a third of the paired functions with paired callees, hidden in turn): %d tried, %d right, %d wrong, %d not found'
      % (tried, ok, bad, tried - ok - bad))
good = ok >= 50 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
W.write_answers(TOOL, answers if good else [])
print('written' if good else 'control below 95%: nothing written')
