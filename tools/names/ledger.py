#!/usr/bin/env python3
# Phase 6k: one answer per port definition the name map could not pair with a Windows (GOG 1.1.641) function.
#   python3 -I tools/names/ledger.py            rebuilds re/names/ledger.tsv and prints the count per answer
#   python3 -I tools/names/ledger.py --check    the two controls: a planted wrong pair and a planted wrong rule
#   python3 -I tools/names/ledger.py --open [DIR]   lists the open rows (of one source directory)
# The rows are the definitions of re/names/port-windows.tsv in recovered code (everything but the native host's own
# directories). A row's answer:
#   paired       a Windows function (the name map or re/names/port-aliases.tsv gives it; then compare.py reads it)
#   folded       a Windows stub that identical bodies share after the linker merged them; windows = the stub
#   inlined      no Windows function: the Windows callers carry the body; windows = those callers
#   part-of      a helper the port split out of an original function; windows = the paired port callers' functions
#   unnecessary  needs no answer: a rule of re/names/unnecessary.tsv covers it, or a pass says why (evidence)
#   open         not answered yet
# Answers come from three places, in this order: the map (a Windows address in port-windows.tsv), the answers the passes
# of this phase wrote (re/names/answers.tsv: file, name, ord, answer, windows, evidence, tool), the rules file.
# re/names/unnecessary.tsv (kind, pattern, reason, date) lists what needs no answer so it is not looked at twice:
#   file   a glob over the path below native/src          class  the class of the definition, exactly
#   name   a regular expression over the whole name       win    a Windows address range LOW-HIGH (the Windows side)
# A rule that covers a definition the map pairs with a Windows function is refused: that code has an answer.
# ord tells definitions of one name in one file apart (0 = the first by line), so an answer survives line shifts.
import collections
import fnmatch
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
N = os.path.join(ROOT, 're', 'names')
PORT = os.path.join(N, 'port-windows.tsv')
ANSWERS = os.path.join(N, 'answers.tsv')
RULES = os.path.join(N, 'unnecessary.tsv')
LEDGER = os.path.join(N, 'ledger.tsv')
BASE = os.path.join(N, 'ledger-base.tsv')  # the rows the phase started with (file, name, ord), written by the first run
PORT_ONLY = ('app', 'render', 'experimental_host', 'runtime')
KINDS = ('paired', 'folded', 'inlined', 'part-of', 'unnecessary', 'open')
DROP_NS = ('sc4::', 'native::', 'nSCRes::', 'SL::')


def plain(name):
    """a port or reference name without namespaces the port added and without template arguments"""
    for ns in DROP_NS:
        if name.startswith(ns):
            name = name[len(ns):]
    return re.sub(r'<[^<>]*>', '', name)


def class_of(name):
    return name.rsplit('::', 1)[0] if '::' in name else ''


def source_dir(path):
    parts = path.split('/')
    return parts[2] if len(parts) > 3 and parts[1] == 'src' else parts[1] if len(parts) > 1 else '?'


_files = {}


def source(path):
    if path not in _files:
        try:
            _files[path] = open(os.path.join(ROOT, path), encoding='utf-8', errors='replace').read().split('\n')
        except OSError:
            _files[path] = []
    return _files[path]


def body(path, line):
    """the text of a definition from its first line to its closing brace ('' when it cannot be cut out)"""
    src = source(path)
    depth, opened, out = 0, False, []
    for i in range(line - 1, min(len(src), line + 3000)):
        raw = src[i]
        text = re.sub(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'', '""', raw.split('//')[0])
        out.append(raw)
        for ch in text:
            if ch == '{':
                depth += 1
                opened = True
            elif ch == '}':
                depth -= 1
        if opened and depth <= 0:
            return '\n'.join(out)
        if not opened and text.rstrip().endswith(';'):
            return '\n'.join(out)
    return ''


def port_rows():
    """every definition of port-windows.tsv: dict(file, line, name, windows, method, mac, join, ord)"""
    rows, seen = [], collections.Counter()
    raw = []
    for line in open(PORT, encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) < 7 or c[0] == 'file':
            continue
        raw.append(c)
    raw.sort(key=lambda c: (c[0], c[2], int(c[1]) if c[1].isdigit() else 0))
    for c in raw:
        k = (c[0], c[2])
        rows.append(dict(file=c[0], line=int(c[1]) if c[1].isdigit() else 0, name=c[2], windows=c[3].zfill(8) if c[3] else '',
                         method=c[4], mac=c[5], join=c[6], ord=seen[k]))
        seen[k] += 1
    return rows


def load_rules(path=RULES):
    rules = []
    if os.path.exists(path):
        for n, line in enumerate(open(path, encoding='utf-8'), 1):
            if line.startswith('#') or not line.strip():
                continue
            c = line.rstrip('\n').split('\t')
            if len(c) < 3 or c[0] not in ('file', 'class', 'name', 'win', 'win-replaced', 'win-notneeded', 'win-unreached', 'own-replaced', 'own-notneeded') or not c[2].strip():
                sys.exit('%s:%d: a rule is kind, pattern, reason, date (kind file / class / name / win; the reason is required)' % (path, n))
            rules.append((c[0], c[1], c[2], re.compile(c[1]) if c[0] == 'name' else None))
    return rules


def rule_for(rules, row):
    rel = row['file'].replace('native/src/', '', 1)
    cls = class_of(row['name'])
    for kind, pat, reason, rx in rules:
        if (kind == 'file' and fnmatch.fnmatchcase(rel, pat)) or (kind == 'class' and cls == pat) or (kind == 'name' and rx.search(row['name'])):
            return kind, pat, reason
    return None


def load_answers(path=ANSWERS):
    out = collections.OrderedDict()
    if os.path.exists(path):
        for line in open(path, encoding='utf-8'):
            if line.startswith('#') or not line.strip():
                continue
            c = (line.rstrip('\n').split('\t') + [''] * 7)[:7]
            out[(c[0], c[1], int(c[2] or 0))] = dict(answer=c[3], windows=c[4], evidence=c[5], tool=c[6])
    return out


def save_answers(answers, path=ANSWERS):
    tmp = path + '.new'
    with open(tmp, 'w', encoding='utf-8') as f:
        f.write('# file\tname\tord\tanswer\twindows\tevidence\ttool (phase 6k; written by the passes through tools/names/ledger.py)\n')
        for (fl, name, o), a in sorted(answers.items()):
            f.write('%s\t%s\t%d\t%s\t%s\t%s\t%s\n' % (fl, name, o, a['answer'], a['windows'], a['evidence'].replace('\t', ' '), a['tool']))
    os.replace(tmp, path)


def put(answers, row, answer, windows, evidence, tool, replace=False):
    """a pass records an answer; an answer already there stays unless replace (returns True when written)"""
    assert answer in KINDS and answer != 'open', answer
    k = (row['file'], row['name'], row['ord'])
    if k in answers and not replace:
        return False
    answers[k] = dict(answer=answer, windows=windows, evidence=evidence, tool=tool)
    return True


def refnames():
    """(file, name, ord) -> the reference symbol tools/names/portmade.py found for a definition (exact signature)"""
    out = {}
    p = os.path.join(N, 'port-refnames.tsv')
    if os.path.exists(p):
        for line in open(p, encoding='utf-8'):
            c = line.rstrip('\n').split('\t')
            if len(c) >= 4 and not line.startswith('#'):
                out[(c[0], c[1], int(c[2]))] = c[3]
    return out


def locked_names():
    out = {}
    for line in open(os.path.join(N, 'locked.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 2 and not line.startswith('#'):
            out[c[0].zfill(8)] = c[1]
    return out


_starts = None


def function_starts():
    """the Windows functions the export knows (address -> body bytes)"""
    global _starts
    if _starts is None:
        _starts = {}
        p = os.path.join(ROOT, 'scratch/downloads/sc4-research-win/artifacts/code/SimCity4-deep/functions.tsv')
        for line in open(p, encoding='utf-8', errors='replace'):
            c = line.split('\t')
            if c[0] != 'address' and len(c) > 2:
                _starts[c[0].zfill(8)] = int(c[2]) if c[2].isdigit() else 0
    return _starts


def build(rows=None, answers=None, rules=None, quiet=False):
    """the ledger rows (recovered code with no Windows address in the map, plus those a pass of this phase answered)
    and the problems found: (kind, text)"""
    rows = port_rows() if rows is None else rows
    answers = load_answers() if answers is None else answers
    rules = load_rules() if rules is None else rules
    lock = locked_names()
    starts = function_starts()
    base = None
    if os.path.exists(BASE):
        base = {tuple(l.rstrip('\n').split('\t')[:2]) + (int(l.rstrip('\n').split('\t')[2]),) for l in open(BASE, encoding='utf-8') if l.strip()}
    problems, out = [], []
    # a rule must not hide code that has a Windows function
    hit = collections.Counter()
    for r in rows:
        if r['windows'] and r['join'] != 'alias':
            m = rule_for(rules, r)
            if m:
                hit[m[:2]] += 1
                if hit[m[:2]] == 1:
                    problems.append(('rule', 'rule %s %s covers %s, which the map pairs with Windows 0x%s' % (m[0], m[1], r['name'], r['windows'])))
    bad_rules = set(hit)
    used = set()
    for r in rows:
        if source_dir(r['file']) in PORT_ONLY:
            continue
        k = (r['file'], r['name'], r['ord'])
        a = answers.get(k)
        if a:
            used.add(k)
        if r['windows'] and not (a and r['join'] == 'alias'):
            if a is None and (base is None or k not in base):
                continue  # paired by 6h: not a row of this ledger
            row = dict(r, answer='paired', evidence='the name map (%s)' % (r['method'] or r['join']), tool='map', windows=r['windows'])
        elif a:
            row = dict(r, **a)
            if a['answer'] in ('paired', 'folded'):
                w = a['windows'].split(',')[0].zfill(8)
                if w not in starts:
                    problems.append(('pair', '%s: 0x%s is not the start of a Windows function' % (r['name'], w)))
                    row.update(answer='open', evidence='refused: ' + a['evidence'])
                elif a['answer'] == 'paired' and w in lock and plain(lock[w].partition('(')[0]) != plain(r['name']) \
                        and 'same function as' not in a['evidence'] and 'a template the Windows build compiled' not in a['evidence']:
                    problems.append(('pair', '%s: Windows 0x%s is %s in the locked map' % (r['name'], w, lock[w])))
                    row.update(answer='open', evidence='refused: ' + a['evidence'])
        else:
            m = rule_for(rules, r)
            if m and m[:2] not in bad_rules:
                row = dict(r, answer='unnecessary', windows='', evidence='rule %s %s: %s' % m, tool='unnecessary.tsv')
            else:
                row = dict(r, answer='open', windows='', evidence='', tool='')
        out.append(row)
    stale = [k for k in answers if k not in used]
    if stale and not quiet:
        problems.append(('stale', '%d answers name a definition the port no longer has (first: %s %s)' % (len(stale), stale[0][0], stale[0][1])))
    return out, problems


def write(ledger):
    if not os.path.exists(BASE):
        with open(BASE, 'w', encoding='utf-8') as f:
            for r in ledger:
                f.write('%s\t%s\t%d\n' % (r['file'], r['name'], r['ord']))
    with open(LEDGER, 'w', encoding='utf-8') as f:
        f.write('file\tline\tname\tord\tanswer\twindows\tevidence\ttool\n')
        for r in ledger:
            f.write('%s\t%d\t%s\t%d\t%s\t%s\t%s\t%s\n' % (r['file'], r['line'], r['name'], r['ord'], r['answer'], r['windows'], r['evidence'], r['tool']))


def table(ledger):
    t = collections.defaultdict(collections.Counter)
    for r in ledger:
        t[source_dir(r['file'])][r['answer']] += 1
    lines = ['%-10s %6s' % ('dir', 'rows') + ''.join(' %11s' % k for k in KINDS)]
    total = collections.Counter()
    for d in sorted(t, key=lambda k: -sum(t[k].values())):
        total.update(t[d])
        lines.append('%-10s %6d' % (d, sum(t[d].values())) + ''.join(' %11d' % t[d][k] for k in KINDS))
    n = sum(total.values())
    lines.append('%-10s %6d' % ('total', n) + ''.join(' %11d' % total[k] for k in KINDS))
    lines.append('answered %d of %d (%.1f%%); open %d' % (n - total['open'], n, 100.0 * (n - total['open']) / n if n else 0.0, total['open']))
    return '\n'.join(lines)


def check():
    """the controls: a wrong pair and a wrong rule must both be refused"""
    rows = port_rows()
    answers = load_answers()
    lock = locked_names()
    victim = next(r for r in rows if not r['windows'] and source_dir(r['file']) not in PORT_ONLY)
    taken = next(a for a, n in sorted(lock.items()) if plain(n.partition('(')[0]) != plain(victim['name']))
    planted = collections.OrderedDict(answers)
    planted[(victim['file'], victim['name'], victim['ord'])] = dict(answer='paired', windows=taken, evidence='planted', tool='check')
    _, problems = build(rows, planted, quiet=True)
    ok1 = any(k == 'pair' and victim['name'] in t for k, t in problems)
    paired = next(r for r in rows if r['windows'] and r['join'] == 'name' and '::' in r['name'])
    rules = load_rules() + [('class', class_of(paired['name']), 'planted', None)]
    led, problems = build(rows, answers, rules, quiet=True)
    ok2 = any(k == 'rule' and class_of(paired['name']) in t for k, t in problems) and not any(
        r['answer'] == 'unnecessary' and r['evidence'].startswith('rule class %s:' % class_of(paired['name'])) for r in led)
    print('control, planted wrong pair (%s at 0x%s = %s): %s' % (victim['name'], taken, lock[taken], 'refused' if ok1 else 'ACCEPTED'))
    print('control, planted wrong rule (class %s, paired in the map): %s' % (class_of(paired['name']), 'refused' if ok2 else 'ACCEPTED'))
    return 0 if ok1 and ok2 else 1


if __name__ == '__main__':
    if sys.argv[1:2] == ['--check']:
        sys.exit(check())
    ledger, problems = build()
    if sys.argv[1:2] == ['--open']:
        want = sys.argv[2] if len(sys.argv) > 2 else None
        for r in ledger:
            if r['answer'] == 'open' and (want is None or source_dir(r['file']) == want):
                print('%s:%d\t%s' % (r['file'], r['line'], r['name']))
        sys.exit(0)
    write(ledger)
    print(table(ledger))
    for kind, text in problems:
        print('PROBLEM (%s): %s' % (kind, text))
    sys.exit(1 if any(k in ('pair', 'rule') for k, _ in problems) else 0)
