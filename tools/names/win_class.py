#!/usr/bin/env python3
# Phase 6l: open Windows functions paired inside their owner class by all the evidence together.
# For an open Windows function W whose owner (win_owner.py) is class K, every port definition of K not yet paired is
# scored: 3 per paired direct callee both call; the virtual calls in order (winport.VSlots, a quarter, -2..+6); the IDs /
# floats / strings both hold (winport.Content, a third, up to +4); the globals both use (winport.Globals, a third, -2..+4);
# the machine-code shape (winport.Shapes, 0..+3, twice). An owner known only from callers (not from the class
# tables) needs evidence beyond shape and virtual calls: shared callees, values or globals. Size and `ret N` must agree. W takes its best y when the score
# reaches MIN, beats the second by MARGIN, and W is y's best too. Windows data and the port's source and binary only.
#   python3 -I tools/names/win_class.py [--dry]   proposals -> re/names/win-class.tsv; answers through write_answers
# Control: the paired functions of each class are hidden 4 at a time (both sides, the class from the port name) and
# scored again; answers are written only at >= 95% right with >= 50 tried.
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import winport  # noqa: E402

DRY = '--dry' in sys.argv
TOOL = 'win_class.py'
MIN = float(os.environ.get('WIN_CLASS_MIN', '4'))
MARGIN = float(os.environ.get('WIN_CLASS_MARGIN', '2'))
S = winport.State(TOOL)
VS, CT, GL, SH = winport.VSlots(S), winport.Content(S), winport.Globals(S), winport.Shapes()
by_class = collections.defaultdict(list)
for name in S.loc:
    if '::' in name and S.def_count[name] == 1 and not name.startswith(winport.HELPER_CLASSES):
        by_class[W.class_of(name)].append(name)


def score(w, y, pw, need_content=False):
    s = 0.0
    content = 0.0
    wc = {pw[x] for x in S.wseq.get(w, ()) if x in pw}
    if wc:
        content += 3 * len(wc & set(S.pseq.get(y, ())))
    v = VS.score(w, y)
    if v is not None:
        s += max(-2.0, min(6.0, v / 4))
    c = CT.score(w, y)
    if c:
        content += min(4.0, c / 3)
    g = GL.score(w, y)
    if g:
        content += max(-2.0, min(4.0, g / 3))
    if need_content and content <= 0:
        return -99.0                      # an owner from callers alone needs evidence beyond shape and virtual calls
    s += content
    h = SH.score(w, y)
    if h is not None:
        s += 2 * h
    return s


def solve(pw, targets, cls_of, free):
    taken = set(pw.values())
    scored = {}
    for w in targets:
        k = cls_of(w)
        if not k:
            continue
        weak = cls_of == S.owner and not S.owner_strong(w)
        lst = sorted(((score(w, y, pw, weak), y) for y in by_class.get(k, ()) if free(y, taken) and S.fits(w, y)), reverse=True)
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
        if s < MIN or (len(lst) > 1 and s - lst[1][0] < MARGIN) or best_of_y[y][1] != w:
            continue
        out[w] = (y, s, lst[1][0] if len(lst) > 1 else None)
    return out


ok = bad = tried = 0
pw0 = dict(S.port_of_win)
byk = collections.defaultdict(list)
for w, y in pw0.items():
    if int(w, 16) < winport.LIBRARY_START and S.def_count[y] == 1 and y in S.loc and '::' in y:
        byk[W.class_of(y)].append((w, y))
for k, lst in byk.items():
    lst.sort()
    for i in range(0, len(lst), 4):
        hid = dict(lst[i:i + 4])
        pw = {a: b for a, b in pw0.items() if a not in hid}
        hy = set(hid.values())
        got = solve(pw, list(hid), lambda w: k, lambda y, taken: y in hy or (y not in taken and not S.win_of_port.get(y)))
        for w, y in hid.items():
            if w in got:
                tried += 1
                if got[w][0] == y:
                    ok += 1
                else:
                    bad += 1
                    if bad <= 10:
                        print('control wrong: %s %s -> %s %.1f %s' % (w, y, got[w][0], got[w][1], got[w][2]))

props, rounds = {}, 0
while True:
    rounds += 1
    targets = [w for w in S.ledger if S.is_open(w) and w not in S.port_of_win and int(w, 16) < winport.LIBRARY_START]
    found = solve(S.port_of_win, targets, S.owner, lambda y, taken: y not in taken and not S.win_of_port.get(y))
    new = 0
    for w, (y, s, s2) in found.items():
        if w in props or S.win_of_port.get(y):
            continue
        props[w] = (y, s, s2)
        S.port_of_win[w] = y
        S.win_of_port[y].add(w)
        S.ledger[w][4] = 'wired'
        new += 1
    if not new or rounds > 10:
        break
answers = []
with open(os.path.join(W.N, 'win-class.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tbytes\tport function\tscore\tsecond\n')
    for w, (y, s, s2) in sorted(props.items()):
        fh.write('%s\t%d\t%s\t%.1f\t%s\n' % (w, S.sizes.get(w, 0), y, s, '' if s2 is None else '%.1f' % s2))
        answers.append(dict(address=w, answer='wired', port=S.defs[y],
                            evidence='best in %s on callees, virtual calls, values, globals and code shape (score %.1f, next %s)'
                                     % (W.class_of(y), s, '-' if s2 is None else '%.1f' % s2)))
print('rounds %d; answers %d' % (rounds, len(answers)))
print('control (paired functions hidden 4 per class at a time): %d tried, %d right, %d wrong' % (tried, ok, bad))
good = ok >= 50 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
W.write_answers(TOOL, answers if good else [])
print('written' if good else 'control below 95%: nothing written')
