#!/usr/bin/env python3
# Phase 6l step 5, the port's own class tables: clang's layout of every polymorphic class of native/src
# (-fdump-vtable-layouts), reduced to one row per slot.
#   python3 -I tools/names/port_vtables.py --digest < clang output    one TU's layouts as rows (used by port_vtables.sh)
#   python3 -I tools/names/port_vtables.py --merge DIR OUT            the TUs' rows, each class once -> OUT
# Row: class, part (0 = the primary table, then one per further base table, in order), base class of the part, index in
# the part (destructor pairs count once: the Windows compiler emits one destructor slot), method, class that defines it
# (the final overrider), 'thunk' when the slot adjusts `this` (the method of a further base, defined once).
import os
import re
import sys

ENTRY = re.compile(r'^\s*(\d+) \| (.*)$')
# the namespaces the port wraps the original's classes in (the original's own, like nSGLDX7 or RZ, stay)
NS = re.compile(r'\b(?:sc4|native|gz|html|s3d|lua5|sc4audio|runtime|gd|sndsys|gzcom|xml|wincompat|sfx|nSCRes|SL)::')


def strip_ns(n):
    return NS.sub('', n)


def split_method(sig):
    """'bool sc4::cSC4Advice::Init(int)' -> ('cSC4Advice', 'Init', '(int)')"""
    sig = sig.strip()
    sig = re.sub(r'\s*\[(?:pure|deleted)\]\s*$', '', sig)
    depth, cut = 0, -1
    for i, ch in enumerate(sig):          # the argument list's opening parenthesis, outside templates
        if ch == '<':
            depth += 1
        elif ch == '>':
            depth -= 1
        elif ch == '(' and depth == 0 and i > 0 and sig[i - 1] != ' ':
            cut = i
            break
    if cut < 0:
        return None
    head, args = sig[:cut], sig[cut:]
    # the qualified name is the last token of head that is not inside template brackets
    depth, start = 0, 0
    for i, ch in enumerate(head):
        if ch == '<':
            depth += 1
        elif ch == '>':
            depth -= 1
        elif ch == ' ' and depth == 0:
            start = i + 1
    q = head[start:].lstrip('*&')
    if q.startswith('operator') or '::operator' in q:
        k = q.rfind('::operator')
        if k < 0:
            return None
        return strip_ns(q[:k]), q[k + 2:], args
    k = q.rfind('::')
    if k < 0:
        return None
    return strip_ns(q[:k]), q[k + 2:], args


def digest(stream):
    cls, part, idx, base, last = None, -1, 0, '', None
    for line in stream:
        if line.startswith("Vtable for '"):
            cls = strip_ns(line.split("'")[1])
            part, idx, base, last = -1, 0, '', None
            continue
        if cls is None:
            continue
        if not line.strip():
            cls = None
            continue
        s = line.strip()
        if s.startswith('-- (') and 'vtable address' in s:
            if last != 'addr':
                part += 1
                idx = 0
            base = strip_ns(s[4:].rsplit(',', 1)[0])      # the last one listed is the most derived class at this offset
            last = 'addr'
            continue
        if s.startswith('[this adjustment') or s.startswith('[return adjustment'):
            continue
        m = ENTRY.match(line)
        if not m:
            continue
        e = m.group(2)
        last = 'entry'
        if e.startswith(('offset_to_top', 'vbase_offset', 'vcall_offset')) or e.endswith(' RTTI'):
            continue
        if part < 0:
            continue
        if e.endswith('[deleting]'):
            continue                      # the second destructor entry: one slot on Windows
        e2 = e.replace(' [complete]', '')
        pure = e2.endswith('[pure]')
        sm = split_method(e2)
        if sm is None:
            idx += 1
            continue
        yield (cls, part, base, idx, sm[1], sm[0], sm[2], 'pure' if pure else '')
        idx += 1


def main():
    if '--digest' in sys.argv:
        for r in digest(sys.stdin):
            sys.stdout.write('%s\t%d\t%s\t%d\t%s\t%s\t%s\t%s\n' % r)
    elif '--merge' in sys.argv:
        d, out = sys.argv[sys.argv.index('--merge') + 1:][:2]
        seen, rows = {}, []
        for name in sorted(os.listdir(d)):
            if not name.endswith('.rows'):
                continue
            cur = {}
            for line in open(os.path.join(d, name), encoding='utf-8', errors='replace'):
                c = line.rstrip('\n').split('\t')
                cur.setdefault(c[0], []).append(c)
            for cls, rs in cur.items():
                if cls not in seen:
                    seen[cls] = name
                    rows.extend(rs)
        with open(out, 'w', encoding='utf-8') as f:
            f.write('class\tpart\tbase of the part\tindex\tmethod\tdefined by\targuments\tnote\n')
            for r in rows:
                f.write('\t'.join(r) + '\n')
        print('%d classes, %d slots -> %s' % (len(seen), len(rows), out))


if __name__ == '__main__':
    main()
