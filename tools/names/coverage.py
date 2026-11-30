#!/usr/bin/env python3
# Phase 6h step 8, coverage: where every port function stands against the Windows (GOG 1.1.641) build.
#   python3 -I tools/names/coverage.py [REPORT_DIR]             prints the table and writes REPORT_DIR/coverage.txt
#   python3 -I tools/names/coverage.py --import FILE...         adds audit verdicts to re/names/checked.tsv first
# Each out-of-line port definition in re/names/port-windows.tsv falls in exactly one class:
#   checked    read against its Windows function by hand or by a verified audit, or explained value by value by
#              tools/names/triage.py (re/names/checked.tsv: same, fixed, platform, verified, auto; a `different` or `open` verdict there is not checked)
#   agree      paired, and tools/names/compare.py finds no constant that differs (not in report.tsv)
#   open       paired, its constants differ (a report.tsv row), not read yet
#   port-only  no Windows function by design: app/, render/, experimental_host/, runtime/ (the native host, our GL
#              renderer and runtime glue)
#   inline     recovered code with no Windows function and a body of 3 lines or fewer: MSVC 7.1 inlines such bodies, so
#              the Windows build has no function to pair (unmatched, an allowed end state)
#   unmatched  recovered code the name map has not paired, longer bodies (ambiguous or no Windows twin; allowed end state)
# re/names/unmatched.tsv lists every inline and unmatched definition (port file:line, name, body lines, class).
# An --import FILE is an audit result (port, name, windows, verdict, note; scratch/s108/audit/*.tsv): same and platform
# rows are imported as such, different rows as `verified` (every one was read against Windows and fixed or rejected,
# PLAN 6h), unclear and unpaired rows are left out. Rows already in checked.tsv keep their verdict.
import collections
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
N = os.path.join(ROOT, 're', 'names')
CHECKED = os.path.join(N, 'checked.tsv')
PORT_ONLY = ('app', 'render', 'experimental_host', 'runtime')
DONE = ('same', 'fixed', 'platform', 'verified', 'auto')


def load_checked():
    out = collections.OrderedDict()
    if os.path.exists(CHECKED):
        for line in open(CHECKED, encoding='utf-8'):
            if line.startswith('#') or not line.strip():
                continue
            c = line.rstrip('\n').split('\t')
            if len(c) >= 2:
                out[c[0].zfill(8)] = c[1]
    return out


args = sys.argv[1:]
if args[:1] == ['--import']:
    have = load_checked()
    added = collections.Counter()
    with open(CHECKED, 'a', encoding='utf-8') as f:
        for path in args[1:]:
            for line in open(path, encoding='utf-8', errors='replace'):
                c = line.rstrip('\n').split('\t')
                if len(c) < 4:
                    continue
                win = c[2].strip().lower().replace('0x', '')
                verdict = {'same': 'same', 'platform': 'platform', 'different': 'verified'}.get(c[3].strip())
                if not verdict or len(win) < 6 or not all(ch in '0123456789abcdef' for ch in win) or win.zfill(8) in have:
                    continue
                note = (c[4] if len(c) > 4 else '').replace('\t', ' ')[:160]
                f.write('%s\t%s\t%s (audit %s)\n' % (win.zfill(8), verdict, note, os.path.basename(path)))
                have[win.zfill(8)] = verdict
                added[verdict] += 1
    print('imported:', dict(added))
    args = []

out_dir = args[0] if args else os.path.join(ROOT, 'scratch', 'win-compare')
checked = load_checked()
report = set()
for line in open(os.path.join(out_dir, 'report.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) > 3 and c[0] != 'score':
        report.add(c[3].zfill(8))

_bodies = {}


def body_lines(path, line):
    """lines from the definition to its closing brace (a rough brace count: strings and comments are skipped)"""
    if path not in _bodies:
        try:
            _bodies[path] = open(os.path.join(ROOT, path), encoding='utf-8', errors='replace').read().split('\n')
        except OSError:
            _bodies[path] = []
    src = _bodies[path]
    depth, opened = 0, False
    for i in range(line - 1, min(len(src), line + 3000)):
        text = src[i].split('//')[0]
        text = re.sub(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'', '', text)
        for ch in text:
            if ch == '{':
                depth += 1
                opened = True
            elif ch == '}':
                depth -= 1
        if opened and depth <= 0:
            return i - (line - 1) + 1
        if not opened and text.rstrip().endswith(';'):
            return 1
    return 0


table = collections.defaultdict(collections.Counter)
unmatched_rows = []
for line in open(os.path.join(N, 'port-windows.tsv'), encoding='utf-8', errors='replace'):
    c = line.rstrip('\n').split('\t')
    if len(c) < 7 or c[0] == 'file':
        continue
    parts = c[0].split('/')
    d = parts[2] if len(parts) > 3 and parts[1] == 'src' else parts[1] if len(parts) > 1 else '?'
    win = c[3].zfill(8) if c[3] else ''
    if not win:
        if d in PORT_ONLY:
            cls = 'port-only'
        else:
            n = body_lines(c[0], int(c[1]) if c[1].isdigit() else 0)
            cls = 'inline' if 0 < n <= 3 else 'unmatched'
            unmatched_rows.append((c[0], c[1], c[2], n, cls))
    elif checked.get(win) in DONE:
        cls = 'checked'
    elif win in report:
        cls = 'open'
    else:
        cls = 'agree'
    table[d][cls] += 1

cols = ('checked', 'agree', 'open', 'inline', 'unmatched', 'port-only')
lines = ['%-18s %6s %8s %7s %6s %7s %9s %10s %9s' % ('dir', 'defs', *cols, 'paired %')]
total = collections.Counter()
for d in sorted(table, key=lambda k: -sum(table[k].values())):
    t = table[d]
    total.update(t)
    defs = sum(t.values())
    paired = t['checked'] + t['agree'] + t['open']
    recovered = defs - t['port-only']
    lines.append('%-18s %6d %8d %7d %6d %7d %9d %10d %8s' % (d, defs, *(t[k] for k in cols),
                                                        '%.1f' % (100.0 * paired / recovered) if recovered else '-'))
defs = sum(total.values())
paired = total['checked'] + total['agree'] + total['open']
recovered = defs - total['port-only']
lines.append('%-18s %6d %8d %7d %6d %7d %9d %10d %8.1f' % ('total', defs, *(total[k] for k in cols), 100.0 * paired / recovered))
lines.append('')
lines.append('recovered code (all but port-only): %d definitions; paired with a Windows function %d (%.1f%%); of the paired, '
             'checked (hand, audit or triage) %d, constants agree %d, open %d (%.1f%% of the paired settled)' % (
                 recovered, paired, 100.0 * paired / recovered, total['checked'], total['agree'], total['open'],
                 100.0 * (total['checked'] + total['agree']) / paired if paired else 0.0))
lines.append('not paired (allowed end state, re/names/unmatched.tsv): %d inline bodies of 3 lines or fewer, %d unmatched' % (
    total['inline'], total['unmatched']))
with open(os.path.join(N, 'unmatched.tsv'), 'w', encoding='utf-8') as f:
    f.write('file\tline\tname\tbody_lines\tclass\n')
    for row in sorted(unmatched_rows):
        f.write('%s\t%s\t%s\t%d\t%s\n' % row)
text = '\n'.join(lines) + '\n'
open(os.path.join(out_dir, 'coverage.txt'), 'w', encoding='utf-8').write(text)
print(text, end='')
