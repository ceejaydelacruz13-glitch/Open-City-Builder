#!/usr/bin/env python3
# Phase 6k step 2: port functions that are a named slot of a paired Windows class table. The name map names a Windows
# function from its slots only when every slot says one name, so two kinds stay unnamed there although the table
# pairing already answers them:
#   - a function all of whose named slots say one name but which also sits in a table that is not paired -> paired
#   - one Windows body in the slots of several methods (the linker folded identical functions, or a derived class keeps
#     the base's body where the reference build compiled its own copy) -> folded; the stub's meaning is read from the
#     disassembly and set against the port body (same / differs / not judged)
#   python3 -I tools/names/slot_answers.py             writes answers (re/names/answers.tsv) and re/names/additions.tsv
#   python3 -I tools/names/slot_answers.py --holdout   precision of slot names against functions the map named otherwise
#   python3 -I tools/names/slot_answers.py --dry       prints what it would write
# additions.tsv (windows, name, method V, mac i386, why) is read by tools/names/merge.py like a run: a pair joins the map
# only where both sides are new.
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ledger as L  # noqa: E402

ROOT, N = L.ROOT, L.N
DEEP = os.path.join(ROOT, 'scratch/downloads/sc4-research-win/artifacts/code/SimCity4-deep')
ADDITIONS = os.path.join(N, 'additions.tsv')
TOOL = 'slot_answers.py'


def bare(n):
    i = n.find('thunk to ')
    return n[i + 9:] if i >= 0 else n


def argc(sig):
    m = re.search(r'\((.*)\)', sig, re.S)
    if not m:
        return None
    p = m.group(1).strip()
    if p in ('', 'void'):
        return 0
    depth, n = 0, 1
    for ch in p:
        if ch in '<(':
            depth += 1
        elif ch in '>)':
            depth -= 1
        elif ch == ',' and depth == 0:
            n += 1
    return n


INT_TYPES = (('std::uint32_t', 'unsigned int'), ('std::int32_t', 'int'), ('std::uint8_t', 'unsigned char'), ('std::int8_t', 'signed char'),
             ('std::uint16_t', 'unsigned short'), ('std::int16_t', 'short'), ('std::uint64_t', 'u64'), ('std::int64_t', 'i64'),
             ('std::size_t', 'unsigned int'), ('uint32_t', 'unsigned int'), ('int32_t', 'int'), ('uint8_t', 'unsigned char'),
             ('uint16_t', 'unsigned short'), ('int16_t', 'short'), ('unsigned long long', 'u64'), ('long long', 'i64'),
             ('unsigned long', 'unsigned int'), ('size_t', 'unsigned int'))


def split_params(sig):
    m = re.search(r'\((.*)\)', sig, re.S)
    if not m or m.group(1).strip() in ('', 'void'):
        return []
    out, depth, cur = [], 0, ''
    for ch in m.group(1):
        if ch in '<(':
            depth += 1
        elif ch in '>)':
            depth -= 1
        if ch == ',' and depth == 0:
            out.append(cur)
            cur = ''
        else:
            cur += ch
    return out + [cur]


def param_types(sig, port):
    """the parameter types of a signature in one spelling for the port's sources and the reference symbols"""
    types = []
    for p in split_params(sig):
        p = p.split('=')[0].strip()
        for a, b in INT_TYPES:
            p = re.sub(r'(?<![\w:])%s\b' % re.escape(a), b, p)
        p = re.sub(r'\blong\b', 'int', p)
        p = re.sub(r'\b(sc4|gz|s3d|std|native|nSCRes|SL)::', '', p)
        p = re.sub(r'\b(class|struct|enum)\s+', '', p)
        if port:  # drop the parameter's name
            m = re.match(r'^(.*?[\w>\*&\]])\s+([A-Za-z_]\w*)(\[\d*\])?$', p)
            if m and m.group(1).split()[-1] not in ('unsigned', 'signed', 'const') and not re.fullmatch(r'(unsigned|signed|const|int|char|short|float|double|bool)', m.group(2)):
                p = m.group(1)
        p = re.sub(r'\bconst\b', '', p)
        types.append(re.sub(r'\s+', '', p))
    return types


def load_slots():
    """(vtable, slot) -> the Windows function in it (a thunk's target), and its kind"""
    out = {}
    for line in open(os.path.join(ROOT, 'scratch/classes/slots.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) < 4:
            continue
        fn = c[2]
        if c[3] == 'thunk' and len(c) > 4 and c[4] not in ('', '-'):
            fn = c[4].split(',')[0]
        out[(c[0].zfill(8), int(c[1]))] = (fn.zfill(8), c[3])
    return out


def load_slot_names():
    out = {}
    for fn in ('slots.tsv', 'slots-derived.tsv'):  # the name transfer's, then tools/names/derived_tables.py's
        p = os.path.join(N, fn)
        if not os.path.exists(p):
            continue
        for line in open(p, encoding='utf-8', errors='replace'):
            c = line.rstrip('\n').split('\t')
            if len(c) >= 3 and c[2] and c[2] != '?':
                out.setdefault((c[0].zfill(8), int(c[1])), (bare(c[2]), c[3] if len(c) > 3 else ''))
    return out


def table_classes():
    out = {}
    for line in open(os.path.join(N, 'vtables.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 2:
            out[c[0].zfill(8)] = c[1]
    p = os.path.join(N, 'derived-tables.tsv')
    if os.path.exists(p):
        for line in open(p, encoding='utf-8', errors='replace'):
            c = line.rstrip('\n').split('\t')
            if len(c) >= 2 and not line.startswith('#'):
                out[c[0].zfill(8)] = c[1]  # also replaces a hierarchy guess the base layout contradicts
    return out


_asm = None


def stub(addr, size):
    """the instructions of a small Windows function as one line ('' when it is longer than 6 instructions)"""
    global _asm
    if _asm is None:
        _asm = {}
        want = {a for a, s in L.function_starts().items() if s <= 24}
        cur = None
        for line in open(os.path.join(DEEP, 'instructions.asm'), encoding='utf-8', errors='replace'):
            a, _, rest = line.partition('\t')
            if a in want:
                cur = a
                _asm[cur] = []
            if cur is not None:
                if int(a, 16) >= int(cur, 16) + max(L.function_starts()[cur], 1):
                    cur = None
                    continue
                _asm[cur].append(rest.rstrip('\n').split('\t')[-1])
    ins = _asm.get(addr)
    return ' | '.join(ins) if ins and len(ins) <= 6 else ''


def stub_kind(text):
    t = re.sub(r'\s+', ' ', text.upper())
    t = re.sub(r' \| RET( 0X[0-9A-F]+)?$', '', t)
    if t in ('RET', '') or re.fullmatch(r'RET( 0X[0-9A-F]+)?', t):
        return 'nothing'
    if t in ('XOR EAX,EAX', 'XOR AL,AL', 'MOV EAX,0X0', 'MOV AL,0X0', 'FLDZ'):
        return 'zero'
    if t in ('MOV AL,0X1', 'MOV EAX,0X1', 'XOR EAX,EAX | INC EAX', 'PUSH 0X1 | POP EAX'):
        return 'one'
    if re.fullmatch(r'(MOV|OR) (EAX|AL|AX),-?0X[0-9A-F]+', t):
        return 'constant'
    if re.fullmatch(r'(MOV|MOVZX|MOVSX|FLD) (EAX|AL|AX|E[CD]X)?,?\s?(DWORD|BYTE|WORD|FLOAT|DOUBLE)? ?(PTR )?\[ECX( \+ 0X[0-9A-F]+)?\]', t):
        return 'member'
    if re.fullmatch(r'LEA EAX,\[ECX \+ 0XFFFF[0-9A-F]{4}\]', t):
        return 'this'  # called through a secondary base: the object itself, adjusted
    if re.fullmatch(r'LEA EAX,\[ECX \+ 0X[0-9A-F]+\]', t):
        return 'member address'
    if t == 'MOV EAX,ECX':
        return 'this'
    if re.fullmatch(r'MOV (EAX|AL),(DWORD|BYTE) PTR \[ESP \+ 0X4\]', t):
        return 'argument'
    if re.fullmatch(r'MOV (E[ACD]X|[ACD]L),(DWORD|BYTE) PTR \[ESP \+ 0X4\] \| MOV (DWORD|BYTE) PTR \[ECX \+ 0X[0-9A-F]+\],(E[ACD]X|[ACD]L)', t):
        return 'set member'
    if re.fullmatch(r'MOV (EAX|AL),(DWORD|BYTE) PTR \[0X[0-9A-F]+\]', t) or re.fullmatch(r'MOV EAX,0X00[4-9A-F][0-9A-F]{5}', t):
        return 'global'
    return 'other'


def body_kind(text, path=''):
    """the meaning of a short port body; a returned constant comes back as ('constant', value or None)"""
    m = re.search(r'\{(.*)\}', text, re.S)
    if not m:
        return 'other'
    b = re.sub(r'//[^\n]*', '', m.group(1))
    b = re.sub(r'\s+', ' ', b).strip()
    b = re.sub(r'^(\(void\)\s*\w+;\s*)+', '', b)
    if b == '':
        return 'nothing'
    r = re.fullmatch(r'return (.*?);', b)
    if r:
        v = r.group(1).strip()
        if re.fullmatch(r'(false|nullptr|NULL)', v):
            return 'zero'
        if v == 'true':
            return 'one'
        num = re.fullmatch(r'(-?0x[0-9a-fA-F]+|-?\d+)[uUlL]*', v)
        if num is None and re.fullmatch(r'(\w+::)*(k[A-Z]\w*|[A-Z][A-Z0-9_]{3,}|GZ\w+)', v):
            # a named constant: its value where the same file or its header states it
            name = v.split('::')[-1]
            for cand in (path, re.sub(r'\.cpp$', '.h', path)):
                d = re.search(r'\b%s\s*(?:=|\{)\s*(-?0x[0-9a-fA-F]+|-?\d+)[uUlL]*\s*[;},]' % re.escape(name), '\n'.join(L.source(cand))) if cand else None
                if d:
                    num = d
                    break
            if num is None:
                return ('constant', None)
        if num:
            n = int(num.group(1), 0) & 0xffffffff
            return 'zero' if n == 0 else 'one' if n == 1 else ('constant', n)
        if re.fullmatch(r'-?\d+\.\d*f?', v):
            return 'zero' if float(v.rstrip('f')) == 0.0 else ('constant', None)
        if v == 'this' or re.fullmatch(r'(static_cast|reinterpret_cast)<[^>]*>\(this\)', v):
            return 'this'
        if re.fullmatch(r'&(this->)?[A-Za-z_]\w*', v):
            return 'member address'
        if re.fullmatch(r'(this->)?(m[A-Z_]\w*|\w+_|field_\w+|unk\w*|[a-z]\w*)(\.\w+)?', v):
            return 'member'
        return 'other'
    if re.fullmatch(r'(this->)?(m[A-Z_]\w*|\w+_|field_\w+|unk\w*|[a-z]\w*) = \w+;', b):
        return 'set member'
    return 'other'


def stub_constant(text):
    m = re.search(r'(?:MOV|OR) (?:EAX|AL|AX),(-?0X[0-9A-F]+)', text.upper())
    return int(m.group(1), 16) & 0xffffffff if m else None


def judge(sk, bk, stub_text=''):
    """same / differs / not judged, for a Windows stub's meaning against a port body's"""
    if isinstance(bk, tuple):
        if sk != 'constant':
            return 'differs' if sk in ('zero', 'one', 'nothing', 'member', 'this') and bk[1] is not None else 'not judged'
        if bk[1] is None:
            return 'not judged'
        return 'same' if stub_constant(stub_text) == bk[1] else 'differs'
    if 'other' in (sk, bk) or not sk:
        return 'not judged'
    if sk == bk or {sk, bk} == {'nothing', 'zero'}:
        return 'same'  # a stub that returns nothing where the port returns 0: no caller can use the value
    if {sk, bk} == {'member', 'member address'}:
        return 'same'  # a reference return: the member's address on Windows, the member by reference in the port
    if {sk, bk} <= {'member', 'global'}:
        return 'not judged'
    return 'differs'


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else ''
    wslot, names, tclass = load_slots(), load_slot_names(), table_classes()
    lock = L.locked_names()
    starts = L.function_starts()
    how = {}
    for line in open(os.path.join(N, 'locked.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3:
            how[c[0].zfill(8)] = c[2]
    # every named slot: which function, which names does that function carry
    says = collections.defaultdict(set)
    by_name = collections.defaultdict(list)
    for key, (name, m) in names.items():
        w = wslot.get(key)
        if not w or w[1] == 'inherited' and False:
            continue
        says[w[0]].add(name)
        by_name[L.plain(name.partition('(')[0])].append((key, name, m, w[0]))

    if mode == '--holdout':
        # a slot name against a function the map named by another method than slots (F features, G call graph, B BSim,
        # c, O callee order, T tables, H hand): how often does the slot say the same function?
        right = wrong = 0
        bad = []
        for key, (name, m) in names.items():
            w = wslot.get(key)
            if not w or how.get(w[0]) not in ('F', 'G', 'B', 'c', 'O', 'T', 'H'):
                continue
            if len(says[w[0]]) != 1:
                continue
            if L.plain(bare(lock[w[0]]).partition('(')[0]) == L.plain(name.partition('(')[0]):
                right += 1
            else:
                wrong += 1
                bad.append('%s[%d] slot says %s; map (%s) says %s' % (key[0], key[1], name, how[w[0]], lock[w[0]]))
        print('hold-out: one-name slots against functions named by other methods: %d agree, %d disagree (%.2f%%)' % (
            right, wrong, 100.0 * right / max(1, right + wrong)))
        for b in bad[:40]:
            print('  ', b)
        return 0

    # a table where a slot's name contradicts the name another method gave a function too long to be a folded stub is
    # misaligned somewhere (cSC4MySim slot 55, s109): nothing is taken from it, its rows are read by hand
    # (a body in the tables of several classes is a shared twin the map named after one of them, not a misalignment)
    suspect = set()
    classes_with = collections.defaultdict(set)
    for key in names:
        w = wslot.get(key)
        if w:
            classes_with[w[0]].add(L.plain(name.partition('(')[0]))  # the names its slots give it
    for key, (name, m) in names.items():
        w = wslot.get(key)
        if w and how.get(w[0]) in ('F', 'G', 'B', 'c', 'O', 'T', 'H') and starts.get(w[0], 0) > 24 and len(says[w[0]]) == 1 \
                and len(classes_with[w[0]]) == 1 \
                and L.plain(bare(lock[w[0]]).partition('(')[0]) != L.plain(name.partition('(')[0]):
            suspect.add(key[0])
    # the same for a hand-confirmed pair (re/names/confirmed.tsv) the slot's name contradicts (police simulator, s116)
    for line in open(os.path.join(N, 'confirmed.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if line.startswith('#') or len(c) < 2:
            continue
        for key, (name, m) in names.items():
            w = wslot.get(key)
            if w and w[0] == c[0].zfill(8) and L.plain(name.partition('(')[0]) != L.plain(c[1].partition('(')[0]):
                suspect.add(key[0])
    # the pass rewrites its own answers and additions: a table that became suspect gives its rows back
    # and a table the name transfer paired from the hierarchy alone (method h): 2 of them were wrong on the hold-out
    # of tools/names/derived_tables.py (0x00aad410 is not cGZWinDlg, 0x00a9b768 not cSC4FoundationModel)
    for line in open(os.path.join(N, 'vtables.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) > 4 and c[4] == 'h':
            suspect.add(c[0].zfill(8))
    derived = set()
    if os.path.exists(os.path.join(N, 'derived-tables.tsv')):
        derived = {l.split('\t')[0].zfill(8) for l in open(os.path.join(N, 'derived-tables.tsv'), encoding='utf-8') if not l.startswith('#')}
    answers = collections.OrderedDict((k, a) for k, a in L.load_answers().items() if a['tool'] != TOOL)
    ledger, _ = L.build(answers=answers, quiet=True)
    mac_addr = {}
    for line in open(os.path.join(N, 'mac', 'funcs.tsv'), encoding='utf-8', errors='replace'):
        c = line.rstrip('\n').split('\t')
        if len(c) >= 3:
            mac_addr.setdefault(c[2], c[0].zfill(8))
    out = collections.Counter()
    additions, conflicts, differs = {}, [], []
    alias_rows = []
    ref = L.refnames()

    def canon(sig):
        s = re.sub(r'\bunsigned long\b', 'unsigned int', sig)
        return re.sub(r'\s+', ' ', re.sub(r'\blong\b', 'int', s)).strip()

    for r in ledger:
        if r['answer'] != 'open':
            continue
        sym = ref.get((r['file'], r['name'], r['ord']))
        cands = by_name.get(L.plain(sym.partition('(')[0]) if sym else L.plain(r['name']))
        if not cands:
            continue
        text = L.body(r['file'], r['line'])
        mine = argc(text.split('{')[0]) if text else None
        if sym:  # the exact reference signature picks the overload
            keep = [c for c in cands if canon(c[1]) == canon(sym)]
            if keep:
                cands = keep
        sigs = {c[1] for c in cands}
        if len(sigs) > 1 and mine is not None:
            keep = [c for c in cands if argc(c[1]) == mine]
            if keep:
                cands = keep
        # const and non-const overloads of one argument count
        if len({c[1] for c in cands}) > 1 and text:
            is_const = bool(re.search(r'\)\s*const\b', text.split('{')[0]))
            keep = [c for c in cands if c[1].rstrip().endswith('const') == is_const]
            if keep:
                cands = keep
        if len({c[1] for c in cands}) > 1 and text:  # overloads of one argument count: the parameter types
            mine_t = param_types(text.split('{')[0], True)
            keep = [c for c in cands if param_types(c[1], False) == mine_t]
            if keep:
                cands = keep
        template_copies = False
        if len({c[1] for c in cands}) > 1 and len({L.plain(c[1].partition('(')[0]) + '(' + ','.join(param_types(c[1], False)) for c in cands}) == 1:
            template_copies = True  # one port template, several Windows instances (cHitResource<A>, cHitResource<B>)
        if len({c[1] for c in cands}) > 1 and not template_copies:
            out['several signatures left'] += 1
            if os.environ.get('SLOT_DEBUG') and out['several signatures left'] <= 25:
                print('  several:', r['file'], r['line'], text.split('{')[0].strip()[:110], '|', ' ; '.join(sorted({c[1] for c in cands}))[:200])
            continue
        addrs = {c[3] for c in cands}
        if template_copies and len(addrs) > 1 and all(a in starts for a in addrs):
            ws = sorted(addrs)
            L.put(answers, r, 'paired', ','.join(ws[:8]), 'a template the Windows build compiled %d times (%s); each copy is a slot of its paired table' % (
                len(addrs), ', '.join(sorted({c[1].partition('(')[0] for c in cands})[:3])), TOOL)
            out['paired (template copies)'] += 1
            continue
        if len(addrs) > 1:
            own = {c[3] for c in cands if L.plain(tclass.get(c[0][0], '')) == L.class_of(L.plain(cands[0][1].partition('(')[0]))}
            if len(own) == 1:
                addrs = own
        if len(addrs) != 1:
            out['several Windows functions'] += 1
            continue
        a = next(iter(addrs))
        key, name, m, _ = cands[0]
        if any(c[0][0] in suspect for c in cands):
            out['held back: a table the map contradicts'] += 1
            conflicts.append('%s:%d\t%s\t0x%s\ttable 0x%s' % (r['file'], r['line'], r['name'], a, key[0]))
            continue
        if a not in starts:
            out['slot target is not a function start'] += 1
            continue
        me = L.plain(name.partition('(')[0])
        others = sorted({L.plain(n.partition('(')[0]) for n in says[a]} - {me})
        where = 'table 0x%s slot %d (%s)' % (key[0], key[1], tclass.get(key[0], '?'))
        size = starts[a]
        if a in lock and L.plain(bare(lock[a]).partition('(')[0]) != me:
            others = sorted(set(others) | {L.plain(bare(lock[a]).partition('(')[0])})
        if not others:
            if a in lock:
                # the map names it as this very function: the join missed (an overload); the answer is the pair
                L.put(answers, r, 'paired', a, where + '; same function as the map names', TOOL)
                alias_rows.append((r['file'], r['name'], a, 'slot of a paired table: %s (tools/names/slot_answers.py)' % name))
                out['paired (the map has it, join missed)'] += 1
            else:
                L.put(answers, r, 'paired', a, where + '; every named slot of the function says this name', TOOL)
                additions[a] = (name, mac_addr.get(name, '00000000'), where)
                out['paired (new)'] += 1
            continue
        sk = stub_kind(stub(a, size)) if size <= 24 and stub(a, size) else ''
        bk = body_kind(text, r['file']) if text else 'other'
        verdict = judge(sk, bk, stub(a, size) if sk else '')
        if isinstance(bk, tuple):
            bk = 'constant' if bk[1] is None else 'constant 0x%x' % bk[1]
        ev = '%s; one Windows body for %d names (%s%s); %d bytes%s; port body %s' % (
            where, len(others) + 1, ', '.join(others[:3]), ', ...' if len(others) > 3 else '', size,
            ', Windows = ' + sk if sk else '', verdict if sk else 'not judged (%s)' % bk)
        if verdict == 'differs':
            differs.append('%s:%d\t%s\t0x%s\tWindows %s (%s)\tport %s' % (r['file'], r['line'], r['name'], a, sk, stub(a, size), bk))
        L.put(answers, r, 'folded', a, ev, TOOL)
        out['folded, ' + verdict] += 1
    for k, v in sorted(out.items(), key=lambda kv: -kv[1]):
        print('%6d  %s' % (v, k))
    with open(os.path.join(N, 'slot-differs.tsv'), 'w', encoding='utf-8') as f:
        f.write('\n'.join(differs) + ('\n' if differs else ''))
    with open(os.path.join(N, 'slot-held.tsv'), 'w', encoding='utf-8') as f:
        f.write('\n'.join(conflicts) + ('\n' if conflicts else ''))
    print('suspect tables: %s' % ' '.join(sorted(suspect)))
    print('folded rows whose port body differs from the Windows stub: %d (re/names/slot-differs.tsv)' % len(differs))
    if mode == '--dry':
        return 0
    L.save_answers(answers)
    have = {}
    if os.path.exists(ADDITIONS):
        for line in open(ADDITIONS, encoding='utf-8'):
            c = line.rstrip('\n').split('\t')
            if len(c) >= 4 and not line.startswith('#') and c[2] != 'V':
                have[c[0].zfill(8)] = c
    for a, (name, mac, where) in additions.items():
        have.setdefault(a, [a, name, 'V', mac, where])
    with open(ADDITIONS, 'w', encoding='utf-8') as f:
        f.write('# windows\tname\tmethod\tmac i386\twhy (phase 6k passes; merged by tools/names/merge.py where both sides are new)\n')
        for a in sorted(have):
            f.write('\t'.join(have[a]) + '\n')
    print('additions.tsv: %d pairs' % len(have))
    # the pairs the name join missed (overloads) reach port-windows.tsv as aliases
    ap = os.path.join(N, 'port-aliases.tsv')
    keep = list(open(ap, encoding='utf-8'))  # append-only: a row this pass paired before is no longer open
    seen = {tuple(l.rstrip('\n').split('\t')[:3]) for l in keep}
    with open(ap, 'w', encoding='utf-8') as f:
        f.writelines(keep)
        for row in sorted(set(alias_rows)):
            if row[:3] not in seen:
                f.write('%s\t%s\t%s\t%s\n' % row)
    print('port-aliases.tsv: +%d' % len(set(alias_rows)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
