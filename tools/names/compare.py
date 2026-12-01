#!/usr/bin/env python3
# Phase 6h step 5, the compare report: for every port function paired with a Windows function (re/names/
# port-windows.tsv), the constants of the port's body against the Windows decompile's: IDs, limits, versions, and the
# float values Windows loads from .rdata (read from the exe at each DAT_ address). Field offsets ("+ 0x..",
# "param_1[0x..]"), vtable call offsets and stack offsets are left out: our layouts are our own 64-bit ones.
# Only distinctive values count (IDs >= 0x10000 outside the exe's address range, floats; a float from .rdata only when
# it is a plain value or a known one like pi). Each function gets the values only Windows has and only the port has,
# ranked by 5 x (Windows values the port has nowhere) + (ones only in another port file) + port-only / 2. Read by hand,
# top first.
#   python3 -I tools/names/compare.py [out dir, default scratch/win-compare]
# Writes report.tsv (score, port file:line, name, windows, windows-only, port-only) and prints the top 40.
import collections
import math
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
N = os.path.join(ROOT, 're', 'names')
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'scratch', 'win-compare')
WX = os.path.join(ROOT, 'scratch', 'downloads', 'sc4-research-win', 'artifacts', 'code', 'SimCity4-deep', 'functions')
NAMED = os.path.join(ROOT, 'scratch', 'win-named', 'functions')
EXE = os.path.join(ROOT, 'scratch', 'testbed', 'game', 'Apps', 'SimCity 4.exe')

# the exe's data, for the float constants Windows reads from memory
d = open(EXE, 'rb').read()
pe = struct.unpack_from('<I', d, 0x3c)[0]
nsec, opt = struct.unpack_from('<H', d, pe + 6)[0], struct.unpack_from('<H', d, pe + 20)[0]
secs, o = [], pe + 24 + opt
for _ in range(nsec):
    name = d[o:o + 8].rstrip(b'\0')
    vs, va, rs, ro = struct.unpack_from('<4I', d, o + 8)
    if name in (b'.rdata', b'.data'):
        secs.append((0x400000 + va, min(vs, rs), ro))
    o += 40


def read(va, n):
    for base, size, ro in secs:
        if base <= va and va + n <= base + size:
            return d[ro + va - base:ro + va - base + n]
    return None


def nice_float(x):
    """a float written by a person: few significant digits"""
    if not math.isfinite(x) or x == 0 or abs(x) > 1e9 or abs(x) < 1e-6:
        return None
    for digits in range(1, 7):
        r = float('%.*g' % (digits, x))
        if abs(r - x) <= abs(x) * 1e-6:
            return r
    return None


KNOWN = (math.pi, math.pi / 2, math.pi / 4, 3 * math.pi / 2, 2 * math.pi, math.e, math.log(2), math.sqrt(2), 1 / math.sqrt(2))


def data_float(x):
    """a float constant read from the exe's data: a plain value (<= 4 significant digits, 1e-4..1e5) or a known one;
    anything else there is an int or a pointer read as a float"""
    if not math.isfinite(x) or x == 0:
        return None
    for k in KNOWN:
        if abs(abs(x) - k) < 1e-5:
            return round(x, 6)
    if not 1e-4 <= abs(x) <= 1e5:
        return None
    r = float('%.4g' % x)
    return r if abs(r - x) <= abs(x) * 1e-6 else None


TEXT_DATA = (0x401000, 0xbc8000)  # addresses in the exe: code and data, not constants
TRIVIAL = {0, 1, 2, 3, 4, -1, 0.5, 0xff, 0xffff, 0xffffffff, 0x80000000, 10, 100}
OFFSET = re.compile(r'(?:\+\s*|\[|-\s*)(0x[0-9a-f]+|\d+)\b(?!\.\d)', re.I)  # not the integer part of a decimal literal
HEX = re.compile(r'\b0x([0-9a-fA-F]+)[uUlL]*\b')
DEC = re.compile(r'(?<![\w.])(\d+)(?![\w.])')
FLT = re.compile(r'(?<![\w.])(\d+\.\d*(?:e[+-]?\d+)?|\d*\.\d+(?:e[+-]?\d+)?)[fF]?(?![\w])')
DAT = re.compile(r'_?DAT_00([0-9a-f]{6})')


def win_consts(text):
    body = text.split('{', 1)[1] if '{' in text else text
    body = re.sub(r'/\*.*?\*/', '', body, flags=re.S)
    body = re.sub(r'"(?:\\.|[^"\\])*"', '""', body)
    # a negative literal is the decompiler's spelling of a 32-bit ID with the top bit set (-0x75b3cc30 = 0x8a4c33d0)
    body = re.sub(r'(?<![\w\]\)])-\s*0x([0-9a-f]{7,8})\b', lambda m: '0x%x' % ((-int(m.group(1), 16)) & 0xffffffff), body)
    # "x + 0x75b3cc30U < 4" is MSVC's range test "x - 0x8a4c33d0 < 4": the ID is the constant's complement
    body = re.sub(r'\+\s*0x([0-9a-f]{7,8})U?(?=\s*<)', lambda m: '- 0x%x' % ((-int(m.group(1), 16)) & 0xffffffff), body)
    out = set()
    for m in DAT.finditer(body):
        va = int(m.group(1), 16)
        raw = read(va, 8)
        if raw is None:
            continue
        f4 = data_float(struct.unpack('<f', raw[:4])[0])
        f8 = data_float(struct.unpack('<d', raw)[0])
        # a float constant: the code uses it as one (the "_DAT" spelling of a float load) or it reads as a nice value
        if m.group(0).startswith('_') or f4 is not None or f8 is not None:
            v = f4 if f4 is not None else f8
            if v is not None:
                out.add(('f', v))
    # switch bisection bounds: MSVC tests "x < case + 1"; a bound whose predecessor the function also has is not a value
    bounds = set()
    for m in re.finditer(r'<\s*(0x[0-9a-f]+)', body):
        v = int(m.group(1), 16)
        if re.search(r'\b0x0*%x\b' % (v - 1), body):
            bounds.add(m.group(1))
    for b in bounds:
        body = re.sub(r'<\s*' + b + r'\b', '< ', body)
    stripped = OFFSET.sub(' ', body)
    stripped = re.sub(r'\*\*\(code \*\*\)\([^)]*\)', ' ', stripped)  # vtable calls
    stripped = re.sub(r'\b(?:local|[a-z]Stack|piStack|iStack|uStack|pcStack|auStack|in_stack)_[0-9a-f]+', ' ', stripped)
    stripped = DAT.sub(' ', stripped)
    stripped = re.sub(r'\b(?:FUN|PTR|LAB|PTR_FUN)_[0-9a-f_]+', ' ', stripped)
    for m in HEX.finditer(stripped):
        out.add(('i', int(m.group(1), 16)))
    for m in DEC.finditer(HEX.sub(' ', stripped)):
        out.add(('i', int(m.group(1))))
    for m in FLT.finditer(stripped):
        x = float(m.group(1))
        if abs(x) >= 1e5 and x != int(x):
            continue   # e.g. -482953.53: Ghidra's reading of an uninitialized stack slot, not a written constant
        v = nice_float(float(m.group(1)))
        if v is not None:
            out.add(('f', v))
    return out


# the port's named constants (enumerators, constexpr / const, #define, static members): name -> value, from every source;
# a name with two different values is left out
NAMED_CONST = re.compile(r'(?:#\s*define\s+([A-Za-z_]\w*)\s+\(?\s*|\b([A-Za-z_]\w*)\s*(?:\{|=)\s*)'
                         r'(0x[0-9a-fA-F]+|\d+(?:\.\d*)?(?:e[+-]?\d+)?)[uUlLfF]*\s*\)?\s*[\},;\n]')
consts, clash = {}, set()
for dirpath, _, files in os.walk(os.path.join(ROOT, 'native', 'src')):
    for f in files:
        if f.endswith(('.h', '.cpp', '.inl')):
            for m in NAMED_CONST.finditer(open(os.path.join(dirpath, f), encoding='utf-8', errors='replace').read()):
                name, val = m.group(1) or m.group(2), m.group(3)
                # only constant names: kName, ALL_CAPS (macros, enumerators); a local brace initialisation such as
                # `key{0x49dd6f4c, ...}` is not a constant (it made every function using a `key` variable "have" that ID)
                if not (re.match(r'k[A-Z0-9]', name) or re.fullmatch(r'[A-Z][A-Z0-9_]*', name)):
                    continue
                v = int(val, 16) if val.lower().startswith('0x') else (float(val) if '.' in val or 'e' in val.lower() else int(val))
                if name in consts and consts[name] != v:
                    clash.add(name)
                consts[name] = v
for name in clash:
    consts.pop(name, None)
IDENT = re.compile(r'\b[A-Za-z_]\w*\b')


def port_consts(text):
    text = re.sub(r'//[^\n]*', '', text)
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    text = re.sub(r'"(?:\\.|[^"\\])*"', '""', text)
    text = re.sub(r"'(?:\\.|[^'\\])*'", "''", text)
    text = re.sub(r'\[(?:0x[0-9a-fA-F]+|\d+)\]', ' ', text)  # array indexes / sizes
    out = set()
    for m in IDENT.finditer(text):
        v = consts.get(m.group(0))
        if v is not None:
            out.add(('f', float(v)) if isinstance(v, float) else ('i', v))
    text = IDENT.sub(lambda m: ' ' if m.group(0) in consts else m.group(0), text)
    for m in FLT.finditer(text):
        v = nice_float(float(m.group(1)))
        if v is not None:
            out.add(('f', v))
    rest = FLT.sub(' ', text)
    for m in HEX.finditer(rest):
        out.add(('i', int(m.group(1), 16)))
    for m in re.finditer(r'(?<![\w.])(\d+)[uUlL]*(?![\w.])', HEX.sub(' ', rest)):
        out.add(('i', int(m.group(1))))
    return out


def norm(cs):
    out = set()
    for k, v in cs:
        if k == 'i':
            v &= 0xffffffff
            if v in TRIVIAL or TEXT_DATA[0] <= v < TEXT_DATA[1]:
                continue
            # a float's bit pattern is that float (only)
            f = data_float(struct.unpack('<f', struct.pack('<I', v))[0]) if v > 0xffff else None
            if f is not None:
                if abs(f) not in TRIVIAL:
                    out.add(('f', round(abs(f), 6)))
                continue
            # masks, complements and small negatives are not IDs: a contiguous run of ones (0x00ffff00), at most 3 bits
            # set, or at most 3 bits clear (0xffffffdf)
            if v > 0xffff:
                ones, run = bin(v).count('1'), v >> ((v & -v).bit_length() - 1)
                if ones <= 3 or ones >= 29 or run & (run + 1) == 0:
                    continue
            out.add(('i', v))
        else:
            # by magnitude: the port's minus sign is a separate token, Windows' is in the bits
            if abs(v) in TRIVIAL:
                continue
            out.add(('f', round(abs(v), 6)))
    return out


def distinctive(c):
    k, v = c
    return (k == 'i' and v >= 0x10000) or k == 'f'


def body_at(path, line):
    lines = open(path, encoding='utf-8', errors='replace').read().split('\n')
    text, depth, started = [], 0, False
    for l in lines[line - 1:line + 3000]:
        text.append(l)
        code = re.sub(r'"(?:\\.|[^"\\])*"', '', l.split('//')[0])
        for ch in code:
            if ch == '{':
                depth += 1
                started = True
            elif ch == '}':
                depth -= 1
        if started and depth <= 0:
            break
    return '\n'.join(text)


def fmt(c):
    k, v = c
    return ('0x%x' % v if v > 255 else str(v)) if k == 'i' else repr(v) + 'f'


# every constant of the port, whole and per file: a Windows value the port has elsewhere is weaker evidence than one it
# has nowhere (helpers, file-level tables and computed ranges move values out of the paired body)
file_consts, all_consts = {}, set()
for dirpath, _, files in os.walk(os.path.join(ROOT, 'native', 'src')):
    for f in files:
        if f.endswith(('.h', '.cpp', '.inl')):
            path = os.path.join(dirpath, f)
            cs = {x for x in norm(port_consts(open(path, encoding='utf-8', errors='replace').read())) if distinctive(x)}
            file_consts[os.path.relpath(path, ROOT)] = cs
            all_consts |= cs


def f5_any(x):
    if x[0] == 'f':
        return float('%.5g' % x[1])
    v = struct.unpack('<f', struct.pack('<I', x[1]))[0]
    return float('%.5g' % abs(v)) if math.isfinite(v) and 1e-6 < abs(v) < 1e9 else None


all_f5 = {f5_any(x) for x in all_consts if x[0] == 'f'} - {None}


def same_stem(path):
    stem = os.path.splitext(path)[0]
    return file_consts.get(stem + '.cpp', set()) | file_consts.get(stem + '.h', set())


rows = []
seen = set()
for line in open(os.path.join(N, 'port-windows.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if c[0] == 'file' or len(c) < 4 or not c[3]:
        continue
    win = '%08x' % int(c[3], 16)
    if (c[0], c[1]) in seen:
        continue
    seen.add((c[0], c[1]))
    wfile = os.path.join(NAMED, win + '.c')
    if not os.path.exists(wfile):
        wfile = os.path.join(WX, win + '.c')
    if not os.path.exists(wfile):
        continue
    w = {x for x in norm(win_consts(open(wfile, encoding='utf-8', errors='replace').read())) if distinctive(x)}
    p = {x for x in norm(port_consts(body_at(os.path.join(ROOT, c[0]), int(c[1])))) if distinctive(x)}
    # a float in one and its integer twin in the other are the same value
    wo = {x for x in w - p if not (x[0] == 'f' and x[1] == int(x[1]) and ('i', int(x[1])) in p)}
    po = {x for x in p - w if not (x[0] == 'f' and x[1] == int(x[1]) and ('i', int(x[1])) in w)}
    # the same float written two ways (bit pattern / decimal) at 5 significant digits, and IDs within 3 of a port value
    # in the same function (the port tests a range where Windows lists the cases)
    def f5(x):
        if x[0] == 'f':
            return float('%.5g' % x[1])
        v = struct.unpack('<f', struct.pack('<I', x[1]))[0]
        return float('%.5g' % abs(v)) if math.isfinite(v) and 1e-6 < abs(v) < 1e9 else None
    pf, wf = {f5(x) for x in p} - {None}, {f5(x) for x in w} - {None}
    pints = {x[1] for x in p if x[0] == 'i'}
    wo = {x for x in wo if f5(x) not in pf and not (x[0] == 'i' and any(x[1] + k in pints for k in (-3, -2, -1, 1, 2, 3)))}
    po = {x for x in po if f5(x) not in wf}
    if not wo and not po:
        continue
    # a run of IDs the port computes from a base in the same file (kBase + i, up to 16) is there too
    stem_ints = {x[1] for x in same_stem(c[0]) if x[0] == 'i'}
    wo = {x for x in wo if not (x[0] == 'i' and any(x[1] - k in stem_ints for k in range(1, 17)))}
    if not wo and not po:
        continue
    nowhere = {x for x in wo if x not in all_consts and f5(x) not in all_f5}
    elsewhere = {x for x in wo - nowhere if x not in same_stem(c[0])}
    samefile = wo - nowhere - elsewhere
    score = 5 * len(nowhere) + len(elsewhere) + 0.5 * len(po) + 0.25 * len(samefile)
    rows.append((score, c[0], c[1], c[2], win, nowhere, elsewhere, po, samefile))

# rows read by hand (re/names/checked.tsv): their verdict is shown, and they sink below the open ones
checked = {}
cpath = os.path.join(N, 'checked.tsv')
if os.path.exists(cpath):
    for line in open(cpath, encoding='utf-8'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 2 and not line.startswith('#'):
            checked[c[0].zfill(8)] = c[1]
rows.sort(key=lambda r: (r[4] in checked, -r[0]))
os.makedirs(OUT, exist_ok=True)
with open(os.path.join(OUT, 'report.tsv'), 'w', encoding='utf-8') as f:
    f.write('score\tport\tname\twindows\tnowhere in the port\tin another port file\tport only\tchecked\tin the same port file\n')
    for s, path, line, name, win, nw, ew, po, sf in rows:
        f.write('%.1f\t%s:%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n' % (s, path, line, name, win, ' '.join(map(fmt, sorted(nw))),
                                                             ' '.join(map(fmt, sorted(ew))), ' '.join(map(fmt, sorted(po))),
                                                             checked.get(win, ''), ' '.join(map(fmt, sorted(sf)))))
print('compared %d paired functions; %d differ in constants; %d have Windows values the port has nowhere (%d checked)' % (
    len(seen), len(rows), sum(1 for r in rows if r[5]), sum(1 for r in rows if r[5] and r[4] in checked)))
for s, path, line, name, win, nw, ew, po, sf in rows[:40]:
    print('%5.1f %-50s %s  nowhere[%s] other-file[%s]' % (s, name[:50], win, ' '.join(map(fmt, sorted(nw)))[:70],
                                                       ' '.join(map(fmt, sorted(ew)))[:30]))
print('written', os.path.relpath(os.path.join(OUT, 'report.tsv'), ROOT))
