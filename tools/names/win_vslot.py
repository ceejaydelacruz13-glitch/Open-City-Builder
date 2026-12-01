#!/usr/bin/env python3
# Phase 6l: open Windows functions paired inside their owner class by the virtual calls they make.
# Most code of this program calls through interfaces. A Windows function's virtual calls show in its decompile as slot
# offsets ((**(code **)(*p + 0x58))(...)); a port function's as interface methods (re/names/port-calls.tsv, kind vcall),
# which the port's own class layouts (re/names/port-vtables.tsv, destructor pairs counted once as the Windows compiler
# does) turn into the same offsets. For an open Windows function W whose owner (win_owner.py) is class K, every port
# definition of K not yet paired is scored: the longest common run of slot offsets in order, each weighted by its rarity
# among the Windows functions, minus half the weight only one side has, plus 3 per paired direct callee both call.
# Size and `ret N` must agree. W takes its best y when the score reaches MIN, beats the second by MARGIN, and W is y's
# best too. Windows data and the port's source only.
#   python3 -I tools/names/win_vslot.py [--dry]   proposals -> re/names/win-vslot.tsv; answers through write_answers
# Control: each paired function of a class with 2 or more virtual calls is hidden in turn (both sides, the class taken
# from its port name) and scored again; answers are written only at >= 95% right with >= 50 tried.
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import winport  # noqa: E402

DRY = '--dry' in sys.argv
TOOL = 'win_vslot.py'
MIN = float(os.environ.get('WIN_VSLOT_MIN', '8'))
MARGIN = float(os.environ.get('WIN_VSLOT_MARGIN', '4'))
S = winport.State(TOOL)

VS = winport.VSlots(S)
woffs = VS.woffs
pcalls = VS.pcalls
lcs = winport.lcs


by_class = collections.defaultdict(list)
for name in S.defs:
    if '::' in name and S.def_count[name] == 1 and not name.startswith(winport.HELPER_CLASSES):
        by_class[W.class_of(name)].append(name)


def score(w, y, pw, taken):
    s = VS.score(w, y)
    if s is None or len(lcs(woffs(w), pcalls.get(y, [])[:60])) < 2:
        return None
    wc = {pw[x] for x in S.wseq.get(w, ()) if x in pw}
    if wc:
        s += 3 * len(wc & set(S.pseq.get(y, ())))
    return s


def solve(pw, targets, cls_of, free):
    taken = set(pw.values())
    scored = {}
    for w in targets:
        k = cls_of(w)
        if not k or len(woffs(w)) < 2:
            continue
        lst = []
        for y in by_class.get(k, ()):
            if not free(y, taken) or not S.fits(w, y):
                continue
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
        if best_of_y[y][1] != w:
            continue
        out[w] = (y, s, lst[1][0] if len(lst) > 1 else None)
    return out


# control: hide paired functions one class at a time (every paired function of the class with 2+ virtual calls)
ok = bad = tried = 0
pw0 = dict(S.port_of_win)
byk = collections.defaultdict(list)
for w, y in pw0.items():
    if int(w, 16) < winport.LIBRARY_START and S.def_count[y] == 1 and len(woffs(w)) >= 2 and len(pcalls.get(y, ())) >= 2:
        byk[W.class_of(y)].append((w, y))
for k, lst in byk.items():
    for i in range(0, len(lst), 4):            # hide up to 4 of the class at once
        hid = dict(lst[i:i + 4])
        pw = {a: b for a, b in pw0.items() if a not in hid}
        hidden_ys = set(hid.values())
        got = solve(pw, list(hid), lambda w: k,
                    lambda y, taken: y in hidden_ys or (y not in taken and not S.win_of_port.get(y)))
        for w, y in hid.items():
            if w in got:
                tried += 1
                if got[w][0] == y:
                    ok += 1
                else:
                    bad += 1
                    if bad <= 12:
                        print('control wrong: %s %s -> %s %.1f %s' % (w, y, got[w][0], got[w][1], got[w][2]))

props, rounds = {}, 0
while True:
    rounds += 1
    targets = [w for w in S.ledger if S.is_open(w) and w not in S.port_of_win and int(w, 16) < winport.LIBRARY_START]
    found = solve(S.port_of_win, targets, S.owner,
                  lambda y, taken: y not in taken and not S.win_of_port.get(y))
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
with open(os.path.join(W.N, 'win-vslot.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tbytes\tport function\tscore\tsecond\n')
    for w, (y, s, s2) in sorted(props.items()):
        fh.write('%s\t%d\t%s\t%.1f\t%s\n' % (w, S.sizes.get(w, 0), y, s, '' if s2 is None else '%.1f' % s2))
        answers.append(dict(address=w, answer='wired', port=S.defs[y],
                            evidence='same virtual calls in the same order within %s (score %.1f, next %s)'
                                     % (W.class_of(y), s, '-' if s2 is None else '%.1f' % s2)))
print('rounds %d; answers %d' % (rounds, len(answers)))
print('control (paired functions with 2+ virtual calls, hidden 4 per class at a time): %d tried, %d right, %d wrong'
      % (tried, ok, bad))
good = ok >= 50 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
W.write_answers(TOOL, answers if good else [])
print('written' if good else 'control below 95%: nothing written')
