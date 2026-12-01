#!/usr/bin/env python3
# Phase 6k step 5: class tables the name transfer left unpaired, through the layout of a base they share with a paired
# table. The name transfer pairs a class by its primary table; where the two compilers split a class differently (MSVC
# keeps the overrides of a secondary base in that base's table, the reference compiler moves them to the primary one)
# the votes miss, and every class below it stays unnamed.
# A Windows table T that is not paired but descends from a paired table B (its inherited slots say from where) has B's
# slot order for B's slots, so each of those slots has a known method signature. The set of signatures T overrides
# (its function differs from B's) is a fingerprint; a reference class part whose slots cover B's signatures has the
# same kind of set (the slots whose function belongs to a class below B). T takes the one reference part whose set is
# equal, when no function the map already names contradicts it and no second table or part ties. Then every overridden
# slot of T is named with the reference part's function for that signature.
#   python3 -I tools/names/derived_tables.py --holdout   the same on tables that are paired already: the class picked
#                                                        and the slot names against re/names/vtables.tsv / slots.tsv
#   python3 -I tools/names/derived_tables.py [--dry]     writes re/names/derived-tables.tsv (table, class, part, base,
#                                                        how), re/names/slots-derived.tsv (table, slot, name, D) and
#                                                        adds the functions to re/names/additions.tsv (method D)
# Only names and slot order come from the reference side.
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ledger as L  # noqa: E402

N, ROOT = L.N, L.ROOT
ADDITIONS = os.path.join(N, 'additions.tsv')
MIN_BLIND = int(os.environ.get('MIN_BLIND', '6'))  # overrides a pair needs when no named function backs it
THUNK = re.compile(r'^(?:non-virtual |virtual )?thunk to ')


def bare(n):
    return THUNK.sub('', n)


def split_name(n):
    """'cA::cB::Method(args) const' -> ('cA::cB', 'Method(args) const'); templates kept"""
    n = bare(n)
    head, par, rest = n.partition('(')
    depth, cut = 0, -1
    for i, ch in enumerate(head):
        if ch == '<':
            depth += 1
        elif ch == '>':
            depth -= 1
        elif ch == ':' and depth == 0 and head[i:i + 2] == '::':
            cut = i
    if cut < 0:
        return '', n
    return head[:cut], head[cut + 2:] + par + rest


def sig_of(n):
    cls, m = split_name(n)
    if m.startswith('~'):
        return '~'
    return m


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ''
    holdout = mode == '--holdout'
    # Windows tables
    wslots = collections.defaultdict(dict)   # table -> slot -> (function, kind, inherited-from)
    for line in open(os.path.join(ROOT, 'scratch/classes/slots.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) < 4:
            continue
        fn = c[4].split(',')[0] if c[3] == 'thunk' and len(c) > 4 and c[4] not in ('', '-') else c[2]
        frm = c[4].zfill(8) if c[3] == 'inherited' and len(c) > 4 and c[4] not in ('', '-') else ''
        wslots[c[0].zfill(8)][int(c[1])] = (fn.zfill(8), c[3], frm)
    paired_t, guessed = {}, {}
    for line in open(os.path.join(N, 'vtables.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 2:
            if len(c) > 4 and c[4] == 'h':
                guessed[c[0].zfill(8)] = c[1]  # a guess from the hierarchy alone: neither a base nor settled
                continue
            paired_t[c[0].zfill(8)] = c[1]
    slotname = {}
    for line in open(os.path.join(N, 'slots.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3 and c[2] and c[2] != '?':
            slotname[(c[0].zfill(8), int(c[1]))] = c[2]
    # reference parts
    mtab = collections.defaultdict(lambda: collections.defaultdict(list))
    for line in open(os.path.join(N, 'mac', 'vtables.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 7:
            mtab[c[1]][int(c[2])].append((int(c[3]), c[5].zfill(8), c[6]))
    mac_addr = {}
    for line in open(os.path.join(N, 'mac', 'funcs.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3:
            mac_addr.setdefault(c[2], c[0].zfill(8))
    lock, m2w = {}, collections.defaultdict(set)
    for line in open(os.path.join(N, 'locked.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 4:
            if holdout and c[2] in ('S', 's', 'V', 'D', 'c'):
                continue  # the hold-out may not lean on names that came from the tables themselves
            lock[c[0].zfill(8)] = bare(c[1])
            if c[3].strip('0'):
                m2w[c[3].zfill(8)].add(c[0].zfill(8))
    starts = L.function_starts()
    # a reference class's own line of ancestors: the classes its parts' slots name
    anc = {}
    for cls, parts in mtab.items():
        s = set()
        for p in parts.values():
            for _, _, n in p:
                if n != '?':
                    s.add(split_name(n)[0])
        anc[cls] = s
    # part -> {signature: (class of the function, reference function name)}
    psig = {}
    for cls, parts in mtab.items():
        for p, slots in parts.items():
            d = {}
            for _, fn, n in slots:
                if n == '?':
                    continue
                sg = sig_of(n)
                if sg in d and sg != '~':
                    d[sg] = None  # the same signature twice in one part: not usable
                else:
                    d.setdefault(sg, (split_name(n)[0], bare(n)))
            psig[(cls, p)] = {k: v for k, v in d.items() if v is not None}
    part_count = {cls: len(parts) for cls, parts in mtab.items()}
    paired_count = collections.Counter(paired_t.values())

    def base_of(t):
        frm = collections.Counter(v[2] for v in wslots[t].values() if v[2])
        return frm.most_common(1)[0][0] if frm else ''

    def paired_ancestor(t, skip_self_pair=False):
        b, hops = base_of(t), 0
        while b and hops < 6:
            if b in paired_t and b in wslots:
                return b
            b, hops = base_of(b), hops + 1
        return ''

    def is_below(t, top):
        b, hops = base_of(t), 0
        while b and hops < 8:
            if b == top:
                return True
            b, hops = base_of(b), hops + 1
        return False

    def study(t, b):
        """the signatures of B's slots, and the ones T overrides: {sig: T's function}"""
        sigs, over = [], {}
        for i in sorted(wslots[b]):
            n = slotname.get((b, i))
            if not n or i not in wslots[t]:
                continue
            sg = sig_of(n)
            if sg == '~':
                continue
            sigs.append(sg)
            if wslots[t][i][0] != wslots[b][i][0]:
                over[sg] = (wslots[t][i][0], i)
        return sigs, over

    by_base = collections.defaultdict(list)
    for t in wslots:
        if (t in paired_t) != holdout:
            continue
        b = paired_ancestor(t)
        if b and b != t and paired_t.get(b) != paired_t.get(t, '-'):
            by_base[b].append(t)

    picks, stats = [], collections.Counter()
    for b, tables in sorted(by_base.items()):
        bcls = paired_t[b]
        if bcls not in anc:
            stats['base class has no reference table'] += len(tables)
            continue
        below = lambda c: c not in anc[bcls]  # noqa: E731
        info = {t: study(t, b) for t in tables}
        base_sigs = set()
        for sigs, _ in info.values():
            base_sigs |= set(sigs)
        if len(base_sigs) < 3:
            stats['base with fewer than 3 named slots'] += len(tables)
            continue
        # reference parts with B's layout: they hold (nearly) all of B's signatures
        cands = {}
        for (cls, p), d in psig.items():
            if cls == bcls or cls in anc[bcls] or bcls not in anc.get(cls, ()):
                continue
            if not holdout and paired_count[cls] >= part_count[cls]:
                continue
            have = sum(1 for s in base_sigs if s in d)
            if have < 0.95 * len(base_sigs):
                continue
            cands[(cls, p)] = frozenset(s for s in base_sigs if s in d and below(d[s][0]))
        claims = collections.defaultdict(list)
        for t in tables:
            sigs, over = info[t]
            dw = frozenset(over)
            # the base link comes from shared slot functions; shared stubs (the linker folds identical tiny functions
            # of unrelated classes) fake one, so two shared functions too long to be folded stubs are required
            shared = sum(1 for i in wslots[b] if i in wslots[t] and wslots[t][i][0] == wslots[b][i][0] and starts.get(wslots[b][i][0], 0) > 24)
            if shared < 2:
                stats['base link rests on stubs only'] += 1
                continue
            if not dw:
                stats['table overrides nothing of the base'] += 1
                continue
            good = []
            for key, dm in cands.items():
                if dm != dw:
                    continue
                d = psig[key]
                agree = clash = 0
                for sg, (fn, i) in over.items():
                    want = m2w.get(mac_addr.get(d[sg][1], ''), ())
                    if want:
                        if fn in want:
                            agree += 1
                        elif starts.get(fn, 99) > 24:
                            clash += 1
                            if os.environ.get('DT_DEBUG') == t.lstrip('0'):
                                print('   CLASH', key, sg, 'table has 0x%s (%s); the map pairs %s with %s' % (fn, lock.get(fn, 'unnamed'), d[sg][1], ','.join(sorted(want))))
                    elif fn in lock and L.plain(lock[fn].partition('(')[0]) != L.plain(d[sg][1].partition('(')[0]) and starts.get(fn, 99) > 24:
                        clash += 1
                        if os.environ.get('DT_DEBUG') == t.lstrip('0'):
                            print('   CLASH', key, sg, 'table has 0x%s = %s in the map; the part says %s' % (fn, lock[fn], d[sg][1]))
                if clash == 0:
                    good.append((agree, key))
            if os.environ.get('DT_DEBUG') == t.lstrip('0'):
                near = sorted(((len(dm ^ dw), key, sorted(dw - dm)[:6], sorted(dm - dw)[:6]) for key, dm in cands.items()), key=lambda x: x[0])[:5]
                print('DEBUG', t, 'base', paired_t[b], 'overrides', len(dw), 'candidates', len(cands))
                for x in near:
                    print('   diff %d %s part %d | only Windows: %s | only reference: %s' % (x[0], x[1][0], x[1][1], x[2], x[3]))
            if not good:
                stats['no reference part with the same override set'] += 1
                continue
            good.sort(reverse=True)
            if len(good) > 1 and good[0][0] == good[1][0]:
                stats['several reference parts tie'] += 1
                continue
            if good[0][0] == 0 and len(dw) < MIN_BLIND:
                stats['no named function agrees and fewer than %d overrides' % MIN_BLIND] += 1
                continue
            claims[good[0][1]].append((t, good[0][0], len(dw)))
        for key, ts in claims.items():
            if len(ts) > 1:
                if os.environ.get('DT_DEBUG') in [x[0].lstrip('0') for x in ts]:
                    print('   CLAIMS', key, [(x[0], x[1], x[2], base_of(x[0])) for x in ts])
                # the table the other claimants descend from is the class itself; they are classes below it that
                # override nothing more of B (their own reference parts tie with the class's and stay unpaired)
                tops = [x for x in ts if all(y is x or is_below(y[0], x[0]) for y in ts)]
                if len(tops) == 1:
                    stats['several tables claim one reference part'] += len(ts) - 1
                    ts = tops
                else:
                    ts.sort(key=lambda x: -x[1])
                    if ts[0][1] == ts[1][1]:
                        stats['several tables claim one reference part'] += len(ts)
                        continue
                    stats['several tables claim one reference part'] += len(ts) - 1
            t, agree, n = ts[0]
            picks.append((t, key, b, agree, n))
            stats['paired'] += 1

    if holdout:
        right = wrong = 0
        nright = nwrong = 0
        bad = []
        for t, (cls, p), b, agree, n in picks:
            if paired_t[t] == cls:
                right += 1
            else:
                wrong += 1
                bad.append('0x%s: picked %s part %d (base %s, %d overrides, %d agree); paired as %s' % (t, cls, p, paired_t[b], n, agree, paired_t[t]))
            _, over = study(t, b)
            d = psig[(cls, p)]
            for sg, (fn, i) in over.items():
                have = slotname.get((t, i))
                if have:
                    if bare(have) == d[sg][1]:
                        nright += 1
                    else:
                        nwrong += 1
        print('hold-out, paired tables below a paired base: %d classes right, %d wrong (%.1f%%); slot names %d same, %d other (%.1f%%)' % (
            right, wrong, 100.0 * right / max(1, right + wrong), nright, nwrong, 100.0 * nright / max(1, nright + nwrong)))
        for k, v in stats.most_common():
            print('   %5d  %s' % (v, k))
        for x in bad[:25]:
            print('  ', x)
        return 0

    for k, v in stats.most_common():
        print('%6d  %s' % (v, k))
    names = {}
    slot_rows, table_rows = [], []
    for t, (cls, p), b, agree, n in picks:
        note = ''
        if t in guessed:
            note = '; the name transfer guessed %s from the hierarchy alone' % guessed[t] if guessed[t] != cls else '; agrees with the hierarchy guess'
        table_rows.append((t, cls, p, b, '%d overrides of %s equal, %d named functions agree%s' % (n, paired_t[b], agree, note)))
        _, over = study(t, b)
        d = psig[(cls, p)]
        for sg, (fn, i) in over.items():
            name = d[sg][1]
            slot_rows.append((t, i, name))
            if fn in starts and fn not in lock:
                names.setdefault(fn, set()).add(name)
    new = {fn: next(iter(ns)) for fn, ns in names.items() if len(ns) == 1}
    print('tables %d; slots named %d; functions with one name, not in the map: %d (several names: %d)' % (
        len(table_rows), len(slot_rows), len(new), sum(1 for ns in names.values() if len(ns) > 1)))
    if mode == '--dry':
        for r in table_rows[:60]:
            print('  ', '\t'.join(str(x) for x in r))
        return 0
    with open(os.path.join(N, 'derived-tables.tsv'), 'w', encoding='utf-8') as f:
        f.write('# windows table\treference class\tpart\tpaired base table\thow (tools/names/derived_tables.py)\n')
        for r in sorted(table_rows):
            f.write('%s\t%s\t%d\t%s\t%s\n' % r)
    with open(os.path.join(N, 'slots-derived.tsv'), 'w', encoding='utf-8') as f:
        for t, i, name in sorted(slot_rows):
            f.write('%s\t%d\t%s\tD\n' % (t.lstrip('0'), i, name))
    have = {}
    if os.path.exists(ADDITIONS):
        for line in open(ADDITIONS, encoding='utf-8'):
            c = line.rstrip('\n').split('\t')
            if len(c) >= 4 and not line.startswith('#') and c[2] != 'D':
                have[c[0].zfill(8)] = c
    tclass = {t: cls for t, cls, _, _, _ in table_rows}
    for fn, name in new.items():
        have.setdefault(fn, [fn, name, 'D', mac_addr.get(name, '00000000'), 'an overridden slot of a table paired through its base layout'])
    with open(ADDITIONS, 'w', encoding='utf-8') as f:
        f.write('# windows\tname\tmethod\tmac i386\twhy (phase 6k passes; merged by tools/names/merge.py where both sides are new)\n')
        for a in sorted(have):
            f.write('\t'.join(have[a]) + '\n')
    print('additions.tsv: %d rows' % len(have))
    return 0


if __name__ == '__main__':
    sys.exit(main())
