#!/usr/bin/env python3
# Registrations, Windows (GOG 1.1.641) against the port: every place a name and a 32-bit ID stand together. On the
# Windows side, a call that takes a string literal and an ID (in either order) or an ID stored right next to a name
# lookup (the UI script vocabularies: id = N; name = lookup("word")); on the port side, a brace pair {"name", ID} or
# {ID, "name"} or a call holding one string literal and one hex ID.
# Each Windows (name, ID) pair is then: same (the port has it), different (the port pairs the name with another ID, or
# the ID with another name), or missing (the port has the name nowhere). The missing and different rows are the work:
# a command, vocabulary word, cheat or script function the port does not register as the original does.
#   python3 -I tools/names/id_name_diff.py [--all]     -> re/names/id-name-diff.tsv and a summary per Windows function
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

HEX = r'(-?0x[0-9a-f]{3,8}|\d{3,10})'
NAME = r'"([A-Za-z_][A-Za-z0-9_ .:\-]{1,60})"'
WIN_CALL = [re.compile(r'\(' + HEX + r',\s*' + NAME), re.compile(r'\(' + NAME + r',\s*' + HEX + r'\s*[,)]')]
WIN_VOCAB = re.compile(r'(\w+) = ' + HEX + r';\s*\n\s*\w+ = FUN_00408480\(' + NAME + r'\)')
PORT_PAIR = [re.compile(r'\{\s*' + NAME + r'\s*,\s*' + HEX + r'u?\s*[,}]'), re.compile(r'\{\s*' + HEX + r'u?\s*,\s*' + NAME + r'\s*[,}]'),
             re.compile(r'\(\s*' + HEX + r'u?\s*,\s*' + NAME), re.compile(r'\(\s*' + NAME + r'\s*,\s*' + HEX + r'u?\s*[,)]')]


def num(s):
    v = int(s, 0)
    return v & 0xffffffff


def win_pairs():
    out = collections.defaultdict(set)      # (name, id) -> functions
    for n in os.listdir(W.WX):
        t = open(os.path.join(W.WX, n), encoding='utf-8', errors='replace').read()
        a = n[:8]
        for m in WIN_VOCAB.finditer(t):
            out[(m.group(3), num(m.group(2)))].add(a)
        for rx in WIN_CALL:
            for m in rx.finditer(t):
                g = m.groups()
                h, s = (g[0], g[1]) if rx is WIN_CALL[0] else (g[1], g[0])
                v = num(h)
                if v >= 0x100 and not (0x400000 <= v < 0xc00000):
                    out[(s, v)].add(a)
    return out


def port_pairs():
    out = collections.defaultdict(set)
    for root, _, files in os.walk(os.path.join(W.ROOT, 'native', 'src')):
        for f in files:
            if not f.endswith(('.cpp', '.h', '.inc')):
                continue
            p = os.path.join(root, f)
            for i, line in enumerate(open(p, encoding='utf-8', errors='replace'), 1):
                for rx in PORT_PAIR:
                    for m in rx.finditer(line):
                        g = m.groups()
                        s, h = (g[0], g[1]) if g[0][:1].isalpha() or g[0][:1] == '_' else (g[1], g[0])
                        try:
                            out[(s, num(h))].add('%s:%d' % (os.path.relpath(p, W.ROOT), i))
                        except ValueError:
                            pass
    return out


def main():
    win, port = win_pairs(), port_pairs()
    pname = collections.defaultdict(set)
    pid = collections.defaultdict(set)
    for s, v in port:
        pname[s].add(v)
        pid[v].add(s)
    rows = []
    for (s, v), fns in sorted(win.items()):
        if (s, v) in port:
            kind = 'same'
        elif s in pname:
            kind = 'different id: port has ' + ' '.join('0x%x' % x for x in sorted(pname[s])[:3])
        elif v in pid:
            kind = 'different name: port has ' + ', '.join(sorted(pid[v])[:3])
        else:
            kind = 'missing'
        rows.append((s, v, kind, sorted(fns)))
    with open(os.path.join(W.N, 'id-name-diff.tsv'), 'w', encoding='utf-8') as f:
        f.write('name\tid\tport\twindows functions\n')
        for s, v, kind, fns in rows:
            f.write('%s\t0x%08x\t%s\t%s\n' % (s, v, kind, ' '.join(fns[:6])))
    c = collections.Counter(r[2].split(':')[0] for r in rows)
    print('Windows (name, id) pairs %d: %s' % (len(rows), ', '.join('%s %d' % kv for kv in c.most_common())))
    byfn = collections.defaultdict(lambda: collections.Counter())
    for s, v, kind, fns in rows:
        for a in fns:
            byfn[a][kind.split(':')[0]] += 1
    named = W.names()
    print('Windows functions with pairs the port lacks or pairs differently:')
    for a, cnt in sorted(byfn.items(), key=lambda kv: -(kv[1]['missing'] + kv[1]['different id'] + kv[1]['different name'])):
        bad = cnt['missing'] + cnt['different id'] + cnt['different name']
        if not bad:
            continue
        print('  %s %-46s same %3d  missing %3d  different %3d' % (a, (named.get(a) or '(unnamed)')[:46], cnt['same'], cnt['missing'],
                                                                cnt['different id'] + cnt['different name']))


if __name__ == '__main__':
    main()
