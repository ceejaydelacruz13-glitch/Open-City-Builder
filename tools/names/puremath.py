#!/usr/bin/env python3
# Phase 6h step 6, selection: the paired Windows functions that are pure math, so the 32-bit harness
# (tools/names/winrun.c) can run them on chosen inputs and their answers become port unit tests.
# Pure = no CALL, no jump table; memory only on the stack, through pointers that come straight from the arguments or
# `this` (ECX at entry), and read from read-only constants (.rdata, VA 0xa80000..0xb07000); no store to a global.
#   python3 -I tools/names/puremath.py > scratch/s111/puremath.tsv
# Columns: windows, bytes, arg_bytes (highest [ESP+n] read, at entry depth), this (reads the object), argptr (reads through a
# pointer argument), x87 (float result), port file:line, port name.
import collections, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
W = os.path.join(ROOT, 'scratch', 'downloads', 'sc4-research-win', 'artifacts', 'code', 'SimCity4-deep')
RDATA = (0xa80000, 0xb07000)

pairs = collections.defaultdict(list)
for line in open(os.path.join(ROOT, 're', 'names', 'port-windows.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 4 and c[3] and c[0] != 'file':
        pairs[int(c[3], 16)].append('%s:%s %s' % (c[0], c[1], c[2]))
size = {}
for line in open(os.path.join(W, 'functions.tsv'), encoding='utf-8', errors='replace'):
    c = line.split('\t')
    if len(c) > 2 and c[0] != 'address':
        size[int(c[0], 16)] = int(c[2])
starts = sorted(a for a in pairs if a in size)
want = {a: a + size[a] for a in starts}
bodies = collections.defaultdict(list)
cur = None
idx = 0
for line in open(os.path.join(W, 'instructions.asm'), encoding='utf-8', errors='replace'):
    p = line.rstrip('\n').split('\t')
    if len(p) < 3:
        continue
    try:
        a = int(p[0], 16)
    except ValueError:
        continue
    while idx < len(starts) and starts[idx] + size[starts[idx]] <= a:
        idx += 1
    if idx < len(starts) and starts[idx] <= a < want[starts[idx]]:
        bodies[starts[idx]].append(p[2])

MEM = re.compile(r'\[([^\]]+)\]')
REGS = ('EAX', 'EBX', 'ECX', 'EDX', 'ESI', 'EDI', 'EBP')
# CRT helpers that are pure (the harness runs them from the image): __ftol (SSE-aware 0x009eef04, x87 0x009f17b4), ceil,
# pow, the 64-bit integer helpers, memmove / memcpy. Pure paired functions join the set (a fixed point below).
PURE_CALLS = {0x009eef04, 0x009f17b4, 0x009f0a20, 0x009efc20, 0x009efeb0, 0x009f0710, 0x009f0d10, 0x009f0fc0, 0x009f6490,
              0x009f64b0, 0x009eeb70, 0x009f19b0}


def classify(body):
    """(ok, arg bytes, uses this, uses arg pointers, x87 result): memory only through argument pointers / `this`, the
    stack, and read-only constants; no calls; no stores to globals"""
    ptr = {'ECX': 'this', 'EDX': 'arg'}   # registers known to hold a pointer argument (thiscall / fastcall at entry)
    depth, argmax, this_used, argptr_used = 0, 0, False, False
    for t in body:
        op = t.split(' ', 1)[0]
        if op.startswith('CALL'):
            mc = re.match(r'CALL 0x([0-9a-f]+)$', t)
            if not mc or int(mc.group(1), 16) not in PURE_CALLS:
                return None
            continue
        if 'JMP dword ptr' in t or op in ('INT', 'IN', 'OUT'):
            return None
        dst = t.split(' ', 1)[1].split(',')[0] if ' ' in t else ''
        for m in MEM.finditer(t):
            e = m.group(1).replace(' ', '')
            base = re.match(r'(E[A-Z]{2})', e)
            if e.startswith('ESP'):
                mm = re.match(r'ESP\+0x([0-9a-f]+)$', e)
                if mm:
                    argmax = max(argmax, int(mm.group(1), 16) - depth)
                continue
            ma = re.match(r'0x([0-9a-f]+)$', e)
            if ma:
                v = int(ma.group(1), 16)
                fpu_read = op.startswith('F') and op not in ('FST', 'FSTP', 'FIST', 'FISTP', 'FNSTSW', 'FNSTCW', 'FSTCW', 'FBSTP')
                if not (RDATA[0] <= v < RDATA[1]) or (m.group(0) in dst and not fpu_read):
                    return None   # a store to a global (one-operand FPU arithmetic reads its operand)
                continue
            if base and ptr.get(base.group(1)):
                if ptr[base.group(1)] == 'this':
                    this_used = True
                else:
                    argptr_used = True
                continue
            return None
        # register provenance
        mreg = re.match(r'(?:MOV|LEA|MOVZX|MOVSX) (E[A-Z]{2}),(.*)$', t)
        if mreg and mreg.group(1) in REGS:
            r, src = mreg.group(1), mreg.group(2).replace(' ', '')
            mm = re.match(r'dwordptr\[ESP\+0x([0-9a-f]+)\]$', src)
            if op == 'MOV' and mm and int(mm.group(1), 16) - depth >= 4:
                ptr[r] = 'arg'
            elif src in ptr and op in ('MOV', 'LEA'):
                ptr[r] = ptr[src]
            elif op == 'LEA' and re.match(r'\[(E[A-Z]{2})[+\-*]', src) and ptr.get(re.match(r'\[(E[A-Z]{2})', src).group(1)):
                ptr[r] = ptr[re.match(r'\[(E[A-Z]{2})', src).group(1)]
            else:
                ptr.pop(r, None)
        elif re.match(r'(?:ADD|SUB|IMUL|SHL|SHR|SAR|AND|OR|XOR|NEG|INC|DEC|POP|CDQ|MUL|DIV|IDIV) (E[A-Z]{2})', t):
            r = re.match(r'\w+ (E[A-Z]{2})', t).group(1)
            if not (op in ('ADD', 'SUB', 'INC', 'DEC') and r in ptr):
                ptr.pop(r, None)
        if op == 'PUSH':
            depth += 4
        elif op == 'POP':
            depth -= 4
        elif t.startswith('SUB ESP,0x'):
            depth += int(t.split('0x')[1], 16)
        elif t.startswith('ADD ESP,0x'):
            depth -= int(t.split('0x')[1], 16)
    x87 = any(t.startswith(('FLD', 'FILD')) for t in body) and not any(
        re.match(r'(MOV|XOR|OR|LEA|MOVZX|MOVSX|SETC|SETNZ|SETZ) (EAX|AL)', t) for t in body[-4:])
    return argmax, this_used, argptr_used, x87


print('windows\tbytes\targ_bytes\tthis\targptr\tx87\tport\tname')
results = {}
while True:
    added = 0
    for a in starts:
        if a in results:
            continue
        body = bodies.get(a, [])
        if not body or len(body) > 600:
            continue
        r = classify(body)
        if r is not None:
            results[a] = r
            PURE_CALLS.add(a)
            added += 1
    if not added:
        break
for a in starts:
    if a not in results:
        continue
    argmax, this_used, argptr_used, x87 = results[a]
    for port in pairs[a]:
        print('%08x\t%d\t%d\t%d\t%d\t%d\t%s' % (a, size[a], max(0, argmax), int(this_used), int(argptr_used), int(x87),
                                               port.replace(' ', '\t', 1)))
