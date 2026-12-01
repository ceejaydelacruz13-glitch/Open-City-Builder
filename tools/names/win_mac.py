#!/usr/bin/env python3
# Phase 6l: open Windows functions named with the Mac build's symbols as SUGGESTIONS, each one verified on the GOG build.
# (USER 2026-12-01: "if it's just names we're talking about it wouldn't hurt to use them and verify that")
# Suggestion: the Mac binaries keep their symbols (the Intel build's tables; the PowerPC build, macppc/ppc.tsv) (re/names/mac/funcs.tsv, its calls in order in feat.tsv, kind c). For every
# Windows function paired with a port function, the Mac function of the same name is lined up with it on the callees
# already paired; a gap holding as many open Windows callees as Mac callees whose names nothing is paired with (1..3,
# paired in order) suggests those names. Every caller suggesting something for a Windows function must agree. Also: the
# unmatched Mac function holding most of an open Windows function's rare constants and strings (2 or more, both builds
# compile them to the same words; a clear margin over the next).
# Verification, Windows (GOG) build and port only: the suggested name must be a port definition not yet paired; size and
# `ret N` must agree; an owner the structure pass knows must be the name's class; and the GOG code must show positive
# evidence for that port function of its own: shared paired callees, the virtual calls in order, values, globals or code
# shape (winport). A suggestion without it stays unverified (listed, not answered).
#   python3 -I tools/names/win_mac.py [--dry]   suggestions -> re/names/win-mac.tsv; verified ones through write_answers;
#                                               unverified ones only as a role (a hint for reading, never an answer)
# Controls: (1) suggestions: each paired callee hidden in turn, the suggestion must name its own port function;
# (2) verification: for each right control suggestion, a wrong port function of the same class with the same `ret N` is
# planted in its place and must be refused. Written only when (wrong suggestion rate) x (rate verification lets a wrong
# one through) leaves 95% or more right (>= 50 tried each).
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import winport  # noqa: E402

DRY = '--dry' in sys.argv
TOOL = 'win_mac.py'
MAC = os.path.join(W.N, 'mac')
S = winport.State(TOOL)
VS, CT, GL, SH = winport.VSlots(S), winport.Content(S), winport.Globals(S), winport.Shapes()
NS = ('sc4::', 'native::', 'gz::', 'html::', 's3d::', 'lua5::', 'nSCRes::', 'SL::')


def plain(n):
    n = W.plain(n.replace('non-virtual thunk to ', ''))
    n = re.sub(r'<[^<>]*>', '', re.sub(r'<[^<>]*>', '', n))
    for ns in NS:
        n = n.replace(ns, '')
    return n


mname = {}
for c in W.rows(os.path.join(MAC, 'funcs.tsv'), skip=0):
    if len(c) >= 3:
        mname[c[0]] = plain(c[2])
by_name = collections.defaultdict(list)
for a, n in mname.items():
    by_name[n].append(a)
mseq = collections.defaultdict(list)
for c in W.rows(os.path.join(MAC, 'feat.tsv'), skip=0):
    if len(c) >= 3 and c[1] == 'c' and c[2] in mname:
        n = mname[c[2]]
        if n not in mseq[c[0]]:
            mseq[c[0]].append(n)


mvals = collections.defaultdict(set)      # Mac function -> its constants (hex words) and strings
for c in W.rows(os.path.join(MAC, 'feat.tsv'), skip=0):
    if len(c) >= 3 and c[1] in ('k', 's') and c[0] in mname:
        mvals[c[0]].add((c[1], c[2] if c[1] == 's' else c[2].lower().zfill(8)))
mdf = collections.Counter(x for v in mvals.values() for x in v)
_wraw = {}


def wraw(w):
    """the Windows function's 32-bit constants (as hex words, from the decompile) and strings, in the Mac file's form"""
    if w not in _wraw:
        t = W.decompile(w)
        v = {('k', '%08x' % (int(x, 16) & 0xffffffff)) for x in re.findall(r'0x([0-9a-f]{5,8})\b', t)}
        v |= {('s', x) for x in W.strings().get(w, [])}
        _wraw[w] = {x for x in v if x in mdf and mdf[x] <= 20}
    return _wraw[w]


def suggest_values(pw):
    """open Windows function -> the unmatched Mac name holding most of its rare constants / strings (2+, clear margin)"""
    import math
    taken_names = set(pw.values())
    holders = collections.defaultdict(set)
    for a, v in mvals.items():
        for x in v:
            if mdf[x] <= 20:
                holders[x].add(a)
    out = {}
    for w in S.ledger:
        if not S.is_open(w) or int(w, 16) >= winport.LIBRARY_START:
            continue
        v = wraw(w)
        if len(v) < 2:
            continue
        sc = collections.Counter()
        for x in v:
            for a in holders[x]:
                sc[a] += math.log(len(mvals) / mdf[x])
        best = sc.most_common(2)
        if not best:
            continue
        a, s1 = best[0]
        s2 = best[1][1] if len(best) > 1 else 0
        n = mname[a]
        shared = sum(1 for x in v if x in mvals[a])
        if shared >= 2 and s1 >= 2 * s2 + 3 and n not in taken_names and len(by_name[n]) == 1:
            out[w] = n
    return out


# a second named build: the 2004 PowerPC Mac Deluxe (re/names/macppc/ppc.tsv: F address name / C caller callee, from
# llvm-objdump of its __text and __coalesced_text). Its compiler inlined other things, so it keeps some helpers separate.
ppc_name, ppc_by_name, ppc_seq = {}, collections.defaultdict(list), collections.defaultdict(list)
PPC = os.path.join(W.N, 'macppc', 'ppc.tsv')
if os.path.exists(PPC):
    for c in W.rows(PPC, skip=0):
        if c[0] == 'F' and len(c) >= 3:
            ppc_name[c[1]] = plain(c[2])
    for c in W.rows(PPC, skip=0):
        if c[0] == 'C' and c[2] in ppc_name:
            n = ppc_name[c[2]]
            if n not in ppc_seq[c[1]]:
                ppc_seq[c[1]].append(n)
    for a, n in ppc_name.items():
        ppc_by_name[n].append(a)
SOURCES = [(by_name, mseq), (ppc_by_name, ppc_seq)]


def evidence(w, y, pw):
    s, kinds = 0.0, []
    wc = {pw[x] for x in S.wseq.get(w, ()) if x in pw}
    sh = len(wc & set(S.pseq.get(y, ())))
    if sh:
        s += 3 * sh
        kinds.append('callees %d' % sh)
    for name, obj, div in (('vcalls', VS, 4), ('values', CT, 3), ('globals', GL, 3)):
        v = obj.score(w, y)
        if v and v > 0:
            s += min(6.0, v / div)
            kinds.append(name)
    h = SH.score(w, y)
    if h and h >= 1.5:
        s += h
        kinds.append('shape')
    return s, kinds


def verify(w, y, pw, taken):
    if y not in S.loc or S.def_count[y] != 1 or y in taken or S.win_of_port.get(y):
        return None, 'no free port definition'
    if not S.fits(w, y):
        return None, 'size / ret disagree'
    o = S.owner(w)
    if o and W.class_of(y) and o != W.class_of(y):
        return None, 'owner %s' % o
    s, kinds = evidence(w, y, pw)
    if s <= 0:
        return None, 'no GOG evidence'
    return s, ', '.join(kinds)


def suggest(pw, hidden_w=None, hidden_n=None, only=None):
    out = collections.defaultdict(set)
    for src_by_name, src_seq in SOURCES:
        for x, s in suggest_one(pw, src_by_name, src_seq, hidden_w, hidden_n, only).items():
            out[x] |= s
    return {x: next(iter(s)) for x, s in out.items() if len(s) == 1}


def suggest_one(pw, by_name, mseq, hidden_w=None, hidden_n=None, only=None):
    taken_names = set(pw.values())
    out = collections.defaultdict(set)
    for w, p in pw.items():
        ms = by_name.get(p, [])
        if len(ms) != 1:
            continue
        mq, wq = mseq.get(ms[0], []), S.wseq.get(w, [])
        if not mq or not wq:
            continue
        if only is not None and only not in wq:
            continue
        anchors = []
        for i, x in enumerate(wq):
            if x != hidden_w and x in pw and pw[x] in mq:
                j = mq.index(pw[x])
                if not anchors or j > anchors[-1][1]:
                    anchors.append((i, j))
        bounds = [(-1, -1)] + anchors + [(len(wq), len(mq))]
        for (i0, j0), (i1, j1) in zip(bounds, bounds[1:]):
            if any(x != hidden_w and x in pw for x in wq[i0 + 1:i1]):
                continue
            wo = [x for x in wq[i0 + 1:i1] if x == hidden_w or (S.is_open(x) and int(x, 16) < winport.LIBRARY_START)]
            mo = [n for n in mq[j0 + 1:j1] if n == hidden_n or (n not in taken_names and len(by_name[n]) == 1)]
            if 1 <= len(wo) == len(mo) <= 3:
                for x, n in zip(wo, mo):
                    out[x].add(n)
    return out


pw0 = dict(S.port_of_win)
taken0 = set(pw0.values())
ok = bad = tried = 0
vtried = vrefused = 0
byclass = collections.defaultdict(list)
for y in S.loc:
    if S.def_count[y] == 1 and '::' in y and not S.win_of_port.get(y) and y not in taken0:
        byclass[W.class_of(y)].append(y)
for wc, pc in list(pw0.items()):
    if int(wc, 16) >= winport.LIBRARY_START or S.def_count[pc] != 1 or hash(wc) % 2:
        continue
    pw = {a: b for a, b in pw0.items() if a != wc}
    got = suggest(pw, hidden_w=wc, hidden_n=pc, only=wc)
    if wc not in got:
        continue
    tried += 1
    if got[wc] == pc:
        ok += 1
        wrong = [y for y in byclass.get(W.class_of(pc), ()) if S.pops.get(wc) is None or S.port_arg_bytes(y) == S.pops.get(wc)]
        if wrong:
            vtried += 1
            s, _ = verify(wc, wrong[hash(wc) % len(wrong)], pw, set(pw.values()))
            if s is None:
                vrefused += 1
    else:
        bad += 1

props = suggest(pw0)
for w, n in suggest_values(pw0).items():
    props.setdefault(w, n)
answers, rows = [], []
for w, n in sorted(props.items()):
    if w in pw0 or not S.is_open(w):
        continue
    s, why = verify(w, n, pw0, taken0)
    rows.append((w, n, 'verified' if s else 'unverified', why))
    if s:
        answers.append(dict(address=w, answer='wired', port=S.defs[n],
                            evidence='Mac symbol suggested (aligned callees); GOG evidence: %s' % why))
claims = collections.Counter(a['port'] for a in answers)
answers = [a for a in answers if claims[a['port']] == 1]
hints = [dict(address=w, answer='', role='Mac builds suggest %s (unverified: %s)' % (n, why))
         for w, n, state, why in rows if state != 'verified']
with open(os.path.join(W.N, 'win-mac.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tsuggested name\tstate\tGOG evidence or reason\n')
    for r in rows:
        fh.write('\t'.join(r) + '\n')
print('suggestions %d; verified %d (%d written); unverified %d' % (len(rows), sum(r[2] == 'verified' for r in rows),
                                                                  len(answers), sum(r[2] != 'verified' for r in rows)))
print('unverified reasons: %s' % collections.Counter(r[3].split(' ')[0] if r[2] != 'verified' else '' for r in rows).most_common(5))
print('control 1 (suggestions, half the paired callees hidden in turn): %d tried, %d right, %d wrong' % (tried, ok, bad))
print('control 2 (verification of a planted wrong function of the same class): %d tried, %d refused' % (vtried, vrefused))
# a written answer is wrong only when the suggestion is wrong AND the verification lets it through
wrong_rate = bad / max(1, ok + bad)
accept_rate = 1 - vrefused / max(1, vtried)
print('estimated precision of verified answers: %.1f%%' % (100 * (1 - wrong_rate * accept_rate)))
good = ok + bad >= 50 and vtried >= 50 and (1 - wrong_rate * accept_rate) >= 0.95
if DRY:
    sys.exit(0)
W.write_answers(TOOL, (answers if good else []) + hints)
print('written' if good else 'a control is under its bar: nothing written')
