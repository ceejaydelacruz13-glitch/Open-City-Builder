#!/usr/bin/env python3
# Phase 6l: open Windows functions the port already has, found by lining up call sequences.
# For every Windows function W that has a port function P (re/names/port-windows.tsv, or a wired answer of the ledger),
# the direct calls W makes (in call-site order, calls.tsv of the export) and the direct calls P makes (in source order,
# re/names/port-calls.tsv) are lined up on the calls already paired (anchors). Between two neighbouring anchors (or an end),
# when exactly one open Windows callee and exactly one port callee without a Windows pairing are left, they are the same
# function. Windows data and the port's source only.
#   python3 -I tools/names/win_seq.py [--dry]     proposals -> re/names/win-seq.tsv; answers through write_answers
# Control: every anchor in turn is hidden (its Windows side treated as open, its port side as unpaired) and the gap rule run
# again; answers are written only when it gets at least 95% of those right (and at least 50 are tried).
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

DRY = '--dry' in sys.argv

ledger = {}
for c in W.rows(W.LEDGER):
    c = list(c)
    if len(c) > 7 and c[7] == 'win_seq.py':
        c[4], c[5] = 'open', ''        # this pass's own earlier answers are worked out again
    ledger[c[0]] = c
defs = {}                                   # port name -> "file:line name" (first definition)
win_of_port = collections.defaultdict(set)  # port name -> Windows addresses paired with it
port_of_win = {}                            # Windows address -> port name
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


LIBRARY_START = 0x009dc000   # from here on: the C runtime, STLport and the bundled libraries, never game or framework code
MAX_GAP = int(os.environ.get('WIN_SEQ_GAP', '1'))   # open functions per gap paired in order
MAX_CALLERS = 8               # a helper called from more places than this is shared library code (templates, folds)
callers_of = collections.defaultdict(set)
for c in W.rows(os.path.join(W.DEEP, 'calls.tsv')):
    if len(c) >= 3 and len(c[2]) <= 8:
        callers_of[W.a8(c[2])].add(W.a8(c[0]))


def is_open(a):
    c = ledger.get(a)
    return bool(c) and len(c) > 4 and c[4] == 'open'


def candidate(a):
    """an open Windows function the gap rule may name: game or framework code with few callers"""
    return is_open(a) and int(a, 16) < LIBRARY_START and len(callers_of.get(a, ())) <= MAX_CALLERS


# Windows call sequences (direct calls, call-site order, first occurrence)
wseq = collections.defaultdict(list)
for c in W.rows(os.path.join(W.DEEP, 'calls.tsv')):
    if len(c) < 3 or len(c[2]) > 8:
        continue
    wseq[W.a8(c[0])].append((int(c[1], 16), W.a8(c[2])))
for k in wseq:
    seen, out = set(), []
    for _, t in sorted(wseq[k]):
        if t not in seen:
            seen.add(t)
            out.append(t)
    wseq[k] = out

# port helper classes Windows inlines or templates away (smart pointers, property helpers, Lua table refs, percentages)
HELPER_CLASSES = ('cRZAutoRefCount::', 'cRZSysServPtr::', 'cSCPropertyHelp::', 'SCLuaTableRef::', 'SC4Percentage::',
                  'cRZString::', 'cRZBaseString::', 'cS3DVector', 'SC4Rect')
def_count = collections.Counter(name for _, _, name, _ in W.port_defs())


def port_candidate(name):
    return def_count[name] == 1 and not name.startswith(HELPER_CLASSES)


# port call sequences (direct calls of functions the port defines, source order, first occurrence)
pseq = collections.defaultdict(list)
for c in W.rows(os.path.join(W.N, 'port-calls.tsv')):
    if len(c) > 5 and c[4] == 'call' and c[5] in defs and not c[5].startswith('std::'):
        if c[5] not in pseq[c[2]]:
            pseq[c[2]].append(c[5])


sizes = W.functions()
src_lines = {}


def body_lines(name):
    """the source lines of a port definition up to its closing brace at the definition's indent (rough, for sizes)"""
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
    """a Windows function of more than 40 bytes is not a port body of one or two lines (an accessor)"""
    return sizes.get(w, 0) <= 40 or body_lines(p) > 2


def gaps(ws, ps, hidden_w=None, hidden_p=None):
    """(windows callee, port callee) pairs the gap rule finds in one aligned caller"""
    def wpaired(w):
        return w != hidden_w and w in port_of_win and port_of_win[w] in ps
    anchors = []          # (windows index, port index)
    for i, w in enumerate(ws):
        if wpaired(w):
            j = ps.index(port_of_win[w])
            if not anchors or j > anchors[-1][1]:
                anchors.append((i, j))
    bounds = [(-1, -1)] + anchors + [(len(ws), len(ps))]
    out = []
    for (i0, j0), (i1, j1) in zip(bounds, bounds[1:]):
        wo = [w for w in ws[i0 + 1:i1] if w == hidden_w or (candidate(w) and w not in port_of_win)]
        po = [p for p in ps[j0 + 1:j1] if p == hidden_p or (not win_of_port.get(p) and port_candidate(p))]
        # every Windows callee in the gap must be open (a paired one out of order means the sequences disagree here)
        if 1 <= len(wo) == len(po) <= MAX_GAP and not any(w != hidden_w and w in port_of_win for w in ws[i0 + 1:i1]):
            pairs = list(zip(wo, po))       # more than one: paired in order
            if not all(size_fits(x, y) for x, y in pairs):
                continue
            out.extend(pairs)
    return out


ok, bad, tried = 0, 0, 0
for w, p in list(port_of_win.items()):      # control, on the pairs known before this pass
    ws, ps = wseq.get(w, []), pseq.get(p, [])
    for wc in ws:
        pc = port_of_win.get(wc)
        if pc is None or pc not in ps:
            continue
        tried += 1
        got = [x for x in gaps(ws, ps, hidden_w=wc, hidden_p=pc) if x[0] == wc]
        if got:
            if got[0][1] == pc:
                ok += 1
            else:
                bad += 1

props, rounds = {}, 0
while True:                                  # each round's pairs are anchors for the next
    rounds += 1
    found = {}
    for w, p in list(port_of_win.items()):
        ws, ps = wseq.get(w, []), pseq.get(p, [])
        if not ws or not ps:
            continue
        for wc, pc in gaps(ws, ps):
            found.setdefault(wc, set()).add((pc, w, p))
    new = 0
    claim = collections.defaultdict(set)    # one port function taken by several Windows functions in one round:
    for wc, s_ in found.items():            # copies of one body (same size) are kept, anything else is dropped
        if len({pc for pc, _, _ in s_}) == 1:
            claim[next(iter(s_))[0]].add(wc)
    for pc, ws_ in claim.items():
        if len(ws_) > 1 and len({sizes.get(x, 0) for x in ws_}) > 1:
            for x in ws_:
                found.pop(x, None)
    for wc, s_ in found.items():
        if {pc for pc, _, _ in s_} and len({pc for pc, _, _ in s_}) == 1 and wc not in props:
            pc = next(iter(s_))[0]
            props[wc] = s_
            port_of_win[wc] = pc
            win_of_port[pc].add(wc)
            ledger[wc][4] = 'wired'
            new += 1
        elif wc not in props:
            props.setdefault(wc, s_)
    if not new or rounds > 20:
        break

answers = []
with open(os.path.join(W.N, 'win-seq.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tport function\tvia (windows caller -> port caller)\tagree\n')
    for wc, s in sorted(props.items()):
        targets = {pc for pc, _, _ in s}
        via = '; '.join('%s -> %s' % (w, p) for _, w, p in sorted(s))[:300]
        fh.write('%s\t%s\t%s\t%d\n' % (wc, ' | '.join(sorted(targets)), via, len(s)))
        if len(targets) == 1:
            pc = next(iter(targets))
            answers.append(dict(address=wc, answer='wired', port=defs[pc],
                                evidence='the only open call between the same paired neighbours as the port\'s %s in %s'
                                         % (pc, via)))
print('rounds %d; proposals %d (%d agree on one port function)' % (rounds, len(props), len(answers)))
print('control (each anchor hidden in turn): %d tried, %d found right, %d found wrong, %d not found'
      % (tried, ok, bad, tried - ok - bad))
good = ok >= 50 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
if not good:
    W.write_answers('win_seq.py', [])
    print('control below 95%: no answers written')
    sys.exit(1)
W.write_answers('win_seq.py', answers)
print('answers written: %d' % len(answers))
