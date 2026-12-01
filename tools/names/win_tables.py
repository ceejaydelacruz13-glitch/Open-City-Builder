#!/usr/bin/env python3
# Phase 6l step 5, wire by table: an unnamed Windows (GOG 1.1.641) function in a slot of a class table is the method
# the port's own class declares at that position.
#   Windows side: the class tables (re/map/vtables.tsv), the class of each (win_owner.table_classes), the method names
#                 the already named slots carry.
#   Port side:    clang's layout of the port's classes (re/names/port-vtables.tsv, tools/names/port_vtables.sh): per
#                 class its parts (the primary table and one per further base), each an ordered list of methods with
#                 the class that defines each.
# A Windows table of class C is matched with the part of the port's C whose methods agree with the table's named slots:
# the named slots are aligned to the part in order (longest common run of equal method names); the match counts when at
# least 2 named slots align, at least 80% of the named ones do, and no other part does as well. An unnamed slot between
# two aligned slots that are equally far apart on both sides (or before the first / after the last with equal lengths)
# takes the port method at its position.
# Answers:  wired    the port defines that method in that class (port_defs), the name is not an overload, and no other
#                    Windows function has it
#           (role)   slot N = Class::Method, with what stands in the way: an overload, the port inherits it from a base
#                    while Windows has its own function (an override the port lacks: to read), a conflict with the map
#   python3 -I tools/names/win_tables.py [--holdout]
# --holdout hides a tenth of the named slot functions, four times, and scores the Class::Method the pass gives them.
import collections
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import win_owner as O  # noqa: E402
import port_vtables as PV  # noqa: E402

fn, named, base = W.functions(), W.names(), W.base()
tables, slots = W.tables(), W.slots()


def port_tables():
    out = collections.defaultdict(lambda: collections.defaultdict(list))
    for c in W.rows(os.path.join(W.N, 'port-vtables.tsv')):
        out[PV.strip_ns(c[0])][int(c[1])].append((c[4], PV.strip_ns(c[5]), c[6], c[7] if len(c) > 7 else ''))
    return out


def lcs(a, b):
    """pairs (i, j) of a longest common subsequence of the method names a (None = unnamed) and b"""
    n, m = len(a), len(b)
    L = [[0] * (m + 1) for _ in range(n + 1)]
    for i in range(n - 1, -1, -1):
        for j in range(m - 1, -1, -1):
            if a[i] is not None and a[i] == b[j]:
                L[i][j] = L[i + 1][j + 1] + 1
            else:
                L[i][j] = max(L[i + 1][j], L[i][j + 1])
    i = j = 0
    out = []
    while i < n and j < m:
        if a[i] is not None and a[i] == b[j] and L[i][j] == L[i + 1][j + 1] + 1:
            out.append((i, j))
            i += 1
            j += 1
        elif L[i + 1][j] >= L[i][j + 1]:
            i += 1
        else:
            j += 1
    return out


def align(t, parts, hide):
    """slot -> index in the chosen port part, the part, the number of aligned named slots; or None"""
    sl = tables[t]
    names = []
    for f in sl:
        m = O.method_of(f, hide)
        if m and len({k for _, k in slots[f]}) > 1:
            m = ''           # a stub folded over several slots: its name says nothing here
        names.append(('~' if m.startswith('~') else m) if m else None)
    have = sum(1 for x in names if x)
    if have < 2:
        return None
    best = []
    for k, part in parts.items():
        pn = ['~' if p[0].startswith('~') else p[0] for p in part]
        pairs = lcs(names, pn)
        best.append((len(pairs), -abs(len(pn) - len(sl)), k, pairs))
    best.sort(reverse=True)
    n, _, k, pairs = best[0]
    if n < 2 or n < 0.8 * have:
        return None
    if len(best) > 1 and best[1][0] == n and best[1][1] == best[0][1]:
        return None          # two parts fit equally
    part = parts[k]
    mapping = {}
    anchors = [(-1, -1)] + pairs + [(len(sl), len(part))]
    for (i1, j1), (i2, j2) in zip(anchors, anchors[1:]):
        if i2 - i1 == j2 - j1:
            for d in range(1, i2 - i1):
                mapping[i1 + d] = j1 + d
    # a gap counts only when no slot in it contradicts the port method at its position by its argument bytes (the port
    # declares some methods in another order, and the Windows compiler lays overloads out in reverse)
    pops = W.pops()
    bad = set()
    for (i1, j1), (i2, j2) in zip(anchors, anchors[1:]):
        if i2 - i1 == j2 - j1:
            for d in range(1, i2 - i1):
                f, want = sl[i1 + d], W.arg_bytes(part[j1 + d][2])
                if f in pops and want is not None and pops[f] != want and fn.get(f, 0) > 1:
                    bad.add((i1, i2))
                    break
    for (i1, j1), (i2, j2) in zip(anchors, anchors[1:]):
        if (i1, i2) in bad:
            for d in range(1, i2 - i1):
                mapping.pop(i1 + d, None)
    for i, j in pairs:
        mapping[i] = j
    return mapping, k, n


def run(hide=None):
    tclass, _ = O.table_classes(hide)
    ports = port_tables()
    overloads = collections.Counter()
    for cls, parts in ports.items():
        seen = set()
        for part in parts.values():
            for m, definer, args, _ in part:
                if (definer, m, args) not in seen:
                    seen.add((definer, m, args))
                    overloads[(definer, m)] += 1
    votes = collections.defaultdict(collections.Counter)   # function -> (definer, method) votes
    where = {}
    stats = collections.Counter()
    for t, sl in tables.items():
        c = tclass.get(t)
        if not c:
            stats['tables without a class'] += 1
            continue
        pc = PV.strip_ns(c)
        if pc not in ports:
            stats['tables whose class the port does not have'] += 1
            continue
        got = align(t, ports[pc], hide)
        if not got:
            stats['tables not aligned'] += 1
            continue
        stats['tables aligned'] += 1
        mapping, k, n = got
        part = ports[pc][k]
        for i, f in enumerate(sl):
            if i in mapping and (f not in named or (hide and f in hide)):
                m, definer, args, note = part[mapping[i]]
                excl = len({x for x, _ in slots[f]}) == 1
                votes[f][(definer, m, pc, excl)] += 1
                where.setdefault(f, (t, i, n))
    return votes, where, stats, overloads


def main():
    if '--holdout' in sys.argv:
        random.seed(6)
        pool = [a for a in named if a in slots and O.cls(a) and 'thunk to ' not in named[a] and len({k for _, k in slots[a]}) == 1]
        res = collections.Counter()
        bad = []
        for _ in range(4):
            sample = set(random.sample(pool, len(pool) // 10))
            O._vec.clear()
            votes, where, stats, overloads = run(sample)
            for a in sample:
                if a not in votes:
                    res['no answer'] += 1
                    continue
                keys = {(d, m) for (d, m, c, e) in votes[a]}
                if len(keys) != 1:
                    res['votes differ'] += 1
                    continue
                d, m = next(iter(keys))
                truth_c, truth_m = O.cls(a), O.method_of(a).replace("`deleting'", '')
                if m == truth_m and d == truth_c:
                    res['right'] += 1
                elif m == truth_m:
                    res['method right, another class defines it in the port'] += 1
                else:
                    res['wrong'] += 1
                    bad.append((a, named[a][:55], '%s::%s' % (d, m), where[a]))
        for k, v in res.most_common():
            print('%-55s %5d' % (k, v))
        for b in bad[:30]:
            print('   ', *b)
        return
    votes, where, stats, overloads = run()
    defs = collections.defaultdict(list)
    for f, line, name, win in W.port_defs():
        defs[name].append((f, line, win))
    out, kinds = [], collections.Counter()
    claimed = collections.defaultdict(list)
    cand = {}
    for a in sorted(votes):
        if a not in base:
            continue
        keys = {(d, m) for (d, m, c, e) in votes[a]}
        t, i, n = where[a]
        if len(keys) != 1:
            cand[a] = ('', 'slot %d of %s' % (i, t), 'the tables that hold it give different methods: ' + ', '.join('%s::%s' % k for k in sorted(keys)[:4]), 'differ')
            continue
        d, m = next(iter(keys))
        tc = {c for (_, _, c, _) in votes[a]}
        excl = any(e for (_, _, _, e) in votes[a])
        role = 'slot %d of %s = %s::%s' % (i, t, d, m)
        ev = '%d named slots of the table align with the port class' % n
        name = '%s::%s' % (d, m)
        if excl and d not in tc:
            cand[a] = ('', role, ev + '; Windows has its own function in %s here, the port inherits %s' % (', '.join(sorted(tc)), name), 'override the port lacks')
        elif overloads[(d, m)] > 1:
            cand[a] = ('', role, ev + '; an overloaded name (%d)' % overloads[(d, m)], 'overload')
        elif name not in defs:
            cand[a] = ('', role, ev + '; the port declares it but has no definition the list knows', 'no definition')
        else:
            free = [(f, line) for f, line, win in defs[name] if not win]
            taken = [win for f, line, win in defs[name] if win]
            if taken and not free:
                cand[a] = ('', role, ev + '; the map pairs %s with %s' % (name, taken[0]), 'conflict with the map')
            elif len(free) != 1:
                cand[a] = ('', role, ev + '; %d definitions of that name' % len(free), 'several definitions')
            else:
                cand[a] = ('%s:%d %s' % (free[0][0], free[0][1], name), role, ev, 'wired')
                claimed[cand[a][0]].append(a)
    for a, (port, role, ev, kind) in cand.items():
        if kind == 'wired' and len(claimed[port]) > 1:
            kind, ev, port = 'two Windows functions', ev + '; %d Windows functions take this method: %s' % (len(claimed[port]), ' '.join(claimed[port])), ''
        kinds[kind] += 1
        out.append(dict(address=a, answer='wired' if kind == 'wired' else '', port=port, role=role, evidence=ev if kind == 'wired' else kind + ': ' + ev))
    W.write_answers('win_tables.py', out)
    print(', '.join('%s %d' % kv for kv in stats.most_common()))
    for k, v in kinds.most_common():
        print('%-28s %5d' % (k, v))


if __name__ == '__main__':
    main()

