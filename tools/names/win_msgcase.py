#!/usr/bin/env python3
# Phase 6l: open Windows functions the port already has, found by matching message cases.
# For every paired function (Windows W with port P) whose bodies test message IDs (DoMessage, DoEvent, command handlers),
# each ID's branch is cut out on both sides: in W's decompile the code after `== 0xID` up to the next ID test, in P's
# source the code after `case ID:` / `== ID` (named constants resolved from the port's constexpr definitions) up to the next
# case or ID test. When a branch holds exactly one open Windows callee and exactly one port callee without a Windows
# pairing, they are the same function.
#   python3 -I tools/names/win_msgcase.py [--dry]   proposals -> re/names/win-msgcase.tsv; answers through write_answers
# Control: branches whose callees are already paired on both sides; answers are written only when the rule agrees with at
# least 95% of them (and at least 30 are tried).
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

DRY = '--dry' in sys.argv
LIBRARY_START = 0x009dc000
HELPERS = ('cRZAutoRefCount::', 'cRZSysServPtr::', 'cSCPropertyHelp::', 'SCLuaTableRef::', 'SC4Percentage::', 'cRZString::',
           'std::', 'cS3DVector', 'SC4Rect')

ledger = {}
for c in W.rows(W.LEDGER):
    c = list(c)
    if len(c) > 7 and c[7] == 'win_msgcase.py':
        c[4], c[5] = 'open', ''
    ledger[c[0]] = c
defs, def_count = {}, collections.Counter()
port_of_win, win_of_port = {}, collections.defaultdict(set)
for f, line, name, win in W.port_defs():
    defs.setdefault(name, (f, line))
    def_count[name] += 1
    if win:
        port_of_win.setdefault(win, name)
        win_of_port[name].add(win)
for a, c in ledger.items():
    if len(c) > 5 and c[4] == 'wired' and c[5] and ' ' in c[5]:
        name = c[5].split(' ', 1)[1]
        port_of_win.setdefault(a, name)
        win_of_port[name].add(a)

# the port's named constants
consts = {}
for dirpath, _, files in os.walk(os.path.join(W.ROOT, 'native', 'src')):
    for fn in files:
        if fn.endswith(('.h', '.cpp')):
            text = open(os.path.join(dirpath, fn), encoding='utf-8', errors='replace').read()
            for m in re.finditer(r'\b(k[A-Za-z0-9_]+)\s*=\s*(0x[0-9a-fA-F]+)u?\b', text):
                consts.setdefault(m.group(1), int(m.group(2), 16))

src_cache = {}


def port_body(name):
    f, line = defs[name]
    if f not in src_cache:
        src_cache[f] = open(os.path.join(W.ROOT, f), encoding='utf-8', errors='replace').read().split('\n')
    lines = src_cache[f]
    out, depth, started = [], 0, False
    for k in range(line - 1, min(len(lines), line + 600)):
        t = lines[k]
        out.append(t)
        depth += t.count('{') - t.count('}')
        if '{' in t:
            started = True
        if started and depth <= 0:
            break
    text = '\n'.join(out)
    text = re.sub(r'//[^\n]*', '', text)
    return text


ID_W = re.compile(r'[=!]= (0x[0-9a-f]{7,8})\b')
CALL_W = re.compile(r'FUN_([0-9a-f]{8})\(')


def win_branches(addr):
    path = os.path.join(W.WX, addr + '.c')
    if not os.path.exists(path):
        return {}
    text = open(path, encoding='utf-8', errors='replace').read()
    marks = [(m.start(), int(m.group(1), 16)) for m in ID_W.finditer(text)]
    out = {}
    for i, (pos, mid) in enumerate(marks):
        end = marks[i + 1][0] if i + 1 < len(marks) else len(text)
        calls = [c for c in CALL_W.findall(text[pos:end])]
        out.setdefault(mid, calls)
    return out


ID_P = re.compile(r'(?:case\s+|[=!]=\s*)(0x[0-9a-fA-F]+u?|k[A-Za-z0-9_]+)\b')
CALL_P = re.compile(r'(?:\b|::|\.|->)([A-Z][A-Za-z0-9_]*)\s*\(')


def port_branches(name):
    text = port_body(name)
    cls = name.rsplit('::', 1)[0] if '::' in name else ''
    marks = []
    for m in ID_P.finditer(text):
        tok = m.group(1)
        v = int(tok.rstrip('u'), 16) if tok.startswith('0x') else consts.get(tok)
        if v is not None and v > 0xffff:
            marks.append((m.start(), v))
    out = {}
    for i, (pos, mid) in enumerate(marks):
        end = marks[i + 1][0] if i + 1 < len(marks) else len(text)
        names = []
        for meth in CALL_P.findall(text[pos:end]):
            full = '%s::%s' % (cls, meth) if cls else meth
            if full in defs:
                names.append(full)
        out.setdefault(mid, names)
    return out


def w_candidate(a):
    c = ledger.get(a)
    return bool(c) and len(c) > 4 and c[4] == 'open' and int(a, 16) < LIBRARY_START


def p_candidate(n):
    return def_count[n] == 1 and not n.startswith(HELPERS) and not win_of_port.get(n)


PLUMBING = {'QueryInterface', 'AddRef', 'Release', 'RefCount'}


def short(n):
    return n.rsplit('::', 1)[-1]


props, ok, bad = collections.defaultdict(set), 0, 0
for w, p in list(port_of_win.items()):
    if p not in defs:
        continue
    wb = win_branches(w)
    if len(wb) < 2:
        continue
    pb = port_branches(p)
    me = short(p)

    def keep_w(c):   # drop COM plumbing and the base class's version of this same method
        n = port_of_win.get(c)
        return not (n and (short(n) in PLUMBING or short(n) == me))
    for mid, wcalls in wb.items():
        if mid not in pb:
            continue
        wcalls = [c for c in wcalls if keep_w(c)]
        pcalls = [n for n in pb[mid] if short(n) not in PLUMBING and short(n) != me]
        wo = sorted({c for c in wcalls if w_candidate(c)})
        po = sorted({n for n in pcalls if p_candidate(n)})
        if len(wo) == 1 and len(po) == 1:
            props[wo[0]].add((po[0], w, p, mid))
        # control: a branch with exactly one paired Windows callee and the matching port callee present
        wp = [c for c in set(wcalls) if c in port_of_win and port_of_win[c] in pcalls]
        wpaired = [c for c in set(wcalls) if c in port_of_win]
        pnames = set(pcalls)
        if len(set(wcalls)) == 1 and len(wpaired) == 1 and len(pnames) == 1:
            if port_of_win[wpaired[0]] in pnames:
                ok += 1
            else:
                bad += 1

claims = collections.Counter(next(iter({x[0] for x in s})) for s in props.values() if len({x[0] for x in s}) == 1)
answers = []
with open(os.path.join(W.N, 'win-msgcase.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tport function\tvia (message: windows caller -> port caller)\n')
    for wc, s in sorted(props.items()):
        targets = {x[0] for x in s}
        via = '; '.join('%08x: %s -> %s' % (mid, w, p) for _, w, p, mid in sorted(s))[:300]
        fh.write('%s\t%s\t%s\n' % (wc, ' | '.join(sorted(targets)), via))
        if len(targets) == 1 and claims[next(iter(targets))] == 1:
            pc = next(iter(targets))
            f, line = defs[pc]
            answers.append(dict(address=wc, answer='wired', port='%s:%d %s' % (f, line, pc),
                                evidence='the one open call in the message %s branch, where the port calls %s' % (via, pc)))
print('proposals %d (%d agree on one port function)' % (len(props), len(answers)))
print('control (single-call branches already paired on both sides): %d agree, %d disagree' % (ok, bad))
good = ok >= 30 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
if not good:
    W.write_answers('win_msgcase.py', [])
    print('control below 95%: no answers written')
    sys.exit(1)
W.write_answers('win_msgcase.py', answers)
print('answers written: %d' % len(answers))
