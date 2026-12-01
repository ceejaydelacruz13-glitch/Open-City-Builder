#!/usr/bin/env python3
# Phase 6l: open Windows functions the port already has, found by source layout.
# MSVC emits a source file's functions in their definition order, and many port files keep the original order. Where two
# Windows functions next to each other in address order (A < B, nothing paired between them) are paired with definitions
# of one port file in increasing line order, and the paired neighbours on both sides continue that order (RUN paired
# functions in a row, same file, increasing lines), the open Windows functions between A and B are the unpaired port
# definitions between A's and B's lines. Taken only when both sides hold the same number (<= MAX_GAP), in order, each
# pair passing the size and `ret N` checks. Windows data and the port's source only.
#   python3 -I tools/names/win_layout.py [--dry]   proposals -> re/names/win-layout.tsv; answers through write_answers
# Control: every paired function inside such a run is hidden in turn (treated as open on the Windows side and unpaired on
# the port side); answers are written only at >= 95% right with >= 50 tried.
import bisect
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

DRY = '--dry' in sys.argv
TOOL = 'win_layout.py'
MAX_GAP = int(os.environ.get('WIN_LAYOUT_GAP', '6'))
RUN = int(os.environ.get('WIN_LAYOUT_RUN', '1'))      # paired neighbours on each side that keep the order
LIBRARY_START = 0x009dc000

ledger = {}
for c in W.rows(W.LEDGER):
    c = list(c)
    if len(c) > 7 and c[7] == TOOL:
        c[4], c[5] = 'open', ''
    ledger[c[0]] = c
defs, loc = {}, {}
win_of_port = collections.defaultdict(set)
port_of_win = {}
by_file = collections.defaultdict(list)
for f, line, name, win in W.port_defs():
    if name not in defs:
        defs[name] = '%s:%d %s' % (f, line, name)
        loc[name] = (f, line)
        by_file[f].append((line, name))
    if win:
        win_of_port[name].add(win)
        port_of_win.setdefault(win, name)
for a, c in ledger.items():
    if len(c) > 5 and c[4] == 'wired' and c[5] and ' ' in c[5]:
        name = c[5].split(' ', 1)[1]
        win_of_port[name].add(a)
        port_of_win.setdefault(a, name)
for f in by_file:
    by_file[f].sort()
def_count = collections.Counter(name for _, _, name, _ in W.port_defs())
sizes = W.functions()
pops = W.pops()
allfn = sorted(int(a, 16) for a in sizes)


def is_open(a):
    c = ledger.get(a)
    return bool(c) and len(c) > 4 and c[4] == 'open'


src_lines = {}


def text_of(f):
    if f not in src_lines:
        src_lines[f] = open(os.path.join(W.ROOT, f), encoding='utf-8', errors='replace').read().split('\n')
    return src_lines[f]


_bl = {}


def body_lines(name):
    if name not in _bl:
        f, line = loc[name]
        text, i = text_of(f), line - 1
        depth, n = 0, 0
        for k in range(i, min(len(text), i + 400)):
            depth += text[k].count('{') - text[k].count('}')
            n += 1
            if depth <= 0 and '{' in ''.join(text[i:k + 1]):
                break
        _bl[name] = n
    return _bl[name]


_ab = {}


def port_arg_bytes(name):
    if name not in _ab:
        f, line = loc[name]
        text = text_of(f)
        blob = ' '.join(text[line - 1:line + 11])
        meth = name.rsplit('::', 1)[-1]
        m = re.search(re.escape(meth) + r'\s*\(', blob)
        r = None
        if m:
            k, depth = m.end() - 1, 0
            for e in range(k, len(blob)):
                if blob[e] == '(':
                    depth += 1
                elif blob[e] == ')':
                    depth -= 1
                    if depth == 0:
                        args = re.sub(r'=\s*[^,)]+', '', blob[k:e + 1])
                        args = re.sub(r'\b(?!const\b|unsigned\b|signed\b|long\b|std::)[A-Za-z_]\w*\s*([,)])', r'\1', args)
                        r = W.arg_bytes(args)
                        break
        _ab[name] = r
    return _ab[name]


def fits(w, p):
    n = body_lines(p)
    if sizes.get(w, 0) > 40 and n <= 2:
        return False
    if sizes.get(w, 0) < 24 and n >= 30:
        return False
    pa = port_arg_bytes(p)
    if w in pops and pa is not None and pops[w] != pa and pops[w] != 0:
        return False
    return True


SEQ = []


def solve(hidden=None):
    """hidden: a Windows address whose pairing is set aside. Returns {windows: port}"""
    pw = {a: p for a, p in port_of_win.items() if a != hidden}
    seq = SEQ if hidden is None else [t for t in SEQ if t[1] != hidden]
    taken = {p for p in pw.values()}
    out = {}
    rng = range(RUN, len(seq) - RUN - 1)
    if hidden is not None:
        k = bisect.bisect_left(seq, (int(hidden, 16), ''))
        rng = range(max(RUN, k - 1), min(len(seq) - RUN - 1, k + 1))
    for i in rng:
        win = seq[i - RUN:i + RUN + 2]                  # RUN before A, A, B, RUN after B
        files = {loc.get(pw[a], (None,))[0] for _, a in win}
        if len(files) != 1 or None in files:
            continue
        lines = [loc[pw[a]][1] for _, a in win]
        if any(y <= x for x, y in zip(lines, lines[1:])):
            continue
        (xa, a), (xb, b) = seq[i], seq[i + 1]
        f = loc[pw[a]][0]
        la, lb = loc[pw[a]][1], loc[pw[b]][1]
        lo, hi = bisect.bisect_right(allfn, xa), bisect.bisect_left(allfn, xb)
        between = ['%08x' % v for v in allfn[lo:hi]]
        wo = [x for x in between if x == hidden or (is_open(x) and x not in pw)]
        if not wo or len(wo) > MAX_GAP:
            continue
        rows = by_file[f]
        po = [n for ln, n in rows[bisect.bisect_right(rows, (la, '￿')):bisect.bisect_left(rows, (lb, ''))]
              if n not in taken and not win_of_port.get(n, set()) - {hidden} and def_count[n] == 1]
        if len(po) != len(wo):
            continue
        pairs = list(zip(wo, po))
        if all(fits(x, y) for x, y in pairs):
            for x, y in pairs:
                out[x] = (y, a, b)
    return out


SEQ[:] = sorted((int(a, 16), a) for a in port_of_win if int(a, 16) < LIBRARY_START)
# control: hide paired functions one at a time (a sample spread over the exe, for time)
ok = bad = tried = 0
paired = sorted(a for a in port_of_win if int(a, 16) < LIBRARY_START and def_count[port_of_win[a]] == 1)
step = 1
base_out = None
for a in paired[::step]:
    got = solve(hidden=a)
    if a in got:
        tried += 1
        if got[a][0] == port_of_win[a]:
            ok += 1
        else:
            bad += 1
            if bad <= 12:
                print('control wrong: %s %s -> %s' % (a, port_of_win[a], got[a][0]))

props, rounds = {}, 0
while True:
    rounds += 1
    SEQ[:] = sorted((int(a, 16), a) for a in port_of_win if int(a, 16) < LIBRARY_START)
    found = solve()
    new = 0
    for x, (y, a, b) in found.items():
        if x in props or x in port_of_win or win_of_port.get(y):
            continue
        props[x] = (y, a, b)
        port_of_win[x] = y
        win_of_port[y].add(x)
        ledger[x][4] = 'wired'
        new += 1
    if not new or rounds > 20:
        break

answers = []
with open(os.path.join(W.N, 'win-layout.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tbytes\tport function\tbetween\n')
    for x, (y, a, b) in sorted(props.items()):
        fh.write('%s\t%d\t%s\t%s %s .. %s %s\n' % (x, sizes.get(x, 0), y, a, port_of_win[a], b, port_of_win[b]))
        answers.append(dict(address=x, answer='wired', port=defs[y],
                            evidence='source layout: between %s (%s) and %s (%s), the same place in the port file'
                                     % (a, port_of_win[a], b, port_of_win[b])))
print('rounds %d; answers %d' % (rounds, len(answers)))
print('control (each paired function in an ordered run hidden in turn): %d tried, %d right, %d wrong' % (tried, ok, bad))
good = ok >= 50 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
W.write_answers(TOOL, answers if good else [])
print('written' if good else 'control below 95%: nothing written')
