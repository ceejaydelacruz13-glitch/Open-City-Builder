#!/usr/bin/env python3
# Phase 6l pre-pass (s122): open Windows functions whose decompile is near-identical to answered library / compiler
# code are answered without a reader. TF-IDF over the normalized decompile (variables, labels and data names folded;
# every call shown as its locked name or its callee's ledger answer), nearest answered neighbours by cosine.
# Rule: body of at least MINT tokens, the nearest neighbour at least TH similar, and the nearest three all answered
# replaced / compiler / not-needed; the row takes the nearest one's answer.
# Hold-out (s122, 5-fold over the 7,400 answered rows, MINT 30, TH 0.9): 1,104 predicted, 98.73% in the no-port group,
# 97.19% the exact kind (the misses inside the group are replaced vs compiler).
#   python3 -I tools/names/win_nn.py          writes its answers (tool win_nn.py), then run win_ledger.py
#   python3 -I tools/names/win_nn.py --eval   the hold-out again
import collections, math, os, random, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import winlib as W  # noqa: E402

TOOL = 'win_nn.py'
MINT = int(os.environ.get('NN_MINT', '30'))
TH = float(os.environ.get('NN_TH', '0.9'))
KS = ('replaced', 'compiler', 'not-needed')

led = {}
for c in W.rows(W.LEDGER):
    if len(c) >= 5:
        k = 'open' if len(c) > 7 and c[7] == TOOL else c[4]     # its own earlier answers are not training data
        led[W.a8(c[0])] = (k, c[2], c[1])
names = W.names()

def callee(a, me):
    if a == me: return 'SELF'
    n = names.get(a)
    if n: return 'N:' + W.plain(n).split('<')[0]
    k = led.get(a, ('?',))[0]
    return 'K:' + k

def toks(a):
    t = W.decompile(a).split('\n')[2:]
    s = '\n'.join(t)
    s = re.sub(r'\b(?:thunk_)?FUN_([0-9a-f]{8})\b', lambda m: ' ' + callee(m.group(1), a) + ' ', s)
    s = re.sub(r'\b(?:pu|pi|pc|pb|ps|pp|u|i|c|b|s|f|d|l|p|ux|ix|bx|cx|dx|uVar|iVar)Var\d+\b', 'V', s)
    s = re.sub(r'\b[a-z]{1,3}Var\d+\b', 'V', s)
    s = re.sub(r'\bparam_\d+\b', 'P', s)
    s = re.sub(r'\b(?:local|auStack|uStack|iStack|pcStack|puStack|piStack|in_stack|extraout|unaff|in)_[0-9A-Za-z_]+\b', 'L', s)
    s = re.sub(r'\b(?:LAB|code_r0x|joined_r0x|switchD|caseD|DAT|PTR|s)_[0-9a-f_A-Za-z]+\b', 'D', s)
    tk = re.findall(r'[A-Za-z_:][A-Za-z0-9_:?<>~-]*|0x[0-9a-f]+|\d+|[^\s\w]', s)
    return tk

def feats(a):
    tk = toks(a)
    f = collections.Counter()
    for n in (1, 3):
        for i in range(len(tk) - n + 1):
            f[' '.join(tk[i:i+n])] += 1
    return f, len(tk)

lab = {}
for a, (k, own, nb) in led.items():
    if k == 'open': continue
    lab[a] = 'R' if k == 'replaced' else 'O'
opn = [a for a, v in led.items() if v[0] == 'open']
allA = list(lab) + opn
F = {}; L = {}
for a in allA:
    F[a], L[a] = feats(a)
df = collections.Counter()
for a in allA:
    df.update(F[a].keys())
N = len(allA)
V = {}
for a in allA:
    v = {t: (1 + math.log(c)) * math.log(N / df[t]) for t, c in F[a].items() if df[t] > 1}
    nrm = math.sqrt(sum(x * x for x in v.values())) or 1
    V[a] = {t: x / nrm for t, x in v.items()}
inv = collections.defaultdict(list)
for a in lab:
    for t, x in V[a].items():
        inv[t].append((a, x))

def nn(a, exclude=None, k=3):
    sc = collections.Counter()
    for t, x in V[a].items():
        for b, y in inv[t]:
            if b != a and (exclude is None or b not in exclude):
                sc[b] += x * y
    return sc.most_common(k)

kind = {a: led[a][0] for a in lab}


def pred(a, exclude=None):
    top = nn(a, exclude=exclude)
    if len(top) < 3 or L[a] < MINT:
        return None
    b, s = top[0]
    if kind[b] in KS and s >= TH and all(kind[x] in KS for x, _ in top):
        return kind[b], b, s, top


if '--eval' in sys.argv:
    keys = sorted(lab)
    random.seed(7)
    random.shuffle(keys)
    n = ok = g = 0
    for i in range(5):
        fo = set(keys[i::5])
        for a in fo:
            p = pred(a, exclude=fo)
            if p:
                n += 1
                ok += kind[a] == p[0]
                g += kind[a] in KS
    print('hold-out: %d predicted, kind %.2f%%, group %.2f%%' % (n, 100.0 * ok / max(1, n), 100.0 * g / max(1, n)))
else:
    out = []
    for a in opn:
        p = pred(a)
        if p:
            k, b, s, top = p
            nm = names.get(b, '')
            out.append(dict(address=a, answer=k, evidence='nearest answered body %s%s (%s, similarity %.2f); the nearest three all %s' % (
                b, ' ' + W.plain(nm) if nm else '', k, s, '/'.join(sorted({kind[x] for x, _ in top})))))
    W.write_answers(TOOL, out)
    print('%d answers' % len(out), collections.Counter(r['answer'] for r in out))
