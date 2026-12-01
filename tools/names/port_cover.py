#!/usr/bin/env python3
# Phase 6l, the two coverages side by side: what the original ran in a scenario (tools/cover, re/names/win-cover.tsv)
# against what the port ran in the same scenario (the coverage build, native/scripts/build_linux_game.sh cover, writing
# SC4_FUNC_COVERAGE). The port's hits are addresses in its executable; its symbol table names them.
#   python3 -I tools/names/port_cover.py HITS EXE STAGE [--top N]
# Reports, for the scenario's stage(s) STAGE (a prefix of the labels in win-cover.tsv):
#   skipped   Windows functions retail ran whose paired port function never ran: behavior the port does not reach
#   by owner  per class, the open Windows functions retail ran against the class's port functions that ran
# Writes re/names/port-cover-STAGE.tsv.
import collections
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import port_vtables as PV  # noqa: E402

SYMBOLS = set()


def port_names(hits, exe):
    """(the port functions the run entered, every port function the executable has a symbol for)"""
    out = subprocess.run(['nm', '-C', '--defined-only', exe], capture_output=True, text=True, check=True).stdout
    by_addr = {}
    for line in out.splitlines():
        parts = line.split(' ', 2)
        if len(parts) == 3 and parts[1] in 'tTwW':
            by_addr[int(parts[0], 16)] = parts[2]
    global SYMBOLS
    SYMBOLS = {PV.strip_ns(W.plain(n)) for n in by_addr.values()}
    ran = set()
    for line in open(hits):
        line = line.strip()
        if line:
            n = by_addr.get(int(line, 16))
            if n:
                ran.add(PV.strip_ns(W.plain(n)))
    return ran


def main():
    hits, exe, stage = sys.argv[1:4]
    top = int(sys.argv[sys.argv.index('--top') + 1]) if '--top' in sys.argv else 30
    ran = port_names(hits, exe)
    retail = {c[0]: c[1] for c in W.rows(os.path.join(W.N, 'win-cover.tsv')) if c[1].startswith(stage)}
    base = W.base()
    led = {c[0]: c for c in W.rows(W.LEDGER)}
    by_win = collections.defaultdict(list)
    for f, line, name, win in W.port_defs():
        if win:
            by_win[win].append(PV.strip_ns(name))
    # the port's thin wrappers: a definition with at most two calls and no member access, and what it calls
    rows = collections.defaultdict(list)
    for c in W.rows(os.path.join(W.N, 'port-calls.tsv')):
        if c[4] != 'def':
            rows[PV.strip_ns(c[2])].append((c[4], PV.strip_ns(W.plain(c[5]))))
    def moved(name):
        r = rows.get(name)
        if r is None or len(r) > 2 or any(k == 'field' for k, _ in r):
            return ''
        return next((t for k, t in r if t in ran), '')
    skipped, inlined, helpers = [], 0, 0
    for a in retail:
        names = by_win.get(a)
        if names and not any(n in ran for n in names):
            if not any(n in SYMBOLS for n in names):
                inlined += 1          # no symbol of its own in the port: the compiler inlined it, its entries are not seen
                continue
            if any(moved(n) for n in names):
                helpers += 1          # a thin wrapper whose helper ran: the port's callers call the helper directly
                continue
            skipped.append((a, names[0]))
    owners = collections.defaultdict(lambda: [0, 0, 0])
    port_ran_by_class = collections.Counter(n.rsplit('::', 1)[0] for n in ran if '::' in n)
    for a in retail:
        if a in base and led.get(a, [''] * 5)[4] == 'open':
            o = PV.strip_ns(led[a][2]).split('<')[0] or '(no owner)'
            owners[o][0] += 1
            owners[o][1] += base[a]
    print('stage %s: retail ran %d of the watched functions; the port ran %d of its functions' % (stage, len(retail), len(ran)))
    print('paired functions retail ran that the port never ran: %d (not counted: %d inlined in the port, %d thin wrappers whose helper ran)' % (len(skipped), inlined, helpers))
    for a, n in sorted(skipped)[:top]:
        print('  %s %s' % (a, n))
    print('open functions retail ran, by owner, with the port functions of that class that ran:')
    for o, (n, b, _) in sorted(owners.items(), key=lambda kv: -kv[1][1])[:top]:
        print('  %7d bytes %4d open  | port ran %4d of its functions  %s' % (b, n, port_ran_by_class.get(o, 0), o))
    with open(os.path.join(W.N, 'port-cover-%s.tsv' % stage.replace(':', '-')), 'w', encoding='utf-8') as f:
        f.write('windows\tport function\tstatus\n')
        for a, n in sorted(skipped):
            f.write('%s\t%s\tretail ran it, the port did not\n' % (a, n))


if __name__ == '__main__':
    main()
