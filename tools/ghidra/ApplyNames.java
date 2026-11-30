// Applies the locked name map to the program (phase 6h step 3): every paired function gets its reference name in its
// class namespace (cSC4AdvisorSafety::DoMessage), every paired vtable a label vftable_<class>_<part>, every named global
// its name. Names only: signatures stay Ghidra's own. Arguments: functions.tsv vtables.tsv globals.tsv (re/names/).
//
//   analyzeHeadless <project dir> <project> -process <program> -noanalysis \
//       -scriptPath tools/ghidra -postScript ApplyNames.java <functions.tsv> <vtables.tsv> <globals.tsv>
//@category OpenCityBuilder

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Namespace;
import ghidra.program.model.symbol.SourceType;
import ghidra.program.model.symbol.SymbolTable;
import java.io.BufferedReader;
import java.io.FileReader;
import java.nio.charset.StandardCharsets;

public class ApplyNames extends GhidraScript {
    private int functions, vtables, globals, failed;

    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        SymbolTable st = currentProgram.getSymbolTable();
        for (String[] c : rows(a[0])) {
            if (c.length < 2) continue;
            Address at = toAddr(Long.parseLong(c[0], 16));
            Function f = getFunctionAt(at);
            if (f == null) {
                disassemble(at);
                f = createFunction(at, null);
            }
            if (f == null) { failed++; continue; }
            String full = c[1];
            int paren = topLevel(full, '(');
            String head = paren >= 0 ? full.substring(0, paren) : full;
            head = head.replace("non-virtual thunk to ", "").replace("virtual thunk to ", "");
            int sep = lastSep(head);
            String cls = sep >= 0 ? head.substring(0, sep) : null;
            String name = clean(sep >= 0 ? head.substring(sep + 2) : head);
            try {
                Namespace ns = cls == null ? currentProgram.getGlobalNamespace() : namespace(st, cls);
                f.setParentNamespace(ns);
                f.setName(name, SourceType.USER_DEFINED);
                f.setComment(full);
                functions++;
            } catch (Exception e) {
                failed++;
            }
        }
        for (String[] c : rows(a[1])) {
            if (c.length < 3) continue;
            try {
                createLabel(toAddr(Long.parseLong(c[0], 16)), "vftable_" + clean(c[1]) + "_" + c[2], true,
                            SourceType.USER_DEFINED);
                vtables++;
            } catch (Exception e) {
                failed++;
            }
        }
        for (String[] c : rows(a[2])) {
            if (c.length < 2) continue;
            try {
                createLabel(toAddr(Long.parseLong(c[0], 16)), clean(c[1]), true, SourceType.USER_DEFINED);
                globals++;
            } catch (Exception e) {
                failed++;
            }
        }
        println(String.format("applied %d function names, %d vtable labels, %d globals; %d failed", functions,
                              vtables, globals, failed));
    }

    // a class path ("nSCRes::cParseError", "cRZCellMap<bool>") as nested namespaces; template arguments kept, cleaned
    private Namespace namespace(SymbolTable st, String path) throws Exception {
        Namespace ns = currentProgram.getGlobalNamespace();
        int start = 0, depth = 0;
        for (int i = 0; i <= path.length(); i++) {
            char ch = i < path.length() ? path.charAt(i) : ':';
            if (ch == '<') depth++;
            else if (ch == '>') depth--;
            else if (depth == 0 && ch == ':' && (i == path.length() || (i + 1 < path.length() && path.charAt(i + 1) == ':'))) {
                String part = clean(path.substring(start, i));
                Namespace next = st.getNamespace(part, ns);
                ns = next != null ? next : st.createNameSpace(ns, part, SourceType.USER_DEFINED);
                i++;
                start = i + 1;
            }
        }
        return ns;
    }

    private static int topLevel(String s, char want) {
        int depth = 0;
        for (int i = 0; i < s.length(); i++) {
            char ch = s.charAt(i);
            if (ch == '<') depth++;
            else if (ch == '>') depth--;
            else if (ch == want && depth == 0) return i;
        }
        return -1;
    }

    private static int lastSep(String s) {
        int depth = 0, last = -1;
        for (int i = 0; i + 1 < s.length(); i++) {
            char ch = s.charAt(i);
            if (ch == '<') depth++;
            else if (ch == '>') depth--;
            else if (depth == 0 && ch == ':' && s.charAt(i + 1) == ':') { last = i; i++; }
        }
        return last;
    }

    private static String clean(String s) {
        return s.trim().replace(' ', '_').replace('`', '_').replace('\'', '_');
    }

    private static java.util.List<String[]> rows(String path) throws Exception {
        java.util.List<String[]> out = new java.util.ArrayList<>();
        try (BufferedReader r = new BufferedReader(new FileReader(path, StandardCharsets.ISO_8859_1))) {
            for (String line; (line = r.readLine()) != null; )
                if (!line.startsWith("#") && !line.isEmpty()) out.add(line.split("\t"));
        }
        return out;
    }
}
