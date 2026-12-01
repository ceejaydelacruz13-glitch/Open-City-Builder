#!/usr/bin/env python3
# Phase 6l, code shape: features of each function's machine code that survive a change of compiler and architecture
# (MSVC 7.1 x86 against clang -O1 x86-64): instructions, direct calls, indirect calls, conditional branches, backward
# jumps (loops), indirect jumps (switch tables), returns, floating-point arithmetic.
#   Windows: the exe's decoded instructions (instructions.asm of the export), cut by functions.tsv.
#   Port:    llvm-objdump of the game binary (bin/sc4_game_linux, debug symbols), each symbol's demangled
#            Class::Method joined to the port definitions by name (names defined once).
#   python3 -I tools/names/shapes.py      -> re/names/shape-win.tsv, re/names/shape-port.tsv
# Used through winport.Shapes. Windows data and the port's own binary only.
import bisect
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

FEATS = ('ins', 'call', 'icall', 'cond', 'back', 'ijmp', 'ret', 'fp')
BIN = os.path.join(W.ROOT, 'bin', 'sc4_game_linux')
X87 = re.compile(r'^F(ADD|SUB|MUL|DIV|SQRT|COM|UCOM|CHS|ABS|SIN|COS|PATAN|RNDINT|SCALE|PREM|XCH|ST|LD|ILD|IST)')
SSE = re.compile(r'^v?(add|sub|mul|div|sqrt|min|max|comi|ucomi|cvt|cmp)[sp][sd]|^v?cvt')


def win():
    fn = W.functions()
    starts = sorted(int(a, 16) for a in fn)
    ends = {s: s + max(fn['%08x' % s], 1) for s in starts}
    feats = {}
    cur, f = None, None
    with open(os.path.join(W.DEEP, 'instructions.asm'), encoding='utf-8', errors='replace') as fh:
        for line in fh:
            if line.startswith(';'):
                continue
            c = line.rstrip('\n').split('\t')
            if len(c) < 3:
                continue
            a = int(c[0], 16)
            i = bisect.bisect_right(starts, a) - 1
            if i < 0 or a >= ends[starts[i]]:
                continue
            s = starts[i]
            if s != cur:
                cur = s
                f = feats.setdefault('%08x' % s, dict.fromkeys(FEATS, 0))
            m, _, ops = c[2].partition(' ')
            f['ins'] += 1
            if m == 'CALL':
                f['call' if ops.startswith('0x') else 'icall'] += 1
            elif m == 'RET':
                f['ret'] += 1
            elif m == 'JMP':
                if ops.startswith('0x'):
                    if int(ops, 16) < a and int(ops, 16) >= s:
                        f['back'] += 1
                else:
                    f['ijmp'] += 1
            elif m.startswith('J'):
                f['cond'] += 1
                if ops.startswith('0x') and s <= int(ops, 16) < a:
                    f['back'] += 1
            elif X87.match(m) and not m.startswith(('FLD', 'FST', 'FILD', 'FIST', 'FXCH')):
                f['fp'] += 1
            elif SSE.match(m.lower()):
                f['fp'] += 1
    return feats


SYM = re.compile(r'^([0-9a-f]+) <(.*)>:$')
INS = re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$')


def plainsym(s):
    s = s.split('(')[0] if '(' in s and not s.startswith('operator') else s
    s = re.sub(r'\[abi:\w+\]', '', s)
    for ns in ('sc4::', 'native::', 'gz::', 'html::', 's3d::', 'lua5::', 'nSCRes::', 'SL::', '(anonymous namespace)::'):
        s = s.replace(ns, '')
    depth, out = 0, ''
    for ch in s:
        if ch == '<':
            depth += 1
        elif ch == '>':
            depth -= 1
        elif depth == 0:
            out += ch
    return out.strip().split(' ')[-1]


def port():
    p = subprocess.Popen(['llvm-objdump', '-d', '-C', '--no-show-raw-insn', '--section=.text', BIN],
                         stdout=subprocess.PIPE, text=True, errors='replace', bufsize=1 << 20)
    feats, cur, lo = {}, None, 0
    for line in p.stdout:
        m = SYM.match(line)
        if m:
            name = plainsym(m.group(2))
            lo = int(m.group(1), 16)
            cur = feats.setdefault(name, [])
            f = dict.fromkeys(FEATS, 0)
            cur.append(f)
            continue
        if cur is None:
            continue
        m = INS.match(line)
        if not m:
            continue
        a, mn, ops = int(m.group(1), 16), m.group(2), m.group(3)
        if mn in ('callq', 'retq', 'jmpq', 'calll', 'retl', 'jmpl'):
            mn = mn[:-1]                  # AT&T operand-size suffixes
        f = cur[-1]
        f['ins'] += 1
        if mn == 'call':
            f['icall' if '*' in ops else 'call'] += 1
        elif mn == 'ret':
            f['ret'] += 1
        elif mn == 'jmp':
            if '*' in ops:
                f['ijmp'] += 1
            else:
                t = ops.split()[0]
                if re.match(r'^[0-9a-f]+$', t) and lo <= int(t, 16) < a:
                    f['back'] += 1
        elif mn.startswith('j'):
            f['cond'] += 1
            t = ops.split()[0] if ops else ''
            if re.match(r'^[0-9a-f]+$', t) and lo <= int(t, 16) < a:
                f['back'] += 1
        elif SSE.match(mn):
            f['fp'] += 1
    p.wait()
    return feats


def main():
    w = win()
    with open(os.path.join(W.N, 'shape-win.tsv'), 'w') as fh:
        fh.write('address\t' + '\t'.join(FEATS) + '\n')
        for a, f in sorted(w.items()):
            fh.write(a + '\t' + '\t'.join(str(f[k]) for k in FEATS) + '\n')
    pf = port()
    with open(os.path.join(W.N, 'shape-port.tsv'), 'w') as fh:
        fh.write('name\tcopies\t' + '\t'.join(FEATS) + '\n')
        for n, lst in sorted(pf.items()):
            if len(lst) == 1:          # a name with several bodies (overloads, templates, statics) says nothing alone
                fh.write(n + '\t1\t' + '\t'.join(str(lst[0][k]) for k in FEATS) + '\n')
    print('windows functions %d; port names %d (%d with one body)' % (len(w), len(pf), sum(len(v) == 1 for v in pf.values())))


if __name__ == '__main__':
    main()
