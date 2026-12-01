#!/usr/bin/env python3
# Phase 6l, shared state of the pairing passes: the ledger, the Windows-port pairs known so far, both builds' call
# sequences and the port-side checks (body size, parameter bytes against `ret N`). Windows data and the port's source only.
import collections
import os
import re

import winlib as W

LIBRARY_START = 0x009dc000
MAX_CALLERS = 8
HELPER_CLASSES = ('cRZAutoRefCount::', 'cRZSysServPtr::', 'cSCPropertyHelp::', 'SCLuaTableRef::', 'SC4Percentage::',
                  'cRZString::', 'cRZBaseString::', 'cS3DVector', 'SC4Rect')


class State:
    def __init__(self, tool):
        self.tool = tool
        self.ledger = {}
        for c in W.rows(W.LEDGER):
            c = list(c)
            if len(c) > 7 and c[7] == tool:
                c[4], c[5] = 'open', ''
            self.ledger[c[0]] = c
        self.defs, self.loc = {}, {}
        self.win_of_port = collections.defaultdict(set)
        self.port_of_win = {}
        for f, line, name, win in W.port_defs():
            if name not in self.defs:
                self.defs[name] = '%s:%d %s' % (f, line, name)
                self.loc[name] = (f, line)
            if win:
                self.win_of_port[name].add(win)
                self.port_of_win.setdefault(win, name)
        for a, c in self.ledger.items():
            if len(c) > 5 and c[4] == 'wired' and c[5] and ' ' in c[5]:
                name = c[5].split(' ', 1)[1]
                self.win_of_port[name].add(a)
                self.port_of_win.setdefault(a, name)
        self.def_count = collections.Counter(name for _, _, name, _ in W.port_defs())
        self.callers_of = collections.defaultdict(set)
        wseq = collections.defaultdict(list)
        for c in W.rows(os.path.join(W.DEEP, 'calls.tsv')):
            if len(c) < 3 or len(c[2]) > 8:
                continue
            self.callers_of[W.a8(c[2])].add(W.a8(c[0]))
            wseq[W.a8(c[0])].append((int(c[1], 16), W.a8(c[2])))
        dyn = os.environ.get('WIN_DYN') and os.path.exists(os.path.join(W.N, 'run-edges-win.tsv'))
        if dyn:       # run-time calls (tools/names/run_edges.py), virtual calls included, at their call-site address
            for c in W.rows(os.path.join(W.N, 'run-edges-win.tsv')):
                self.callers_of[c[2]].add(c[0])
                wseq[c[0]].append((int(c[1], 16) - 5, c[2]))
        self.wseq = {}
        for k, v in wseq.items():
            seen, out = set(), []
            for _, t in sorted(v):
                if t not in seen:
                    seen.add(t)
                    out.append(t)
            self.wseq[k] = out
        self.pseq = collections.defaultdict(list)
        self.pcallers = collections.defaultdict(set)
        for c in W.rows(os.path.join(W.N, 'port-calls.tsv')):
            if len(c) > 5 and c[4] == 'call' and c[5] in self.defs and not c[5].startswith('std::'):
                self.pcallers[c[5]].add(c[2])
                if c[5] not in self.pseq[c[2]]:
                    self.pseq[c[2]].append(c[5])
        if dyn and os.path.exists(os.path.join(W.N, 'run-edges-port.tsv')):
            extra = collections.defaultdict(list)
            for c in W.rows(os.path.join(W.N, 'run-edges-port.tsv')):
                if c[2] in self.defs and not c[2].startswith('std::'):
                    self.pcallers[c[2]].add(c[0])
                    extra[c[0]].append((int(c[1], 16), c[2]))
            for caller, lst in extra.items():
                for _, callee in sorted(lst):
                    if callee not in self.pseq[caller]:
                        self.pseq[caller].append(callee)     # after the source-order calls: order is approximate
        self.sizes = W.functions()
        self.pops = W.pops()
        self._src, self._bl, self._ab = {}, {}, {}

    def is_open(self, a):
        c = self.ledger.get(a)
        return bool(c) and len(c) > 4 and c[4] == 'open'

    def port_candidate(self, name):
        return self.def_count[name] == 1 and not name.startswith(HELPER_CLASSES)

    def text(self, f):
        if f not in self._src:
            self._src[f] = open(os.path.join(W.ROOT, f), encoding='utf-8', errors='replace').read().split('\n')
        return self._src[f]

    def body_lines(self, name):
        if name not in self._bl:
            f, line = self.loc[name]
            text, i = self.text(f), line - 1
            depth, n = 0, 0
            for k in range(i, min(len(text), i + 400)):
                depth += text[k].count('{') - text[k].count('}')
                n += 1
                if depth <= 0 and '{' in ''.join(text[i:k + 1]):
                    break
            self._bl[name] = n
        return self._bl[name]

    def port_arg_bytes(self, name):
        if name not in self._ab:
            f, line = self.loc[name]
            blob = ' '.join(self.text(f)[line - 1:line + 11])
            meth = name.rsplit('::', 1)[-1]
            m = re.search(re.escape(meth) + r'\s*\(', blob)
            r = None
            if m:
                k, depth = m.end() - 1, 0
                for e in range(k, len(blob)):
                    if blob[e] == '(':
                        depth += 1
                    elif blob[e] == ')':
                        depth -= 1
                        if depth == 0:
                            args = re.sub(r'=\s*[^,)]+', '', blob[k:e + 1])
                            args = re.sub(r'\b(?!const\b|unsigned\b|signed\b|long\b|std::)[A-Za-z_]\w*\s*([,)])', r'\1', args)
                            r = W.arg_bytes(args)
                            break
            self._ab[name] = r
        return self._ab[name]

    def fits(self, w, p):
        """size and `ret N` agree (a cdecl / static function pops nothing whatever it takes)"""
        n = self.body_lines(p)
        s = self.sizes.get(w, 0)
        if s > 40 and n <= 2:
            return False
        if s < 24 and n >= 30:
            return False
        pa = self.port_arg_bytes(p)
        if w in self.pops and pa is not None and self.pops[w] not in (pa, 0):
            return False
        return True

    def owner_strong(self, w):
        """True when the owner comes from the class tables (a slot, a constructor storing it, a creator), not from callers"""
        c = self.ledger.get(w)
        return bool(c) and len(c) > 3 and c[3].startswith(('slot', 'stores', 'creator'))

    def owner(self, w):
        c = self.ledger.get(w)
        o = c[2] if c and len(c) > 2 else ''
        return '' if o.startswith(('fn ', 'table_')) else o


def def_body_lines(S, f, line):
    text, i = S.text(f), line - 1
    depth, n = 0, 0
    for k in range(i, min(len(text), i + 400)):
        depth += text[k].count('{') - text[k].count('}')
        n += 1
        if depth <= 0 and '{' in ''.join(text[i:k + 1]):
            break
    return n


def def_arg_bytes(S, f, line, name):
    blob = ' '.join(S.text(f)[line - 1:line + 11])
    meth = name.rsplit('::', 1)[-1]
    m = re.search(re.escape(meth) + r'\s*\(', blob)
    if not m:
        return None
    k, depth = m.end() - 1, 0
    for e in range(k, len(blob)):
        if blob[e] == '(':
            depth += 1
        elif blob[e] == ')':
            depth -= 1
            if depth == 0:
                args = re.sub(r'=\s*[^,)]+', '', blob[k:e + 1])
                args = re.sub(r'\b(?!const\b|unsigned\b|signed\b|long\b|std::)[A-Za-z_]\w*\s*([,)])', r'\1', args)
                return W.arg_bytes(args)
    return None


def paired_definitions(S):
    """(file, line) of every port definition the map or a wired answer pairs with a Windows function"""
    out = {(f, line) for f, line, _, win in W.port_defs() if win}
    for c in S.ledger.values():
        if len(c) > 5 and c[4] == 'wired' and ' ' in c[5]:
            f, line = c[5].split(' ', 1)[0].rsplit(':', 1)
            out.add((f, int(line)))
    return out


class VSlots:
    """virtual-call slot offsets in call order: Windows from the decompile, port from its vcalls and its class layouts"""
    VC = re.compile(r'\(\*\*\(code \*\*\)\((?:[^()]|\([^()]*\))*?\+ (0x[0-9a-f]+)\)\)\s*\(')

    def __init__(self, S):
        import math
        self.S, self._wo = S, {}
        slot_of = collections.defaultdict(set)
        for c in W.rows(os.path.join(W.N, 'port-vtables.tsv')):
            if len(c) > 4 and c[1] == '0' and c[3].isdigit():
                slot_of[(c[0], c[4])].add(int(c[3]) * 4)
        self.pcalls = collections.defaultdict(list)
        for c in W.rows(os.path.join(W.N, 'port-calls.tsv')):
            if len(c) > 5 and c[4] == 'vcall' and '::' in c[5]:
                k, m = c[5].rsplit('::', 1)
                offs = slot_of.get((k, m)) or slot_of.get((k.split('::')[-1], m))
                if offs and len(offs) == 1:
                    self.pcalls[c[2]].append(next(iter(offs)))
        df, n = collections.Counter(), 0
        for w in S.sizes:
            if int(w, 16) < LIBRARY_START:
                o = self.woffs(w)
                if o:
                    n += 1
                    df.update(set(o))
        self.wt = {k: math.log((n + 1) / (1 + v)) for k, v in df.items()}
        self.wt_default = math.log(n + 1)

    def woffs(self, w):
        if w not in self._wo:
            self._wo[w] = [int(x, 16) for x in self.VC.findall(W.decompile(w))][:60]
        return self._wo[w]

    def weight(self, off):
        return self.wt.get(off, self.wt_default)

    def score(self, w, y):
        """weighted common run of offsets minus half the weight only one side has; None when either side has under 2"""
        a, b = self.woffs(w), self.pcalls.get(y, [])[:60]
        if len(a) < 2 or len(b) < 2:
            return None
        common = lcs(a, b)
        ca = collections.Counter(common)
        s = sum(self.weight(x) for x in common)
        s -= 0.5 * sum(self.weight(x) * max(0, k - ca[x]) for x, k in collections.Counter(a).items())
        s -= 0.5 * sum(self.weight(x) * max(0, k - ca[x]) for x, k in collections.Counter(b).items())
        return s


def lcs(a, b):
    if not a or not b:
        return []
    m = [[0] * (len(b) + 1) for _ in range(len(a) + 1)]
    for i in range(len(a) - 1, -1, -1):
        for j in range(len(b) - 1, -1, -1):
            m[i][j] = m[i + 1][j + 1] + 1 if a[i] == b[j] else max(m[i + 1][j], m[i][j + 1])
    out, i, j = [], 0, 0
    while i < len(a) and j < len(b):
        if a[i] == b[j]:
            out.append(a[i])
            i += 1
            j += 1
        elif m[i + 1][j] >= m[i][j + 1]:
            i += 1
        else:
            j += 1
    return out


class Content:
    """distinctive values (IDs, floats) and string literals of both sides, as win_content.py reads them"""

    def __init__(self, S):
        import math
        import win_content as WC
        self.WC = WC
        self.idx = WC.port_index()
        self.holds = collections.defaultdict(set)
        for x, ds in self.idx.items():
            for _, _, name, _ in ds:
                self.holds[name].add(x)
        self.strs = W.strings()
        pstr = collections.defaultdict(set)
        for name, (f, line) in S.loc.items():
            try:
                body = WC.cmp.body_at(os.path.join(W.ROOT, f), line)
            except (OSError, IndexError):
                continue
            for s in re.findall(r'"((?:\\.|[^"\\]){4,})"', body):
                pstr[s].add(name)
                self.holds[name].add(('s', s))
        self.df = {x: len({d[2] for d in ds}) for x, ds in self.idx.items()}
        for s, names in pstr.items():
            self.df[('s', s)] = len(names)
        n = len(S.defs) + 1
        self.wt = {x: math.log(n / v) for x, v in self.df.items()}
        self._wv = {}

    def wvals(self, w):
        if w not in self._wv:
            WC = self.WC
            v = {x for x in WC.win_values(w) if WC.in_port(x) and not WC.idiom(x)}
            v |= {('s', s) for s in self.strs.get(w, []) if len(s) >= 4 and ('s', s) in self.df}
            self._wv[w] = {x for x in v if x in self.wt}
        return self._wv[w]

    def score(self, w, y):
        """the rarity weight of the values both hold; None when W holds none"""
        v = self.wvals(w)
        if not v:
            return None
        return sum(self.wt[x] for x in v if x in self.holds.get(y, ()))


class Globals:
    """the Windows build's globals (.data / .bss, from 0x00b07000) and the port identifiers they are, learned from the
    paired functions: a global G and an identifier T go together when T is in at least SHARE of the port functions whose
    Windows functions use G, in at least MIN_PAIRS of them, and is the rarest such identifier"""
    DAT = re.compile(r'\b(?:DAT|PTR_DAT|PTR)_00([0-9a-f]{6})\b')
    IDENT = re.compile(r'\b([A-Za-z_]\w*(?:::\w+)*)\b')
    SKIP = {'if', 'for', 'while', 'return', 'const', 'auto', 'static_cast', 'reinterpret_cast', 'nullptr', 'true',
            'false', 'int', 'float', 'bool', 'void', 'std', 'uint32_t', 'int32_t', 'this', 'else', 'break', 'continue',
            'unsigned', 'char', 'double', 'size_t', 'std::uint32_t', 'std::int32_t', 'sizeof', 'case', 'default'}

    def __init__(self, S, share=0.8, min_pairs=3):
        import math
        self.S, self._wg, self._pt = S, {}, {}
        uses = collections.defaultdict(list)
        df = collections.Counter()
        for w, p in S.port_of_win.items():
            if S.def_count.get(p) != 1 or p not in S.loc:
                continue
            g = self.wglobals(w)
            if not g:
                continue
            t = self.ptokens(p)
            for x in g:
                uses[x].append(t)
        for p in S.loc:
            if S.def_count.get(p) == 1:
                df.update(self.ptokens(p))
        n = len(S.loc) + 1
        self.map = {}
        for x, bags in uses.items():
            if len(bags) < min_pairs:
                continue
            cnt = collections.Counter(t for b in bags for t in b)
            best = [(c / len(bags), -df[t], t) for t, c in cnt.items() if c >= share * len(bags)]
            if best:
                best.sort(reverse=True)
                t = best[0][2]
                self.map[x] = (t, math.log(n / max(1, df[t])))

    def wglobals(self, w):
        if w not in self._wg:
            self._wg[w] = {int(x, 16) for x in self.DAT.findall(W.decompile(w)) if int(x, 16) >= 0xb07000}
        return self._wg[w]

    def ptokens(self, p):
        if p not in self._pt:
            f, line = self.S.loc[p]
            text = self.S.text(f)
            i, depth, out = line - 1, 0, []
            for k in range(i, min(len(text), i + 400)):
                code = text[k].split('//')[0]
                out.append(code)
                depth += code.count('{') - code.count('}')
                if depth <= 0 and '{' in ''.join(out):
                    break
            self._pt[p] = set(self.IDENT.findall(' '.join(out))) - self.SKIP
        return self._pt[p]

    def score(self, w, y):
        """rarity weight of W's mapped globals y's body names, minus half the weight it lacks; None without any"""
        g = [self.map[x] for x in self.wglobals(w) if x in self.map]
        if not g or y not in self.S.loc:
            return None
        t = self.ptokens(y)
        return sum(wt for tok, wt in g if tok in t) - 0.5 * sum(wt for tok, wt in g if tok not in t)


class Shapes:
    """machine-code shape of both builds (tools/names/shapes.py): a similarity that survives the change of compiler"""

    def __init__(self):
        import math
        self.log1p = math.log1p
        self.win = {c[0]: [int(x) for x in c[1:]] for c in W.rows(os.path.join(W.N, 'shape-win.tsv'))}
        self.port = {c[0]: [int(x) for x in c[2:]] for c in W.rows(os.path.join(W.N, 'shape-port.tsv'))}

    def distance(self, w, y):
        a, b = self.win.get(w), self.port.get(y)
        if not a or not b:
            return None
        return sum(abs(self.log1p(x) - self.log1p(z)) for x, z in zip(a, b))

    def score(self, w, y):
        """3 at equal shapes, falling to 0 at a distance of 3; None when a side is missing or W is tiny"""
        d = self.distance(w, y)
        if d is None or self.win[w][0] < 12:
            return None
        return max(0.0, 3.0 - d)
