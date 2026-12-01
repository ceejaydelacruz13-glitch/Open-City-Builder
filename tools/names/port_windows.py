#!/usr/bin/env python3
# Joins the port's functions with the original Windows build (GOG 1.1.641): every out-of-line definition in native/src
# (.cpp files and headers)
# (Class::Method, or a free function the map names) gets the Windows address the name map (re/names/functions.tsv, tools/names/run.sh) gives its
# reference-build name. A Mac i386 address in a comment next to the definition ("i386 0x0033...", "(i386 0033...)")
# joins by address first; otherwise the name joins when it names one Windows function (overloads: by argument count).
#   python3 -I tools/names/port_windows.py [out.tsv, default re/names/port-windows.tsv]
# Output columns: file, line, name, windows address, map method, mac i386 address, join (addr / name / argc / ambiguous /
# none). Prints the coverage per source directory. Local data (re/ is never committed).
import collections
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, 'native', 'src')
MAP = os.path.join(ROOT, 're', 'names', 'functions.tsv')
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 're', 'names', 'port-windows.tsv')

DEF = re.compile(r'^(?:[A-Za-z_][\w:<>,*&\s]*?[\s*&])?((?:[A-Za-z_]\w*(?:<[^<>()]*>)?::)+~?[A-Za-z_]\w*)\s*\(')
# a free function (no class); a call or a declaration never counts: the body must open before any ';' (below)
NOT_FUNCTIONS = {'if', 'for', 'while', 'switch', 'return', 'sizeof', 'defined', 'static_assert', 'decltype', 'alignof',
                 'main'}
FREE = re.compile(r'^(?:static\s+)?[A-Za-z_][\w:<>,*&\s]*?[\s*&]([A-Za-z_]\w*)\s*\(')
I386 = re.compile(r'i386\s+(?:0x)?([0-9a-fA-F]{6,8})\b')
SKIP_LEAD = ('return ', 'if ', 'else', 'for ', 'while ', 'switch ', 'case ', 'using ', 'typedef ', 'namespace ', '#', '//', '*')
DROP_NS = ('sc4::', 'native::', 'nSCRes::', 'SL::')


def argc(params):
    params = params.strip()
    if params in ('', 'void'):
        return 0
    depth, n = 0, 1
    for ch in params:
        if ch in '<(':
            depth += 1
        elif ch in '>)':
            depth -= 1
        elif ch == ',' and depth == 0:
            n += 1
    return n


def plain(name):
    for ns in DROP_NS:
        if name.startswith(ns):
            name = name[len(ns):]
    return re.sub(r'<[^<>]*>', '', name)


# the name map: reference name -> [(windows, method, mac, argc)]
by_name = collections.defaultdict(list)
by_mac = {}
for line in open(MAP, encoding='utf-8', errors='replace'):
    cols = line.rstrip('\n').split('\t')
    if len(cols) < 4:
        continue
    win, full, method, mac = cols[0], cols[1], cols[2], cols[3]
    head, _, rest = full.partition('(')
    params = rest.rsplit(')', 1)[0] if rest else ''
    entry = (win.zfill(8), method, mac.zfill(8), argc(params), params)
    by_name[plain(head)].append(entry)
    by_mac[mac.zfill(8).lower()] = entry

rows = []
for dirpath, _, files in os.walk(SRC):
    for f in sorted(files):
        if not f.endswith(('.cpp', '.h')):
            continue          # headers too: out-of-line template and inline definitions sit at column 0 there
        path = os.path.join(dirpath, f)
        lines = open(path, encoding='utf-8', errors='replace').read().split('\n')
        for i, text in enumerate(lines):
            if not text or text[0] in ' \t' or text.lstrip().startswith(SKIP_LEAD):
                continue
            m = DEF.match(text)
            if not m:
                m = FREE.match(text)
                if not m or m.group(1) in NOT_FUNCTIONS:
                    continue
            # a definition: the body opens after the parameter list closes (it may span many lines), before any ';'
            tail = ' '.join(lines[i:i + 4])
            depth, close = 0, -1
            joined = ' '.join(lines[i:i + 24])
            for k in range(m.end() - 1, len(joined)):
                ch = joined[k]
                if ch == '(':
                    depth += 1
                elif ch == ')':
                    depth -= 1
                    if depth == 0:
                        close = k
                        break
            if close >= 0:
                tail = joined[:close] + ' '.join([joined[close:]])[:400]
            brace, semi = tail.find('{', close if close >= 0 else 0), tail.find(';', close if close >= 0 else 0)
            if brace < 0 or (0 <= semi < brace):
                continue
            name = plain(m.group(1))
            params = tail[m.end():].split(')')[0]
            near = ' '.join(lines[max(0, i - 4):i + 1])
            macs = I386.findall(near)
            win = method = mac = ''
            how = 'none'
            for a in macs:
                e = by_mac.get(a.zfill(8).lower())
                if e:
                    win, method, mac, _, _ = e
                    how = 'addr'
                    break
            mparams = None
            if how == 'none':
                cands = by_name.get(name, [])
                if len(cands) == 1:
                    win, method, mac, _, mparams = cands[0]
                    how = 'name'
                elif cands:
                    same = [c for c in cands if c[3] == argc(params)]
                    if len(same) == 1:
                        win, method, mac, _, mparams = same[0]
                        how = 'argc'
                    else:
                        how = 'ambiguous'
            rel = os.path.relpath(path, ROOT)
            rows.append((rel, i + 1, name, win, method, mac or (macs[0].zfill(8) if macs else ''), how, (params, mparams)))

# In-class definitions in headers (phase 6h step 1): the enclosing class from a brace stack, the function by a line in
# its body that names it and opens its body ("int GetX() const { ... }"). Joined by Class::name like the rest.
CLASS = re.compile(r'^\s*(?:template\s*<[^>]*>\s*)?(?:class|struct)\s+(?:\w+\s+)*?([A-Za-z_]\w*)\s*(?:final\s*)?(?::[^;{]*)?\{?\s*$')
INCLASS = re.compile(r'^\s+(?:(?:virtual|static|inline|explicit|constexpr)\s+)*(?:[A-Za-z_][\w:<>,*&\s]*?[\s*&])?(~?[A-Za-z_]\w*)\s*\(([^;{]*)\)\s*(?:const)?\s*(?:noexcept)?\s*(?:override|final)?\s*(?::[^;{]*)?\{')
KEYWORDS = {'if', 'for', 'while', 'switch', 'return', 'sizeof', 'catch', 'operator'}


def strip_code(line):
    line = re.sub(r'"(?:\\.|[^"\\])*"', '""', line)
    line = re.sub(r"'(?:\\.|[^'\\])*'", "''", line)
    return line.split('//')[0]


for dirpath, _, files in os.walk(SRC):
    for f in sorted(files):
        if not f.endswith('.h'):
            continue
        path = os.path.join(dirpath, f)
        lines = open(path, encoding='utf-8', errors='replace').read().split('\n')
        stack = []  # (class name or None, depth when it opened)
        depth, pending, in_comment = 0, None, False
        for i, raw in enumerate(lines):
            text = raw
            if in_comment:
                if '*/' not in text:
                    continue
                text, in_comment = text.split('*/', 1)[1], False
            text = re.sub(r'/\*.*?\*/', '', text)
            if '/*' in text:
                text, in_comment = text.split('/*', 1)[0], True
            code = strip_code(text)
            m = CLASS.match(code)
            if m and not code.rstrip().endswith(';'):
                pending = m.group(1)
            cls = next((c for c, _ in reversed(stack) if c), None)
            fm = INCLASS.match(code)
            if fm and cls and stack and stack[-1][1] == depth - 1 and stack[-1][0] == cls and fm.group(1) not in KEYWORDS:
                name = plain(cls + '::' + fm.group(1))
                near = ' '.join(lines[max(0, i - 2):i + 1])
                macs = I386.findall(near)
                win = method = mac = ''
                how = 'none'
                cands = by_name.get(name, [])
                mparams = None
                if len(cands) == 1:
                    win, method, mac, _, mparams = cands[0]
                    how = 'name'
                elif cands:
                    same = [c for c in cands if c[3] == argc(fm.group(2))]
                    if len(same) == 1:
                        win, method, mac, _, mparams = same[0]
                        how = 'argc'
                    else:
                        how = 'ambiguous'
                rows.append((os.path.relpath(path, ROOT), i + 1, name, win, method, mac, how, (fm.group(2), mparams)))
            for ch in code:
                if ch == '{':
                    depth += 1
                    stack.append((pending, depth - 1))
                    pending = None
                elif ch == '}':
                    depth -= 1
                    if stack:
                        stack.pop()
            if code.strip().endswith(';'):
                pending = None



def param_types(params):
    """a parameter list as its types only: names, defaults, const, class keywords and std:: dropped"""
    out, depth, cur = [], 0, ''
    for ch in params + ',':
        if ch in '<(':
            depth += 1
        elif ch in '>)':
            depth -= 1
        if ch == ',' and depth == 0:
            out.append(cur)
            cur = ''
        else:
            cur += ch
    types = []
    for p in out:
        p = p.split('=')[0]
        p = re.sub(r'\b(const|class|struct|enum|std::|sc4::|gz::|s3d::)\b|std::|sc4::|gz::|s3d::', ' ', p)
        p = re.sub(r'\s+', ' ', p).strip()
        # drop a trailing parameter name (an identifier after the type)
        m = re.match(r'^(.*?[\w>*&\]])\s+([A-Za-z_]\w*)$', p)
        if m and not m.group(1).endswith(('unsigned', 'signed', 'long', 'short')):
            p = m.group(1)
        types.append(re.sub(r'\s*([*&])', r'\1', p).replace(' ', ''))
    return [t for t in types if t not in ('', 'void')]


# re/names/port-aliases.tsv (file, port name, windows, why): a port function under another name than the map's (a renamed
# or split-off function), paired by tools/names/pair_consts.py; it joins rows the name join left without an address. Two
# aliases for one (file, name) are overloads: each row takes the one whose Windows signature (re/names/locked.tsv) has
# the row's parameter types (s111: both View3DWin DoMessage(cGZMessage&) and DoMessage(cIGZMessage2*) took the last).
ALIASES = os.path.join(ROOT, 're', 'names', 'port-aliases.tsv')
if os.path.exists(ALIASES):
    alias = collections.defaultdict(list)
    for line in open(ALIASES, encoding='utf-8'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3 and not line.startswith('#'):
            alias[(c[0], c[1])].append(c[2].zfill(8))
    win_params = {}
    for line in open(os.path.join(ROOT, 're', 'names', 'locked.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 2:
            m = re.search(r'\((.*)\)\s*(?:const)?\s*$', c[1])
            win_params[c[0].zfill(8)] = m.group(1) if m else None
    for k, r in enumerate(rows):
        cands = alias.get((r[0], r[2]), [])
        if not cands or r[3]:
            continue
        if len(cands) > 1:
            mine = param_types(r[7][0])
            cands = [a for a in cands if win_params.get(a) is not None and param_types(win_params[a]) == mine]
            if len(cands) != 1:
                continue
        rows[k] = (r[0], r[1], r[2], cands[0], 'A', '', 'alias', r[7])


# Two port definitions of one name joined to the same Windows function by name or argument count are overloads the
# map names only one of: only the definition whose parameter types are the map's keeps the pair (VehicleManager and
# WinMapView DoMessage(cGZMessage&) / DoMessage(cIGZMessage2*) both joined the one the map named).
groups = collections.defaultdict(list)
for k, r in enumerate(rows):
    if r[6] in ('name', 'argc'):
        groups[(r[2], r[3])].append(k)
split = 0
for (name, win), ks in groups.items():
    if len(ks) < 2:
        continue
    sigs = {param_types(rows[k][7][0]).__repr__() for k in ks}
    if len(sigs) < 2:
        continue  # the same signature twice (a definition under two #if branches): leave them
    match = [k for k in ks if rows[k][7][1] is not None and param_types(rows[k][7][0]) == param_types(rows[k][7][1])]
    for k in ks:
        if len(match) == 1 and k == match[0]:
            continue
        r = rows[k]
        rows[k] = (r[0], r[1], r[2], '', '', '', 'ambiguous', r[7])
        split += 1
print('overloads unjoined (the map names another overload):', split)

with open(OUT, 'w', encoding='utf-8') as out:
    out.write('file\tline\tname\twindows\tmethod\tmac_i386\tjoin\n')
    for r in rows:
        out.write('\t'.join(str(c) for c in r[:7]) + '\n')

per = collections.defaultdict(collections.Counter)
for r in rows:
    parts = r[0].split(os.sep)
    key = '/'.join(parts[2:4]) if len(parts) > 4 and parts[2] == 'app' else parts[2]
    per[key][r[6]] += 1
print('%-14s %7s %7s %7s %7s %7s %7s' % ('dir', 'defs', 'addr', 'name', 'argc', 'ambig', 'none'))
tot = collections.Counter()
for key in sorted(per, key=lambda k: -sum(per[k].values())):
    c = per[key]
    tot.update(c)
    print('%-14s %7d %7d %7d %7d %7d %7d' % (key, sum(c.values()), c['addr'], c['name'], c['argc'], c['ambiguous'], c['none']))
print('%-14s %7d %7d %7d %7d %7d %7d' % ('total', sum(tot.values()), tot['addr'], tot['name'], tot['argc'], tot['ambiguous'], tot['none']))
print('written', os.path.relpath(OUT, ROOT))
