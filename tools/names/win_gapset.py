#!/usr/bin/env python3
# Phase 6l: open Windows functions the port already has, found by intersecting call gaps across callers.
# win_seq.py pairs a gap only when it holds exactly one open Windows callee and one unpaired port callee. Here every gap
# of up to MAX_GAP on each side counts: for an open Windows callee W, each paired caller (Windows C with port P) whose
# aligned gap holds W offers the set of unpaired port callees in the same gap. The sets from all of W's callers are
# intersected; one port function left, offered by two callers or more, is W. The pairing must also hold the other way:
# the port function's own candidate sets (from each port caller's gaps) must intersect to W alone.
# Windows data and the port's source only.
#   python3 -I tools/names/win_gapset.py [--dry]   proposals -> re/names/win-gapset.tsv; answers through write_answers
# Control: every anchor in turn is hidden and the rule run again; answers are written only at >= 95% right (>= 50 tried).
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

DRY = '--dry' in sys.argv
TOOL = 'win_gapset.py'
MAX_GAP = int(os.environ.get('WIN_GAPSET_GAP', '4'))
MIN_CALLERS = int(os.environ.get('WIN_GAPSET_MIN', '2'))

ledger = {}
for c in W.rows(W.LEDGER):
    c = list(c)
    if len(c) > 7 and c[7] == TOOL:
        c[4], c[5] = 'open', ''
    ledger[c[0]] = c
defs = {}
win_of_port = collections.defaultdict(set)
port_of_win = {}
for f, line, name, win in W.port_defs():
    defs.setdefault(name, '%s:%d %s' % (f, line, name))
    if win:
        win_of_port[name].add(win)
        port_of_win.setdefault(win, name)
for a, c in ledger.items():
    if len(c) > 5 and c[4] == 'wired' and c[5] and ' ' in c[5]:
        name = c[5].split(' ', 1)[1]
        win_of_port[name].add(a)
        port_of_win.setdefault(a, name)

LIBRARY_START = 0x009dc000
MAX_CALLERS = 8
callers_of = collections.defaultdict(set)
wseq = collections.defaultdict(list)
for c in W.rows(os.path.join(W.DEEP, 'calls.tsv')):
    if len(c) < 3 or len(c[2]) > 8:
        continue
    callers_of[W.a8(c[2])].add(W.a8(c[0]))
    wseq[W.a8(c[0])].append((int(c[1], 16), W.a8(c[2])))
for k in wseq:
    seen, out = set(), []
    for _, t in sorted(wseq[k]):
        if t not in seen:
            seen.add(t)
            out.append(t)
    wseq[k] = out


def is_open(a):
    c = ledger.get(a)
    return bool(c) and len(c) > 4 and c[4] == 'open'


def candidate(a):
    return is_open(a) and int(a, 16) < LIBRARY_START and len(callers_of.get(a, ())) <= MAX_CALLERS


HELPER_CLASSES = ('cRZAutoRefCount::', 'cRZSysServPtr::', 'cSCPropertyHelp::', 'SCLuaTableRef::', 'SC4Percentage::',
                  'cRZString::', 'cRZBaseString::', 'cS3DVector', 'SC4Rect')
def_count = collections.Counter(name for _, _, name, _ in W.port_defs())


def port_candidate(name):
    return def_count[name] == 1 and not name.startswith(HELPER_CLASSES)


pseq = collections.defaultdict(list)
pcallers = collections.defaultdict(set)
for c in W.rows(os.path.join(W.N, 'port-calls.tsv')):
    if len(c) > 5 and c[4] == 'call' and c[5] in defs and not c[5].startswith('std::'):
        pcallers[c[5]].add(c[2])
        if c[5] not in pseq[c[2]]:
            pseq[c[2]].append(c[5])

sizes = W.functions()
src_lines = {}


def body_lines(name):
    loc = defs[name].split(' ', 1)[0]
    f, line = loc.rsplit(':', 1)
    if f not in src_lines:
        src_lines[f] = open(os.path.join(W.ROOT, f), encoding='utf-8', errors='replace').read().split('\n')
    text = src_lines[f]
    i = int(line) - 1
    depth, n = 0, 0
    for k in range(i, min(len(text), i + 400)):
        depth += text[k].count('{') - text[k].count('}')
        n += 1
        if depth <= 0 and '{' in ''.join(text[i:k + 1]):
            break
    return n


def size_fits(w, p):
    """a > 40 byte Windows function is not a one- or two-line port accessor; a port body of 30+ lines is not a
    Windows function under 24 bytes"""
    n = body_lines(p)
    if sizes.get(w, 0) > 40 and n <= 2:
        return False
    if sizes.get(w, 0) < 24 and n >= 30:
        return False
    return True


def gapsets(ws, ps, hidden_w=None, hidden_p=None):
    """(windows open callees, port unpaired callees) per gap of one aligned caller pair"""
    def wpaired(w):
        return w != hidden_w and w in port_of_win and port_of_win[w] in ps
    anchors = []
    for i, w in enumerate(ws):
        if wpaired(w):
            j = ps.index(port_of_win[w])
            if not anchors or j > anchors[-1][1]:
                anchors.append((i, j))
    bounds = [(-1, -1)] + anchors + [(len(ws), len(ps))]
    out = []
    for (i0, j0), (i1, j1) in zip(bounds, bounds[1:]):
        if any(w != hidden_w and w in port_of_win for w in ws[i0 + 1:i1]):
            continue
        wo = [w for w in ws[i0 + 1:i1] if w == hidden_w or (candidate(w) and w not in port_of_win)]
        po = [p for p in ps[j0 + 1:j1]
              if p == hidden_p or ((not win_of_port.get(p) or p == hidden_p) and port_candidate(p))]
        if wo and po and len(wo) <= MAX_GAP and len(po) <= MAX_GAP:
            out.append((wo, po))
    return out


def solve(pairs_known, hidden_w=None, hidden_p=None, only=None):
    """W -> port function, by intersection over callers, checked the other way round"""
    wsets = collections.defaultdict(list)      # W -> [(caller, set of port callees)]
    psets = collections.defaultdict(list)      # P -> [(caller, set of windows callees)]
    for w, p in pairs_known:
        ws, ps = wseq.get(w, []), pseq.get(p, [])
        if not ws or not ps:
            continue
        if only is not None and only not in ws:
            continue
        for wo, po in gapsets(ws, ps, hidden_w, hidden_p):
            for x in wo:
                wsets[x].append((w, frozenset(y for y in po if size_fits(x, y))))
            for y in po:
                psets[y].append((w, frozenset(wo)))
    out = {}
    for x, lst in wsets.items():
        if only is not None and x != only:
            continue
        callers = {c for c, _ in lst}
        if len(callers) < MIN_CALLERS:
            continue
        s = None
        for _, st in lst:
            s = set(st) if s is None else s & st
        if not s or len(s) != 1:
            continue
        y = next(iter(s))
        r = None
        for _, st in psets[y]:
            r = set(st) if r is None else r & st
        if r != {x}:
            continue
        out[x] = (y, sorted(callers))
    return out


known = list(port_of_win.items())
ok = bad = tried = 0
for wc, pc in known:
    if int(wc, 16) >= LIBRARY_START or len(callers_of.get(wc, ())) > MAX_CALLERS or def_count[pc] != 1:
        continue
    cs = [w for w in callers_of.get(wc, ()) if w in port_of_win]
    if len(cs) < MIN_CALLERS:
        continue
    tried += 1
    got = solve([(w, port_of_win[w]) for w in cs], hidden_w=wc, hidden_p=pc, only=wc)
    if wc in got:
        if got[wc][0] == pc:
            ok += 1
        else:
            bad += 1
            if bad <= 15:
                print('control wrong: %s %s -> %s' % (wc, pc, got[wc][0]))

props, rounds = {}, 0
while True:
    rounds += 1
    found = solve(list(port_of_win.items()))
    new = 0
    for x, (y, cs) in found.items():
        if x in props or x in port_of_win or win_of_port.get(y):
            continue
        props[x] = (y, cs)
        port_of_win[x] = y
        win_of_port[y].add(x)
        ledger[x][4] = 'wired'
        new += 1
    if not new or rounds > 20:
        break

answers = []
with open(os.path.join(W.N, 'win-gapset.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tbytes\tport function\twindows callers\n')
    for x, (y, cs) in sorted(props.items()):
        fh.write('%s\t%d\t%s\t%s\n' % (x, sizes.get(x, 0), y, ' '.join('%s=%s' % (c, port_of_win.get(c, '')) for c in cs)))
        answers.append(dict(address=x, answer='wired', port=defs[y],
                            evidence='the one unpaired port callee left in every gap it shares with %d paired callers (%s)'
                                     % (len(cs), ', '.join(cs)[:200])))
print('rounds %d; answers %d' % (rounds, len(answers)))
print('control (each paired callee hidden in turn): %d tried, %d right, %d wrong, %d not found'
      % (tried, ok, bad, tried - ok - bad))
good = ok >= 50 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
W.write_answers(TOOL, answers if good else [])
print('written' if good else 'control below 95%: nothing written')
