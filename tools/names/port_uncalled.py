#!/usr/bin/env python3
# Phase 6l: port functions nothing in the port calls, whose Windows function the original does call.
# A port function with a Windows counterpart (re/names/port-windows.tsv, or a wired answer of the 6l ledger) is listed
# when the port's call graph (re/names/port-calls.tsv, tools/names/port_calls.sh) has no call or virtual call of any
# method with its name, no source line takes its address or names it without calling it, while the Windows function
# has callers or sits in a class table. Retail coverage (re/names/win-cover.tsv) ranks the list: what the original
# runs comes first. The volcanic ash spray (fixed s118, 62369b84) is the kind of fault this finds.
#   python3 -I tools/names/port_uncalled.py [--all]    -> re/names/port-uncalled.tsv, prints the top of the list
# Control: --plant NAME removes every call of NAME from the graph first; NAME must then be listed (exit 1 if not).
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

plant = sys.argv[sys.argv.index('--plant') + 1] if '--plant' in sys.argv else None


def short(name):
    return name.rsplit('::', 1)[-1]


# the port's call graph: every method name something calls or virtually calls (by its short name: an override is
# reached through its base's slot, so a call of Base::M counts for Derived::M)
called = collections.Counter()
callees_of = collections.defaultdict(set)
for c in W.rows(os.path.join(W.N, 'port-calls.tsv')):
    if len(c) > 5 and c[4] in ('call', 'vcall') and c[5]:
        if plant and c[5].endswith(plant):
            continue
        called[short(c[5])] += 1
        callees_of[c[2]].add(c[5])


def thin_wrapper(name):
    """a body that only forwards to one function the port does call (a date wrapper around its day-number form...)"""
    cs = {t for t in callees_of.get(name, ()) if not t.startswith(('std::', 'cRZString::', 'cIGZDate::'))}
    return len(cs) == 1 and called[short(next(iter(cs)))] > 1

# names used without a call: address taken, passed as a callback, bound (strip comments and strings first)
SRC = os.path.join(W.ROOT, 'native', 'src')
bare = collections.Counter()
token = re.compile(r'[A-Za-z_]\w*')
for dirpath, _, files in os.walk(SRC):
    for f in files:
        if not f.endswith(('.cpp', '.h', '.mm', '.inc')):
            continue
        text = open(os.path.join(dirpath, f), encoding='utf-8', errors='replace').read()
        text = re.sub(r'/\*.*?\*/', ' ', text, flags=re.S)
        text = re.sub(r'//[^\n]*', ' ', text)
        text = re.sub(r'"(?:\\.|[^"\\])*"', '""', text)
        for m in re.finditer(r'(&\s*[\w:]+::|::)(\w+)\b(?!\s*\()', text):
            bare[m.group(2)] += 1
        # calls the parsed graph can miss: member calls inside templates (T::Name(, obj.Name(, p->Name()
        for m in re.finditer(r'(?:\.|->|(?<![\w:])[A-Z]\w{0,2}::)(\w+)\s*\(', text):
            bare[m.group(1)] += 1

# Windows side: callers and table slots
callers, _ = W.calls()
in_table = set(W.slots())
cover = {}
for c in W.rows(os.path.join(W.N, 'win-cover.tsv')):
    cover[c[0]] = c[1] if len(c) > 1 else ''
sizes = W.functions()
names = W.names()
rt_caller = {}
for c in W.rows(os.path.join(W.N, 'win-callers.tsv')):
    if len(c) > 1 and c[1]:
        f0 = W.owner_of(int(c[1].split(',')[0], 16))
        rt_caller[c[0]] = '%s %s' % (f0, W.plain(names.get(f0, ''))) if f0 else c[1]

pairs = {}
for f, line, name, win in W.port_defs():
    if win and '::' in name:
        pairs.setdefault(name, (f, line, win))
for c in W.rows(W.LEDGER):
    if len(c) > 5 and c[4] == 'wired' and c[5] and ' ' in c[5]:
        loc, name = c[5].split(' ', 1)
        f, _, line = loc.rpartition(':')
        if '::' in name:
            pairs.setdefault(name, (f, int(line), c[0]))

SKIP = {'QueryInterface', 'AddRef', 'Release', 'GetGZCLSID', 'FinalRelease'}   # reached through the COM plumbing
out = []
for name, (f, line, win) in pairs.items():
    m = short(name)
    if m in SKIP or m.startswith('~') or m == name.split('::')[-2]:
        continue                 # destructors and constructors are not called by name
    if called[m] or bare[m] or thin_wrapper(name):
        continue
    if not callers.get(win) and win not in in_table:
        continue                 # the original does not call it either
    out.append((0 if win in cover else 1, -sizes.get(win, 0), win, name, '%s:%d' % (f, line), cover.get(win, '')))
out.sort()
with open(os.path.join(W.N, 'port-uncalled.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tbytes\tport function\twhere\tretail reached it in\tretail caller\twindows callers\n')
    for ran, neg, win, name, where, stage in out:
        fh.write('%s\t%d\t%s\t%s\t%s\t%s\t%s\n' % (win, -neg, name, where, stage, rt_caller.get(win, ''),
                                               ','.join(sorted(callers.get(win, set())))[:200] or 'table slot'))
ran = [o for o in out if o[0] == 0]
print('port functions never called whose Windows function is called: %d (%d of them run in the retail scenarios)' % (len(out), len(ran)))
for o in (out if '--all' in sys.argv else ran[:40]):
    print('  %s %5d %-55s %-50s <- %s' % (o[2], -o[1], o[3], o[4], rt_caller.get(o[2], '')))
if plant:
    hit = any(o[3].endswith(plant) for o in out)
    print('control --plant %s: %s' % (plant, 'listed' if hit else 'NOT LISTED'))
    sys.exit(0 if hit else 1)
