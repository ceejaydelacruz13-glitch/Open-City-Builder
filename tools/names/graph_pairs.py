#!/usr/bin/env python3
# Phase 6k step 6: pairs for functions no class table reaches, from the call graph around the pairs the map has.
# For a reference function that is not paired, the candidates are the unnamed Windows functions that a Windows partner
# of one of its paired callers calls, and those that call a Windows partner of one of its paired callees. A candidate
# is scored on what both builds of one source keep:
#   callers   paired callers on both sides (the same function calls both)
#   callees   paired callees on both sides
#   keys      rare strings / 32-bit IDs / returned constants both use (obfeat's s, k, r)
#   args      the argument bytes the Windows function pops (`ret N`) against the reference signature (a mismatch
#             rejects the candidate; unknown when the function is cdecl or takes a class by value)
#   size      instruction counts within 4x of each other (else rejected)
# A pair is taken when each is the other's best, the score is at least MIN and the runner-up on either side is at most
# half of it, and at least two different kinds of evidence support it. Rounds repeat, new pairs feeding the next.
#   python3 -I tools/names/graph_pairs.py --holdout N    forgets every Nth pair of the map first and scores what the
#                                                        pass says about them (right / wrong / not found)
#   python3 -I tools/names/graph_pairs.py [--dry]        adds the pairs to re/names/additions.tsv (method P)
# Only the reference build's names and call graph are used, to find the Windows function; nothing is read from its code.
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ledger as L  # noqa: E402

N, ROOT = L.N, L.ROOT
ADDITIONS = os.path.join(N, 'additions.tsv')
DEEP = os.path.join(ROOT, 'scratch/downloads/sc4-research-win/artifacts/code/SimCity4-deep')
MIN = float(os.environ.get('GRAPH_MIN', '2'))
SOLE = float(os.environ.get('GRAPH_SOLE', '1.5'))  # 0 turns the sole-candidate rule off
SKIP_MAC = re.compile(r'^(std::|__gnu_cxx::|operator |cRZAutoRefCount<|__)')


def load_feat(path):
    calls, callers, keys, size = collections.defaultdict(set), collections.defaultdict(set), collections.defaultdict(set), {}
    for line in open(path, encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) < 3:
            continue
        a = int(c[0], 16)
        if c[1] == 'c':
            b = int(c[2], 16)
            calls[a].add(b)
            callers[b].add(a)
        elif c[1] in 'ksr':
            keys[a].add((c[1], c[2]))
        elif c[1] == 'n':
            size[a] = int(c[2])
    return calls, callers, keys, size


def ret_bytes():
    """Windows function -> the bytes its `ret N` pops (0 for a plain ret; absent when it has both kinds or none)"""
    starts = sorted(int(a, 16) for a in L.function_starts())
    ends = {a: a + max(1, L.function_starts()['%08x' % a]) for a in starts}
    import bisect
    out = collections.defaultdict(set)
    for line in open(os.path.join(DEEP, 'instructions.asm'), encoding='utf-8', errors='replace'):
        if '\tRET' not in line:
            continue
        c = line.rstrip('\n').split('\t')
        a = int(c[0], 16)
        i = bisect.bisect_right(starts, a) - 1
        if i < 0 or a >= ends[starts[i]]:
            continue
        m = re.match(r'RET(?: 0x([0-9a-fA-F]+))?$', c[-1].strip())
        if m:
            out[starts[i]].add(int(m.group(1), 16) if m.group(1) else 0)
    return {a: next(iter(v)) for a, v in out.items() if len(v) == 1}


BYVAL = re.compile(r'^(?:const )?(?:c[A-Z]\w*|t[A-Z]\w*|SC4\w+|std::\w+)(?:<.*>)?$')


def expected_bytes(sig):
    """the argument bytes a thiscall / stdcall function of this reference signature pops; None when not knowable"""
    m = re.search(r'\((.*)\)', sig, re.S)
    if not m:
        return None
    p = m.group(1).strip()
    if p in ('', 'void'):
        return 0
    depth, cur, parts = 0, '', []
    for ch in p:
        if ch in '<(':
            depth += 1
        elif ch in '>)':
            depth -= 1
        if ch == ',' and depth == 0:
            parts.append(cur.strip())
            cur = ''
        else:
            cur += ch
    parts.append(cur.strip())
    n = 0
    for t in parts:
        if t == '...':
            return None
        if t.endswith(('*', '&')) or '(*)' in t:
            n += 4
        elif t in ('double', 'long long', 'unsigned long long'):
            n += 8
        elif BYVAL.match(t):
            return None  # a class by value: its size is not in the signature
        else:
            n += 4
    return n


def inlined(mname, mcalls, mcallers, msize, wcalls, w2m, m2w, lib, starts, score, dry):
    """step 7: an open definition whose reference function is not virtual, whose reference callers are all paired, and
    whose Windows callers call no unnamed function that could be it (size and argument bytes): the Windows compiler
    inlined it there. The Windows callers are the answer; compare.py reads the body with them."""
    TOOL = 'graph_pairs.py --inlined'
    virt = set()
    for line in open(os.path.join(N, 'mac', 'vtables.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 6:
            virt.add(int(c[5], 16))
    by_plain = collections.defaultdict(list)
    canon = lambda t: re.sub(r'\s+', ' ', re.sub(r'\blong\b', 'int', re.sub(r'\bunsigned long\b', 'unsigned int', t))).strip()  # noqa: E731
    by_canon = {}
    for a, n in mname.items():
        by_plain[L.plain(n.partition('(')[0])].append(a)
        by_canon.setdefault(canon(n), a)
    answers = collections.OrderedDict((k, a) for k, a in L.load_answers().items() if a['tool'] != TOOL)
    ledger, _ = L.build(answers=answers, quiet=True)
    ref = L.refnames()
    out = collections.Counter()
    for r in ledger:
        if r['answer'] != 'open':
            continue
        sym = ref.get((r['file'], r['name'], r['ord']))
        ms = [by_canon[canon(sym)]] if sym and canon(sym) in by_canon else by_plain.get(L.plain(r['name']), [])
        ms = [m for m in ms if m not in m2w]
        if len(ms) != 1:
            continue
        m = ms[0]
        if m in virt:
            continue
        cs = mcallers.get(m, set())
        if 0 < msize.get(m, 99) <= 5 and r['file'].endswith(('.h', '.hpp', '.inl')) and all(c in m2w for c in cs) is False or \
                (0 < msize.get(m, 99) <= 5 and r['file'].endswith(('.h', '.hpp', '.inl')) and not cs):
            # a body of at most 5 instructions defined in the class: MSVC 7.1 /O2 expands these at every call
            L.put(answers, r, 'inlined', '', 'not virtual, %d instructions in the reference build, defined in the class: expanded at its call sites (by size; the callers are not all paired, so they are not listed)' % msize[m], TOOL)
            out['inlined (by size)'] += 1
            continue
        if not cs:
            out['no caller in the reference build'] += 1
            continue
        if any(c not in m2w for c in cs):
            out['a reference caller is not paired yet'] += 1
            continue
        ws = sorted({m2w[c] for c in cs})
        could = set()
        for w in ws:
            for y in wcalls.get(w, ()):
                if y in w2m or y in lib or y not in starts:
                    continue
                if score(m, y) is not None:
                    could.add(y)
        if could:
            out['a Windows caller calls an unnamed function that could be it'] += 1
            continue
        L.put(answers, r, 'inlined', ','.join('%08x' % w for w in ws[:8]),
              'not virtual; its %d reference caller%s all paired, and no Windows caller calls an unnamed function of fitting size and argument bytes: inlined into %s%s' % (
                  len(cs), '' if len(cs) == 1 else 's are', ', '.join(mname[w2m[w]].partition('(')[0] for w in ws[:3]), ', ...' if len(ws) > 3 else ''), TOOL)
        out['inlined'] += 1
    for k, v in sorted(out.items(), key=lambda kv: -kv[1]):
        print('%6d  %s' % (v, k))
    if not dry:
        L.save_answers(answers)
    return 0


def tables(mname, mcalls, mcallers, wcalls, wcallers, m2w, w2m, lib, starts, score, args):
    """step 5, classes with no paired table: a reference class and a Windows table pair when the functions of the one
    look like the functions of the other. Every unpaired virtual function of the class is scored against the table's
    own functions (the score above: paired callers, paired callees, rare keys, argument bytes, size) and each takes
    its best partner once; functions the map already pairs count 3. A class and a table pair when each is the other's
    best by twice the runner-up, with at least 2 function pairs. The pairs go to re/names/class-seeds.tsv, where
    tools/names/run.sh (obname) aligns the slots, checks every `ret N` against its name and names them."""
    hold = '--tables-holdout' in args
    own_m = collections.defaultdict(set)     # reference class -> its own virtual functions
    part_len = collections.defaultdict(dict)
    by_name = {}
    for a, n in mname.items():
        by_name.setdefault(n, a)
    for line in open(os.path.join(N, 'mac', 'vtables.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) < 7:
            continue
        part_len[c[1]][int(c[2])] = part_len[c[1]].get(int(c[2]), 0) + 1
        n = re.sub(r'^(?:non-virtual |virtual )?thunk to ', '', c[6])
        if n.startswith(c[1] + '::') and n in by_name:
            own_m[c[1]].add(by_name[n])
    own_w = collections.defaultdict(set)
    wlen = collections.Counter()
    for line in open(os.path.join(ROOT, 'scratch/classes/slots.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) < 4:
            continue
        t = int(c[0], 16)
        wlen[t] += 1
        if c[3] in ('own', 'thunk'):
            fn = c[4].split(',')[0] if c[3] == 'thunk' and len(c) > 4 and c[4] not in ('', '-') else c[2]
            own_w[t].add(int(fn, 16))
    paired_t, paired_c = {}, collections.Counter()
    for fn in ('vtables.tsv', 'derived-tables.tsv'):
        p = os.path.join(N, fn)
        if not os.path.exists(p):
            continue
        for line in open(p, encoding='utf-8', errors='replace'):
            c = line.rstrip('\n').split('\t')
            if len(c) >= 2 and not line.startswith('#') and not (fn == 'vtables.tsv' and len(c) > 4 and c[4] == 'h'):
                paired_t[int(c[0], 16)] = c[1]
                paired_c[c[1]] += 1
    truth = dict(paired_t) if hold else {}
    if hold:  # forget what the tables themselves gave: the classes, and the names their slots carry
        slot_named = set()
        for line in open(os.path.join(N, 'locked.tsv'), encoding='utf-8', errors='replace'):
            c = line.rstrip('\n').split('\t')
            if len(c) >= 4 and c[2] in ('S', 's', 'V', 'D', 'c'):
                slot_named.add(int(c[0], 16))
        for w in slot_named:
            m = w2m.pop(w, None)
            if m is not None:
                m2w.pop(m, None)
        paired_t, paired_c = {}, collections.Counter()
    w_tables = collections.defaultdict(set)
    for t, fns in own_w.items():
        if t in paired_t:
            continue
        for w in fns:
            w_tables[w].add(t)
    sc = collections.defaultdict(lambda: collections.defaultdict(dict))   # class -> table -> {m: (score, w)}
    for cls, ms in own_m.items():
        if not hold and paired_c[cls] >= len(part_len[cls]):
            continue
        for m in ms:
            if m in m2w:
                for t in w_tables.get(m2w[m], ()):
                    sc[cls][t][m] = (3.0, m2w[m])
                continue
            cand = set()
            for x in mcallers.get(m, ()):
                if x in m2w:
                    cand |= {y for y in wcalls.get(m2w[x], ()) if y not in w2m}
            for x in mcalls.get(m, ()):
                if x in m2w:
                    cand |= {y for y in wcallers.get(m2w[x], ()) if y not in w2m}
            for w in cand:
                if w not in w_tables:
                    continue
                r = score(m, w)
                if r and r[0] >= 1.0 and len(r[1]) >= 2:
                    for t in w_tables[w]:
                        if r[0] > sc[cls][t].get(m, (0, 0))[0]:
                            sc[cls][t][m] = (r[0], w)
    best_c, best_t = {}, collections.defaultdict(list)
    for cls, ts in sc.items():
        tot = []
        for t, d in ts.items():
            lens = part_len[cls].values()
            if not any(0 <= n - wlen[t] <= 2 for n in lens) and not (len(part_len[cls]) > 1 and wlen[t] <= max(lens)):
                continue
            used, total, n = set(), 0.0, 0
            for m, (s, w) in sorted(d.items(), key=lambda kv: -kv[1][0]):
                if w in used:
                    continue
                used.add(w)
                total += s
                n += 1
            tot.append((total, n, t))
        tot.sort(reverse=True)
        if tot:
            best_c[cls] = tot
            for total, n, t in tot:
                best_t[t].append((total, cls))
    picks = []
    for cls, tot in best_c.items():
        total, n, t = tot[0]
        if n < 2 or total < 4 or (len(tot) > 1 and tot[1][0] > total / 2):
            continue
        back = sorted(best_t[t], reverse=True)
        if back[0][1] != cls or (len(back) > 1 and back[1][0] > total / 2):
            continue
        picks.append((t, cls, total, n))
    if hold:
        right = sum(1 for t, cls, _, _ in picks if truth.get(t) == cls)
        wrong = [(t, cls, total, n) for t, cls, total, n in picks if truth.get(t) not in (None, cls)]
        print('hold-out, classes and tables paired from their functions alone: %d right, %d wrong, %d on tables the map has no class for (%.1f%%)' % (
            right, len(wrong), len(picks) - right - len(wrong), 100.0 * right / max(1, right + len(wrong))))
        for t, cls, total, n in wrong[:20]:
            print('   0x%08x: picked %s (%.1f from %d functions); paired as %s' % (t, cls, total, n, truth[t]))
        return 0
    # a seed is a class's PRIMARY table (obname aligns the reference primary part with it; a secondary table seeded
    # as primary gets every slot name wrong): the pick moves to the primary table of the Windows class it is a part
    # of, and is dropped when that primary is already paired with another class
    primary = {}
    for line in open(os.path.join(ROOT, 'scratch/classes/classes.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3:
            for part in c[2].split(','):
                if ':' in part:
                    primary[int(part.split(':')[1], 16)] = int(c[0], 16)
    moved, seen = [], set()
    for t, cls, total, n in picks:
        pt = primary.get(t, t)
        if paired_t.get(pt, cls) != cls or pt in seen or (pt in paired_t and pt != t):
            continue
        seen.add(pt)
        moved.append((pt, cls, total, n, '' if pt == t else ' (found on its part 0x%x)' % t))
    picks = moved
    print('new class / table pairs: %d' % len(picks))
    seeds = os.path.join(N, 'class-seeds.tsv')
    have = {l.split('\t')[0].zfill(8) for l in open(seeds, encoding='utf-8') if not l.startswith('#')}
    refused = set()
    rp = os.path.join(N, 'seeds-refused.tsv')
    if os.path.exists(rp):
        refused = {(l.split('\t')[0].zfill(8), l.split('\t')[1]) for l in open(rp, encoding='utf-8') if l.count('\t') >= 1}
    for t, cls, total, n, note in sorted(picks):
        print('   %x\t%s\t%.1f from %d functions%s' % (t, cls, total, n, note))
    if '--dry' not in args:
        with open(seeds, 'a', encoding='utf-8') as f:
            for t, cls, total, n, note in sorted(picks):
                if '%08x' % t not in have and ('%08x' % t, cls) not in refused:
                    f.write('%x\t%s\tits functions look like the class\'s: score %.1f from %d function pairs%s (tools/names/graph_pairs.py --tables, s116)\n' % (t, cls, total, n, note))
    return 0


def main():
    args = sys.argv[1:]
    holdout = int(args[args.index('--holdout') + 1]) if '--holdout' in args else 0
    dry = '--dry' in args or holdout
    mcalls, mcallers, mkeys, msize = load_feat(os.path.join(N, 'mac', 'feat.tsv'))
    wcalls, wcallers, wkeys, wsize = load_feat(os.path.join(N, 'win', 'feat.tsv'))
    mname = {}
    for line in open(os.path.join(N, 'mac', 'funcs.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3:
            mname[int(c[0], 16)] = c[2]
    lib = set()
    for line in open(os.path.join(ROOT, 're/map/libraries.tsv'), encoding='utf-8', errors='replace'):
        lib.add(int(line.split('\t')[0], 16))
    m2w, w2m = {}, {}
    rows = []
    for line in open(os.path.join(N, 'functions.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 4 and c[3].strip('0') and 'thunk to ' not in c[1]:
            rows.append((int(c[0], 16), int(c[3], 16)))
    forgotten = {}
    for i, (w, m) in enumerate(rows):
        if holdout and i % holdout == 0 and m in mname:
            forgotten[m] = w
            continue
        if m not in m2w and w not in w2m:
            m2w[m] = w
            w2m[w] = m
    mkeyn = collections.Counter(k for ks in mkeys.values() for k in ks)
    wkeyn = collections.Counter(k for ks in wkeys.values() for k in ks)
    pops = ret_bytes()
    starts = {int(a, 16) for a in L.function_starts()}

    def score(m, w):
        """(score, kinds of evidence) for reference function m against Windows function w, or None when ruled out"""
        sm, sw = msize.get(m, 0), wsize.get(w, 0)
        if sm > 12 and sw > 12 and not (0.25 <= sm / sw <= 4.0):
            return None
        exp = expected_bytes(mname.get(m, ''))
        got = pops.get(w)
        kinds, s = set(), 0.0
        if exp is not None and got is not None:
            if got != exp and not (got == 0 and exp > 0 and '::' not in mname.get(m, '').split('(')[0]):
                return None  # a plain ret with arguments is cdecl: only free functions may be
            if got == exp and exp > 0:
                s += 0.5
                kinds.add('args')
        a = {m2w[x] for x in mcallers.get(m, ()) if x in m2w} & wcallers.get(w, set())
        if a:
            s += min(len(a), 3) * 1.5
            kinds.add('callers')
        mc = {m2w[x] for x in mcalls.get(m, ()) if x in m2w}
        wc = {x for x in wcalls.get(w, ()) if x in w2m}
        b = mc & wc
        if b:
            s += min(len(b), 4) * 1.0 - 0.25 * min(len(mc ^ wc), 4)
            kinds.add('callees')
        k = {x for x in mkeys.get(m, set()) & wkeys.get(w, set()) if mkeyn[x] <= 3 and wkeyn[x] <= 3}
        if k:
            s += min(len(k), 3) * 2.0
            kinds.add('keys')
        return s, kinds

    if '--tables' in args or '--tables-holdout' in args:
        return tables(mname, mcalls, mcallers, wcalls, wcallers, m2w, w2m, lib, starts, score, args)
    if '--recheck' in args:
        # every pair this pass added, scored again on the map as it is now (after pairs were withdrawn): one that no
        # longer has two kinds of evidence beside the argument bytes is withdrawn too, until nothing changes
        gone = {}
        while True:
            drop = []
            for line in open(ADDITIONS, encoding='utf-8'):
                c = line.rstrip('\n').split('\t')
                if len(c) < 5 or c[2] != 'P' or c[0].zfill(8) in gone:
                    continue
                w, m = int(c[0], 16), int(c[3], 16)
                if m2w.get(m) != w:
                    continue
                del m2w[m], w2m[w]
                r = score(m, w)
                if r is None or r[0] < MIN or len(r[1] - {'args'}) < 2:
                    drop.append((c[0].zfill(8), c[1]))
                else:
                    m2w[m], w2m[w] = w, m
            if not drop:
                break
            gone.update(drop)
        print('recheck: %d pairs no longer hold' % len(gone))
        if gone and '--dry' not in args:
            rows = [l for l in open(ADDITIONS, encoding='utf-8')]
            open(ADDITIONS, 'w', encoding='utf-8').writelines(l for l in rows if l.split('\t')[0].zfill(8) not in gone)
            for fn in ('locked.tsv', 'functions.tsv'):
                keep = [l for l in open(os.path.join(N, fn), encoding='latin-1')
                        if not (l.split('\t')[0].zfill(8) in gone and l.split('\t')[2:3] == ['P'])]
                open(os.path.join(N, fn), 'w', encoding='latin-1').writelines(keep)
            with open(os.path.join(N, 'pairs-withdrawn.tsv'), 'a', encoding='utf-8') as f:
                for w, n in sorted(gone.items()):
                    f.write('%s\t%s\tits evidence rested on a withdrawn pair (graph_pairs.py --recheck)\n' % (w, n))
        return 0
    if '--inlined' in args:
        return inlined(mname, mcalls, mcallers, msize, wcalls, w2m, m2w, lib, starts, score, '--dry' in args)
    found = {}
    for rnd in range(8):
        cand_m = collections.defaultdict(dict)
        cand_w = collections.defaultdict(dict)
        for m in mname:
            if m in m2w or SKIP_MAC.match(mname[m]) or 'thunk to ' in mname[m]:
                continue
            c = set()
            for x in mcallers.get(m, ()):
                if x in m2w:
                    c |= {y for y in wcalls.get(m2w[x], ()) if y not in w2m}
            for x in mcalls.get(m, ()):
                if x in m2w:
                    c |= {y for y in wcallers.get(m2w[x], ()) if y not in w2m}
            for w in c:
                if w in lib or w not in starts:
                    continue
                r = score(m, w)
                if r and r[0] > 0:
                    cand_m[m][w] = r
                    cand_w[w][m] = r
        new = 0
        for m, ws in cand_m.items():
            order = sorted(ws.items(), key=lambda kv: -kv[1][0])
            w, (s, kinds) = order[0]
            back = sorted(cand_w[w].items(), key=lambda kv: -kv[1][0])
            # the only candidate each way, with the argument bytes agreeing: one kind of evidence is enough
            # (the argument bytes plus ONE other kind was not enough: 0x00491230 passed that as OnMouseDownL and is
            # not; where Windows inlined the real partner, the only candidate left is some other callee)
            sole = SOLE and len(order) == 1 and len(back) == 1 and 'args' in kinds and len(kinds - {'args'}) >= 2 and s >= SOLE
            if not sole:
                if s < MIN or len(kinds - {'args'}) < 2 and not ('keys' in kinds and 'args' in kinds and s >= MIN + 1):
                    continue
                if len(order) > 1 and order[1][1][0] > s / 2:
                    continue
                if back[0][0] != m or (len(back) > 1 and back[1][1][0] > s / 2):
                    continue
            m2w[m] = w
            w2m[w] = m
            found[m] = (w, s, sorted(kinds))
            new += 1
        print('round %d: %d new pairs' % (rnd + 1, new), file=sys.stderr)
        if not new:
            break

    if holdout:
        right = wrong = 0
        bad = []
        for m, w in forgotten.items():
            if m in found:
                if found[m][0] == w:
                    right += 1
                else:
                    wrong += 1
                    bad.append('%s: map 0x%08x, pass 0x%08x (%.1f %s)' % (mname[m][:70], w, found[m][0], found[m][1], '+'.join(found[m][2])))
        print('hold-out 1/%d: %d forgotten, %d right, %d wrong, %d not found (%.2f%% precision); pairs outside the hold-out: %d' % (
            holdout, len(forgotten), right, wrong, len(forgotten) - right - wrong, 100.0 * right / max(1, right + wrong),
            len(found) - right - wrong))
        for b in bad[:30]:
            print('  ', b)
        return 0
    print('new pairs: %d' % len(found))
    if dry:
        for m, (w, s, kinds) in sorted(found.items(), key=lambda kv: -kv[1][1])[:40]:
            print('   0x%08x  %-70s %.1f %s' % (w, mname[m][:70], s, '+'.join(kinds)))
        return 0
    have = {}
    if os.path.exists(ADDITIONS):
        for line in open(ADDITIONS, encoding='utf-8'):
            c = line.rstrip('\n').split('\t')
            if len(c) >= 4 and not line.startswith('#'):
                have[c[0].zfill(8)] = c
    for m, (w, s, kinds) in found.items():
        have.setdefault('%08x' % w, ['%08x' % w, mname[m], 'P', '%08x' % m, 'call graph around the map: %s, score %.1f' % (' + '.join(kinds), s)])
    with open(ADDITIONS, 'w', encoding='utf-8') as f:
        f.write('# windows\tname\tmethod\tmac i386\twhy (phase 6k passes; merged by tools/names/merge.py where both sides are new)\n')
        for a in sorted(have):
            f.write('\t'.join(have[a]) + '\n')
    print('additions.tsv: %d rows' % len(have))
    return 0


if __name__ == '__main__':
    sys.exit(main())
