#!/usr/bin/env python3
# Phase 6h, triage of the compare report: for every open report row (not settled in re/names/checked.tsv), try to explain
# each differing constant with a rule; a row whose every value is explained is "explained" (with the reasons), the rest is
# the residue to read on Windows by hand.
#   python3 -I tools/names/triage.py [--validate] [--write]
#     (no flag)   writes scratch/win-compare/triage.tsv and prints the counts per rule and row class
#     --validate  runs the rules over the rows already found to differ for real (checked.tsv: fixed, different, verified)
#                 and lists every one the rules would have explained away: a rule that explains a real difference is wrong.
#                 Run it in a copy of an older tree (native/src from a commit before the fixes, re/names copied, tools
#                 copied): only rows fixed after that commit still hold their real difference there. s110 check on
#                 2724552c: the 13 rows fixed in s110 all stay unexplained (the 5 listed are rows fixed before it).
#     --write     appends the explained rows to re/names/checked.tsv as verdict `auto` with the reasons
# Rules, per value:
#   Windows-only value (in the port's file but not in the paired function, or in another port file):
#     port-callee   the port function names a function or constant whose definition (same file, or the paired file's
#                   header / source twin) holds the value: the port moved the code into a helper or a table
#   port-only value:
#     debug         every port line holding it is a log / trace / debug-switch line
#     win-callee    a function the Windows function calls (two levels) holds it: Windows kept the helper, the port inlined it
#     reciprocal    Windows has 1 / value (the port multiplies where Windows divides, or the reverse)
#     idiom         the x87 rounding constants (1.5 * 2^23 = 12582912, 0x4b400000) and the debug fill 0xdeadbeef
import collections
import struct
import importlib.util
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
N = os.path.join(ROOT, 're', 'names')
W = os.path.join(ROOT, 'scratch', 'downloads', 'sc4-research-win', 'artifacts', 'code', 'SimCity4-deep')
OUT = os.path.join(ROOT, 'scratch', 'win-compare')

flags = set(sys.argv[1:])
argv = sys.argv
sys.argv = [argv[0], OUT]
spec = importlib.util.spec_from_file_location('compare', os.path.join(ROOT, 'tools', 'names', 'compare.py'))
cmp = importlib.util.module_from_spec(spec)
_stdout = sys.stdout
sys.stdout = open(os.devnull, 'w')
spec.loader.exec_module(cmp)  # also rewrites report.tsv, so the triage always reads the current report
sys.stdout = _stdout
sys.argv = argv

checked = collections.OrderedDict()
for line in open(os.path.join(N, 'checked.tsv'), encoding='utf-8'):
    if line.startswith('#') or not line.strip():
        continue
    c = line.rstrip('\n').split('\t')
    checked[c[0].zfill(8)] = c[1]
SETTLED = ('same', 'fixed', 'platform', 'verified', 'auto')
REAL = ('fixed', 'different', 'verified')

# Windows call graph: caller -> callees
callees = collections.defaultdict(set)
for line in open(os.path.join(W, 'calls.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 3 and c[0] != 'caller':
        callees[c[0].zfill(8)].add(c[2].zfill(8))
_wcache = {}


def win_values(addr):
    if addr not in _wcache:
        path = os.path.join(cmp.NAMED, addr + '.c')
        if not os.path.exists(path):
            path = os.path.join(cmp.WX, addr + '.c')
        _wcache[addr] = ({x for x in cmp.norm(cmp.win_consts(open(path, encoding='utf-8', errors='replace').read()))
                          if cmp.distinctive(x)} if os.path.exists(path) else set())
    return _wcache[addr]


def win_callee_values(addr, depth=2):
    out, frontier, seen = set(), {addr}, {addr}
    for _ in range(depth):
        nxt = set()
        for a in frontier:
            for b in callees.get(a, ()):
                if b not in seen:
                    seen.add(b)
                    nxt.add(b)
                    out |= win_values(b)
        frontier = nxt
    return out


# port sources by file, and the definitions in them: name -> (file, text of the definition)
_src = {}


def src(path):
    if path not in _src:
        full = os.path.join(ROOT, path)
        _src[path] = open(full, encoding='utf-8', errors='replace').read() if os.path.exists(full) else ''
    return _src[path]


def twins(path):
    stem = os.path.splitext(path)[0]
    return [p for p in (stem + '.cpp', stem + '.h', stem + '.inl') if os.path.exists(os.path.join(ROOT, p))]


DEF = re.compile(r'^[^\n;{}]*?\b([A-Za-z_]\w*)\s*(?:\([^;{]*\)[^;{]*\{|(?:\[[^\]]*\])?\s*=|\{)', re.M)


def definitions(path):
    """the named top-level pieces of a file (functions, tables, constants) with their text"""
    text = src(path)
    out = []
    for m in DEF.finditer(text):
        name = m.group(1)
        if name in ('if', 'for', 'while', 'switch', 'return', 'else', 'case'):
            continue
        start = m.start()
        # the piece runs to the end of its braces or its statement
        depth, i, opened = 0, m.end() - 1, False
        while i < len(text):
            ch = text[i]
            if ch == '{':
                depth += 1
                opened = True
            elif ch == '}':
                depth -= 1
                if opened and depth <= 0:
                    break
            elif ch == ';' and depth <= 0:
                break
            i += 1
        out.append((name, text[start:i + 1]))
    return out


_defs = {}


def defs_with_value(path, value):
    key = (path, value)
    if key not in _defs:
        names = set()
        for p in twins(path):
            for name, text in definitions(p):
                if value in {x for x in cmp.norm(cmp.port_consts(text)) if cmp.distinctive(x)}:
                    names.add(name)
        _defs[key] = names
    return _defs[key]


_global = None


def global_index():
    """every named definition in native/src: value -> {names}, and how many definitions carry each name"""
    global _global
    if _global is None:
        by_value, name_count = collections.defaultdict(set), collections.Counter()
        for dirpath, _, files in os.walk(os.path.join(ROOT, 'native', 'src')):
            for fname in files:
                if fname.endswith(('.h', '.cpp', '.inl')):
                    rel = os.path.relpath(os.path.join(dirpath, fname), ROOT)
                    for name, text in definitions(rel):
                        name_count[name] += 1
                        for x in cmp.norm(cmp.port_consts(text)):
                            if cmp.distinctive(x):
                                by_value[x].add(name)
        _global = (by_value, name_count)
    return _global


DEBUG_LINE = re.compile(r'printf|fprintf|puts\(|getenv|DEBUG|Trace|SC4_UNWIRED|assert|static_assert|LOG', re.I)


def only_on_debug_lines(body, value):
    hit = False
    for line in body.split('\n'):
        vals = {x for x in cmp.norm(cmp.port_consts(line)) if cmp.distinctive(x)}
        if value in vals:
            if not DEBUG_LINE.search(line):
                return False
            hit = True
    return hit


IDIOM = {('f', 12582912.0), ('f', 12582900.0), ('i', 0x4b400000), ('i', 0xdeadbeef)}


def parse(token):
    if token.startswith('0x'):
        return ('i', int(token, 16))
    if token.endswith('f'):
        return ('f', round(float(token[:-1]), 6))
    return ('i', int(token, 16) if token.startswith('0x') else int(token))


def float_bits(token):
    """the float a 32-bit integer constant spells (Windows stores a float literal through an integer move), or None"""
    if not token.startswith('0x'):
        return None
    v = int(token, 16)
    if v < 0x33000000 or 0x50000000 <= v < 0xb3000000 or v >= 0xd0000000:
        return None  # outside 2^-25 .. 2^33 in either sign: not a float anyone writes
    f = struct.unpack('<f', struct.pack('<I', v))[0]
    return f  # judged by whether the port holds the same float, not by how round it is


def artifacts(tokens, body, path, idents, others=()):
    """Windows-only values that are no IDs: {token: reason}.
    float-bits  the integer is the bit pattern of a float the port function (or a constant it names) holds
    byte-flag   two or more values equal but for a low byte of 0..3: one byte written into a stale stack slot
    bool-over-id  another constant of the Windows function with its low byte replaced by 00 / 01"""
    out = {}
    FL = r'(?<![\w.])(-?\d+\.\d*(?:[eE][-+]?\d+)?)f?\b'
    floats = {round(float(x), 5) for x in re.findall(FL, body)}
    for name, text in definitions(path):  # the constants and tables the function names
        if name in idents:
            floats |= {round(float(x), 5) for x in re.findall(FL, text)}
    groups = collections.defaultdict(list)
    for t in tokens:
        f = float_bits(t)
        if f is not None and (round(f, 5) in floats or defs_with_value(path, ('f', round(f, 6))) & idents):
            out[t] = '%s float-bits %g' % (t, f)
        elif t.startswith('0x'):
            v = int(t, 16)
            if v >> 8 and (v & 0xff) <= 3:
                groups[v >> 8].append(t)
    for g in groups.values():
        if len(g) >= 2:
            for t in g:
                out[t] = '%s byte-flag' % t
    # a bool returned in AL over a register that still holds an ID: the ID with its low byte 00 or 01
    ids = {v[1] >> 8 for v in others if v[0] == 'i' and v[1] > 0xffff and (v[1] & 0xff) > 1}
    for t in tokens:
        if t not in out and t.startswith('0x'):
            v = int(t, 16)
            if (v & 0xff) <= 1 and v >> 8 in ids:
                out[t] = '%s bool-over-id' % t
    return out


def explain(row):
    """(reasons per value, unexplained values) for one report row"""
    path, line = row['port'].rsplit(':', 1)
    body = cmp.body_at(os.path.join(ROOT, path), int(line))
    idents = set(re.findall(r'\b[A-Za-z_]\w*\b', body))
    w_here = win_values(row['windows'])
    w_callee = None
    reasons, left = [], []
    art = artifacts(row['winonly'], body, path, idents, w_here)
    for token in row['winonly']:
        if token in art:
            reasons.append(art[token])
            continue
        v = parse(token)
        own = row['name'].split('::')[-1]
        names = (defs_with_value(path, v) & idents) - {own}
        if names:
            reasons.append('%s port-callee %s' % (token, sorted(names)[0]))
            continue
        # a helper or host elsewhere in the port: a name the function uses whose definition holds the value, specific
        # enough (at most 3 definitions carry the name) not to be a generic Init / DoMessage match
        by_value, name_count = global_index()
        names = {n for n in by_value.get(v, ()) & idents if n != own and name_count[n] <= 3 and len(n) > 4}
        if names:
            reasons.append('%s port-callee-elsewhere %s' % (token, sorted(names)[0]))
        else:
            left.append(token)
    for token in row['portonly']:
        v = parse(token)
        if v in IDIOM:
            reasons.append('%s idiom' % token)
            continue
        if only_on_debug_lines(body, v):
            reasons.append('%s debug' % token)
            continue
        if v[0] == 'f' and v[1] and ('f', round(1.0 / v[1], 6)) in w_here | {('f', round(1.0 / v[1], 5))}:
            reasons.append('%s reciprocal' % token)
            continue
        if w_callee is None:
            w_callee = win_callee_values(row['windows'])
        if v in w_callee or (v[0] == 'f' and cmp.f5_any(v) in {cmp.f5_any(x) for x in w_callee}):
            reasons.append('%s win-callee' % token)
            continue
        left.append(token)
    return reasons, left


rows = []
for line in open(os.path.join(OUT, 'report.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if c[0] == 'score' or len(c) < 8:
        continue
    c += [''] * (9 - len(c))
    rows.append({'score': float(c[0]), 'port': c[1], 'name': c[2], 'windows': c[3].zfill(8), 'nowhere': c[4].split(),
                 'winonly': c[5].split() + c[8].split(), 'portonly': c[6].split()})

if '--validate' in flags:
    bad = 0
    pool = [r for r in rows if checked.get(r['windows']) in REAL and not r['nowhere']]
    for r in pool:
        reasons, left = explain(r)
        if not left:
            bad += 1
            print('WOULD HIDE  %s %s %s  (%s)  %s' % (r['windows'], checked[r['windows']], r['name'], '; '.join(reasons), r['port']))
    print('validate: %d rows with a real difference (and no nowhere values); the rules would explain away %d' % (len(pool), bad))
    sys.exit(1 if bad else 0)

open_rows = [r for r in rows if checked.get(r['windows']) not in SETTLED]
counts, rule_counts, out = collections.Counter(), collections.Counter(), []
for r in open_rows:
    if r['nowhere']:
        path, line = r['port'].rsplit(':', 1)
        body = cmp.body_at(os.path.join(ROOT, path), int(line))
        art = artifacts(r['nowhere'], body, path, set(re.findall(r'\b[A-Za-z_]\w*\b', body)), win_values(r['windows']))
        if not all(t in art for t in r['nowhere']):
            counts['residue (Windows value nowhere in the port)'] += 1
            out.append((r, [], [t for t in r['nowhere'] if t not in art]))
            continue
    reasons, left = explain(r)
    for x in reasons:
        rule_counts[x.split()[1]] += 1
    path, line = r['port'].rsplit(':', 1)
    lines = cmp.body_at(os.path.join(ROOT, path), int(line)).count('\n') + 1
    if left and lines <= 3 and len(r['winonly']) >= 4:
        counts['pairing? (short port body, many Windows-only values)'] += 1
        out.append((r, reasons + ['pairing? port body %d lines' % lines], left))
        continue
    counts['explained' if not left else 'residue'] += 1
    out.append((r, reasons, left))
with open(os.path.join(OUT, 'triage.tsv'), 'w', encoding='utf-8') as f:
    f.write('verdict\tscore\tport\tname\twindows\tunexplained\treasons\n')
    for r, reasons, left in sorted(out, key=lambda t: (not t[2], -t[0]['score'])):
        verdict = 'explained' if not left else ('pairing?' if reasons and reasons[-1].startswith('pairing?') else 'residue')
        f.write('%s\t%.1f\t%s\t%s\t%s\t%s\t%s\n' % (verdict, r['score'], r['port'], r['name'],
                                                 r['windows'], ' '.join(left), '; '.join(reasons)))
print('triage of %d open rows:' % len(open_rows), dict(counts))
print('values explained per rule:', dict(rule_counts))
print('written', os.path.relpath(os.path.join(OUT, 'triage.tsv'), ROOT))
if '--write' in flags:
    with open(os.path.join(N, 'checked.tsv'), 'a', encoding='utf-8') as f:
        n = 0
        for r, reasons, left in out:
            if not left and r['windows'] not in checked:
                f.write('%s\tauto\t%s (tools/names/triage.py)\n' % (r['windows'], '; '.join(reasons)[:300]))
                checked[r['windows']] = 'auto'
                n += 1
    print('appended %d rows as auto to re/names/checked.tsv' % n)
