#!/usr/bin/env python3
# Phase 6l step 8, small bodies: the unnamed Windows (GOG 1.1.641) functions whose whole body is one of a few shapes
# (the exe's shape census, scratch/classes/shapes.tsv, made by tools/obcmp/obshape from the instructions).
#   thunk     SUB/ADD ECX, n; JMP method: the adjustor the compiler emits for a method reached through a further base's
#             table. Compiler-made: the method it jumps to is the code. Answer `compiler`, with the target.
#   catch     MOV EAX, address in code; RET: the tail of a catch block, returning where to go on. Answer `compiler`.
#   accessor  one field read or written, `return this`, or nothing at all: no behavior of its own, the field is
#             checked where its callers use it. Answer `not-needed` (a table pass that wires the slot wins over it).
#   constant  returns one constant: role only (an ID is looked for in the port by the content pass)
#   factory   allocates N bytes and runs a constructor: role `creates CLASS`
#   python3 -I tools/names/win_small.py [--check]
# --check: every thunk must be 16 bytes or less with exactly one jump target, and a planted body (a named function over
#          64 bytes given the thunk shape) must be refused.
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

fn, named, base = W.functions(), W.names(), W.base()
callers, callees = W.calls()


def shapes():
    out = {}
    for c in W.rows(os.path.join(W.ROOT, 'scratch', 'classes', 'shapes.tsv'), skip=0):
        if len(c) >= 5:
            out[W.a8(c[0])] = c[4]
    return out


def thunk_target(a):
    """the one function a thunk jumps to, or None when the body is not a thunk's"""
    ts = {t for _, t in callees.get(a, ())}
    if fn.get(a, 99) > 16 or len(ts) != 1:
        return None
    return next(iter(ts))


def describe(t):
    return '%s (%s)' % (t, W.plain(named[t])) if t in named else '%s (unnamed)' % t


def classify(a, shape):
    p = shape.split()
    if p[0] == 'thunk':
        t = thunk_target(a)
        if t is None:
            return None
        return dict(address=a, answer='compiler', role='adjustor thunk to ' + describe(t), evidence='the body adjusts `this` and jumps; compiler-made')
    if p[0] == 'const' and len(p) > 2:
        v = int(p[2], 16)
        if 0x401000 <= v < 0xa80000 and not callers.get(a):
            return dict(address=a, answer='compiler', role='end of a catch block', evidence='returns the code address 0x%x to resume at; compiler-made' % v)
        return dict(address=a, role='returns the constant 0x%x' % v)
    if p[0] in ('get', 'set', 'setconst', 'this', 'empty') and fn.get(a, 99) <= 16:
        return dict(address=a, answer='not-needed', role='accessor: ' + shape, evidence='one field read or written and nothing else: the field is checked where its callers use it')
    if p[0] == 'factory' and len(p) >= 4:
        ctor = W.a8(p[3])
        return dict(address=a, role='creates an object of %s bytes with the constructor %s' % (p[1], describe(ctor)))
    return None


def main():
    sh = shapes()
    if '--check' in sys.argv:
        bad = [a for a in base if sh.get(a, '').startswith('thunk') and thunk_target(a) is None]
        print('thunk shapes that are not a thunk body (left open): %d' % len(bad))
        victim = next(a for a in sorted(named) if fn.get(a, 0) > 64)
        r = classify(victim, 'thunk')
        print('control (a %d-byte function given the thunk shape): %s' % (fn[victim], 'refused' if r is None else 'ACCEPTED'))
        sys.exit(0 if r is None else 1)
    out, kinds = [], collections.Counter()
    for a in sorted(base):
        s = sh.get(a, '-')
        if s == '-':
            continue
        r = classify(a, s)
        if r:
            out.append(r)
            kinds[(r.get('answer') or 'role only') + ': ' + r['role'].split(':')[0].split(' 0x')[0].split(' to ')[0].split(' of ')[0]] += 1
    W.write_answers('win_small.py', out)
    for k, v in kinds.most_common():
        print('%5d  %s' % (v, k))
    tg = collections.Counter()
    for r in out:
        if r['role'].startswith('adjustor thunk'):
            tg['to a named method' if '(unnamed)' not in r['role'] else 'to an unnamed method'] += 1
    print('thunks: ' + ', '.join('%s %d' % kv for kv in tg.items()))


if __name__ == '__main__':
    main()
