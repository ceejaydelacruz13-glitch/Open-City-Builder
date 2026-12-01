#!/usr/bin/env python3
# Phase 6l: open Windows functions paired inside the source file their address block belongs to.
# MSVC emits each source file as one block of the exe, and a port file is the port of one original file. For every port
# file F: the Windows functions already paired with F's definitions give F's block (the span between the first and last
# of them, kept when at least PURE of the paired functions inside the span belong to F). The open functions inside the
# block are scored against F's definitions not yet paired: the machine-code shape (winport.Shapes, x2), parameter bytes
# against `ret N` (+1, a mismatch excludes), shared paired callees (+3 each), virtual calls / values / globals (capped
# bonuses), and the source order when F keeps the Windows order (+2 for the candidate whose line falls between the lines
# of the paired neighbours on both sides). W takes its best y when the score reaches MIN, beats the second by MARGIN and
# W is y's best too. Windows data and the port's source and binary only.
#   python3 -I tools/names/win_file.py [--dry]   proposals -> re/names/win-file.tsv; answers through write_answers
# Control: in every file, the paired functions inside its block are hidden 3 at a time (both sides) and scored again;
# answers are written only at >= 95% right with >= 50 tried.
import bisect
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import winport  # noqa: E402

DRY = '--dry' in sys.argv
TOOL = 'win_file.py'
MIN = float(os.environ.get('WIN_FILE_MIN', '3'))
MARGIN = float(os.environ.get('WIN_FILE_MARGIN', '1.5'))
PURE = 0.8
S = winport.State(TOOL)
VS, CT, GL, SH = winport.VSlots(S), winport.Content(S), winport.Globals(S), winport.Shapes()
fn_sorted = sorted(S.sizes)


def file_of(name):
    return S.loc[name][0] if name in S.loc else None


def blocks(pw):
    """port file -> (lo, hi, [(addr, name) paired inside, sorted])"""
    byfile = collections.defaultdict(list)
    for w, y in pw.items():
        f = file_of(y)
        if f and int(w, 16) < winport.LIBRARY_START:
            byfile[f].append(w)
    allpaired = sorted(pw)
    out = {}
    for f, ws in byfile.items():
        if len(ws) < 2:
            continue
        ws.sort()
        lo, hi = ws[0], ws[-1]
        inside = allpaired[bisect.bisect_left(allpaired, lo):bisect.bisect_right(allpaired, hi)]
        mine = sum(1 for x in inside if file_of(pw[x]) == f)
        if mine < PURE * len(inside):
            continue
        out[f] = (lo, hi, [(x, pw[x]) for x in inside if file_of(pw[x]) == f])
    return out


def ordered(pairs):
    lines = [S.loc[y][1] for _, y in pairs]
    inc = sum(1 for a, b in zip(lines, lines[1:]) if b > a)
    return len(lines) >= 3 and inc >= 0.8 * (len(lines) - 1)


def score(w, y, pw, pairs, keeps_order):
    pa = S.port_arg_bytes(y)
    s = 0.0
    if w in S.pops and pa is not None:
        if S.pops[w] != pa and S.pops[w] != 0:
            return None
        if S.pops[w] == pa:
            s += 1
    if not S.fits(w, y):
        return None
    h = SH.score(w, y)
    if h is not None:
        s += 2 * h - 1.5                  # shape: -1.5 for an unlike shape, up to +4.5 for an equal one
    wc = {pw[x] for x in S.wseq.get(w, ()) if x in pw}
    if wc:
        s += 3 * len(wc & set(S.pseq.get(y, ())))
    v = VS.score(w, y)
    if v:
        s += max(-2.0, min(4.0, v / 4))
    c = CT.score(w, y)
    if c:
        s += min(4.0, c / 3)
    g = GL.score(w, y)
    if g:
        s += max(-2.0, min(3.0, g / 3))
    if keeps_order:
        addrs = [x for x, _ in pairs]
        i = bisect.bisect_left(addrs, w)
        lo_line = S.loc[pairs[i - 1][1]][1] if i > 0 else 0
        hi_line = S.loc[pairs[i][1]][1] if i < len(pairs) else 10 ** 9
        if lo_line < S.loc[y][1] < hi_line:
            s += 2
    return s


def solve(pw, hidden=()):
    hidden = set(hidden)
    taken = set(pw.values())
    res = {}
    for f, (lo, hi, pairs) in blocks(pw).items():
        cands = [y for y, (ff, _) in S.loc.items() if ff == f and S.def_count[y] == 1 and y not in taken
                 and (y in hidden or not S.win_of_port.get(y)) and not y.startswith(winport.HELPER_CLASSES)]
        if not cands:
            continue
        a0, a1 = bisect.bisect_left(fn_sorted, lo), bisect.bisect_right(fn_sorted, hi)
        opens = [w for w in fn_sorted[a0:a1] if w not in pw and (S.is_open(w) or w in {h for h in hidden})]
        if not opens:
            continue
        keeps = ordered(pairs)
        scored = {}
        for w in opens:
            lst = sorted(((sc, y) for y in cands for sc in [score(w, y, pw, pairs, keeps)] if sc is not None), reverse=True)
            if lst:
                scored[w] = lst
        best_of = {}
        for w, lst in scored.items():
            for sc, y in lst:
                if y not in best_of or sc > best_of[y][0] + 1e-9:
                    best_of[y] = (sc, w)
                elif abs(sc - best_of[y][0]) < 1e-9:
                    best_of[y] = (sc, None)
        for w, lst in scored.items():
            sc, y = lst[0]
            if sc < MIN or (len(lst) > 1 and sc - lst[1][0] < MARGIN) or best_of[y][1] != w:
                continue
            res[w] = (y, sc, lst[1][0] if len(lst) > 1 else None, f)
    return res


pw0 = dict(S.port_of_win)
ok = bad = tried = 0
for f, (lo, hi, pairs) in blocks(pw0).items():
    inner = [(x, y) for x, y in pairs[1:-1] if S.def_count[y] == 1]       # keep the block's two ends
    for i in range(0, len(inner), 3):
        hid = dict(inner[i:i + 3])
        pw = {a: b for a, b in pw0.items() if a not in hid}
        S.win_of_port_backup = None
        got = solve(pw, hidden=list(hid) + list(hid.values()))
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
    found = solve(S.port_of_win)
    new = 0
    for w, (y, sc, s2, f) in found.items():
        if w in props or S.win_of_port.get(y):
            continue
        props[w] = (y, sc, s2, f)
        S.port_of_win[w] = y
        S.win_of_port[y].add(w)
        S.ledger[w][4] = 'wired'
        new += 1
    if not new or rounds > 10:
        break
answers = []
with open(os.path.join(W.N, 'win-file.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tbytes\tport function\tscore\tsecond\tfile\n')
    for w, (y, sc, s2, f) in sorted(props.items()):
        fh.write('%s\t%d\t%s\t%.1f\t%s\t%s\n' % (w, S.sizes.get(w, 0), y, sc, '' if s2 is None else '%.1f' % s2, f))
        answers.append(dict(address=w, answer='wired', port=S.defs[y],
                            evidence='inside the block of %s; best of its unpaired definitions on shape, ret bytes, calls, values and order (score %.1f, next %s)'
                                     % (f.split('/')[-1], sc, '-' if s2 is None else '%.1f' % s2)))
print('rounds %d; answers %d' % (rounds, len(answers)))
print('control (paired functions inside their file block, hidden 3 at a time): %d tried, %d right, %d wrong' % (tried, ok, bad))
good = ok >= 50 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
W.write_answers(TOOL, answers if good else [])
print('written' if good else 'control below 95%: nothing written')
