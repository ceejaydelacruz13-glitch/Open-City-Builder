#!/usr/bin/env python3
# Phase 6l: open Windows (GOG 1.1.641) functions answered by what they are a copy of.
#  1. creators   a function the class-ID pass names "creator of X" (operator new + X's constructor) is wired to the port's
#                GZCOM_CreateX, the definition that builds the object (not the weak SC4_UNWIRED fallback in GZCOM.cpp,
#                which made every creator a two-definition name the other passes skip); `covered` when the port builds
#                X directly (new / make_unique outside the creator files: its own city-class factory). Checked: the constructor the
#                Windows creator calls (win_small.py) must belong to X too when it is named. A class whose only port
#                creator is the fallback goes to re/names/family-creators-missing.tsv (the port cannot create it by ID).
#  2. families   structural copies (the decompile with addresses, numbers and variable names blanked, >= MIN_LINES lines,
#                >= MIN_BYTES bytes): a family whose answered members agree on one answer that is not `wired` (replaced,
#                covered, compiler, not-needed, unreached) by >= 2 of them, and has no member wired by hand, gives that
#                answer to its open members. Library template copies (the STLport tree erase, node allocators) are the
#                bulk.
#  3. suspects   members of such a family that a pass wired to port code, and creators a pass wired to anything but
#                a GZCOM creator: re/names/family-suspects.tsv, to read (a
#                template copy wired to a port function is usually the caller's inlined loop, not the function).
# Control for 2: every answered non-wired member is hidden in turn and predicted from the rest of its family; answers are
# written only at >= 95% right with >= 50 tried. Windows data and the port's source only.
#   python3 -I tools/names/win_family.py [--dry]      WIN_FAMILY_LIST=1 prints each answering family with its seeds
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402
import winport  # noqa: E402

DRY = '--dry' in sys.argv
TOOL = 'win_family.py'
MIN_LINES = int(os.environ.get('WIN_FAMILY_LINES', '8'))
MIN_BYTES = int(os.environ.get('WIN_FAMILY_BYTES', '24'))   # short wrappers look alike whatever they wrap
S = winport.State(TOOL)
hand = {}
for c in W.rows(os.path.join(W.N, 'win-hand.tsv'), skip=0):
    if len(c) > 1:
        hand[W.a8(c[0])] = c[1]
answers_by = collections.defaultdict(dict)        # address -> tool -> answer row
for r in W.load_answers():
    answers_by[r['address']][r['tool']] = r


# ---- 1. creators
def creator_defs():
    out = collections.defaultdict(list)
    for f, line, name, _ in W.port_defs():
        short = name.rsplit('::', 1)[-1]               # some creators sit in namespace gzcom
        if short.startswith('GZCOM_Create'):
            body = winport.def_body_lines(S, f, line)
            text = '\n'.join(S.text(f)[line - 1:line - 1 + body])
            stub = 'SC4_UNWIRED' in text or '__attribute__((weak))' in S.text(f)[line - 1]
            out[short[len('GZCOM_Create'):]].append((f, line, name, stub))
    return out


def direct_constructions():
    """class -> the first place the port builds it with new / make_unique outside the GZCOM creator files"""
    rx = re.compile(r'\bnew\s+(?:\w+::)*(\w+)\s*[({]|make_(?:unique|shared)<(?:\w+::)*(\w+)>')
    out = {}
    src = os.path.join(W.ROOT, 'native', 'src')
    for d, _, files in sorted(os.walk(src)):
        if os.sep + 'gzcom_creators' in d:
            continue
        for fn in sorted(files):
            if not fn.endswith(('.cpp', '.h')) or fn.startswith('GZCOM'):
                continue
            path = os.path.join(d, fn)
            rel = os.path.relpath(path, W.ROOT)
            for i, l in enumerate(open(path, encoding='utf-8', errors='replace'), 1):
                for m in rx.finditer(l.split('//')[0]):
                    out.setdefault(m.group(1) or m.group(2), '%s:%d' % (rel, i))
    return out


cdefs = creator_defs()
built = direct_constructions()
creator_answers, missing, creator_bad, creator_suspects, checked = [], [], [], [], 0
for w, c in S.ledger.items():
    if len(c) < 4 or not c[3].startswith('creator of '):
        continue
    if not S.is_open(w):
        if c[4] == 'wired' and w not in hand and 'GZCOM_Create' not in c[5]:
            creator_suspects.append((w, c[5], c[7] if len(c) > 7 else '', 'creator of ' + c[3].split()[2], 0, ''))
        continue
    k = c[3][len('creator of '):].split()[0]
    ctor = ''
    for r in answers_by[w].values():
        m = re.search(r'with the constructor [0-9a-f]+ \(([\w:]+)::~?\w+\)', r['role'] + ' ' + r['evidence'])
        if m:
            ctor = m.group(1)
    checked += bool(ctor)
    if ctor and ctor.split('::')[-1] != k:
        creator_bad.append((w, k, ctor))
        continue
    real = [d for d in cdefs.get(k, []) if not d[3]]
    if len(real) == 1:
        f, line, name, _ = real[0]
        creator_answers.append(dict(address=w, answer='wired', port='%s:%d %s' % (f, line, name),
                                    evidence='creator of %s (class ID registration%s) = the port\'s GZCOM creator'
                                             % (k, ', constructor ' + ctor if ctor else '')))
    elif k in built and 'GZCOM_Create' + k in S.text(built[k].rsplit(':', 1)[0])[int(built[k].rsplit(':', 1)[1]) - 1]:
        creator_answers.append(dict(address=w, answer='wired', port='%s GZCOM_Create%s' % (built[k], k),
                                    evidence='creator of %s (class ID registration%s) = the port\'s GZCOM creator (in a '
                                             'namespace the definition index misses)' % (k, ', constructor ' + ctor if ctor else '')))
    elif k in built:
        creator_answers.append(dict(address=w, answer='covered',
                                    evidence='creator of %s (class ID registration%s); the port builds it directly at %s'
                                             % (k, ', constructor ' + ctor if ctor else '', built[k])))
    else:
        missing.append((w, S.sizes.get(w, 0), k, 'fallback only' if cdefs.get(k) else 'no creator', ctor))
with open(os.path.join(W.N, 'family-creators-missing.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\tbytes\tclass\tport creator\twindows constructor\n')
    for row in sorted(missing):
        fh.write('%s\t%d\t%s\t%s\t%s\n' % row)


# ---- 2. families
BLANK = [(re.compile(r'\b(?:FUN|DAT|PTR_DAT|PTR|LAB|PTR_FUN|switchD|caseD|thunk_FUN)_[0-9a-f]+\w*'), 'X'),
         (re.compile(r'0x[0-9a-f]+|\b\d+\.\d+(?:e[-+]?\d+)?|\b\d+\b'), 'K'),
         (re.compile(r'\b(?:param|local|[a-z]{1,3}Stack|[a-z]{1,4}Var|in_|extraout_|unaff_)\w*'), 'V')]


def norm(a):
    lines = [l for l in W.decompile(a).split('\n')[1:] if l.strip() and not l.lstrip().startswith('/*')]
    t = '\n'.join(lines)
    for rx, rep in BLANK:
        t = rx.sub(rep, t)
    return t, len(lines)


fam = collections.defaultdict(list)
for w, c in S.ledger.items():
    if int(w, 16) >= winport.LIBRARY_START or S.sizes.get(w, 0) < MIN_BYTES or len(c) < 5:
        continue
    try:
        t, n = norm(w)
    except (OSError, ValueError):
        continue
    if n >= MIN_LINES:
        fam[t].append(w)


def answer_of(w):
    return hand.get(w) or S.ledger[w][4]


def predict(members, skip=None):
    """the family's answer from its answered members (skip one), or None"""
    kinds = collections.Counter()
    for m in members:
        if m == skip:
            continue
        a = answer_of(m)
        if a == 'wired' and hand.get(m) == 'wired':
            return None                   # a member read by hand as game code: not a template family
        if a not in ('open', 'wired', '') and not S.ledger[m][3].startswith('creator of '):
            kinds[a] += 1
    if len(kinds) != 1:
        return None
    k, n = kinds.most_common(1)[0]
    return k if n >= 2 else None


ok = bad = 0
for t, members in fam.items():
    if len(members) < 3:
        continue
    for m in members:
        a = answer_of(m)
        if a in ('open', 'wired', '') or S.ledger[m][3].startswith('creator of '):
            continue
        p = predict(members, skip=m)
        if p is None:
            continue
        if p == a:
            ok += 1
        else:
            bad += 1
            if bad <= 8:
                print('control wrong: %s is %s, family says %s' % (m, a, p))

fam_answers, suspects = [], []
for t, members in fam.items():
    if len(members) < 2:
        continue
    p = predict(members)
    if p is None:
        continue
    seeds = sorted(m for m in members if answer_of(m) == p)
    if os.environ.get('WIN_FAMILY_LIST') and any(S.is_open(m) for m in members):
        print('FAMILY %s open %d of %d, %d lines, %d bytes, seeds %s: %s' % (p, sum(S.is_open(m) for m in members),
              len(members), t.count('\n') + 1, S.sizes.get(members[0], 0), ', '.join(seeds[:2]),
              ' | '.join(x.strip() for x in t.split('\n')[2:7])[:150]))
    for m in members:
        if S.is_open(m) and not S.ledger[m][3].startswith('creator of '):
            fam_answers.append(dict(address=m, answer=p,
                                    evidence='structural copy (%d members) of %s, answered %s'
                                             % (len(members), ', '.join(seeds[:3]), p)))
        elif answer_of(m) == 'wired' and m not in hand:
            suspects.append((m, S.ledger[m][5], S.ledger[m][7] if len(S.ledger[m]) > 7 else '', p, len(members),
                             ', '.join(seeds[:3])))
suspects += creator_suspects
with open(os.path.join(W.N, 'family-suspects.tsv'), 'w', encoding='utf-8') as fh:
    fh.write('windows\twired to\tby\tfamily answer\tfamily size\tseeds\n')
    for row in sorted(suspects):
        fh.write('%s\t%s\t%s\t%s\t%d\t%s\n' % row)

print('creators: %d answered (%d covered by a direct construction; %d checked against their constructor), %d missing in the port (family-creators-missing.tsv), '
      '%d with a constructor of another class, %d wired elsewhere by a pass (suspects)'
      % (len(creator_answers), sum(r['answer'] == 'covered' for r in creator_answers), checked, len(missing), len(creator_bad), len(creator_suspects)))
for row in creator_bad[:5]:
    print('  creator check failed: %s class %s constructor %s' % row)
print('families: %d answers by kind %s; %d suspects (family-suspects.tsv)'
      % (len(fam_answers), dict(collections.Counter(r['answer'] for r in fam_answers)), len(suspects)))
print('control (answered members hidden in turn): %d right, %d wrong' % (ok, bad))
good = ok >= 50 and ok * 100 >= 95 * (ok + bad)
if DRY:
    sys.exit(0)
W.write_answers(TOOL, creator_answers + (fam_answers if good else []))
print('written %d creators%s' % (len(creator_answers), ' + %d family answers' % len(fam_answers) if good
                                 else '; family control below 95%: no family answers'))
