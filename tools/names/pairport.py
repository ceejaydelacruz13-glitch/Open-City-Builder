#!/usr/bin/env python3
# Phase 6h: the port <-> Windows pairing from our port source and the Windows binary alone (no other build's names). The
# port's names are labels; the evidence for each pair is what both sides contain.
#   stage A, anchors: (1) a string literal found in one port function and one Windows function only; (2) distinctive
#     constants (IDs, floats), weighted by rarity on the Windows side, the best Windows function holding most of the
#     port function's weight and beating the second (tools/names/compare.py's reading of both sides).
#   stage B, the call graph: from paired functions, the direct calls of a port function and of its Windows pair, in
#     order; an unpaired callee in the same position on both sides between two paired ones pairs (two callers agreeing).
# A cross-check of the name map (USER s110: the Mac build may be a reference, the Windows build is always the oracle):
# where this pass and the map disagree, the Windows code decides. Measured each run against re/names/confirmed.tsv (the hand-confirmed truth set, by port name) and, for information,
# against the earlier map's port-windows.tsv.
#   python3 -I tools/names/pairport.py      -> re/names/pairport.tsv (file, line, port name, windows, stage, evidence)
import collections
import importlib.util
import math
import os
import pickle
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
N = os.path.join(ROOT, 're', 'names')
W = os.path.join(ROOT, 'scratch', 'downloads', 'sc4-research-win', 'artifacts', 'code', 'SimCity4-deep')
OUT = os.path.join(ROOT, 'scratch', 'win-compare')
PORT_ONLY = ('app', 'render', 'experimental_host', 'runtime')

argv = sys.argv
sys.argv = [argv[0], os.path.join(OUT, 'pp-tmp')]
spec = importlib.util.spec_from_file_location('compare', os.path.join(ROOT, 'tools', 'names', 'compare.py'))
cmp = importlib.util.module_from_spec(spec)
_stdout = sys.stdout
sys.stdout = open(os.devnull, 'w')
spec.loader.exec_module(cmp)
sys.stdout = _stdout
sys.argv = argv

# ---- the Windows side -------------------------------------------------------------------------------------------------
win_vals = pickle.load(open(os.path.join(OUT, 'winconsts.pickle'), 'rb'))  # made by pair_consts.py
win_funcs = set()
for line in open(os.path.join(W, 'functions.tsv'), encoding='utf-8', errors='replace'):
    c = line.split('\t')
    if c[0] != 'address':
        win_funcs.add(c[0].zfill(8))
win_strings = collections.defaultdict(set)
for line in open(os.path.join(W, 'string-references.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 4 and c[0] != 'function' and len(c[3]) >= 6:
        win_strings[c[0].zfill(8)].add(c[3])
calls = collections.defaultdict(list)  # caller -> callees in call-site order
for line in open(os.path.join(W, 'calls.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 3 and c[0] != 'caller':
        calls[c[0].zfill(8)].append((int(c[1], 16), c[2].zfill(8)))
for k in calls:
    calls[k] = [t for _, t in sorted(calls[k])]
df = collections.Counter(v for vals in win_vals.values() for v in vals)
total = len(win_vals)
index = collections.defaultdict(set)
for addr, vals in win_vals.items():
    for v in vals:
        if df[v] <= 25:
            index[v].add(addr)
string_owner = collections.defaultdict(set)
for addr, ss in win_strings.items():
    for s in ss:
        string_owner[s].add(addr)

# ---- the port side ----------------------------------------------------------------------------------------------------
STR = re.compile(r'"((?:\\.|[^"\\])*)"')
port = []  # (file, line, name, body)
for line in open(os.path.join(N, 'port-windows.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if c[0] == 'file' or len(c) < 3:
        continue
    parts = c[0].split('/')
    if len(parts) > 3 and parts[2] in PORT_ONLY:
        continue
    port.append((c[0], int(c[1]), c[2], cmp.body_at(os.path.join(ROOT, c[0]), int(c[1]))))
earlier = {}
for line in open(os.path.join(N, 'port-windows.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 4 and c[3] and c[0] != 'file':
        earlier[(c[0], int(c[1]))] = c[3].zfill(8)


def code_strings(body):
    body = re.sub(r'//[^\n]*', '', body)
    out = set()
    for line in body.split('\n'):
        if re.search(r'printf|fprintf|getenv|DEBUG|Trace', line):
            continue  # our own log text
        for m in STR.finditer(line):
            s = m.group(1).encode('utf-8').decode('unicode_escape', errors='ignore') if '\\' in m.group(1) else m.group(1)
            if len(s) >= 6:
                out.add(s)
    return out


port_str = {i: code_strings(p[3]) for i, p in enumerate(port)}
port_str_owner = collections.defaultdict(set)
for i, ss in port_str.items():
    for s in ss:
        port_str_owner[s].add(i)

pairs = {}  # port index -> (windows, stage, evidence)

# stage A1: strings unique on both sides
for s, owners in port_str_owner.items():
    if len(owners) == 1 and len(string_owner.get(s, ())) == 1:
        i = next(iter(owners))
        w = next(iter(string_owner[s]))
        prev = pairs.get(i)
        if prev and prev[0] != w:
            pairs[i] = (None, 'A1', 'strings disagree')
        elif not prev:
            pairs[i] = (w, 'A1', 'string "%s"' % s[:40])
pairs = {i: p for i, p in pairs.items() if p[0]}

# stage A2: constants
def weight(v):
    return math.log(total / df[v]) if df[v] else 0.0


for i, (f, line, name, body) in enumerate(port):
    if i in pairs or body.count('\n') < 3:
        continue
    vals = {x for x in cmp.norm(cmp.port_consts(body)) if cmp.distinctive(x)}
    if len(vals) < 2:
        continue
    weights = {v: weight(v) for v in vals if df[v]}
    have = sum(weights.values())
    if have <= 0:
        continue
    score = collections.Counter()
    for v, wv in weights.items():
        for a in index.get(v, ()):
            score[a] += wv
    if not score:
        continue
    top = score.most_common(2)
    a, s1 = top[0]
    s2 = top[1][1] if len(top) > 1 else 0.0
    if s1 / have >= 0.6 and (not s2 or s1 / s2 >= 2.0) and s1 >= 8.0:
        pairs[i] = (a, 'A2', 'constants %.2f / margin %s' % (s1 / have, '%.1f' % (s1 / s2) if s2 else 'only'))

# a Windows function two port functions claim pairs with neither (overloads and helpers stay open)
claims = collections.Counter(p[0] for p in pairs.values())
pairs = {i: p for i, p in pairs.items() if claims[p[0]] == 1}
stage_a = len(pairs)

# ---- stage B: the call graph ------------------------------------------------------------------------------------------
defs_by_name = collections.defaultdict(list)
for i, (f, line, name, body) in enumerate(port):
    defs_by_name[name.split('::')[-1]].append(i)
CALL = re.compile(r'\b([A-Za-z_]\w*)\s*\(')
SKIP = {'if', 'for', 'while', 'switch', 'return', 'sizeof', 'static_cast', 'reinterpret_cast', 'const_cast',
        'dynamic_cast', 'decltype', 'catch'}


def port_calls(i):
    """the port functions a body calls, in order, when the called name belongs to one port function only"""
    f, line, name, body = port[i]
    head = body.split('{', 1)[1] if '{' in body else body
    head = re.sub(r'//[^\n]*', '', head)
    head = re.sub(r'"(?:\\.|[^"\\])*"', '""', head)
    out = []
    own_class = name.rsplit('::', 1)[0] if '::' in name else None
    for m in CALL.finditer(head):
        n = m.group(1)
        if n in SKIP:
            continue
        cands = defs_by_name.get(n, [])
        if len(cands) > 1 and own_class:
            cands = [k for k in cands if port[k][2].rsplit('::', 1)[0] == own_class] or cands
        if len(cands) == 1 and cands[0] != i:
            out.append(cands[0])
    return out


for round_ in range(6):
    win_taken = {p[0] for p in pairs.values()}
    votes = collections.defaultdict(collections.Counter)
    for i, (w, stage, ev) in list(pairs.items()):
        pc = port_calls(i)
        wc = [t for t in calls.get(w, []) if t in win_funcs]
        # walk both lists between paired anchors: segments of equal length 1..3 of unpaired callees pair in order
        pos_p = [k for k, x in enumerate(pc) if x in pairs]
        pos_w = {}
        for k, x in enumerate(wc):
            pos_w.setdefault(x, k)
        bounds = [(-1, -1)]
        for k in pos_p:
            wk = pos_w.get(pairs[pc[k]][0])
            if wk is not None and wk > bounds[-1][1]:
                bounds.append((k, wk))
        bounds.append((len(pc), len(wc)))
        for (p0, w0), (p1, w1) in zip(bounds, bounds[1:]):
            seg_p = [x for x in pc[p0 + 1:p1] if x not in pairs]
            seg_w = [x for x in wc[w0 + 1:w1] if x not in win_taken]
            seg_p = list(dict.fromkeys(seg_p))
            seg_w = list(dict.fromkeys(seg_w))
            if 1 <= len(seg_p) == len(seg_w) <= 3:
                for x, y in zip(seg_p, seg_w):
                    votes[x][y] += 1
    added = 0
    claimed = collections.Counter()
    picks = {}
    for x, c in votes.items():
        (y, n), *rest = c.most_common(2) + [(None, 0)]
        if n >= 2 and (not rest or rest[0][1] == 0 or n >= 2 * rest[0][1]):
            picks[x] = y
            claimed[y] += 1
    for x, y in picks.items():
        if claimed[y] == 1:
            pairs[x] = (y, 'B', 'call graph, %d callers agree' % votes[x][y])
            added += 1
    if not added:
        break

# ---- measure ----------------------------------------------------------------------------------------------------------
by_name = collections.defaultdict(set)
for i, (w, stage, ev) in pairs.items():
    by_name[port[i][2]].add(w)
truth = right = wrong = 0
for line in open(os.path.join(N, 'confirmed.tsv'), encoding='utf-8'):
    if line.startswith('#') or not line.strip():
        continue
    c = line.rstrip('\n').split('\t')
    if c[0].startswith('PLANT'):
        continue
    truth += 1
    got = by_name.get(c[1])
    if got:
        if c[0].zfill(8) in got:
            right += 1
        else:
            wrong += 1
            print('TRUTH WRONG %s %s got %s' % (c[0], c[1], ' '.join(sorted(got))))
agree = disagree = new = 0
for i, (w, stage, ev) in pairs.items():
    e = earlier.get((port[i][0], port[i][1]))
    if e is None:
        new += 1
    elif e == w:
        agree += 1
    else:
        disagree += 1
with open(os.path.join(N, 'pairport.tsv'), 'w', encoding='utf-8') as out:
    out.write('file\tline\tport name\twindows\tstage\tevidence\tearlier map\n')
    for i, (w, stage, ev) in sorted(pairs.items()):
        f, line, name, _ = port[i]
        out.write('%s\t%d\t%s\t%s\t%s\t%s\t%s\n' % (f, line, name, w, stage, ev, earlier.get((f, line), '')))
st = collections.Counter(p[1] for p in pairs.values())
print('port functions (recovered code): %d; paired %d (A1 strings %d, A2 constants %d, B call graph %d)' % (
    len(port), len(pairs), st['A1'], st['A2'], st['B']))
print('truth set: %d pairs, %d right, %d wrong, %d not paired' % (truth, right, wrong, truth - right - wrong))
print('against the earlier map: %d agree, %d disagree, %d new' % (agree, disagree, new))
print('written', os.path.relpath(os.path.join(N, 'pairport.tsv'), ROOT))
