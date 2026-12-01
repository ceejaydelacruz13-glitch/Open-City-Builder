#!/usr/bin/env python3
# Phase 6l, twins: unnamed Windows (GOG 1.1.641) functions whose instructions equal another function's once every
# number is masked (same mnemonics, same registers, same operand forms; 6 instructions or more). Such a family is one
# source body compiled several times: a template, or a method every class of a kind repeats.
#   replaced   a member of the family is a fingerprinted library function (re/map/libraries.tsv: STLport, the C
#              runtime): this is another copy of that template body; the port uses the standard library's
#   compiler   every named member is a deleting destructor: the compiler's wrapper around a destructor
#   (role)     every named member carries one method name: `twin of N named methods called M = Owner::M`. A name only:
#              the hold-out gives 98.2% (446 right, 8 wrong), under the 99% a pass needs to wire on its own.
#              Otherwise `twin of Class::Method (N named)` or `family of N unnamed`.
#   python3 -I tools/names/win_twins.py [--holdout]
# --holdout: the method name a family gives one of its named members from the other named members, against its own.
import collections
import hashlib
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

fn, named, base = W.functions(), W.names(), W.base()
IMM = re.compile(r'0x[0-9a-f]+|\b\d+\b')
MIN = 6


def families():
    starts = sorted(int(a, 16) for a in fn)
    ends = [s + max(fn['%08x' % s], 1) for s in starts]
    fam = collections.defaultdict(list)
    cur, buf, i = None, [], 0

    def flush():
        if cur is not None and len(buf) >= MIN:
            text = '\n'.join(buf)
            fam[(hashlib.md5(text.encode()).hexdigest(), len(buf))].append(cur)

    with open(os.path.join(W.DEEP, 'instructions.asm'), encoding='utf-8', errors='replace') as f:
        for line in f:
            if line.startswith(';'):
                continue
            c = line.rstrip('\n').split('\t')
            if len(c) < 3:
                continue
            a = int(c[0], 16)
            while i < len(starts) and a >= ends[i]:
                i += 1
            if i < len(starts) and a >= starts[i]:
                s = '%08x' % starts[i]
                if s != cur:
                    flush()
                    cur, buf = s, []
                m, _, ops = c[2].partition(' ')
                buf.append(m + ' ' + IMM.sub('N', ops))
    flush()
    return {k: v for k, v in fam.items() if len(v) >= 2}


def method(a):
    n = W.plain(named[a].replace('non-virtual thunk to ', ''))
    return n.rsplit('::', 1)[1] if '::' in n else n


def main():
    lib = {}
    for line in open(os.path.join(W.ROOT, 're', 'map', 'libraries.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3:
            lib[W.a8(c[0])] = (c[1], c[2])
    fam = families()
    if '--holdout' in sys.argv:
        res = collections.Counter()
        bad = []
        for (h, n), members in fam.items():
            nm = [a for a in members if a in named and 'thunk to ' not in named[a] and '::' in W.plain(named[a])]
            if len(nm) < 3:
                continue
            for a in nm:
                others = {method(b).replace("`deleting'", '') for b in nm if b != a}
                others = {('~' if o.startswith('~') else o) for o in others}
                mine = method(a).replace("`deleting'", '')
                mine = '~' if mine.startswith('~') else mine
                if len(others) != 1:
                    res['the others differ'] += 1
                elif next(iter(others)) == mine:
                    res['right'] += 1
                else:
                    res['wrong'] += 1
                    if len(bad) < 15:
                        bad.append((a, named[a][:50], next(iter(others)), n))
        for k, v in res.most_common():
            print('%-20s %5d' % (k, v))
        for b in bad:
            print('   ', *b)
        return
    owner = {r['address']: r['owner'] for r in W.load_answers() if r['tool'] == 'win_owner.py' and r['owner']}
    defs = collections.defaultdict(list)
    for f, line, name, win in W.port_defs():
        defs[name].append((f, line, win))
    out, kinds, claimed = [], collections.Counter(), collections.defaultdict(list)
    cand = {}
    for (h, n), members in fam.items():
        op = [a for a in members if a in base]
        if not op:
            continue
        libs = sorted({lib[a][1] for a in members if a in lib})
        nm = [a for a in members if a in named and 'thunk to ' not in named[a]]
        meths = collections.Counter(method(a).replace("`deleting'", '') for a in nm)
        deleting = nm and all("`deleting'" in named[a] for a in nm)
        for a in op:
            if libs:
                cand[a] = ('replaced', '', 'copy of a library template body', 'the same %d instructions as %s (%s); family of %d' % (n, libs[0][:70], lib[next(x for x in members if x in lib)][0], len(members)))
            elif deleting:
                cand[a] = ('compiler', '', 'deleting destructor', 'the same %d instructions as %d named deleting destructors (%s)' % (n, len(nm), W.plain(named[nm[0]])[:50]))
            elif len(meths) == 1 and len(nm) >= 2 and not next(iter(meths)).startswith('~'):
                m = next(iter(meths))
                o = owner.get(a, '')
                role = 'twin of %d named methods called %s' % (len(nm), m)
                name = '%s::%s' % (o, m)
                cand[a] = ('', '', role + (' = ' + name if o and not o.startswith(('table_', 'fn ')) else ''), 'the same %d instructions as %s' % (n, W.plain(named[nm[0]])[:50]))
            elif nm:
                cand[a] = ('', '', 'twin of %s (%d named in a family of %d)' % (W.plain(named[nm[0]])[:60], len(nm), len(members)), '')
            else:
                cand[a] = ('', '', 'family of %d unnamed functions with the same %d instructions' % (len(members), n), '')
    for a, (ans, port, role, ev) in sorted(cand.items()):
        if ans == 'wired' and len(claimed[port]) > 1:
            ans, port, ev = '', '', ev + '; %d functions fit this method' % len(claimed[port])
        kinds[ans or 'role only'] += 1
        out.append(dict(address=a, answer=ans, port=port, role=role, evidence=ev))
    W.write_answers('win_twins.py', out)
    for k, v in kinds.most_common():
        print('%-10s %5d' % (k, v))


if __name__ == '__main__':
    main()
