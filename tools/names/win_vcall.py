#!/usr/bin/env python3
# Phase 6l: open Windows functions reached through a class table, paired by the virtual call that reaches them.
# The coverage runs of the original record each function's first run-time caller (re/names/win-callers.tsv) and, since
# s119, every caller (re/names/run-edges-win.tsv), which for
# a table slot is the code making the virtual call. When that caller C is paired with port function P, the methods P
# calls virtually (re/names/port-calls.tsv, kind vcall) name what C may be calling. An open Windows function W in a class
# table whose owner (win_owner.py) is class K is K::M when exactly one of those methods M has a free port definition
# K::M (AddRef / Release / QueryInterface left out: every
# object has them); size and `ret N` must agree. Windows data, the coverage runs of the original and the port's source only.
#   python3 -I tools/names/win_vcall.py [--dry]   proposals -> re/names/win-vcall.tsv; answers through write_answers
# Control: every paired table-slot function with a paired run-time caller is hidden in turn (its definition counted as
# free) and found again; answers are written only at >= 95% right with >= 50 tried.
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import winport  # noqa: E402

DRY = '--dry' in sys.argv
TOOL = 'win_vcall.py'
S = winport.State(TOOL)
slots = W.slots()
rt = collections.defaultdict(set)
for c in W.rows(os.path.join(W.N, 'win-callers.tsv')):
    if len(c) < 2:
        continue
    for x in c[1].split():
        f = W.owner_of(int(x, 16)) if all(ch in '0123456789abcdefABCDEF' for ch in x) else None
        if f:
            rt[W.a8(c[0])].add(f)
COMMON = {'AddRef', 'Release', 'QueryInterface', 'RemoveRef', 'RefCount'}   # every object's; says nothing
if os.path.exists(os.path.join(W.N, 'run-edges-win.tsv')):     # every run-time caller (tools/names/run_edges.py)
    for c in W.rows(os.path.join(W.N, 'run-edges-win.tsv')):
        rt[c[2]].add(c[0])
vmeth = collections.defaultdict(set)     # port function -> methods it calls virtually
for c in W.rows(os.path.join(W.N, 'port-calls.tsv')):
    if len(c) > 5 and c[4] == 'vcall' and '::' in c[5]:
        m = c[5].rsplit('::', 1)[1]
        if m not in COMMON:
            vmeth[c[2]].add(m)
by_class = collections.defaultdict(lambda: collections.defaultdict(list))
for name in S.defs:
    if '::' in name:
        k, m = name.rsplit('::', 1)
        by_class[k][m].append(name)
named = W.names()


def win_class(w, hidden=None):
    """the owner of an open function, or the class of a paired function's port name (control)"""
    if w == hidden:
        return W.class_of(S.port_of_win[w])
    return S.owner(w)


def solve(w, free, hidden=None):
    k = win_class(w, hidden)
    if not k or w not in slots:
        return None
    meths = set()
    for c in rt.get(w, ()):
        p = S.port_of_win.get(c)
        if p:
            meths |= vmeth.get(p, set())
    if not meths:
        return None
    cands = set()
    for m in meths:
        for y in by_class.get(k, {}).get(m, ()):
            if free(y) and S.def_count[y] == 1 and S.fits(w, y):
                cands.add(y)
    return next(iter(cands)) if len(cands) == 1 else None


taken = set(S.port_of_win.values())
ok = bad = tried = 0
for w, y in list(S.port_of_win.items()):
    if w not in slots or w not in rt or S.def_count[y] != 1:
        continue
    got = solve(w, lambda z: z == y or z not in taken, hidden=w)
    if got:
        tried += 1
        if got == y:
            ok += 1
        else:
            bad += 1
            if bad <= 10:
                print('control wrong: %s %s -> %s' % (w, y, got))

props = {}
for w in sorted(S.ledger):
    if not S.is_open(w) or w in S.port_of_win:
        continue
    y = solve(w, lambda z: z not in taken and not S.win_of_port.get(z))
    if y:
        props.setdefault(y, []).append(w)
answers = []
with open(os.path.join(W.N, 'win-vcall.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tbytes\tport function\n')
    for y, ws in sorted(props.items()):
        if len(ws) != 1:
            continue
        w = ws[0]
        fh.write('%s\t%d\t%s\n' % (w, S.sizes.get(w, 0), y))
        answers.append(dict(address=w, answer='wired', port=S.defs[y],
                            evidence='table slot of %s reached at run time from %s, whose port function calls %s virtually'
                                     % (S.owner(w), ' '.join(sorted(rt[w]))[:60], y.rsplit('::', 1)[1])))
print('answers %d' % len(answers))
print('control (paired table slots with a paired run-time caller, hidden in turn): %d tried, %d right, %d wrong' % (tried, ok, bad))
good = ok >= 50 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
W.write_answers(TOOL, answers if good else [])
print('written' if good else 'control below 95%: nothing written')
