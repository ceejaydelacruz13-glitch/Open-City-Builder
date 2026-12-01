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
# Templates: a template name may be suggested though another instantiation is paired; it is then `covered` by the port's
# template, verified when the Windows function's machine-code shape equals that paired instantiation's (distance <= 0.6).
# A class-table suggestion (control 3: 177 right / 0 wrong) needs only the structural checks: a free port definition,
# size and `ret N`, the owner.
# Standard library: a suggested std:: / __gnu_cxx:: member whose Windows body holds no string and no game ID is
# `replaced` (the port uses its own C++ library).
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


TEMPLATES = set()      # plain names whose Mac originals are template members (Class<T>::Method, Function<T>)


def note_template(raw, n):
    head = raw.split('(')[0]
    if '<' in head:
        TEMPLATES.add(n)


mname = {}
for c in W.rows(os.path.join(MAC, 'funcs.tsv'), skip=0):
    if len(c) >= 3:
        mname[c[0]] = plain(c[2])
        note_template(c[2], mname[c[0]])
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
            note_template(c[2], ppc_name[c[1]])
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
            mo = [n for n in mq[j0 + 1:j1] if n == hidden_n or (n not in taken_names and len(by_name[n]) == 1)
                  or n in TEMPLATES]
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

STD = ('std::', '__gnu_cxx::', '_STL::', 'bool __gnu_cxx::', 'bool std::')
# class tables: each Windows table lined up with the Mac table (re/names/mac/vtables.tsv: table, class, part, index, slot,
# function, name) sharing the most paired method names in order; open slots between two shared names take the Mac
# names in the same gap (equal counts, up to 3). When the structure pass gives the table's class, the Mac table of that
# class is taken directly and one shared name is enough to anchor.
mvt = collections.defaultdict(list)
for c in W.rows(os.path.join(MAC, 'vtables.tsv'), skip=0):
    if len(c) >= 7 and c[2] == '0':
        mvt[c[0]].append((int(c[3]), plain(c[6])))
mvt = {t: [n for _, n in sorted(v)] for t, v in mvt.items()}
mvt_class = collections.defaultdict(list)
TEMPLATE_CLASSES = set()
for c in W.rows(os.path.join(MAC, 'vtables.tsv'), skip=0):
    if len(c) >= 7 and c[2] == '0' and c[0] not in mvt_class[plain(c[1])]:
        mvt_class[plain(c[1])].append(c[0])
        if '<' in c[1]:
            TEMPLATE_CLASSES.add(plain(c[1]))
import win_owner  # noqa: E402
TCLASS = {t: plain(k) for t, k in win_owner.table_classes()[0].items()} if isinstance(win_owner.table_classes(), tuple) \
    else {t: plain(k) for t, k in win_owner.table_classes().items()}
mvt_by_name = collections.defaultdict(set)
for t, names in mvt.items():
    for n in set(names):
        mvt_by_name[n].add(t)
WT = W.tables()


def suggest_tables(pw, hidden=None):
    taken_names = set(pw.values())
    out = collections.defaultdict(set)
    for t, slots in WT.items():
        wn = [pw.get(a) if a != hidden else None for a in slots]
        known = [n for n in wn if n]
        if len(known) < (1 if TCLASS.get(t) else 3):
            continue
        cand = collections.Counter(v for n in set(known) for v in mvt_by_name.get(n, ()))
        k = TCLASS.get(t)
        same = [v for v in mvt_class.get(k, ()) if cand.get(v)] if k else []
        if len(same) == 1:
            mn = mvt[same[0]]             # the Mac table of the class the structure pass gives this table
        else:
            best = cand.most_common(2)
            if not best or best[0][1] < 3 or (len(best) > 1 and best[1][1] == best[0][1] and
                                              mvt[best[0][0]] != mvt[best[1][0]]):
                continue
            mn = mvt[best[0][0]]
        anchors = []
        for i, n in enumerate(wn):
            if n and n in mn:
                j = mn.index(n)
                if not anchors or j > anchors[-1][1]:
                    anchors.append((i, j))
        bounds = [(-1, -1)] + anchors + [(len(wn), len(mn))]
        for (i0, j0), (i1, j1) in zip(bounds, bounds[1:]):
            wo = [slots[i] for i in range(i0 + 1, i1)]
            mo = mn[j0 + 1:j1]
            if not wo or len(wo) != len(mo) or len(wo) > 3:
                continue
            if any(a in pw and a != hidden for a in wo):
                continue
            for a, n in zip(wo, mo):
                if a == hidden or (S.is_open(a) and n not in taken_names):
                    out[a].add(n)
    return {a: next(iter(v)) for a, v in out.items() if len(v) == 1}


def collapse(mn):
    """the Mac table as the Windows compiler lays it out: the destructor pair counts once; None when the table has
    overloads (MSVC groups and reverses them, which this does not model)"""
    out = []
    for n in mn:
        if out and n == out[-1] and n.rsplit('::', 1)[-1].startswith('~'):
            continue
        out.append(n)
    meths = [n.rsplit('::', 1)[-1] for n in out]
    return None if len(set(meths)) != len(meths) else out


def suggest_tables0(pw, hide_tables=()):
    """tables of a known class with no shared name: slot i = slot i of the collapsed Mac table, when the lengths agree"""
    out = {}
    taken_names = set(pw.values())
    for t, slots in WT.items():
        k = TCLASS.get(t)
        if not k:
            continue
        if t not in hide_tables and any(a in pw for a in slots):
            continue
        vs = [v for v in mvt_class.get(k, ())]
        lists = {tuple(collapse(mvt[v]) or ()) for v in vs}
        if len(lists) != 1:
            continue                      # one class, one layout (a template's tables per type all agree)
        mn = list(next(iter(lists)))
        if not mn or len(mn) != len(slots):
            continue
        for a, n in zip(slots, mn):
            if (t in hide_tables or S.is_open(a)) and (t in hide_tables or n not in taken_names):
                out.setdefault(a, set()).add(n)
    return {a: next(iter(v)) for a, v in out.items() if len(v) == 1}


GENERIC = {'QueryInterface', 'AddRef', 'Release', 'RemoveRef', 'RefCount', 'GetGZCLSID', 'Init', 'Shutdown'}
coll_by_len = collections.defaultdict(list)
for v, names in mvt.items():
    c = collapse(names)
    if c:
        coll_by_len[len(c)].append((v, c))


def suggest_tables_len(pw, hidden=frozenset()):
    """any table: the one Mac table of the same collapsed length whose methods agree with every paired slot (2+)"""
    out = {}
    taken_names = set(pw.values())
    for t, slots in WT.items():
        if len(slots) < 6:
            continue
        known = [(i, pw[a].rsplit('::', 1)[-1]) for i, a in enumerate(slots) if a in pw and a not in hidden]
        specific = [m for _, m in known if m not in GENERIC and not m.startswith('~')]
        if len(specific) < 2:
            continue                      # COM housekeeping agrees with almost any table
        fit = [c for v, c in coll_by_len.get(len(slots), ()) if all(c[i].rsplit('::', 1)[-1] == m for i, m in known)]
        if len({tuple(c) for c in fit}) != 1:
            continue
        c = fit[0]
        for i, a in enumerate(slots):
            if (a in hidden or (S.is_open(a) and a not in pw)) and (a in hidden or c[i] not in taken_names):
                out.setdefault(a, set()).add(c[i])
    return {a: next(iter(v)) for a, v in out.items() if len(v) == 1}


l_ok = l_bad = 0
for t, slots in list(WT.items()):
    pairedslots = [a for a in slots if a in pw0]
    if len(pairedslots) < 4:
        continue
    hide = frozenset(pairedslots[1::2])
    got = suggest_tables_len({a: b for a, b in pw0.items() if a not in hide}, hidden=hide)
    for a in hide:
        if a in got:
            l_ok += got[a].rsplit('::', 1)[-1] == pw0[a].rsplit('::', 1)[-1]
            l_bad += got[a].rsplit('::', 1)[-1] != pw0[a].rsplit('::', 1)[-1]
print('control 5 (tables matched by length + agreeing paired slots, half the paired slots hidden): %d right, %d wrong' % (l_ok, l_bad))
L_GOOD = l_ok >= 50 and l_ok * 100 >= 95 * (l_ok + l_bad)

z_ok = z_bad = 0
for t, slots in WT.items():
    k = TCLASS.get(t)
    if not k or sum(1 for a in slots if a in pw0) < 3:
        continue
    got = suggest_tables0({a: b for a, b in pw0.items() if a not in slots}, hide_tables={t})
    for a in slots:
        if a in pw0 and a in got and W.class_of(pw0[a]) == k:
            z_ok += got[a].rsplit('::', 1)[-1] == pw0[a].rsplit('::', 1)[-1]
            z_bad += got[a].rsplit('::', 1)[-1] != pw0[a].rsplit('::', 1)[-1]
print('control 4 (class tables aligned by index alone, all paired slots hidden): %d right, %d wrong' % (z_ok, z_bad))
Z_GOOD = z_ok >= 50 and z_ok * 100 >= 95 * (z_ok + z_bad)

vt_ok = vt_bad = 0
for t, slots in list(WT.items())[::3]:
    for a in slots:
        if a in pw0 and S.def_count.get(pw0[a]) == 1 and hash(a) % 4 == 0:
            got = suggest_tables({k: v for k, v in pw0.items() if k != a}, hidden=a).get(a)
            if got:
                vt_ok += got == pw0[a]
                vt_bad += got != pw0[a]
            break
print('control 3 (class-table suggestions, a paired slot hidden): %d right, %d wrong' % (vt_ok, vt_bad))

win_of_name = collections.defaultdict(list)
for a, n in pw0.items():
    win_of_name[n].append(a)


def template_copy(w, n):
    """a Windows function already paired with template n whose machine-code shape equals W's (another instantiation)"""
    a = SH.win.get(w)
    if not a or a[0] < 12:
        return None
    for x in win_of_name.get(n, ()):
        b = SH.win.get(x)
        if b and sum(abs(SH.log1p(p) - SH.log1p(q)) for p, q in zip(a, b)) <= 0.6:
            return x
    return None


props = suggest(pw0)
from_tables = set()
if L_GOOD:
    for a, n in suggest_tables_len(pw0).items():
        if a not in props:
            props[a] = n
            from_tables.add(a)
tmpl_slots = {}
if Z_GOOD:
    for a, n in suggest_tables0(pw0).items():
        if a in props:
            continue
        if W.class_of(n) in TEMPLATE_CLASSES:
            tmpl_slots[a] = n             # one port template for every instantiation: covered, not wired
        else:
            props[a] = n
            from_tables.add(a)
for a, n in suggest_tables(pw0).items():
    if a not in props:
        props[a] = n
        from_tables.add(a)
for w, n in suggest_values(pw0).items():
    props.setdefault(w, n)
answers, rows = [], []
for w, n in sorted(props.items()):
    if w in pw0 or not S.is_open(w):
        continue
    if n in TEMPLATES and n in S.loc and win_of_name.get(n):
        twin = template_copy(w, n)
        if twin:
            rows.append((w, n, 'verified', 'template copy of %s' % twin))
            answers.append(dict(address=w, answer='covered', port='',
                                evidence='Mac symbol suggested the template %s; the same machine-code shape as %s, already paired with it: another instantiation of %s'
                                         % (n, twin, S.defs[n])))
            continue
    if n.startswith(STD) and not W.strings().get(w) and not CT.wvals(w) and S.sizes.get(w, 0) < 800:
        rows.append((w, n, 'verified', 'standard library'))
        answers.append(dict(address=w, answer='replaced', port='',
                            evidence='Mac symbol suggested %s; no strings or game IDs in it: the port uses its own C++ standard library'
                                     % n[:120]))
        continue
    s, why = verify(w, n, pw0, taken0)
    if s is None and why == 'no GOG evidence' and w in from_tables:
        s, why = 1.0, 'the slot of the matching class table (structural checks passed)'
    rows.append((w, n, 'verified' if s else 'unverified', why))
    if s:
        answers.append(dict(address=w, answer='wired', port=S.defs[n],
                            evidence='Mac symbol suggested (aligned callees); GOG evidence: %s' % why))
for a, n in sorted(tmpl_slots.items()):
    if not S.is_open(a) or not S.fits(a, n) if n in S.loc else not S.is_open(a):
        continue
    rows.append((a, n, 'verified', 'template class table slot'))
    answers.append(dict(address=a, answer='covered', port='',
                        evidence='slot of a class table of the template %s, aligned by index with the Mac tables of that class (control 4): %s, one port template for every instantiation (%s)'
                                 % (W.class_of(n), n, S.defs.get(n, 'defined in a header'))))
claims = collections.Counter(a['port'] for a in answers if a['port'])
answers = [a for a in answers if not a['port'] or claims[a['port']] == 1]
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
