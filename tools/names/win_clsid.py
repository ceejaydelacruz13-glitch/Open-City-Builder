#!/usr/bin/env python3
# Phase 6l, classes by their class ID: the Windows (GOG 1.1.641) build registers every creatable class with its COM
# director as a pair (class ID, creator function): two pushes next to each other. The port's sources give each class ID
# its class name (kCLSID_cFoo = 0x...). So a creator, the constructor it runs and the tables that constructor stores
# into its object get their class from the Windows code and the ID alone.
#   re/names/win-ctors.tsv   address, name (cFoo::cFoo() for the constructor, GZCOM_CreatecFoo() for the creator),
#                            evidence: read by win_owner.py as names for deciding table classes
#   answers                  wired: the creator to the port's GZCOM_CreatecFoo, the constructor to the port's cFoo::cFoo,
#                            when the port defines exactly one without a Windows function
#   python3 -I tools/names/win_clsid.py [--holdout]
# --holdout: the registrations whose creator or constructor the map already names, scored against those names.
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

fn, named, base = W.functions(), W.names(), W.base()
callers, callees = W.calls()
PUSH = re.compile(r'^PUSH 0x([0-9a-f]+)$')
ALLOC = '005e55e0'


def port_clsids():
    out = {}
    rx = re.compile(r'\bkCLSID_(\w+)\s*=\s*0x([0-9a-fA-F]+)')
    for root, _, files in os.walk(os.path.join(W.ROOT, 'native', 'src')):
        for name in files:
            if name.endswith(('.h', '.cpp')):
                for m in rx.finditer(open(os.path.join(root, name), encoding='utf-8', errors='replace').read()):
                    out.setdefault(int(m.group(2), 16), set()).add(m.group(1))
    return {v: next(iter(n)) for v, n in out.items() if len(n) == 1}


def const_returns():
    """function -> the constant it returns (the exe's shape census: `const d VALUE`)"""
    out = {}
    for c in W.rows(os.path.join(W.ROOT, 'scratch', 'classes', 'shapes.tsv'), skip=0):
        if len(c) >= 5 and c[4].startswith('const d '):
            out[W.a8(c[0])] = int(c[4].split()[2], 16)
    return out


def registrations(ids):
    """(creator -> class ID): PUSH creator with the class ID pushed next to it, either as a number or as the result of
    a call to a function that returns it (PUSH creator; CALL GetClassID; PUSH EAX; ...; CALL AddClass)"""
    consts = const_returns()
    out = collections.defaultdict(set)
    ins = []
    with open(os.path.join(W.DEEP, 'instructions.asm'), encoding='utf-8', errors='replace') as f:
        for line in f:
            c = line.rstrip('\n').split('\t')
            if len(c) >= 3 and (c[2].startswith('PUSH 0x') or c[2].startswith('CALL 0x') or True):
                ins.append(c[2])
    for i, text in enumerate(ins):
        m = PUSH.match(text)
        if not m:
            continue
        a = '%08x' % int(m.group(1), 16)
        if a not in fn or fn[a] < 4:
            continue
        found = set()
        for j in list(range(i + 1, min(i + 4, len(ins)))) + list(range(max(0, i - 2), i)):
            t = ins[j]
            m2 = PUSH.match(t)
            if m2 and int(m2.group(1), 16) in ids:
                found.add(int(m2.group(1), 16))
            elif t.startswith('CALL 0x'):
                v = consts.get('%08x' % int(t[5:], 16))
                if v in ids:
                    found.add(v)
                if j > i:
                    if not found and v is None:
                        break          # another call first: not this push's partner
        if len(found) == 1:
            out[a].add(next(iter(found)))
    return {a: next(iter(c)) for a, c in out.items() if len(c) == 1}


def constructor(creator):
    """the constructor a creator runs: its one callee besides the allocator (None when it builds the object in line)"""
    if creator in W.writers():
        return None            # it stores class tables itself: the constructor is built in, its callee is a base's
    ts = [t for _, t in callees.get(creator, ()) if t != ALLOC]
    ts = list(dict.fromkeys(ts))
    return ts[0] if len(ts) == 1 else None


def main():
    ids = port_clsids()
    regs = registrations(ids)
    if '--holdout' in sys.argv:
        res = collections.Counter()
        bad = []
        for creator, cid in regs.items():
            cls = ids[cid]
            if creator in named:
                ok = cls in named[creator]
                res['creator ' + ('right' if ok else 'wrong')] += 1
                if not ok:
                    bad.append((creator, named[creator][:50], cls))
            ctor = constructor(creator)
            if ctor and ctor in named:
                ok = W.class_of(named[ctor]).split('::')[-1] == cls or ('%s::%s' % (cls, cls)) in named[ctor]
                res['constructor ' + ('right' if ok else 'wrong')] += 1
                if not ok:
                    bad.append((ctor, named[ctor][:50], cls))
        print('class IDs in the port %d; registrations found %d' % (len(ids), len(regs)))
        for k, v in sorted(res.items()):
            print('%-20s %4d' % (k, v))
        for b in bad[:20]:
            print('   ', *b)
        return
    defs = collections.defaultdict(list)
    for f, line, name, win in W.port_defs():
        defs[name].append((f, line, win))
    rows, out, n = [], [], collections.Counter()
    for creator, cid in sorted(regs.items()):
        cls = ids[cid]
        ev = 'registered with class ID 0x%08x = %s' % (cid, cls)
        ctor = constructor(creator)
        for a, name, what in ((creator, 'GZCOM_Create' + cls, 'creator'), (ctor, '%s::%s' % (cls, cls), 'constructor')):
            if not a or a in named:
                continue
            rows.append((a, name + '()', ev + (' (its creator %s)' % creator if what == 'constructor' else '')))
            if a not in base:
                continue
            free = [(f, line) for f, line, win in defs.get(name, []) if not win]
            if len(free) == 1 and len(defs[name]) == 1:
                out.append(dict(address=a, answer='wired', port='%s:%d %s' % (free[0][0], free[0][1], name), owner=cls, role=what, evidence=ev))
                n['wired ' + what] += 1
            else:
                out.append(dict(address=a, owner=cls, role='%s of %s' % (what, cls), evidence=ev))
                n['named ' + what] += 1
        if not ctor and creator not in named:
            # the creator builds the object itself: it stores the class's tables, so it stands for the constructor
            rows.append((creator, '%s::%s()' % (cls, cls), ev + ' (built in the creator)', 'inline'))
    with open(os.path.join(W.N, 'win-ctors.tsv'), 'w', encoding='utf-8') as f:
        for r in rows:
            f.write('\t'.join(r + ('',) * (4 - len(r))) + '\n')
    W.write_answers('win_clsid.py', out)
    print('class IDs in the port %d; registrations %d; names written %d; %s' % (len(ids), len(regs), len(rows), dict(n)))


if __name__ == '__main__':
    main()
