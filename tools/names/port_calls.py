#!/usr/bin/env python3
# Phase 6l, the port's own call graph: for every function defined in native/src, in source order, what it calls
# (directly or through a class table) and which members it touches. Read with libclang, so the callee of every call is
# the one the compiler resolves (overloads, templates and inherited methods included).
#   python3 -I tools/names/port_calls.py --one SOURCE OUT      one source of the link list -> rows
#   python3 -I tools/names/port_calls.py --merge DIR OUT       the sources' rows, each definition once -> OUT
# Row: file, line, function, n (position in the body), kind, target
#   kind  call   a direct call (target = the function, Class::Method(args) without the port's namespaces)
#         vcall  a call through the class table (a virtual method called on an object)
#         field  a data member read or written (target = Class::member)
# tools/names/port_calls.sh runs it over the game's link list.
import os
import re
import sys

import clang.cindex as ci

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, 'native', 'src') + os.sep
NS = re.compile(r'\b(?:sc4|native|gz|html|s3d|lua5|sc4audio|runtime|gd|sndsys|gzcom|xml|wincompat|sfx|nSCRes|SL)::')
K = ci.CursorKind
DEFS = {K.FUNCTION_DECL, K.CXX_METHOD, K.CONSTRUCTOR, K.DESTRUCTOR, K.FUNCTION_TEMPLATE, K.CONVERSION_FUNCTION}
SCOPES = {K.NAMESPACE, K.CLASS_DECL, K.STRUCT_DECL, K.CLASS_TEMPLATE, K.CLASS_TEMPLATE_PARTIAL_SPECIALIZATION, K.UNION_DECL, K.LINKAGE_SPEC, K.UNEXPOSED_DECL}


def qual(c):
    parts = []
    while c is not None and c.kind != K.TRANSLATION_UNIT:
        if c.spelling and c.kind != K.LINKAGE_SPEC:
            parts.append(c.spelling)
        c = c.semantic_parent
    return NS.sub('', '::'.join(reversed(parts)))


def in_src(c):
    f = c.location.file
    return f is not None and os.path.abspath(f.name).startswith(SRC)


def body_rows(fn):
    out = []

    def walk(c):
        for ch in c.get_children():
            k = ch.kind
            if k == K.CALL_EXPR:
                ref = ch.referenced
                if ref is not None and ref.kind in DEFS:
                    virt = False
                    if ref.kind in (K.CXX_METHOD, K.DESTRUCTOR) and ref.is_virtual_method():
                        # a qualified call (Base::Method()) is direct even when the method is virtual
                        first = next(iter(ch.get_children()), None)
                        virt = not (first is not None and first.kind == K.MEMBER_REF_EXPR and any(
                            g.kind in (K.TYPE_REF, K.NAMESPACE_REF) for g in first.get_children()))
                    out.append(('vcall' if virt else 'call', qual(ref)))
            elif k == K.MEMBER_REF_EXPR:
                ref = ch.referenced
                if ref is not None and ref.kind == K.FIELD_DECL:
                    out.append(('field', qual(ref)))
            elif k in (K.LAMBDA_EXPR,):
                pass
            walk(ch)

    walk(fn)
    return out


def one(source, outpath, args):
    index = ci.Index.create()
    tu = index.parse(source, args=args)
    rows = []

    def top(c):
        for ch in c.get_children():
            if not in_src(ch):
                continue
            if ch.kind in DEFS and ch.is_definition():
                f = os.path.relpath(os.path.abspath(ch.location.file.name), ROOT)
                name = qual(ch)
                for n, (kind, target) in enumerate(body_rows(ch)):
                    rows.append('%s\t%d\t%s\t%d\t%s\t%s\n' % (f, ch.location.line, name, n, kind, target))
                rows.append('%s\t%d\t%s\t-1\tdef\t\n' % (f, ch.location.line, name))
            elif ch.kind in SCOPES:
                top(ch)

    top(tu.cursor)
    with open(outpath, 'w', encoding='utf-8') as f:
        f.writelines(rows)
    errs = [d for d in tu.diagnostics if d.severity >= 3]
    return len(errs)


def main():
    if '--one' in sys.argv:
        i = sys.argv.index('--one')
        src, out = sys.argv[i + 1], sys.argv[i + 2]
        n = one(src, out, sys.argv[i + 3:])
        if n:
            sys.stderr.write('%s: %d errors\n' % (src, n))
    elif '--merge' in sys.argv:
        i = sys.argv.index('--merge')
        d, out = sys.argv[i + 1], sys.argv[i + 2]
        seen = set()
        n = 0
        with open(out, 'w', encoding='utf-8') as f:
            f.write('file\tline\tfunction\tn\tkind\ttarget\n')
            for name in sorted(os.listdir(d)):
                if not name.endswith('.calls'):
                    continue
                cur = {}
                for line in open(os.path.join(d, name), encoding='utf-8', errors='replace'):
                    c = line.split('\t', 3)
                    cur.setdefault((c[0], c[1]), []).append(line)
                for key, lines in cur.items():
                    if key not in seen:
                        seen.add(key)
                        f.writelines(lines)
                        n += len(lines)
        print('%d definitions, %d rows -> %s' % (len(seen), n, out))


if __name__ == '__main__':
    main()
