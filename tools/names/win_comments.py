#!/usr/bin/env python3
# Phase 6l: Windows (GOG 1.1.641) functions the port's own comments cite by address ("0x0067f1e0"). The porter read
# those functions; the comment says where their code went. Two rules resolve a citation to a port definition:
#   name    an identifier right before the address ("Init 0x0048e900", "CheckConstraintTiles (PC 0x0072b480)") that is
#           the method name of exactly one port definition in the same file, or in the class of the definition around
#           the comment
#   above   the comment block directly above a definition (only comment lines between them) cites the address in its
#           first line: the definition is that function
# A resolved citation of an open function whose port definition has no Windows function yet is wired; other citations
# of open functions are listed (re/names/win-cited.tsv) for reading by hand into win-hand.tsv.
#   python3 -I tools/names/win_comments.py [--holdout]
# --holdout: the same rules on citations of functions the map pairs; right = the resolved definition is the paired one.
import bisect
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

ADDR = re.compile(r'0x(00[4-9a][0-9a-f]{5})\b')
NAMEBEFORE = re.compile(r'([A-Za-z_~][\w:~]*)\s*\(?\s*(?:(?:Windows|PC|Win|GOG|at)\s+)?$')
base = W.base()
led = {c[0]: c[4] for c in W.rows(W.LEDGER)}
alldefs = list(W.port_defs())
defs = collections.defaultdict(list)          # file -> sorted [(line, name, windows)]
for f, line, name, win in alldefs:
    defs[f].append((line, name, win))
for f in defs:
    defs[f].sort()
bymethod = collections.defaultdict(list)
for f, line, name, win in alldefs:
    bymethod[name.rsplit('::', 1)[-1]].append((f, line, name, win))
windows_of = {(f, line): win for f, line, name, win in alldefs}


def holder(f, n):
    ds = defs.get(f, [])
    i = bisect.bisect_right(ds, (n, '￿', '')) - 1
    return ds[i] if i >= 0 else None


DECL = re.compile(r'^\s*(?:[\w:<>,*&\s]+?\s)?[*&]?(~?[A-Za-z_]\w*)\s*\([^;]*\)[^;{]*[;{]\s*//')
OTHER = re.compile(r'\b[A-Za-z_]\w*::[A-Za-z_~]\w*')


def resolve(rel, lines, n, m):
    """(file, line, name, rule) the citation at line n (1-based), match m, points to, or None"""
    text = lines[n - 1]
    before = text[:m.start()]
    h = holder(rel, n)
    # decl: a trailing comment on the line that declares or defines the method
    d = DECL.match(text)
    if d and before.count('//') == 1 and not OTHER.search(before.split('//', 1)[1]):
        ident = d.group(1)
        cls = None
        for k in range(n - 1, 0, -1):          # the class the declaration sits in (header) or the definition's own class
            c = re.match(r'\s*(?:class|struct)\s+(\w+)', lines[k - 1])
            if c:
                cls = c.group(1)
                break
        cands = [x for x in bymethod.get(ident, ()) if x[2].rsplit('::', 1)[0].split('::')[-1] == cls] if cls else []
        if len(cands) == 1:
            return cands[0][0], cands[0][1], cands[0][2], 'decl'
    if OTHER.search(before):
        return None              # the comment speaks of another class's function
    nb = NAMEBEFORE.search(before)
    if nb:
        ident = nb.group(1).split('::')[-1]
        cands = [x for x in bymethod.get(ident, ()) if x[0] == rel]
        if len(cands) == 1:
            return cands[0][0], cands[0][1], cands[0][2], 'name'
        return None
    if not rel.endswith('.cpp'):
        return None
    # above: a comment block directly above a definition, citing in its first line
    j = n
    while j <= len(lines) and lines[j - 1].lstrip().startswith(('//', '*', '/*')):
        j += 1
    first = n < 2 or not lines[n - 2].lstrip().startswith(('//', '*', '/*'))
    if first and j <= len(lines):
        for line, name, win in defs.get(rel, ()):
            if line == j:
                return rel, line, name, 'above'
    return None


def citations():
    for root, _, files in os.walk(os.path.join(W.ROOT, 'native', 'src')):
        for fname in sorted(files):
            if not fname.endswith(('.cpp', '.h', '.inc')):
                continue
            p = os.path.join(root, fname)
            rel = os.path.relpath(p, W.ROOT)
            lines = open(p, encoding='utf-8', errors='replace').read().split('\n')
            for n, line in enumerate(lines, 1):
                if '//' not in line and '/*' not in line and not line.lstrip().startswith('*'):
                    continue
                for m in ADDR.finditer(line):
                    yield m.group(1), rel, n, resolve(rel, lines, n, m), line.strip()


def main():
    if '--holdout' in sys.argv:
        res = collections.Counter()
        bad = []
        for a, rel, n, r, text in citations():
            if a in base or not r:
                continue
            paired = {(f, l) for f, l, nm, w in alldefs if w == a}
            if not paired:
                continue
            ok = (r[0], r[1]) in paired
            res[(r[3], 'right' if ok else 'wrong')] += 1
            if not ok and len(bad) < 20:
                bad.append((a, '%s:%d' % (rel, n), r[2], text[:90]))
        for k, v in sorted(res.items()):
            print('%-6s %-6s %5d' % (k[0], k[1], v))
        for b in bad:
            print('   ', *b)
        return
    rows, out = [], {}
    claims = collections.defaultdict(set)
    for a, rel, n, r, text in citations():
        if a not in base or led.get(a) != 'open':
            continue
        rows.append((a, base[a], '%s:%d %s (%s)' % r if r else '', '%s:%d' % (rel, n), text[:200]))
        if r and not windows_of.get((r[0], r[1])):
            claims[(r[0], r[1], r[2])].add(a)
            out.setdefault(a, set()).add((r[0], r[1], r[2], r[3], '%s:%d' % (rel, n)))
    answers = []
    for a, rs in out.items():
        keys = {(f, l, nm) for f, l, nm, rule, at in rs}
        if len(keys) == 1:
            f, l, nm = next(iter(keys))
            rule, at = next(iter((x[3], x[4]) for x in rs))
            if len(claims[(f, l, nm)]) == 1:
                answers.append(dict(address=a, answer='wired', port='%s:%d %s' % (f, l, nm), evidence='the port cites it at %s (%s rule)' % (at, rule)))
                continue
        answers.append(dict(address=a, role='cited by the port: ' + '; '.join(sorted('%s:%d %s' % k for k in keys))[:200]))
    cited = {r[0] for r in rows}
    for a in cited - set(out):
        at = next(r for r in rows if r[0] == a)
        answers.append(dict(address=a, role='cited by the port at %s' % at[3], evidence=at[4][:160]))
    rows.sort(key=lambda r: (-r[1], r[0]))
    with open(os.path.join(W.N, 'win-cited.tsv'), 'w', encoding='utf-8') as f:
        f.write('address\tbytes\tresolved to\tcomment at\tcomment\n')
        for r in rows:
            f.write('%s\t%d\t%s\t%s\t%s\n' % r)
    W.write_answers('win_comments.py', answers)
    print('open functions cited: %d; wired %d; listed for reading %d' % (
        len(cited), sum(1 for x in answers if x.get('answer')), sum(1 for x in answers if not x.get('answer'))))


if __name__ == '__main__':
    main()
