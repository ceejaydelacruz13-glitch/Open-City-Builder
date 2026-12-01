#!/usr/bin/env python3
# Phase 6l: open Windows functions the port already has, chosen among the candidates of their callers' gaps by content.
# For every paired caller (Windows C with port P), the calls are lined up on the callees already paired (as win_seq.py);
# each gap offers its open Windows callees the unpaired port callees of the same gap (up to MAX_GAP a side). Every
# (Windows W, port y) offer is scored:
#   callees   W's direct callees that are paired, whose port function y calls too (+3 each); W calls paired functions and
#             y calls none of them (-3)
#   ret       the bytes W pops at return (`ret N`) equal the stack bytes of y's parameter list (+1); they differ (excluded)
#   owner     the structure pass's owner of W is y's class (+2); another known class (-2)
#   offers    each further paired caller offering y (+1)
#   position  a gap with as many open Windows callees as unpaired port callees puts y at W's place in it (+2)
#   vslots    the virtual calls' slot offsets in order (winport.VSlots), a quarter of that score as a bonus, capped at +6
#   content   the IDs / floats / strings both hold, by rarity (winport.Content), a third of that weight, capped at +4
#   shape     the machine-code shape of both builds (winport.Shapes), 0..+3
#   globals   the globals both use (winport.Globals, learned from the paired functions), a third, capped at +4
#   size      a Windows body over 40 bytes against a port body of 1-2 lines, or under 24 bytes against 30+ lines (excluded)
# W takes its best y when the score is >= MIN_SCORE, beats the second by >= MARGIN, and W is also y's best Windows function.
# Windows data and the port's source only.
#   python3 -I tools/names/win_local.py [--dry] [--dyn]   proposals -> re/names/win-local.tsv; answers through write_answers
#   --dyn: the run-time call sequences of both builds (tools/names/run_edges.py: virtual calls included, call-site order,
#          only callers both runs recorded); answers as win_dyn.py, proposals in re/names/win-dyn.tsv
# Control: each paired callee (Windows wc / port pc, inside a paired caller) is hidden in turn and scored again; answers are
# written only at >= 95% right with >= 50 tried.
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import winport  # noqa: E402

DRY = '--dry' in sys.argv
DYN = '--dyn' in sys.argv       # the run-time call sequences (tools/names/run_edges.py) instead of the static ones
TOOL = 'win_dyn.py' if DYN else 'win_local.py'
MAX_GAP = int(os.environ.get('WIN_LOCAL_GAP', '8'))
MIN_SCORE = int(os.environ.get('WIN_LOCAL_MIN', '2'))
MARGIN = int(os.environ.get('WIN_LOCAL_MARGIN', '2'))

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
pcallees = collections.defaultdict(set)
for c in W.rows(os.path.join(W.N, 'port-calls.tsv')):
    if len(c) > 5 and c[4] == 'call' and c[5] in defs and not c[5].startswith('std::'):
        pcallees[c[2]].add(c[5])
        if c[5] not in pseq[c[2]]:
            pseq[c[2]].append(c[5])


def ordered(pairs):
    seq = collections.defaultdict(list)
    for caller, site, callee in sorted(pairs):
        if callee not in seq[caller]:
            seq[caller].append(callee)
    return seq


if DYN:
    # both sides as the programs ran them, in call-site order, virtual calls included: Windows return addresses from
    # tools/cover, the port's from its coverage build. Only callers both runs recorded take part.
    dw = []
    for c in W.rows(os.path.join(W.N, 'run-edges-win.tsv')):
        dw.append((c[0], int(c[1], 16), c[2]))
        callers_of[c[2]].add(c[0])
    dp = []
    for c in W.rows(os.path.join(W.N, 'run-edges-port.tsv')):
        if c[2] in defs and not c[2].startswith('std::'):
            dp.append((c[0], int(c[1], 16), c[2]))
            pcallees[c[0]].add(c[2])
    wseq, pseq = ordered(dw), ordered(dp)

sizes = W.functions()
VS = winport.VSlots(type('Sizes', (), {'sizes': sizes})())
CT = winport.Content(type('Defs', (), {'defs': defs, 'loc': {n: (d.split(' ', 1)[0].rsplit(':', 1)[0], int(d.split(' ', 1)[0].rsplit(':', 1)[1])) for n, d in defs.items()}})())
GL = winport.Globals(winport.State(TOOL))
SH = winport.Shapes()   # learned from the pairs known when the pass starts
pops = W.pops()
src_lines = {}


def src(name):
    loc = defs[name].split(' ', 1)[0]
    f, line = loc.rsplit(':', 1)
    if f not in src_lines:
        src_lines[f] = open(os.path.join(W.ROOT, f), encoding='utf-8', errors='replace').read().split('\n')
    return src_lines[f], int(line) - 1


_bl = {}


def body_lines(name):
    if name not in _bl:
        text, i = src(name)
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
    """stack bytes of the definition's parameter list, or None (unknown / variadic / class by value)"""
    if name not in _ab:
        text, i = src(name)
        blob = ' '.join(text[i:i + 12])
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


def size_ok(w, p):
    n = body_lines(p)
    if sizes.get(w, 0) > 40 and n <= 2:
        return False
    if sizes.get(w, 0) < 24 and n >= 30:
        return False
    return True


def wpaired_callees(w, hidden_w=None):
    return {port_of_win[x] for x in wseq.get(w, ()) if x != hidden_w and x in port_of_win}


def score(w, y, offers, hidden_w=None):
    if not size_ok(w, y):
        return None
    s = 0
    pa = port_arg_bytes(y)
    if w in pops and pa is not None:
        if pops[w] != pa:
            if not (pops[w] == 0):      # cdecl / static functions pop nothing whatever they take
                return None
        else:
            s += 1
    wc = wpaired_callees(w, hidden_w)
    if wc:
        shared = len(wc & pcallees.get(y, set()))
        s += 3 * shared if shared else -3
    own = ledger.get(w, [''] * 4)[2] if w in ledger else ''
    ycls = W.class_of(y)
    if own and ycls and not own.startswith(('fn ', 'table_')):
        s += 2 if own == ycls else -2
    s += offers - 1
    v = VS.score(w, y)
    if v is not None:
        s += max(0.0, min(6.0, v / 4))    # the virtual calls in order (winport.VSlots): a bonus, capped
    c = CT.score(w, y)
    if c:
        s += min(4.0, c / 3)              # the IDs / floats / strings both hold (winport.Content): a bonus, capped
    g = GL.score(w, y) if GL else None
    if g:
        s += max(0.0, min(4.0, g / 3))    # the globals both use (winport.Globals): a bonus, capped
    h = SH.score(w, y)
    if h:
        s += h                            # the machine-code shape (winport.Shapes): 0..+3
    return s


def gapsets(ws, ps, hidden_w=None, hidden_p=None):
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
        po = [p for p in ps[j0 + 1:j1] if p == hidden_p or (not win_of_port.get(p) and port_candidate(p))]
        if wo and po and len(wo) <= MAX_GAP and len(po) <= MAX_GAP:
            out.append((wo, po))
    return out


def solve(pairs, hidden_w=None, hidden_p=None, only=None):
    offers = collections.defaultdict(collections.Counter)    # W -> y -> callers offering
    rank_hits = collections.defaultdict(collections.Counter)  # W -> y -> gaps of equal counts with y at W's position
    for w, p in pairs:
        ws, ps = wseq.get(w, []), pseq.get(p, [])
        if not ws or not ps:
            continue
        for wo, po in gapsets(ws, ps, hidden_w, hidden_p):
            for x in wo:
                if only is not None and x != only:
                    continue
                for y in po:
                    offers[x][y] += 1
                if len(wo) == len(po) > 1:
                    rank_hits[x][po[wo.index(x)]] += 1
    scored = {}
    for x, cnt in offers.items():
        lst = []
        for y, n in cnt.items():
            s = score(x, y, n, hidden_w)
            if s is not None:
                lst.append((s + (2 if rank_hits[x][y] else 0), y))
        lst.sort(reverse=True)
        scored[x] = lst
    best_w_of = {}
    for x, lst in scored.items():
        for s, y in lst:
            if y not in best_w_of or s > best_w_of[y][0]:
                best_w_of[y] = (s, x, best_w_of.get(y, (None, None, None))[0])
            elif s == best_w_of[y][0]:
                best_w_of[y] = (s, None, s)
    out = {}
    for x, lst in scored.items():
        if not lst or lst[0][0] < MIN_SCORE:
            continue
        if len(lst) > 1 and lst[0][0] - lst[1][0] < MARGIN:
            continue
        y = lst[0][1]
        if only is None and best_w_of.get(y, (0, None))[1] != x:
            continue
        out[x] = (y, lst[0][0], lst[1][0] if len(lst) > 1 else None)
    return out


ok = bad = tried = 0
for wc, pc in list(port_of_win.items()):
    if int(wc, 16) >= LIBRARY_START or len(callers_of.get(wc, ())) > MAX_CALLERS or def_count[pc] != 1:
        continue
    cs = [w for w in callers_of.get(wc, ()) if w in port_of_win and pc in pseq.get(port_of_win[w], ())]
    if not cs:
        continue
    tried += 1
    got = solve([(w, port_of_win[w]) for w in cs], hidden_w=wc, hidden_p=pc, only=wc)
    if wc in got:
        if got[wc][0] == pc:
            ok += 1
        else:
            bad += 1
            if bad <= 12:
                print('control wrong: %s %s -> %s %s' % (wc, pc, got[wc][0], got[wc][1:]))

props, rounds = {}, 0
while True:
    rounds += 1
    found = solve(list(port_of_win.items()))
    new = 0
    for x, (y, s, s2) in found.items():
        if x in props or x in port_of_win or win_of_port.get(y):
            continue
        props[x] = (y, s, s2)
        port_of_win[x] = y
        win_of_port[y].add(x)
        ledger[x][4] = 'wired'
        new += 1
    if not new or rounds > 20:
        break

answers = []
with open(os.path.join(W.N, 'win-dyn.tsv' if DYN else 'win-local.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tbytes\tport function\tscore\tsecond\n')
    for x, (y, s, s2) in sorted(props.items()):
        fh.write('%s\t%d\t%s\t%d\t%s\n' % (x, sizes.get(x, 0), y, s, '' if s2 is None else s2))
        answers.append(dict(address=x, answer='wired', port=defs[y],
                            evidence='best of its callers\' gap candidates (score %d, next %s: shared callees, ret bytes, owner)'
                                     % (s, '-' if s2 is None else s2)))
print('rounds %d; answers %d' % (rounds, len(answers)))
print('control (each paired callee hidden in turn): %d tried, %d right, %d wrong, %d not found'
      % (tried, ok, bad, tried - ok - bad))
good = ok >= 50 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
W.write_answers(TOOL, answers if good else [])
print('written' if good else 'control below 95%: nothing written')
