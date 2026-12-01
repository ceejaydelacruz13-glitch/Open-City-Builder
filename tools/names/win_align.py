#!/usr/bin/env python3
# Phase 6l: names open slots of a Windows class table from another table of the same interface.
# Two tables that hold the same function at the same slot, several times, derive from one class: a slot one of them
# overrides is the same virtual in the other. When table B's slot k carries a locked name (Class::Method), table A's
# open slot k is that Method of A's class. A's class in the port is the class most of A's already wired slots belong
# to; the port definition is that class's Method (overloads by argument count against B's name).
# Windows data only: the class tables (re/map/vtables.tsv), the locked names (read only), the ledger's answers and the
# port's own definitions.
#   python3 -I tools/names/win_align.py            proposals to re/names/win-align.tsv, answers through write_answers
#   python3 -I tools/names/win_align.py --dry      proposals and the control only
# Control: every slot already wired by another pass or by hand is inferred again; the answers are written only when
# the inference agrees with at least 95% of those (and with at least 20 of them).
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

DRY = '--dry' in sys.argv
MIN_SHARED = 3          # identical slots at the same offsets, each in few tables
MAX_SPREAD = 8          # a slot function held by more tables than this is too common to show kinship (purecall...)
MIN_SIZE = 9            # one-instruction stubs say nothing

tables = W.tables()
names = W.names()
sizes = W.functions()
ledger = {c[0]: c for c in W.rows(W.LEDGER)}

spread = collections.Counter()
for t, sl in tables.items():
    for s in set(sl):
        spread[s] += 1


def distinctive(s):
    return spread[s] <= MAX_SPREAD and sizes.get(s, 0) >= MIN_SIZE


METHOD = re.compile(r'^(?:[\w:<>]+::)?(~?\w+)\((.*)\)')


def method_of(name):
    p = W.plain(name)
    if '::' not in p:
        return None, None
    m = METHOD.match(name.replace(' const', ''))
    if not m:
        return None, None
    return p.rsplit('::', 1)[1], m.group(2)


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


# the port's definitions by class and method, with their parameter text
src_cache = {}


def params_at(path, line):
    if path not in src_cache:
        src_cache[path] = open(os.path.join(W.ROOT, path), encoding='utf-8', errors='replace').read().split('\n')
    text = ' '.join(src_cache[path][line - 1:line + 6])
    head = text.split('(', 1)[1] if '(' in text else ''
    depth, out = 1, []
    for ch in head:
        if ch == '(':
            depth += 1
        elif ch == ')':
            depth -= 1
            if depth == 0:
                break
        out.append(ch)
    return ''.join(out)


defs = collections.defaultdict(list)   # (class, method) -> [(file, line)]
for f, line, name, win in W.port_defs():
    if '::' in name:
        cls, meth = name.rsplit('::', 1)
        defs[(cls.split('::')[-1], meth)].append((f, line))


def port_class_of(answer_port):
    name = answer_port.split(' ', 1)[1] if ' ' in answer_port else ''
    return name.rsplit('::', 1)[0].split('::')[-1] if '::' in name else ''


def table_port_class(t):
    votes = collections.Counter()
    for s in tables[t]:
        c = ledger.get(s)
        if spread[s] == 1 and c and len(c) > 5 and c[4] == 'wired' and c[5]:   # the class's own overrides only
            votes[port_class_of(c[5])] += 1
    if not votes:
        return '', 0, 0
    cls, n = votes.most_common(1)[0]
    return cls, n, sum(votes.values())


port_classes = {c for c, _ in defs}


def ctor_class(t):
    """the port class of the wired constructor / destructor that stores the table, when exactly one class is named"""
    got = set()
    for w, ts in W.writers().items():
        if t in ts:
            c = ledger.get(w)
            if c and len(c) > 5 and c[4] == 'wired' and c[5]:
                got.add(port_class_of(c[5]))
            elif w in names and W.class_of(names[w]).split('::')[-1] in port_classes:
                got.add(W.class_of(names[w]).split('::')[-1])
    return got.pop() if len(got) == 1 else ''


def own_named_class(t):
    """the class the locked names of the table's own slots (held by no other table) agree on, when the port has it"""
    votes = collections.Counter()
    for s in tables[t]:
        if spread[s] == 1 and s in names:
            c = W.class_of(names[s]).split('::')[-1]
            if c:
                votes[c] += 1
    if not votes:
        return ''
    c, n = votes.most_common(1)[0]
    return c if n >= 2 and n * 4 >= sum(votes.values()) * 3 and c in port_classes else ''


# kin: tables sharing distinctive slots at the same offsets
by_slot = collections.defaultdict(set)
for t, sl in tables.items():
    for k, s in enumerate(sl):
        if distinctive(s):
            by_slot[(k, s)].add(t)
kin = collections.defaultdict(collections.Counter)
last_shared = collections.defaultdict(int)
for (k, s), ts in by_slot.items():
    if len(ts) < 2:
        continue
    for a in ts:
        for b in ts:
            if a != b:
                kin[a][b] += 1
                last_shared[(a, b)] = max(last_shared[(a, b)], k)


def infer(t, k):
    """(method, params, evidence) for slot k of table t from its kin, or None when they disagree or say nothing"""
    seen = {}
    for b, n in kin[t].items():
        if n < MIN_SHARED or k >= len(tables[b]):
            continue
        same_len = len(tables[b]) == len(tables[t])
        if not same_len and k > last_shared[(t, b)]:
            continue          # past the common base: the slot may be the other class's own virtual
        nm = names.get(tables[b][k], '')
        meth, params = method_of(nm) if nm else (None, None)
        if meth:
            seen.setdefault((meth, argc(params)), []).append((b, nm, n))
    if len(seen) != 1:
        return None
    (meth, n_args), ev = next(iter(seen.items()))
    best = max(ev, key=lambda e: e[2])
    return meth, n_args, best


def port_for(cls, meth, n_args):
    cands = defs.get((cls, meth), [])
    if len(cands) > 1:
        cands = [d for d in cands if argc(params_at(*d)) == n_args]
    return cands[0] if len(cands) == 1 else None


proposals, control_ok, control_bad, bad_rows = [], 0, 0, []
for t in sorted(tables):
    if not kin[t]:
        continue
    cls, votes, total = table_port_class(t)
    if votes < 2 or votes * 4 < total * 3:
        cls = ''
    if not cls:
        cls = own_named_class(t)
    if not cls:
        cls = ctor_class(t)
    for k, s in enumerate(tables[t]):
        c = ledger.get(s)
        if not c or len(c) < 5:
            continue
        got = infer(t, k)
        if not got:
            continue
        meth, n_args, (b, bname, shared) = got
        if c[4] == 'wired' and c[5]:
            if cls and port_class_of(c[5]) == cls:
                d = port_for(cls, meth, n_args)
                if d:
                    if ('%s:%d' % d) == c[5].split(' ')[0]:
                        control_ok += 1
                    else:
                        control_bad += 1
                        bad_rows.append((t, k, s, c[5], '%s:%d %s::%s' % (d[0], d[1], cls, meth), bname))
            continue
        if c[4] != 'open':
            continue
        d = port_for(cls, meth, n_args) if cls else None
        proposals.append(dict(table=t, slot=k, address=s, method=meth, kin=b, kin_name=bname, shared=shared,
                              port_class=cls, port='%s:%d %s::%s' % (d[0], d[1], cls, meth) if d else ''))

with open(os.path.join(W.N, 'win-align.tsv'), 'w', encoding='utf-8') as f:
    f.write('address\ttable\tslot\tmethod\tport class\tport\tkin table\tkin name\tshared slots\n')
    for p in proposals:
        f.write('%s\t%s\t0x%x\t%s\t%s\t%s\t%s\t%s\t%d\n' % (p['address'], p['table'], 4 * p['slot'], p['method'],
                                                         p['port_class'], p['port'], p['kin'], p['kin_name'], p['shared']))
wired = [p for p in proposals if p['port']]
print('proposals %d (open slots named by a kin table); with a port definition %d; no port class %d; class but no definition %d'
      % (len(proposals), len(wired), sum(1 for p in proposals if not p['port_class']),
         sum(1 for p in proposals if p['port_class'] and not p['port'])))
print('control (already wired slots inferred again): %d agree, %d disagree' % (control_ok, control_bad))
for r in bad_rows[:10]:
    print('  disagree: table %s slot 0x%x %s: wired %s, inferred %s (kin %s)' % (r[0], 4 * r[1], r[2], r[3], r[4], r[5]))
ok = control_ok >= 20 and control_ok * 100 >= 95 * (control_ok + control_bad)
if DRY:
    sys.exit(0)
if not ok:
    W.write_answers('win_align.py', [])
    print('control below 95% (or under 20 checks): no answers written')
    sys.exit(1)
W.write_answers('win_align.py', [dict(address=p['address'], answer='wired', port=p['port'], owner=p['port_class'],
                                      role='slot 0x%x of %s' % (4 * p['slot'], p['table']),
                                      evidence='%s holds %s at that slot and shares %d slot functions with %s at the same offsets'
                                               % (p['kin'], p['kin_name'], p['shared'], p['table']))
                                 for p in wired])
print('answers written: %d' % len(wired))
