#!/usr/bin/env python3
# Phase 6h: divisions the original does as multiplications. The port comes mostly from the Mac build (gcc keeps `x / c`);
# MSVC 7.1 compiled many of them as `x * (1/c)` with the reciprocal rounded to float or double, which can differ in the
# last bit. For every paired port function that divides by a literal, this lists whether the Windows function multiplies
# by that literal's rounded reciprocal (FMUL [const]) and whether it also divides by the literal itself (FDIV [const]).
#   python3 -I tools/names/reciprocals.py > scratch/s111/reciprocals.tsv
# A division by a negative literal is also matched against the positive reciprocal ("negated").
# Columns: verdict (reciprocal = Windows multiplies and never divides by c; both; divide), port file:line, port name,
# windows, the literal, the port line.
import bisect, collections, os, re, struct

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
W = os.path.join(ROOT, 'scratch', 'downloads', 'sc4-research-win', 'artifacts', 'code', 'SimCity4-deep')
EXE = os.path.join(ROOT, 'scratch', 'testbed', 'game', 'Apps', 'SimCity 4.exe')

d = open(EXE, 'rb').read()
pe = struct.unpack_from('<I', d, 0x3c)[0]
nsec = struct.unpack_from('<H', d, pe + 6)[0]
opt = struct.unpack_from('<H', d, pe + 20)[0]
base = struct.unpack_from('<I', d, pe + 24 + 28)[0]
secs = [struct.unpack_from('<8sIIII', d, pe + 24 + opt + 40 * i) for i in range(nsec)]


def read(va, fmt):
    rva = va - base
    for _, vs, va_, rs, rp in secs:
        if va_ <= rva < va_ + vs and rva - va_ + struct.calcsize(fmt) <= rs:
            return struct.unpack_from(fmt, d, rp + rva - va_)[0]
    return None


def f32(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]


# port definitions with a Windows pair
rows = []
for line in open(os.path.join(ROOT, 're', 'names', 'port-windows.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 4 and c[3] and c[0] != 'file' and c[1].isdigit():
        rows.append((c[0], int(c[1]), c[2], int(c[3], 16)))
src = {}


def body(path, line):
    if path not in src:
        try:
            src[path] = open(os.path.join(ROOT, path), encoding='utf-8', errors='replace').read().split('\n')
        except OSError:
            src[path] = []
    lines, depth, opened, out = src[path], 0, False, []
    for i in range(line - 1, min(len(lines), line + 2000)):
        t = lines[i].split('//')[0]
        out.append((i + 1, lines[i]))
        for ch in t:
            if ch == '{':
                depth += 1
                opened = True
            elif ch == '}':
                depth -= 1
        if opened and depth <= 0:
            break
    return out


DIV = re.compile(r'(?<![/*])/\s*\(?\s*(-?\d+\.\d*(?:e[+-]?\d+)?|\d+\.?\d*e[+-]?\d+)(f?)\b')
want = collections.defaultdict(list)
for path, line, name, win in rows:
    for ln, text in body(path, line):
        code = text.split('//')[0]
        for m in DIV.finditer(code):
            c = float(m.group(1))
            if c == 0.0:
                continue
            mant, _ = __import__('math').frexp(abs(c))
            if mant == 0.5:
                continue   # a power of two: x / c and x * (1/c) are the same number
            if re.search(r'1(?:\.0*)?f?\s*$', code[:m.start()].rstrip().rstrip('(').rstrip()):
                continue   # 1.0f / c: already the reciprocal
            want[win].append((path, ln, name, c, m.group(2) == 'f', text.strip()))

size = {}
for line in open(os.path.join(W, 'functions.tsv'), encoding='utf-8', errors='replace'):
    c = line.split('\t')
    if len(c) > 2 and c[0] != 'address':
        size[int(c[0], 16)] = int(c[2])
starts = sorted(a for a in want if a in size)
ops = collections.defaultdict(list)
for line in open(os.path.join(W, 'instructions.asm'), encoding='utf-8', errors='replace'):
    p = line.split('\t')
    if len(p) < 3:
        continue
    try:
        a = int(p[0], 16)
    except ValueError:
        continue
    k = bisect.bisect_right(starts, a) - 1
    if k >= 0 and a < starts[k] + size[starts[k]]:
        m = re.match(r'(FMUL|FDIV|FDIVR|FLD|FIMUL|FIDIV)\s+(float|double|qword) ptr \[0x([0-9a-f]+)\]', p[2])
        if m:   # the export spells a 64-bit operand `double ptr`
            v = read(int(m.group(3), 16), '<f' if m.group(2) == 'float' else '<d')
            if v is not None:
                ops[starts[k]].append((m.group(1), v, 'float' if m.group(2) == 'float' else 'qword'))

print('verdict\tport\tname\twindows\tliteral\tconstant\tport line')
for win in starts:
    have = ops.get(win, [])
    for path, ln, name, c, isf, text in want[win]:
        kinds = set()
        for op, v, typ in have:
            if op == 'FMUL':
                # a negative literal: MSVC multiplies by the positive reciprocal and subtracts or negates
                for r, tag in ((1.0 / c, ''), (1.0 / -c, ' negated')) if c < 0 else ((1.0 / c, ''),):
                    if typ == 'float' and v == f32(r):
                        kinds.add('float' + tag)
                    elif typ == 'qword' and v == r:
                        kinds.add('double' + tag)
        div = any(op in ('FDIV', 'FDIVR') and (v in (c, -c) or v in (f32(c), f32(-c))) for op, v, typ in have)
        verdict = 'reciprocal' if kinds and not div else 'both' if kinds and div else 'divide' if div else 'neither'
        print('%s\t%s:%d\t%s\t%08x\t%g\t%s\t%s' % (verdict, path, ln, name, win, c, '/'.join(sorted(kinds)) or '-', text[:120]))
