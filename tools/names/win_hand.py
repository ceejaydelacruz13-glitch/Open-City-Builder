#!/usr/bin/env python3
# Phase 6l step 9, verdicts read by hand: re/names/win-hand.tsv (address, answer, port function "file:line Name" or
# empty, evidence, date) becomes answers of the ledger. An answer that names a port function is checked: the port must
# define it at that file and line.
#   python3 -I tools/names/win_hand.py
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

path = os.path.join(W.N, 'win-hand.tsv')
defs = {('%s:%d' % (f, line), name) for f, line, name, win in W.port_defs()}
out, bad = [], 0
if os.path.exists(path):
    for n, c in enumerate(W.rows(path, skip=0), 1):
        if len(c) < 4 or c[1] not in W.ANSWER_KINDS or not c[3].strip():
            print('%s:%d: a row is address, answer, port function, evidence, date' % (path, n))
            bad += 1
            continue
        if c[2]:
            where, _, name = c[2].partition(' ')
            if (where, name) not in defs:
                print('%s:%d: the port does not define %s' % (path, n, c[2]))
                bad += 1
                continue
        # `covered` may name a port function that is already paired or shared: it is recorded as evidence, not claimed
        port = c[2] if c[1] in ('wired', 'ported') else ''
        ev = c[3] if port or not c[2] else '%s; in %s' % (c[3], c[2])
        out.append(dict(address=c[0], answer=c[1], port=port, evidence=ev))
W.write_answers('win_hand.py', out)
print('%d verdicts read by hand%s' % (len(out), '; %d rows refused' % bad if bad else ''))
sys.exit(1 if bad else 0)
