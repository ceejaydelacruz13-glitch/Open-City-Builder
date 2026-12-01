#!/usr/bin/env python3
# Phase 6l step 6, wire by content: the pairs tools/names/pairport.py finds from the port's source and the Windows
# (GOG 1.1.641) binary alone (a string literal one function has on each side; distinctive constants weighted by rarity),
# kept only where the structure pass (win_owner.py) gives the Windows function the port function's class: two
# independent kinds of evidence, the content and the owner.
#   python3 -I tools/names/win_pairs.py [--holdout]    reads re/names/pairport.tsv (run pairport.py first)
# --holdout: the same rule over pairs whose Windows function the map names, with those names hidden from the structure
#            pass; right = the map's class and method equal the port function's.
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import win_owner as O  # noqa: E402
import port_vtables as PV  # noqa: E402

named, base = W.names(), W.base()


def pairs():
    for c in W.rows(os.path.join(W.N, 'pairport.tsv')):
        if len(c) >= 6 and c[3]:
            yield c[0], int(c[1]), c[2], W.a8(c[3]), c[4], c[5]


def norm_class(c):
    return PV.strip_ns(c).split('<')[0]


def main():
    if '--holdout' in sys.argv:
        rows = [p for p in pairs() if p[3] in named and 'thunk to ' not in named[p[3]]]
        hide = {p[3] for p in rows}
        own, role, ev, _, _ = O.owners(hide=hide)
        res = collections.Counter()
        for f, line, name, w, stage, e in rows:
            pc = norm_class(name.rsplit('::', 1)[0]) if '::' in name else ''
            truth = W.plain(named[w])
            right = norm_class(W.class_of(named[w])) == pc and truth.rsplit('::', 1)[-1] == name.rsplit('::', 1)[-1]
            o = own.get(w, '')
            k = 'owner agrees' if o and norm_class(o) == pc else 'owner differs' if o and not o.startswith('table_') else 'no owner'
            res[(k, 'right' if right else 'wrong')] += 1
        for k, v in sorted(res.items()):
            print('%-14s %-6s %4d' % (k[0], k[1], v))
        return
    owner = {r['address']: r['owner'] for r in W.load_answers() if r['tool'] == 'win_owner.py' and r['owner']}
    mapped = {(f, line) for f, line, name, win in W.port_defs() if win}
    out, n = [], collections.Counter()
    for f, line, name, w, stage, e in pairs():
        if w not in base or (f, line) in mapped:
            continue
        pc = norm_class(name.rsplit('::', 1)[0]) if '::' in name else ''
        o = owner.get(w, '')
        if o and pc and norm_class(o) == pc:
            out.append(dict(address=w, answer='wired', port='%s:%d %s' % (f, line, name), evidence='%s; owner %s by structure' % (e, o)))
            n['wired'] += 1
        else:
            out.append(dict(address=w, role='content fits %s (%s)' % (name, e), evidence='owner by structure: %s' % (o or 'none')))
            n['content only (role)'] += 1
    W.write_answers('win_pairs.py', out)
    print(dict(n))


if __name__ == '__main__':
    main()
