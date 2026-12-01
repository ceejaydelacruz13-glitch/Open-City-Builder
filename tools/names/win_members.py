#!/usr/bin/env python3
# Phase 6l, wire by members: an unnamed Windows (GOG 1.1.641) method and a port method of the same class touch the same
# data members.
#   Windows side: the offsets a function reads or writes through its object (the decompile's first parameter:
#                 param_1[N], *(T *)(param_1 + N), this->field_0xN).
#   Port side:    the members each definition touches (re/names/port-calls.tsv, kind field).
#   Learned:      per class, offset -> member, from the functions paired on both sides: an offset and a member that
#                 occur together in 2 or more pairs, each the other's most frequent partner.
#   Matched:      an unnamed function whose owner (win_owner.py) is class C, against C's port definitions that have no
#                 Windows function: both member sets weighted by rarity inside the class; the best must share 3 members
#                 or more, reach a similarity of 0.6 and beat the second by half.
#   python3 -I tools/names/win_members.py [--holdout]
# --holdout hides a tenth of the paired functions (both sides), four times, learns from the rest and scores the result.
import collections
import math
import os
import random
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import port_vtables as PV  # noqa: E402

fn, named, base = W.functions(), W.names(), W.base()
SIG = re.compile(r'\(\s*([A-Za-z_][\w ]*?)\s*(\*?)\s*(param_1|this)\b')
ELEM = {'int': 4, 'uint': 4, 'undefined4': 4, 'float': 4, 'long': 4, 'ulong': 4, 'undefined': 1, 'undefined1': 1, 'char': 1, 'byte': 1,
        'uchar': 1, 'short': 2, 'ushort': 2, 'undefined2': 2, 'void': 1, 'double': 8, 'undefined8': 8, 'bool': 1}
_off = {}


def offsets(a):
    """the byte offsets a Windows function touches through its object"""
    if a in _off:
        return _off[a]
    text = W.decompile(a)
    out = set()
    head, _, body = text.partition('{')
    m = SIG.search(head)
    if m and 'thiscall' in head or (m and m.group(3) == 'this'):
        typ, ptr, name = m.group(1).split()[-1], m.group(2), m.group(3)
        size = ELEM.get(typ, 4) if ptr else 0
        if ptr and typ not in ELEM:
            size = 0          # a structure pointer: fields are spelled out
        n = re.escape(name)
        if size:
            for x in re.finditer(n + r'\[(0x[0-9a-f]+|\d+)\]', body):
                out.add(int(x.group(1), 0) * size)
            for x in re.finditer(r'\(\s*' + n + r'\s*\+\s*(0x[0-9a-f]+|\d+)\s*\)', body):
                out.add(int(x.group(1), 0) * size)
            if re.search(r'\*' + n + r'\b', body):
                out.add(0)
        for x in re.finditer(r'\(\s*(?:\(\w+\)\s*)?' + n + r'\s*\+\s*(0x[0-9a-f]+|\d+)\s*\)', body):
            if not size:
                out.add(int(x.group(1), 0))
        for x in re.finditer(n + r'->field_0x([0-9a-f]+)', body):
            out.add(int(x.group(1), 16))
        for x in re.finditer(r'\(int\)\s*' + n + r'\s*\+\s*(0x[0-9a-f]+|\d+)', body):
            out.add(int(x.group(1), 0))
    out.discard(0)             # the class table pointer
    _off[a] = out
    return out


def port_members():
    out = collections.defaultdict(set)
    for c in W.rows(os.path.join(W.N, 'port-calls.tsv')):
        if c[4] == 'field':
            out[(c[0], int(c[1]))].add(c[5])
    return out


def klass(name):
    return PV.strip_ns(name.rsplit('::', 1)[0]).split('<')[0] if '::' in name else ''


def learn(pairs, members):
    """pairs: (windows, (file, line), class) -> per class {offset: member}"""
    co = collections.defaultdict(lambda: collections.defaultdict(collections.Counter))
    for w, key, c in pairs:
        ms = {m for m in members.get(key, ()) if klass(m) == c}
        for o in offsets(w):
            for m in ms:
                co[c][o][m] += 1
    out = {}
    for c, table in co.items():
        back = collections.defaultdict(collections.Counter)
        for o, ms in table.items():
            for m, n in ms.items():
                back[m][o] += n
        mp = {}
        for o, ms in table.items():
            (m, n), rest = ms.most_common(1)[0], ms.most_common(2)[1:]
            if n >= 2 and (not rest or n > rest[0][1]) and back[m].most_common(1)[0][0] == o:
                mp[o] = m
        if mp:
            out[c] = mp
    return out


def match(targets, cands, maps, members):
    """targets: windows -> class; cands: class -> [(file, line, name)] -> windows -> (name, key, evidence)"""
    out = {}
    for u, c in targets.items():
        mp = maps.get(c)
        if not mp or c not in cands:
            continue
        s = {mp[o] for o in offsets(u) if o in mp}
        if len(s) < 3:
            continue
        pool = cands[c]
        df = collections.Counter(m for f, l, n in pool for m in members.get((f, l), ()) if klass(m) == c)
        wt = lambda m: math.log(1 + len(pool) / (1 + df[m]))
        scored = []
        for f, l, n in pool:
            ms = {m for m in members.get((f, l), ()) if klass(m) == c and m in mp.values()}
            if len(ms) < 3:
                continue
            inter = s & ms
            if len(inter) < 3:
                continue
            sim = sum(wt(m) for m in inter) / sum(wt(m) for m in s | ms)
            scored.append((sim, len(inter), n, (f, l)))
        scored.sort(reverse=True)
        if scored and scored[0][0] >= 0.6 and (len(scored) == 1 or scored[0][0] >= 1.5 * scored[1][0]):
            sim, k, n, key = scored[0]
            out[u] = (n, key, 'members: %d shared, similarity %.2f%s' % (k, sim, ', next %.2f' % scored[1][0] if len(scored) > 1 else ''))
    return out


def main():
    members = port_members()
    defs = list(W.port_defs())
    if '--holdout' in sys.argv:
        random.seed(6)
        paired = [(w, (f, l), klass(n), n) for f, l, n, w in defs if w and w in named and klass(n)]
        res = collections.Counter()
        bad = []
        for _ in range(4):
            sample = random.sample(paired, len(paired) // 10)
            hid = {p[0] for p in sample}
            maps = learn([(w, k, c) for w, k, c, n in paired if w not in hid], members)
            cands = collections.defaultdict(list)
            for f, l, n, w in defs:
                if klass(n) and (not w or w in hid):
                    cands[klass(n)].append((f, l, n))
            got = match({w: c for w, k, c, n in sample}, cands, maps, members)
            for w, k, c, n in sample:
                if w not in got:
                    res['none'] += 1
                elif got[w][1] == k or got[w][0] == n:
                    res['right'] += 1
                else:
                    res['wrong'] += 1
                    if len(bad) < 20:
                        bad.append((w, n, got[w][0], got[w][2]))
        for k, v in res.most_common():
            print('%-6s %5d' % (k, v))
        for b in bad:
            print('   ', *b)
        return
    owner = {r['address']: r['owner'] for r in W.load_answers() if r['tool'] == 'win_owner.py' and r['owner']}
    paired = [(w, (f, l), klass(n)) for f, l, n, w in defs if w and w in named and klass(n)]
    maps = learn(paired, members)
    cands = collections.defaultdict(list)
    for f, l, n, w in defs:
        if klass(n) and not w:
            cands[klass(n)].append((f, l, n))
    targets = {a: PV.strip_ns(o).split('<')[0] for a, o in owner.items() if a in base and not o.startswith(('table_', 'fn '))}
    got = match(targets, cands, maps, members)
    claimed = collections.Counter(v[1] for v in got.values())
    out = []
    for u, (n, key, ev) in sorted(got.items()):
        if claimed[key] == 1:
            out.append(dict(address=u, answer='wired', port='%s:%d %s' % (key[0], key[1], n), evidence=ev + '; owner %s by structure' % owner[u]))
        else:
            out.append(dict(address=u, role='members fit %s' % n, evidence=ev + '; %d Windows functions fit it' % claimed[key]))
    W.write_answers('win_members.py', out)
    print('classes with an offset map: %d (%d offsets); wired %d, role only %d' % (
        len(maps), sum(len(m) for m in maps.values()), sum(1 for r in out if r.get('answer')), sum(1 for r in out if not r.get('answer'))))


if __name__ == '__main__':
    main()
