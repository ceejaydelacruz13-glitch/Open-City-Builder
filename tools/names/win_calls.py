#!/usr/bin/env python3
# Phase 6l step 6, wire by the call graph: inside a function that is paired on both sides, the calls come in the same
# order. The Windows (GOG 1.1.641) function's direct calls (calls.tsv, tail jumps included) are aligned with the port
# function's direct calls to functions the port defines (re/names/port-calls.tsv, tools/names/port_calls.sh) by the
# callees already paired (longest common run of equal names). An unnamed Windows callee and a port callee without a
# Windows function that sit alone in the same gap vote for each other.
#   wired   2 or more paired callers vote for the same port function and at least 80% of the votes agree (hold-out
#           33 right, 0 wrong)
#   (role)  one caller plus the owner class from the structure pass (hold-out 74 right, 7 wrong: a name, not an answer)
#           and weaker candidates are recorded with their votes
#   python3 -I tools/names/win_calls.py [--holdout]
# --holdout hides a tenth of the paired functions on both sides, four times, and scores what the rule gives them.
import collections
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import port_vtables as PV  # noqa: E402
from win_tables import lcs  # noqa: E402

fn, named, base = W.functions(), W.names(), W.base()
callers, callees = W.calls()


def port_graph():
    calls, defined = collections.defaultdict(list), collections.defaultdict(set)
    for c in W.rows(os.path.join(W.N, 'port-calls.tsv')):
        key = (c[0], int(c[1]))
        defined[c[2]].add(key)
        if c[4] == 'call':
            calls[key].append(c[5])
    return calls, defined


def run(hide=frozenset()):
    pcalls, pdefined = port_graph()
    defs = collections.defaultdict(list)      # name -> [(file, line, windows)]
    w2name, key2w = {}, {}
    for f, line, name, win in W.port_defs():
        win = '' if win in hide else win
        defs[name].append((f, line, win))
        if win:
            w2name[win] = name
            key2w[(f, line)] = win
    votes = collections.defaultdict(lambda: collections.defaultdict(set))    # windows fn -> port name -> callers
    for (f, line), w in key2w.items():
        if (f, line) not in pcalls or w not in callees:
            continue
        a_t = [t for _, t in callees[w]]
        a = [w2name.get(t) for t in a_t]                       # None = no paired port function
        b = [n for n in pcalls[(f, line)] if n in pdefined or n in defs]
        if not a or not b:
            continue
        pairs = lcs(a, b)
        if len(pairs) < 1:
            continue
        anchors = [(-1, -1)] + pairs + [(len(a), len(b))]
        for (i1, j1), (i2, j2) in zip(anchors, anchors[1:]):
            wa = [a_t[i] for i in range(i1 + 1, i2) if a[i] is None and (a_t[i] in base or a_t[i] in hide)]
            pb = [b[j] for j in range(j1 + 1, j2) if b[j] in defs and all(not x[2] for x in defs[b[j]]) and len(defs[b[j]]) == 1]
            wa, pb = list(dict.fromkeys(wa)), list(dict.fromkeys(pb))
            if len(wa) == 1 and len(pb) == 1:
                votes[wa[0]][pb[0]].add(w)
    return votes, defs


def decide(votes, defs, owner):
    out = {}
    for u, cand in votes.items():
        ranked = sorted(cand.items(), key=lambda kv: -len(kv[1]))
        name, cs = ranked[0]
        total = sum(len(v) for v in cand.values())
        pc = PV.strip_ns(name.rsplit('::', 1)[0]).split('<')[0] if '::' in name else ''
        o = PV.strip_ns(owner.get(u, '')).split('<')[0]
        if len(cs) >= 2 and len(cs) >= 0.8 * total:
            out[u] = (name, 'callers', '%d paired callers agree (%d votes in all)' % (len(cs), total))
        elif len(ranked) == 1 and pc and o == pc:
            out[u] = (name, 'caller+owner', '1 paired caller; owner %s by structure' % o)
        else:
            out[u] = (name, 'weak', '%d of %d votes' % (len(cs), total))
    return out


def main():
    owner = {r['address']: r['owner'] for r in W.load_answers() if r['tool'] == 'win_owner.py' and r['owner']}
    if '--holdout' in sys.argv:
        import win_owner as O
        random.seed(6)
        paired = [(w, n) for f, l, n, w in W.port_defs() if w and w in named and 'thunk to ' not in named[w]]
        uniq = collections.Counter(n for _, n in paired)
        pool = [(w, n) for w, n in paired if uniq[n] == 1]
        res = collections.Counter()
        bad = []
        for _ in range(4):
            sample = dict(random.sample(pool, len(pool) // 10))
            hide = frozenset(sample)
            own, _, _, _, _ = O.owners(hide=set(hide))
            votes, defs = run(hide)
            got = decide(votes, defs, own)
            for w, truth in sample.items():
                if w not in got:
                    res[('none', '')] += 1
                    continue
                name, how, ev = got[w]
                ok = name == truth
                res[(how, 'right' if ok else 'wrong')] += 1
                if not ok and how != 'weak' and len(bad) < 25:
                    bad.append((w, truth, name, how, ev))
        for k, v in sorted(res.items()):
            print('%-14s %-6s %5d' % (k[0], k[1], v))
        for b in bad:
            print('   ', *b)
        return
    votes, defs = run()
    got = decide(votes, defs, owner)
    out, n = [], collections.Counter()
    claimed = collections.defaultdict(list)
    for u, (name, how, ev) in got.items():
        if how != 'weak':
            claimed[name].append(u)
    for u, (name, how, ev) in sorted(got.items()):
        if u not in base:
            continue
        f, line, _ = defs[name][0]
        if how == 'callers' and len(claimed[name]) == 1:
            out.append(dict(address=u, answer='wired', port='%s:%d %s' % (f, line, name), evidence='call order: ' + ev))
            n['wired'] += 1
        else:
            out.append(dict(address=u, role='call order fits %s' % name, evidence=ev + ('; %d Windows functions fit it' % len(claimed[name]) if len(claimed[name]) > 1 else '')))
            n['role only'] += 1
    W.write_answers('win_calls.py', out)
    print(dict(n))


if __name__ == '__main__':
    main()
