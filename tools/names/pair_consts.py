#!/usr/bin/env python3
# Phase 6h step 4, one more pairing pass: port functions with no Windows address, paired by their constants. Each port
# function body (over 3 lines) gives its distinctive constants (IDs >= 0x10000, floats; tools/names/compare.py's
# reading); every Windows function's decompile gives its own. A value counts by its rarity on the Windows side (log of
# the inverse document frequency); the best Windows function must hold most of the port function's weight, beat the
# second best clearly, and not be named in the locked map already.
#   python3 -I tools/names/pair_consts.py              precision on the already paired functions, then the new pairs ->
#                                                      scratch/win-compare/pair_consts.tsv
#   python3 -I tools/names/pair_consts.py --aliases    appends port functions matching an already named Windows function
#                                                      under another name to re/names/port-aliases.tsv (coverage >= 0.8)
#   python3 -I tools/names/pair_consts.py --corrections  also appends the new pairs to re/names/corrections.tsv (then run
#                                                      tools/names/merge.py, --lock after review, port_windows.py)
# The candidate must also sit within 0x3000 of another paired Windows function of the same class (MSVC links a class's
# methods together), and no paired Windows function of the same class may call it (then it is that function's
# helper, inlined in the port), nor an unpaired function near the class (ambiguous wrapper / helper). The thresholds are the ones whose precision on the known pairs is at least 99% (printed each run).
import collections
import importlib.util
import math
import os
import pickle
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
N = os.path.join(ROOT, 're', 'names')
W = os.path.join(ROOT, 'scratch', 'downloads', 'sc4-research-win', 'artifacts', 'code', 'SimCity4-deep')
OUT = os.path.join(ROOT, 'scratch', 'win-compare')
CACHE = os.path.join(OUT, 'winconsts.pickle')

flags = set(sys.argv[1:])
argv = sys.argv
sys.argv = [argv[0], os.path.join(OUT, 'pc-tmp')]
spec = importlib.util.spec_from_file_location('compare', os.path.join(ROOT, 'tools', 'names', 'compare.py'))
cmp = importlib.util.module_from_spec(spec)
_stdout = sys.stdout
sys.stdout = open(os.devnull, 'w')
spec.loader.exec_module(cmp)
sys.stdout = _stdout
sys.argv = argv

# every Windows function's distinctive constants (cached: the decompile does not change)
if os.path.exists(CACHE):
    win = pickle.load(open(CACHE, 'rb'))
else:
    win = {}
    for line in open(os.path.join(W, 'functions.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if c[0] == 'address' or len(c) < 6:
            continue
        path = os.path.join(cmp.NAMED, c[0].zfill(8) + '.c')
        if not os.path.exists(path):
            path = os.path.join(W, c[5])
        if os.path.exists(path):
            vals = {x for x in cmp.norm(cmp.win_consts(open(path, encoding='utf-8', errors='replace').read())) if cmp.distinctive(x)}
            if vals:
                win[c[0].zfill(8)] = vals
    os.makedirs(OUT, exist_ok=True)
    pickle.dump(win, open(CACHE, 'wb'))
df = collections.Counter(v for vals in win.values() for v in vals)
index = collections.defaultdict(set)
for addr, vals in win.items():
    for v in vals:
        if df[v] <= 25:
            index[v].add(addr)
total = len(win)


def weight(v):
    return math.log(total / df[v]) if df[v] else 0.0


locked = set()
for line in open(os.path.join(N, 'functions.tsv'), encoding='latin-1'):
    c = line.split('\t')
    if c and c[0] and not c[0].startswith('#'):
        locked.add(c[0].zfill(8))

PORT_ONLY = ('app', 'render', 'experimental_host', 'runtime')
known, unknown = [], []
for line in open(os.path.join(N, 'port-windows.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if c[0] == 'file' or len(c) < 7:
        continue
    parts = c[0].split('/')
    if len(parts) > 3 and parts[2] in PORT_ONLY:
        continue
    body = cmp.body_at(os.path.join(ROOT, c[0]), int(c[1]))
    if body.count('\n') < 3:
        continue
    vals = {x for x in cmp.norm(cmp.port_consts(body)) if cmp.distinctive(x)}
    if not vals:
        continue
    (known if c[3] else unknown).append((c[0], int(c[1]), c[2], c[3].zfill(8) if c[3] else '', vals))


# where each class's paired Windows functions sit (MSVC links a class's methods from one object file, close together)
class_addrs = collections.defaultdict(list)
for f, line, name, addr, vals in known:
    if '::' in name:
        class_addrs[name.rsplit('::', 1)[0]].append(int(addr, 16))
for f2 in [os.path.join(N, 'port-windows.tsv')]:
    for line in open(f2, encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 4 and c[3] and c[0] != 'file' and '::' in c[2]:
            class_addrs[c[2].rsplit('::', 1)[0]].append(int(c[3], 16))
NEAR = 0x3000
callers = collections.defaultdict(set)
for line in open(os.path.join(W, 'calls.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 3 and c[0] != 'caller':
        callers[c[2].zfill(8)].add(c[0].zfill(8))
class_of_win = {}
for line in open(os.path.join(N, 'port-windows.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 4 and c[3] and c[0] != 'file' and '::' in c[2]:
        class_of_win.setdefault(c[3].zfill(8), set()).add(c[2].rsplit('::', 1)[0])


def wrapped(name, addr, known_answer=None):
    """an unpaired function near the class calls the candidate: the port function may be that wrapper with the helper
    inlined, so the pair is ambiguous (in the precision test the known answer counts as unpaired, as it is in a real run)"""
    for c in callers.get(addr, ()):
        if c != addr and (c not in locked or c == known_answer) and near_class(name, c, exclude=None if c == known_answer else known_answer):
            return True
    return False


def helper_of_paired(name, addr, exclude=None):
    """a paired Windows function of the same class calls the candidate: it is that function's helper"""
    if '::' not in name:
        return False
    cls = name.rsplit('::', 1)[0]
    return any(cls in class_of_win.get(c, ()) for c in callers.get(addr, ()) if c != exclude)


def near_class(name, addr, exclude=None):
    """the candidate sits within NEAR of another paired function of the same class (the pair under test left out)"""
    if '::' not in name:
        return False
    a = int(addr, 16)
    others = [x for x in class_addrs.get(name.rsplit('::', 1)[0], ()) if exclude is None or x != int(exclude, 16)]
    return any(abs(a - x) <= NEAR for x in others)


def best(vals, pool_ok):
    weights = {v: weight(v) for v in vals if df[v]}
    have = sum(weights.values())
    if have <= 0:
        return None
    score = collections.Counter()
    for v, wv in weights.items():
        for addr in index.get(v, ()):
            if pool_ok(addr):
                score[addr] += wv
    if not score:
        return None
    top = score.most_common(2)
    a, s1 = top[0]
    s2 = top[1][1] if len(top) > 1 else 0.0
    # the Windows function's own distinctive weight not explained by the port function (a big function sharing a few IDs)
    extra = sum(weight(v) for v in win[a] if v not in vals)
    return a, s1 / have, (s1 / s2) if s2 else float('inf'), s1, extra


GRID = [(cov, margin) for cov in (0.5, 0.6, 0.7, 0.8) for margin in (1.5, 2.0, 3.0)]
# The precision test mirrors the real pass: the pool is every Windows function not in the locked map, plus the known
# answer (as if it were still unnamed); a Windows function two port functions claim pairs with neither.
results = [(f, line, name, addr, best(vals, lambda a, addr=addr: a not in locked or a == addr))
           for f, line, name, addr, vals in known if len(vals) >= 2]
chosen = None
print('precision on %d paired port functions with 2+ distinctive values:' % len(results))
for cov, margin in GRID:
    hits = [(addr, b) for f, line, name, addr, b in results if b and b[1] >= cov and b[2] >= margin and b[3] >= 8.0
            and near_class(name, b[0], exclude=addr) and not helper_of_paired(name, b[0], exclude=addr)
            and not wrapped(name, b[0], known_answer=addr)]
    claims = collections.Counter(b[0] for addr, b in hits)
    hits = [(addr, b) for addr, b in hits if claims[b[0]] == 1]
    right = sum(1 for addr, b in hits if b[0] == addr)
    prec = right / len(hits) if hits else 0.0
    print('  coverage >= %.1f, margin >= %.1f: %4d answered, %4d right (%.1f%%)' % (cov, margin, len(hits), right, 100 * prec))
    if prec >= 0.99 and (chosen is None or len(hits) > chosen[2]):
        chosen = (cov, margin, len(hits))
if '--wrong' in flags:
    shown, (cov_w, margin_w) = 0, (chosen[0], chosen[1]) if chosen else (0.6, 2.0)
    for f, line, name, addr, b in results:
        if b and b[1] >= cov_w and b[2] >= margin_w and b[3] >= 8.0 and b[0] != addr and shown < 25 and near_class(name, b[0], exclude=addr) and not helper_of_paired(name, b[0], exclude=addr) and not wrapped(name, b[0], known_answer=addr):
            shown += 1
            print('WRONG %-55s known %s got %s cov %.2f margin %.1f extra %.1f' % (name[:55], addr, b[0], b[1], min(b[2], 99), b[4]))
if not chosen:
    sys.exit('no threshold reaches 99% precision; nothing paired')
cov, margin, _ = chosen
print('using coverage >= %.1f, margin >= %.1f' % (cov, margin))

taken = collections.Counter()
new = []
for f, line, name, addr, vals in unknown:
    if len(vals) < 2:
        continue
    b = best(vals, lambda a: a not in locked)
    if b and b[1] >= cov and b[2] >= margin and b[3] >= 8.0 and near_class(name, b[0]) and not helper_of_paired(name, b[0]) \
            and not wrapped(name, b[0]):
        new.append((f, line, name, b))
        taken[b[0]] += 1
new = [r for r in new if taken[r[3][0]] == 1]  # a Windows function two port functions claim pairs with neither
with open(os.path.join(OUT, 'pair_consts.tsv'), 'w', encoding='utf-8') as out:
    out.write('windows\tport name\tport\tcoverage\tmargin\tweight\n')
    for f, line, name, b in sorted(new, key=lambda r: -r[3][1]):
        out.write('%s\t%s\t%s:%d\t%.2f\t%.1f\t%.1f\n' % (b[0], name, f, line, b[1], min(b[2], 99), b[3]))
# Port functions whose constants match an already named Windows function: the port's name differs from the map's (a
# renamed or differently qualified function), listed for review in alias.tsv (never written to the map automatically).
names = {}
for line in open(os.path.join(N, 'functions.tsv'), encoding='latin-1'):
    c = line.rstrip('\n').split('\t')
    if len(c) > 1:
        names[c[0].zfill(8)] = c[1]
joined = {}
for line in open(os.path.join(N, 'port-windows.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) > 3 and c[3] and c[0] != 'file':
        joined.setdefault(c[3].zfill(8), []).append(c[2])
aliases = []
for f, line, name, addr, vals in unknown:
    if len(vals) < 2:
        continue
    b = best(vals, lambda a: a in locked)
    if b and b[1] >= cov and b[2] >= margin and b[3] >= 8.0 and near_class(name, b[0]):
        aliases.append((b[0], names.get(b[0], '?'), name, '%s:%d' % (f, line), ','.join(joined.get(b[0], [])), b[1]))
with open(os.path.join(OUT, 'alias.tsv'), 'w', encoding='utf-8') as out:
    out.write('windows\tmap name\tport name\tport\talready joined to\tcoverage\n')
    for r in aliases:
        out.write('%s\t%s\t%s\t%s\t%s\t%.2f\n' % r)
print('unpaired port functions matching an already named Windows function (alias.tsv): %d, of them not joined to any '
      'port function: %d' % (len(aliases), sum(1 for r in aliases if not r[4])))
print('unpaired port functions with constants: %d; new pairs: %d -> %s' % (
    len(unknown), len(new), os.path.relpath(os.path.join(OUT, 'pair_consts.tsv'), ROOT)))
if '--aliases' in flags:
    have = set()
    apath = os.path.join(N, 'port-aliases.tsv')
    if os.path.exists(apath):
        have = {tuple(l.split('\t')[:2]) for l in open(apath, encoding='utf-8') if not l.startswith('#')}
    with open(apath, 'a', encoding='utf-8') as out:
        n = 0
        for win_addr, mapname, pname, where, joined_to, coverage in aliases:
            f = where.rsplit(':', 1)[0]
            if coverage >= 0.8 and not joined_to and (f, pname) not in have:
                out.write('%s\t%s\t%s\tconstants match %s (coverage %.2f; tools/names/pair_consts.py)\n' % (f, pname, win_addr, mapname, coverage))
                n += 1
    print('appended %d aliases to re/names/port-aliases.tsv' % n)
if '--corrections' in flags:
    # the name: the port's own signature, read from our source (no other build is consulted)
    import re

    def types(params):
        out, depth, cur = [], 0, ''
        for ch in params + ',':
            depth += ch in '<(' 
            depth -= ch in '>)'
            if ch == ',' and depth == 0:
                p = re.sub(r'\b(const|class|struct|enum)\b|std::|sc4::|gz::|s3d::', ' ', cur.split('=')[0])
                p = re.sub(r'\s+', ' ', p).strip()
                m = re.match(r'^(.*?[\w>*&\]])\s+([A-Za-z_]\w*)$', p)
                if m and not m.group(1).endswith(('unsigned', 'signed', 'long', 'short')):
                    p = m.group(1)
                p = re.sub(r'\s*([*&])', r'\1', p).replace(' ', '')
                if p not in ('', 'void'):
                    out.append(p)
                cur = ''
            else:
                cur += ch
        return out

    def port_params(f, line):
        text = ' '.join(open(os.path.join(ROOT, f), encoding='utf-8', errors='replace').read().split('\n')[line - 1:line + 3])
        m = re.search(r'::\w+\s*\(((?:[^()]|\([^()]*\))*)\)', text)
        return types(m.group(1)) if m else None

    def port_signature(f, line, name):
        text = ' '.join(open(os.path.join(ROOT, f), encoding='utf-8', errors='replace').read().split('\n')[line - 1:line + 3])
        m = re.search(r'::\w+\s*\(((?:[^()]|\([^()]*\))*)\)', text)
        return '%s(%s)' % (name, ', '.join(types(m.group(1)))) if m else name

    with open(os.path.join(N, 'corrections.tsv'), 'a', encoding='latin-1') as out:
        for f, line, name, b in new:
            full, mac = port_signature(f, line, name), ''
            out.write('%s\t%s\t%s\tpaired by constants against the port source (tools/names/pair_consts.py: coverage %.2f, margin %.1f)\n' % (
                b[0].lstrip('0') or '0', full, mac, b[1], min(b[2], 99)))
    print('appended %d pairs to re/names/corrections.tsv' % len(new))
