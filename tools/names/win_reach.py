#!/usr/bin/env python3
# Phase 6l step 3, reach: which functions of the Windows (GOG 1.1.641) exe anything in it can reach. Walks from the
# roots through direct calls, jumps into another function, function addresses taken by code, and the class tables a
# reached function stores (every slot of such a table).
# Roots: the exe's entry point; every function pointer held in data outside the class tables (initializer lists,
# callback and handler tables: kept, their users are not traced); every slot of a table no code stores (held by data).
# An unnamed function the walk does not reach is `unreached`: no path in the retail exe leads to it. Indirect calls go
# through tables and taken addresses, both followed, so the walk errs toward reaching.
#   python3 -I tools/names/win_reach.py [--check]     writes `unreached` answers to re/names/win-answers.tsv
#   --check: the named functions the walk does not reach, by class (code the port carries that retail cannot run is
#            worth a look), and the control: without the entry point the reached set must shrink
import collections
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

fn, named, base = W.functions(), W.names(), W.base()
callers, callees = W.calls()
tables, writers = W.tables(), W.writers()
jumpers, takers = W.refs()


def entry_point():
    d = open(W.EXE, 'rb').read(0x400)
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    rva = struct.unpack_from('<I', d, pe + 0x28)[0]
    base_va = struct.unpack_from('<I', d, pe + 0x34)[0]
    return W.owner_of(base_va + rva) or '%08x' % (base_va + rva)


def walk(with_entry=True):
    out_edges = collections.defaultdict(set)
    for f, cs in callees.items():
        out_edges[f].update(t for _, t in cs)
    for to, frs in jumpers.items():
        for fr in frs:
            out_edges[fr].add(to)
    roots = set()
    for to, frs in takers.items():
        for fr in frs:
            if fr.startswith('data:'):
                roots.add(to)
            else:
                out_edges[fr].add(to)
    stored = set()
    for f, ts in writers.items():
        stored.update(ts)
    for t, sl in tables.items():
        if t not in stored:
            roots.update(sl)
    if with_entry:
        roots.add(entry_point())
    seen, todo = set(), [r for r in roots if r in fn]
    seen.update(todo)
    seen_tables = set()
    while todo:
        f = todo.pop()
        nxt = set(out_edges.get(f, ()))
        for t in writers.get(f, ()):
            if t not in seen_tables:
                seen_tables.add(t)
                nxt.update(tables[t])
        for g in nxt:
            if g in fn and g not in seen:
                seen.add(g)
                todo.append(g)
    return seen, roots


def main():
    seen, roots = walk()
    un = [a for a in sorted(base) if a not in seen]
    print('functions %d, reached %d; roots %d (entry %s)' % (len(fn), len(seen), len(roots), entry_point()))
    print('unnamed functions not reached: %d (%d bytes)' % (len(un), sum(base[a] for a in un)))
    if '--check' in sys.argv:
        nu = [a for a in named if a in fn and a not in seen and 'thunk to ' not in named[a]]
        by = collections.Counter(W.class_of(named[a]) or '(free)' for a in nu)
        print('named functions not reached: %d; by class: %s' % (len(nu), ', '.join('%s %d' % kv for kv in by.most_common(25))))
        s2, _ = walk(False)
        print('control (no entry point): reached %d, %s' % (len(s2), 'shrinks' if len(s2) < len(seen) else 'DOES NOT SHRINK'))
        return
    W.write_answers('win_reach.py', [dict(address=a, answer='unreached', evidence='no call, jump, taken address or stored table leads to it from the entry point or from any pointer in data') for a in un])


if __name__ == '__main__':
    main()
