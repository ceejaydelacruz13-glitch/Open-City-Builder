#!/usr/bin/env python3
# Phase 6l, reading by hand: each open Windows (GOG 1.1.641) function next to the port functions most likely to be it,
# with the evidence, and a checked way to record the verdict in re/names/win-hand.tsv.
#   python3 -I tools/names/review.py --queue [MAX]       builds re/names/review-queue.tsv: every open function with up to 3
#                                                        candidates (unpaired port functions of its owner class, of its
#                                                        callers' port functions, and calling its callees' port functions),
#                                                        scored; ordered by best score, then margin over the second
#   python3 -I tools/names/review.py --show ADDR [...]   the decompile (first LINES lines), callers / callees with their
#                                                        port functions, and each candidate's source beside its evidence
#   python3 -I tools/names/review.py --next N            --show for the next N queue rows that have no hand verdict
#   python3 -I tools/names/review.py --skip ADDR WHY    sets a row aside (re/names/review-skipped.tsv) so --next moves on
#   python3 -I tools/names/review.py --verdict ADDR ANSWER [N|FILE:LINE NAME] EVIDENCE...
#                                                        appends to win-hand.tsv; N picks candidate N of the queue row.
#                                                        Refused: an address not open in the ledger, a port function the
#                                                        port does not define, an answer the ledger does not know
# Windows data and the port's source only.
import collections
import datetime
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import winport  # noqa: E402

QUEUE = os.environ.get('REVIEW_QUEUE') or os.path.join(W.N, 'review-queue.tsv')   # REVIEW_QUEUE: another queue in this format (win_likely.py --queue)
HAND = os.path.join(W.N, 'win-hand.tsv')
SKIP = os.path.join(W.N, 'review-skipped.tsv')
LINES = int(os.environ.get('REVIEW_LINES', '45'))


def load_queue():
    out = {}
    if os.path.exists(QUEUE):
        for c in W.rows(QUEUE):
            out[c[0]] = c
    return out


def hand_done():
    done = {c[0] for c in W.rows(HAND, skip=0) if c}
    if os.path.exists(SKIP):
        done |= {c[0] for c in W.rows(SKIP, skip=0) if c}
    return done


def build(maxn):
    S = winport.State('review')
    VS, CT, GL = winport.VSlots(S), winport.Content(S), winport.Globals(S)
    taken = set(S.port_of_win.values())
    free = lambda y: y in S.loc and S.def_count[y] == 1 and y not in taken and not S.win_of_port.get(y)
    by_class = collections.defaultdict(list)
    for y in S.loc:
        if free(y):
            by_class[W.class_of(y)].append(y)
    rows = []
    for w in sorted(S.ledger):
        if not S.is_open(w) or int(w, 16) >= winport.LIBRARY_START:
            continue
        cands = set(by_class.get(S.owner(w), ())) if S.owner(w) else set()
        for c in S.callers_of.get(w, ()):
            p = S.port_of_win.get(c)
            if p:
                cands |= {y for y in S.pseq.get(p, ()) if free(y)}
        wc = [S.port_of_win[x] for x in S.wseq.get(w, ()) if x in S.port_of_win]
        for x in wc:
            cands |= {y for y in S.pcallers.get(x, ()) if free(y)}
        scored = []
        for y in cands:
            if not S.fits(w, y):
                continue
            ev, s = [], 0.0
            shared = len(set(wc) & set(S.pseq.get(y, ())))
            if shared:
                s += 3 * shared
                ev.append('callees %d' % shared)
            o, yc = S.owner(w), W.class_of(y)
            if o and o == yc:
                s += 2
                ev.append('owner')
            elif o and yc:
                s -= 2
            for name, obj, div in (('vcalls', VS, 4), ('values', CT, 3), ('globals', GL, 3)):
                v = obj.score(w, y)
                if v:
                    s += max(-2.0, min(6.0, v / div))
                    ev.append('%s %.0f' % (name, v))
            if any(S.port_of_win.get(c) and y in S.pseq.get(S.port_of_win[c], ()) for c in S.callers_of.get(w, ())):
                s += 1
                ev.append('caller calls it')
            scored.append((s, y, ', '.join(ev)))
        scored.sort(reverse=True)
        top = scored[:3]
        best = top[0][0] if top else -99
        margin = best - top[1][0] if len(top) > 1 else best
        rows.append((best, margin, w, S.sizes.get(w, 0), S.owner(w), top))
    rows.sort(key=lambda r: (-r[0], -r[1]))
    with open(QUEUE, 'w', encoding='utf-8') as f:
        f.write('address\tbytes\towner\tbest\tmargin\tcandidate 1\tevidence 1\tcandidate 2\tevidence 2\tcandidate 3\tevidence 3\n')
        for best, margin, w, size, owner, top in rows[:maxn]:
            cells = []
            for s, y, ev in top:
                cells += [S.defs[y], '%.1f: %s' % (s, ev)]
            cells += [''] * (6 - len(cells))
            f.write('%s\t%d\t%s\t%.1f\t%.1f\t%s\n' % (w, size, owner, best, margin, '\t'.join(cells)))
    print('queue: %d open functions, %d with a candidate -> %s' % (len(rows), sum(1 for r in rows if r[5]), QUEUE))


def body(loc):
    f, line = loc.rsplit(':', 1)
    text = open(os.path.join(W.ROOT, f), encoding='utf-8', errors='replace').read().split('\n')
    i, depth, out = int(line) - 1, 0, []
    for k in range(i, min(len(text), i + 120)):
        out.append(text[k])
        depth += text[k].count('{') - text[k].count('}')
        if depth <= 0 and '{' in ''.join(out):
            break
    return out


def show(addrs):
    S = winport.State('review')
    q = load_queue()
    nm = W.names()
    for w in addrs:
        w = W.a8(w)
        c = S.ledger.get(w, [w, '?', '', '', '?'])
        print('=' * 100)
        print('%s  %s bytes  owner %s  %s  pops %s' % (w, c[1], c[2] or '-', c[4], S.pops.get(w, '?')))
        if c[3]:
            print('role: ' + c[3][:200])
        cs = sorted(S.callers_of.get(w, ()))
        print('callers: ' + ', '.join('%s=%s' % (x, S.port_of_win.get(x) or nm.get(x, '?')) for x in cs[:6]))
        print('callees: ' + ', '.join('%s=%s' % (x, S.port_of_win.get(x) or ('OPEN' if S.is_open(x) else nm.get(x, '-')))
                                      for x in S.wseq.get(w, ())[:12]))
        dec = W.decompile(w).split('\n')[2:]
        dec = [l for l in dec if l.strip()]
        print('\n'.join(dec[:LINES]) + ('\n  ... %d more lines' % (len(dec) - LINES) if len(dec) > LINES else ''))
        row = q.get(w)
        if row:
            for k in range(3):
                if len(row) > 5 + 2 * k and row[5 + 2 * k]:
                    loc = row[5 + 2 * k].split(' ', 1)[0]
                    print('--- candidate %d: %s   [%s]' % (k + 1, row[5 + 2 * k], row[6 + 2 * k]))
                    b = body(loc)
                    print('\n'.join(b[:LINES]) + ('\n  ... %d more lines' % (len(b) - LINES) if len(b) > LINES else ''))


def verdict(args):
    w, answer = W.a8(args[0]), args[1]
    if answer not in W.ANSWER_KINDS:
        sys.exit('unknown answer %s (one of %s)' % (answer, ', '.join(W.ANSWER_KINDS)))
    S = winport.State('review')
    if not S.is_open(w):
        sys.exit('%s is not open in the ledger' % w)
    rest = args[2:]
    port = ''
    if answer in ('wired', 'ported'):
        if not rest:
            sys.exit('a wired verdict names the port function (candidate number or "FILE:LINE NAME")')
        if rest[0].isdigit():
            row = load_queue().get(w)
            k = int(rest[0])
            if not row or len(row) <= 3 + 2 * k or not row[3 + 2 * k]:
                sys.exit('no candidate %d in the queue for %s' % (k, w))
            port, rest = row[3 + 2 * k], rest[1:]
        else:
            port, rest = rest[0] + ' ' + rest[1], rest[2:]
        loc, name = port.split(' ', 1)
        if S.defs.get(name, '').split(' ', 1)[0] != loc and not any(
                '%s:%d' % (f, l) == loc and n == name for f, l, n, _ in W.port_defs()):
            sys.exit('the port does not define %s' % port)
    ev = ' '.join(rest).strip()
    if not ev:
        sys.exit('a verdict needs its evidence')
    with open(HAND, 'a', encoding='utf-8') as f:
        f.write('%s\t%s\t%s\t%s\t%s\n' % (w, answer, port, ev, datetime.date.today().isoformat()))
    print('recorded %s %s %s' % (w, answer, port))


if __name__ == '__main__':
    a = sys.argv[1:]
    if not a:
        sys.exit(__doc__ if __doc__ else 'see the header')
    if a[0] == '--queue':
        build(int(a[1]) if len(a) > 1 else 10 ** 6)
    elif a[0] == '--show':
        show(a[1:])
    elif a[0] == '--next':
        done = hand_done()
        n = int(a[1]) if len(a) > 1 else 5
        rows = [w for w, c in load_queue().items() if w not in done and len(c) > 5 and c[5]]
        S = winport.State('review')
        show([w for w in rows if S.is_open(w)][:n])
    elif a[0] == '--verdict':
        verdict(a[1:])
    elif a[0] == '--skip':
        with open(SKIP, 'a', encoding='utf-8') as f:
            f.write('%s\t%s\t%s\n' % (W.a8(a[1]), ' '.join(a[2:]), datetime.date.today().isoformat()))
