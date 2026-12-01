#!/usr/bin/env python3
# Phase 6l, run-time calls: who calls whom while the program runs, virtual calls included, in both builds.
#   Windows: tools/cover's ob-cover-edges.txt ("FUNCTION SITE SITE ...", return addresses), each site's caller from the
#            function ranges of the export.
#   Port:    the coverage build's SC4_FUNC_EDGES file ("FUNCTION SITE", relative to the load address), named with the
#            coverage binary's symbol table (demangled, reduced to Class::Method as tools/names/shapes.py does).
#   python3 -I tools/names/run_edges.py --win EDGES [EDGES...]       merges into re/names/run-edges-win.tsv
#   python3 -I tools/names/run_edges.py --port EDGES BINARY          merges into re/names/run-edges-port.tsv
# Rows: caller, call site (Windows: the return address; port: offset of the return address in the caller), callee.
import bisect
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import shapes  # noqa: E402

WOUT = os.path.join(W.N, 'run-edges-win.tsv')
POUT = os.path.join(W.N, 'run-edges-port.tsv')


def merge(path, rows, head):
    old = set()
    if os.path.exists(path):
        old = {tuple(c[:3]) for c in W.rows(path)}
    allr = old | set(rows)
    with open(path, 'w', encoding='utf-8') as f:
        f.write(head + '\n')
        for r in sorted(allr):
            f.write('\t'.join(r) + '\n')
    return len(allr) - len(old), len(allr)


def win(files):
    rows = set()
    for p in files:
        for line in open(p, encoding='utf-8', errors='replace'):
            c = line.split()
            if len(c) < 2:
                continue
            callee = W.a8(c[0])
            for s in c[1:]:
                caller = W.owner_of(int(s, 16))
                if caller:
                    rows.add((caller, W.a8(s), callee))
    new, tot = merge(WOUT, rows, 'caller\tsite\tcallee')
    print('windows: %d new call edges, %d in all -> %s' % (new, tot, WOUT))


def port(edges, binary):
    out = subprocess.run(['llvm-nm', '-C', '--defined-only', '-n', binary], capture_output=True, text=True,
                         errors='replace').stdout
    starts, names = [], []
    for line in out.split('\n'):
        c = line.split(' ', 2)
        if len(c) == 3 and c[1] in 'tTwW':
            starts.append(int(c[0], 16))
            names.append(shapes.plainsym(c[2]))
    by_addr = dict(zip(starts, names))
    rows = set()
    for line in open(edges, encoding='utf-8', errors='replace'):
        c = line.split()
        if len(c) != 2:
            continue
        fn, site = int(c[0], 16), int(c[1], 16)
        callee = by_addr.get(fn)
        i = bisect.bisect_right(starts, site) - 1
        if callee is None or i < 0:
            continue
        rows.add((names[i], '%x' % (site - starts[i]), callee))
    new, tot = merge(POUT, rows, 'caller\tsite offset\tcallee')
    print('port: %d new call edges, %d in all -> %s' % (new, tot, POUT))


if __name__ == '__main__':
    a = sys.argv[1:]
    if a and a[0] == '--win':
        win(a[1:])
    elif a and a[0] == '--port' and len(a) == 3:
        port(a[1], a[2])
    else:
        sys.exit('usage: --win EDGES... | --port EDGES BINARY')
