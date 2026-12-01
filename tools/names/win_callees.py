#!/usr/bin/env python3
# Phase 6l step 6, wire by callees: a large function is told apart by what it calls. For an unnamed Windows
# (GOG 1.1.641) function: the set of port functions its direct callees are paired with. For a port definition without
# a Windows function: the set of functions it calls directly (re/names/port-calls.tsv). Both weighted by rarity; the
# best port function must share 4 callees or more, reach a similarity of 0.5 and beat the second by half. With the
# structure pass's owner equal to the port function's class the pair is wired; without, it is recorded as a role.
#   python3 -I tools/names/win_callees.py [--holdout]
import collections
import math
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import port_vtables as PV  # noqa: E402
from win_calls import port_graph  # noqa: E402

fn, named, base = W.functions(), W.names(), W.base()
callers, callees = W.calls()
MIN_SHARED, MIN_SIM, MARGIN = 4, 0.5, 1.5


def klass(name):
    return PV.strip_ns(name.rsplit('::', 1)[0]).split('<')[0] if '::' in name else ''


def setup(hide=frozenset()):
    pcalls, pdefined = port_graph()
    w2name, cands = {}, []
    names = collections.Counter(n for f, l, n, w in W.port_defs())
    for f, line, name, win in W.port_defs():
        if win and win not in hide:
            w2name[win] = name
        elif names[name] == 1:
            cands.append((f, line, name))
    cset = {}
    for f, line, name in cands:
        s = {n for n in pcalls.get((f, line), ()) if n != name}
        if len(s) >= MIN_SHARED:
            cset[(f, line, name)] = s
    df = collections.Counter(n for s in cset.values() for n in s)
    index = collections.defaultdict(list)
    for key, s in cset.items():
        for n in s:
            index[n].append(key)
    return w2name, cset, df, index


def match(u, w2name, cset, df, index):
    s = {w2name[t] for _, t in callees.get(u, ()) if t in w2name}
    if len(s) < MIN_SHARED:
        return None
    wt = lambda n: math.log(1 + len(cset) / (1 + df[n]))
    score = collections.Counter()
    for n in s:
        if df[n] <= 400:
            for key in index.get(n, ()):
                score[key] += 1
    best = []
    for key, k in score.items():
        if k < MIN_SHARED:
            continue
        ps = cset[key]
        inter = s & ps
        sim = sum(wt(n) for n in inter) / sum(wt(n) for n in s | ps)
        best.append((sim, len(inter), key))
    best.sort(reverse=True)
    if best and best[0][0] >= MIN_SIM and (len(best) == 1 or best[0][0] >= MARGIN * best[1][0]):
        return best[0]
    return None


def main():
    if '--holdout' in sys.argv:
        import win_owner as O
        random.seed(6)
        names = collections.Counter(n for f, l, n, w in W.port_defs())
        paired = [(w, n) for f, l, n, w in W.port_defs() if w and w in named and names[n] == 1]
        res = collections.Counter()
        bad = []
        for _ in range(4):
            sample = dict(random.sample(paired, len(paired) // 10))
            w2name, cset, df, index = setup(frozenset(sample))
            own, _, _, _, _ = O.owners(hide=set(sample))
            for w, truth in sample.items():
                got = match(w, w2name, cset, df, index)
                if not got:
                    res[('none', '')] += 1
                    continue
                o = PV.strip_ns(own.get(w, '')).split('<')[0]
                kind = 'owner agrees' if o and o == klass(got[2][2]) else 'no owner check'
                ok = got[2][2] == truth
                res[(kind, 'right' if ok else 'wrong')] += 1
                if not ok and len(bad) < 15:
                    bad.append((w, truth, got[2][2], '%.2f' % got[0], got[1], kind))
        for k, v in sorted(res.items()):
            print('%-16s %-6s %5d' % (k[0], k[1], v))
        for b in bad:
            print('   ', *b)
        return
    owner = {r['address']: r['owner'] for r in W.load_answers() if r['tool'] == 'win_owner.py' and r['owner']}
    w2name, cset, df, index = setup()
    found = {}
    for u in base:
        got = match(u, w2name, cset, df, index)
        if got:
            found[u] = got
    claimed = collections.Counter(g[2] for g in found.values())
    out, n = [], collections.Counter()
    for u, (sim, k, key) in sorted(found.items()):
        o = PV.strip_ns(owner.get(u, '')).split('<')[0]
        ev = 'callees: %d shared, similarity %.2f' % (k, sim)
        if o and o == klass(key[2]) and claimed[key] == 1:
            out.append(dict(address=u, answer='wired', port='%s:%d %s' % key, evidence=ev + '; owner %s by structure' % owner[u]))
            n['wired'] += 1
        else:
            out.append(dict(address=u, role='callees fit %s' % key[2], evidence=ev + '; owner by structure: %s' % (owner.get(u) or 'none')))
            n['role only'] += 1
    W.write_answers('win_callees.py', out)
    print(dict(n))


if __name__ == '__main__':
    main()
