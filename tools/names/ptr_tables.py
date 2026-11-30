#!/usr/bin/env python3
# Phase 6h step 4, pointer tables: arrays of function pointers in the data of both builds (handler lists, dispatch
# tables; e.g. cSC4ViewInputControlQuery's SetOrGet* handlers, called through the table only) are aligned by the
# entries already paired, and the rest pair by position. A Mac table matches a Windows table at one shift when 3+ of
# its paired entries land on their partners there (or 1-2 do and 2+ null entries sit at the same positions, none at
# one side only) and none lands elsewhere; then each position where both entries are
# unpaired functions pairs them. Rounds repeat. Appends to re/names/functions.tsv (method T).
#   python3 -I tools/names/ptr_tables.py [--holdout N] [--dry]
# A table = a run of 3+ dwords that are function starts, with at most 4 null dwords in a row inside it. Runs inside
# vtables are left out (the slot stage's; a pointer-position match inside them scored 7 wrong on the hold-out). Local
# data.
import collections
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
N = os.path.join(ROOT, 're', 'names')
WEXE = os.path.join(ROOT, 'scratch', 'testbed', 'game', 'Apps', 'SimCity 4.exe')
MBIN = os.path.join(ROOT, 'scratch', 'downloads', 'mac-reva', 'SC4RH-i386')
WX = os.path.join(ROOT, 'scratch', 'downloads', 'sc4-research-win', 'artifacts', 'code', 'SimCity4-deep')
args = sys.argv[1:]
holdout = int(args[args.index('--holdout') + 1]) if '--holdout' in args else 0
dry = '--dry' in args or holdout


def pe_data(path):
    d = open(path, 'rb').read()
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    nsec, opt = struct.unpack_from('<H', d, pe + 6)[0], struct.unpack_from('<H', d, pe + 20)[0]
    base = struct.unpack_from('<I', d, pe + 24 + 28)[0]
    out, o = [], pe + 24 + opt
    for _ in range(nsec):
        name = d[o:o + 8].rstrip(b'\0')
        vs, va, rs, ro = struct.unpack_from('<4I', d, o + 8)
        if name in (b'.rdata', b'.data'):
            out.append((base + va, d[ro:ro + min(vs, rs)]))
        o += 40
    return out


def macho_data(path):
    d = open(path, 'rb').read()
    ncmds = struct.unpack_from('<7I', d, 0)[4]
    out, o = [], 28
    for _ in range(ncmds):
        cmd, size = struct.unpack_from('<2I', d, o)
        if cmd == 1:
            seg = d[o + 8:o + 24].rstrip(b'\0')
            vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<4I', d, o + 24)
            if seg == b'__DATA':
                out.append((vmaddr, d[fileoff:fileoff + filesize]))
        o += size
    return out


def tables(blocks, starts, skip=frozenset()):
    found = []
    for base, blob in blocks:
        n = len(blob) // 4
        vals = struct.unpack_from('<%dI' % n, blob, 0)
        i = 0
        while i < n:
            if vals[i] not in starts or base + 4 * i in skip:
                i += 1
                continue
            run, nulls, j = [], 0, i
            while j < n and base + 4 * j not in skip and (vals[j] in starts or (vals[j] == 0 and nulls < 4)):
                nulls = nulls + 1 if vals[j] == 0 else 0
                run.append(vals[j])
                j += 1
            while run and run[-1] == 0:
                run.pop()
            if sum(1 for v in run if v) >= 3:
                found.append((base + 4 * i, run))
            i = j
    return found


wstarts = set()
for line in open(os.path.join(WX, 'functions.tsv'), encoding='latin-1'):
    c = line.split('\t')
    if c[0] != 'address':
        wstarts.add(int(c[0], 16))
mname = {}
for line in open(os.path.join(N, 'mac', 'funcs.tsv'), encoding='latin-1'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 3:
        mname[int(c[0], 16)] = c[2]
# vtable slots are the slot stage's (GCC's two destructor slots and overload order shift positions): they end a run
# (on the Windows side only tables paired with a Mac class: obclass also takes some handler arrays for vtables)
paired_vt = {int(l.split('\t')[0], 16) for l in open(os.path.join(N, 'vtables.tsv'))}
wvt, mvt = set(), set()
for line in open(os.path.join(ROOT, 'scratch', 'classes', 'slots.tsv')):
    c = line.split('\t')
    if int(c[0], 16) in paired_vt:
        wvt.add(int(c[0], 16) + 4 * int(c[1]))
for line in open(os.path.join(N, 'mac', 'vtables.tsv'), encoding='latin-1'):
    c = line.split('\t')
    if len(c) >= 5:
        mvt.add(int(c[4], 16))
wt, mt = tables(pe_data(WEXE), wstarts, wvt), tables(macho_data(MBIN), set(mname), mvt)

w2m, m2w, rows = {}, {}, []
for line in open(os.path.join(N, 'functions.tsv'), encoding='latin-1'):
    c = line.rstrip('\n').split('\t')
    if len(c) >= 4 and c[3]:
        w, m = int(c[0], 16), int(c[3], 16)
        rows.append((w, m))
        w2m[w] = m
        m2w.setdefault(m, w)
truth = {}
if holdout:
    for k, (w, m) in enumerate(rows):
        if k % holdout == 0 and w2m.get(w) == m:
            truth[w] = m
            del w2m[w]
            if m2w.get(m) == w:
                del m2w[m]

# where each Windows function sits in a table: (table index, position)
wpos = collections.defaultdict(list)
for ti, (_, run) in enumerate(wt):
    for p, v in enumerate(run):
        if v:
            wpos[v].append((ti, p))

added = {}
for rnd in range(20):
    proposals = collections.defaultdict(set)
    for _, mrun in mt:
        votes = collections.Counter()
        anchored = 0
        for p, v in enumerate(mrun):
            w = m2w.get(v)
            if v and w is not None:
                anchored += 1
                for ti, q in wpos.get(w, ()):
                    votes[(ti, q - p)] += 1
        if not votes:
            continue
        (ti, shift), n = votes.most_common(1)[0]
        wrun = wt[ti][1]
        if n < 3:
            # one or two anchors: the gaps must agree too (2+ nulls at the same positions, none at only one side)
            both = one = 0
            for p in range(max(0, -shift), min(len(mrun), len(wrun) - shift)):
                a, b = mrun[p] == 0, wrun[p + shift] == 0
                both += a and b
                one += a != b
            if not (both >= 2 and one == 0):
                continue
        bad = 0
        for p, v in enumerate(mrun):
            q = p + shift
            if not v or not 0 <= q < len(wrun) or not wrun[q]:
                continue
            w = wrun[q]
            if (v in m2w and m2w[v] != w) or (w in w2m and w2m[w] != v):
                bad += 1
        if bad:
            continue
        for p, v in enumerate(mrun):
            q = p + shift
            if v and 0 <= q < len(wrun) and wrun[q] and v not in m2w and wrun[q] not in w2m:
                proposals[wrun[q]].add(v)
    claims = collections.Counter(next(iter(s)) for s in proposals.values() if len(s) == 1)
    new = 0
    for w, ms in proposals.items():
        if len(ms) != 1:
            continue
        m = next(iter(ms))
        if claims[m] != 1 or m in m2w or w in w2m:
            continue
        w2m[w], m2w[m] = m, w
        added[w] = m
        new += 1
    print('round %d: %d pairs from pointer tables' % (rnd + 1, new))
    if not new:
        break

print('tables: Windows %d, Mac %d' % (len(wt), len(mt)))
if holdout:
    bare = lambda n: n[n.find('thunk to ') + 9:] if 'thunk to ' in n else n
    right = sum(1 for w, m in truth.items() if w in added and bare(mname.get(added[w], '')) == bare(mname.get(m, '')))
    wrong = [w for w, m in truth.items() if w in added and bare(mname.get(added[w], '')) != bare(mname.get(m, ''))]
    for w in wrong[:10]:
        print('  WRONG %06x: table %s, map %s' % (w, mname.get(added[w], '?')[:60], mname.get(truth[w], '?')[:60]))
    print('hold-out: %d forgotten, %d found again right, %d wrong' % (len(truth), right, len(wrong)))
print('pointer tables: %d new pairs' % (len(added) - sum(1 for w in added if w in truth)))
if not dry:
    with open(os.path.join(N, 'functions.tsv'), 'a', encoding='latin-1') as f:
        for w in sorted(added):
            f.write('%x\t%s\tT\t%08x\n' % (w, mname.get(added[w], '?'), added[w]))
