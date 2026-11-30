#!/usr/bin/env python3
# The large check of the name map (phase 6h step 4): every key (string, 32-bit ID, returned ID) found in exactly one
# function of the Windows build and exactly one of the Mac build pairs those two functions on its own. Each such pair
# the map also names is scored by name (a thunk and its body are one function): agree / disagree. Thousands of pairs
# that no hand labeling made; a pass that raises "disagree" or lowers "agree" is not kept.
#   python3 -I tools/names/key-check.py [functions.tsv, default re/names/functions.tsv] [-v]
# Float-like IDs (low 16 bits zero) are left out. Exit 0 always (a measurement); -v lists the disagreements.
import collections
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
N = os.path.join(ROOT, 're', 'names')
args = [a for a in sys.argv[1:] if a != '-v']
verbose = '-v' in sys.argv
FN = args[0] if args else os.path.join(N, 'functions.tsv')


def keys(path):
    d = collections.defaultdict(set)
    for line in open(path, encoding='latin-1'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3 and c[1] in ('k', 's', 'r'):
            if c[1] == 'k' and c[2].endswith('0000'):
                continue
            d[(c[1], c[2])].add(int(c[0], 16))
    return d


def bare(n):
    i = n.find('thunk to ')
    return n[i + 9:] if i >= 0 else n


w, m = keys(os.path.join(N, 'win', 'feat.tsv')), keys(os.path.join(N, 'mac', 'feat.tsv'))
mname = {}
for line in open(os.path.join(N, 'mac', 'funcs.tsv'), encoding='latin-1'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 3:
        mname[int(c[0], 16)] = c[2]
wname = {}
for line in open(FN, encoding='latin-1'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 2 and not c[0].startswith('#'):
        wname[int(c[0], 16)] = c[1]

pairs = {}
for k, ws in w.items():
    ms = m.get(k)
    if len(ws) == 1 and ms and len(ms) == 1:
        a, b = next(iter(ws)), next(iter(ms))
        pairs.setdefault(a, set()).add(bare(mname.get(b, '?')))
agree = disagree = unnamed = 0
bad = []
for a, names in pairs.items():
    if len(names) != 1:
        continue  # the keys themselves disagree (inlining): no verdict
    want = next(iter(names))
    if a not in wname:
        unnamed += 1
    elif bare(wname[a]).split('(')[0] == want.split('(')[0]:   # the function's name; a pair made from the port source carries the port's parameter spelling
        agree += 1
    else:
        disagree += 1
        bad.append((a, wname[a], want))
print('key check: %d functions keyed on both sides; map agrees %d, disagrees %d, unnamed %d' % (
    agree + disagree + unnamed, agree, disagree, unnamed))
if verbose:
    for a, got, want in sorted(bad):
        print('  %06x map %s | keys %s' % (a, got[:70], want[:70]))
