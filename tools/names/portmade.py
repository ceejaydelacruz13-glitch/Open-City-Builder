#!/usr/bin/env python3
# Phase 6k steps 3-4: the open port definitions whose name the reference symbols do not have.
#   1. The upstream's own function list (scratch/downloads/DeSCAi4/notes/ledger.csv: 64-bit address, symbol, the
#      unique name it gave an overload) names a definition that carries its "@ 0x100..." comment or one of those unique
#      names: the reference symbol goes to re/names/port-refnames.tsv (file, name, ord, symbol, how); when the map has
#      that symbol the definition is paired through re/names/port-aliases.tsv.
#   2. A body of three lines or fewer that only returns or stores a member, a constant or nothing, with no reference
#      symbol: an accessor the port added -> unnecessary (the member is checked where paired code uses it).
#   3. Anything longer is a helper the port split out of an original function: part-of the Windows functions of the
#      paired definitions that call it (through other helpers too); the callers' names are the evidence. A helper no
#      definition calls by name -> unnecessary (no call site: dead, or test-only).
#   python3 -I tools/names/portmade.py [--dry]
# Only names are taken from the reference side; nothing here reads reference code.
import collections
import csv
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ledger as L  # noqa: E402
import slot_answers as S  # noqa: E402

N, ROOT = L.N, L.ROOT
TOOL = 'portmade.py'
UPSTREAM = os.path.join(ROOT, 'scratch/downloads/DeSCAi4/notes/ledger.csv')
REFNAMES = os.path.join(N, 'port-refnames.tsv')
ALIASES = os.path.join(N, 'port-aliases.tsv')
A64 = re.compile(r'0x(1[0-9a-fA-F]{8})\b')
CALL = re.compile(r'\b([A-Za-z_]\w*)\s*\(')
KEYWORDS = {'if', 'for', 'while', 'switch', 'return', 'sizeof', 'static_cast', 'reinterpret_cast', 'const_cast',
            'dynamic_cast', 'catch', 'defined', 'alignof', 'decltype', 'assert', 'operator'}


def canon(sig):
    """a symbol with the 64-bit and the 32-bit build's integer spellings made one"""
    s = sig.replace('unsigned long long', 'u64').replace('long long', 'i64')
    s = re.sub(r'\bunsigned long\b', 'unsigned int', s)
    s = re.sub(r'\blong\b', 'int', s)
    return re.sub(r'\s+', ' ', s).strip()


def main():
    dry = '--dry' in sys.argv
    # reference names: the 32-bit symbols, the map
    mac_heads, mac_canon = set(), {}
    for line in open(os.path.join(N, 'mac', 'funcs.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3:
            mac_heads.add(L.plain(c[2].partition('(')[0]))
            mac_canon.setdefault(canon(c[2]), c[2])
    mapped = collections.defaultdict(list)
    for line in open(os.path.join(N, 'functions.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 2 and 'thunk to ' not in c[1]:
            mapped[canon(c[1])].append(c[0].zfill(8))
    # the upstream list
    by_addr, by_unique = {}, collections.defaultdict(set)
    for c in csv.reader(open(UPSTREAM, encoding='utf-8', errors='replace')):
        if len(c) < 3 or not c[0].startswith('0x'):
            continue
        by_addr[int(c[0], 16)] = c[1]
        cls = L.class_of(L.plain(c[1].partition('(')[0])).split('::')[-1]
        if c[2]:
            by_unique[(cls, c[2])].add(c[1])

    answers = collections.OrderedDict((k, a) for k, a in L.load_answers().items() if a['tool'] != TOOL)
    rows = L.port_rows()
    ledger, _ = L.build(rows=rows, answers=answers, quiet=True)
    out = collections.Counter()

    # ---- 1. upstream names
    refnames, aliases = {}, []
    for r in ledger:
        if r['answer'] != 'open':
            continue
        src = L.source(r['file'])
        here = src[r['line'] - 1] if 0 < r['line'] <= len(src) else ''
        sym, how = None, ''
        m = A64.findall(here.split('//', 1)[1]) if '//' in here else []
        if len(m) == 1 and int(m[0], 16) in by_addr:
            sym, how = by_addr[int(m[0], 16)], 'the 64-bit address on its line'
        else:
            p = L.plain(r['name'])
            s = by_unique.get((L.class_of(p).split('::')[-1], p.split('::')[-1]))
            if s and len(s) == 1:
                sym, how = next(iter(s)), "the upstream's unique name"
        if sym is None:
            continue
        sym32 = mac_canon.get(canon(sym), sym)
        refnames[(r['file'], r['name'], r['ord'])] = (sym32, how)
        if L.plain(sym.partition('(')[0]) != L.plain(r['name']):
            out['renamed: reference symbol found'] += 1
        w = mapped.get(canon(sym))
        if w and len(w) == 1:
            aliases.append((r['file'], r['name'], w[0], 'reference symbol %s by %s (tools/names/portmade.py)' % (sym32, how)))
            out['paired through the map (alias)'] += 1

    # ---- 2 + 3. port-made definitions
    defs = []
    for r in rows:
        text = L.body(r['file'], r['line'])
        head, _, rest = text.partition('{')
        defs.append((r, set(CALL.findall(rest)) - KEYWORDS, rest))
    by_token = collections.defaultdict(list)
    classes_defining = collections.defaultdict(set)
    for i, (r, called, _) in enumerate(defs):
        for t in called:
            by_token[t].append(i)
        classes_defining[r['name'].split('::')[-1]].add(L.class_of(r['name']))
    # every use of a name anywhere in native/src that is not a declaration or definition line (free functions, lambdas
    # and templates are not rows of the port table, so the rows alone cannot say "nothing calls it")
    uses = collections.Counter()
    typeish = re.compile(r'^[\w:<>,\*&\s~\[\]]+$')
    for base, _, names in os.walk(os.path.join(ROOT, 'native', 'src')):
        for fn in names:
            if not fn.endswith(('.h', '.hpp', '.cpp', '.inl', '.cc')):
                continue
            for line in open(os.path.join(base, fn), encoding='utf-8', errors='replace'):
                code = line.split('//')[0]
                for m in CALL.finditer(code):
                    pre = code[:m.start()].strip()
                    if pre and typeish.match(pre) and not re.search(r'\b(return|else|case|throw|new|delete|co_return)$', pre) \
                            and not pre.endswith(('::', ',')):
                        continue  # "Type Name(" : a declaration or a definition
                    uses[m.group(1)] += 1

    def is_portmade(r):
        k = (r['file'], r['name'], r['ord'])
        return not r['windows'] and L.plain(r['name']) not in mac_heads and k not in refnames

    def callers(i):
        r = defs[i][0]
        m = r['name'].split('::')[-1]
        cls = L.class_of(r['name'])
        unique = len(classes_defining[m]) == 1
        found = []
        for j in by_token.get(m, ()):
            if j == i:
                continue
            d, _, body = defs[j]
            if L.class_of(d['name']) == cls or d['file'] == r['file'] or unique \
                    or (cls and re.search(r'\b%s::%s\s*\(' % (re.escape(cls.split('::')[-1]), re.escape(m)), body)):
                found.append(j)
        return found

    def windows_of(i, depth=0, seen=None):
        """the Windows functions of the paired definitions that reach definition i (through port-made helpers)"""
        seen = seen if seen is not None else set()
        res = {}
        for j in callers(i):
            if j in seen:
                continue
            seen.add(j)
            d = defs[j][0]
            if d['windows']:
                res[d['windows']] = d['name']
            elif depth < 4 and is_portmade(d):
                res.update(windows_of(j, depth + 1, seen))
        return res

    idx = {(d[0]['file'], d[0]['name'], d[0]['ord']): i for i, d in enumerate(defs)}
    for r in ledger:
        if r['answer'] != 'open' or not is_portmade(r):
            continue
        i = idx[(r['file'], r['name'], r['ord'])]
        text = L.body(r['file'], r['line'])
        lines = text.count('\n') + 1 if text else 0
        kind = S.body_kind(text, r['file']) if text else 'other'
        kind = kind[0] if isinstance(kind, tuple) else kind
        if 0 < lines <= 3 and kind != 'other':
            L.put(answers, r, 'unnecessary', '', 'an accessor the port added (no reference symbol; its body: %s)' % kind, TOOL)
            out['unnecessary: accessor'] += 1
            continue
        if 0 < lines <= 3:
            inner = re.search(r'\{(.*)\}', text, re.S)
            stmt = re.sub(r'\s+', ' ', re.sub(r'//[^\n]*', '', inner.group(1))).strip() if inner else ''
            # one statement that only passes the call on: `return x->F(a);`, `F(a);`, `return F(a) != 0;`
            if stmt.count(';') == 1 and re.fullmatch(r'(return )?!?[\w:.\->\[\]<>\*&() ]*\b\w+\([^;{}]*\)( (==|!=) (0|nullptr|false|true))?;', stmt) \
                    and not re.search(r'[^=!<>]=[^=]', stmt):
                L.put(answers, r, 'unnecessary', '', 'a one-statement forwarder the port added (no reference symbol): %s' % stmt[:90], TOOL)
                out['unnecessary: forwarder'] += 1
                continue
        cs = callers(i)
        w = windows_of(i)
        if w:
            names = sorted(set(w.values()))
            L.put(answers, r, 'part-of', ','.join(sorted(w)[:8]),
                  'a helper the port split out (no reference symbol); called from %d paired function%s: %s%s' % (
                      len(w), '' if len(w) == 1 else 's', ', '.join(names[:4]), ', ...' if len(names) > 4 else ''), TOOL)
            out['part-of a paired caller'] += 1
        elif uses[r['name'].split('::')[-1]] == 0 and not r['name'].split('::')[-1].startswith('~') \
                and r['name'].split('::')[-1] != L.class_of(r['name']).split('::')[-1]:
            L.put(answers, r, 'unnecessary', '', 'a function the port added (no reference symbol) whose name is called nowhere in native/src: dead or test-only', TOOL)
            out['unnecessary: no call site'] += 1
        elif cs:
            out['open: its callers are not paired yet'] += 1
        else:
            out['open: called somewhere, the caller is not a known definition'] += 1

    for k, v in sorted(out.items(), key=lambda kv: -kv[1]):
        print('%6d  %s' % (v, k))
    if dry:
        return 0
    L.save_answers(answers)
    with open(REFNAMES, 'w', encoding='utf-8') as f:
        f.write('# file\tname\tord\treference symbol\thow (tools/names/portmade.py)\n')
        for (fl, name, o), (sym, how) in sorted(refnames.items()):
            f.write('%s\t%s\t%d\t%s\t%s\n' % (fl, name, o, sym, how))
    have = set()
    keep = []
    for line in open(ALIASES, encoding='utf-8'):  # append-only: a row this pass paired before is no longer open
        keep.append(line)
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3:
            have.add((c[0], c[1], c[2].zfill(8)))
    with open(ALIASES, 'w', encoding='utf-8') as f:
        f.writelines(keep)
        for a in sorted(set(aliases)):
            if (a[0], a[1], a[2]) not in have:
                f.write('%s\t%s\t%s\t%s\n' % a)
    print('port-refnames.tsv: %d names; port-aliases.tsv: +%d' % (len(refnames), len(set(aliases))))
    return 0


if __name__ == '__main__':
    sys.exit(main())
