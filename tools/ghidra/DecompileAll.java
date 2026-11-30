// Writes the decompilation of every function in the program to <out dir>/<address>.c (phase 6h step 3: the named
// Windows decompile), the full name in the first line. Existing files are kept unless "force" is given, so a stopped
// run resumes. Argument: <out dir> [force]
//
//   analyzeHeadless <project dir> <project> -process <program> -noanalysis -readOnly \
//       -scriptPath tools/ghidra -postScript DecompileAll.java <out dir>
//@category OpenCityBuilder

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

public class DecompileAll extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] a = getScriptArgs();
        File out = new File(a[0]);
        out.mkdirs();
        boolean force = a.length > 1 && a[1].equals("force");
        DecompInterface dec = new DecompInterface();
        dec.openProgram(currentProgram);
        int done = 0, kept = 0, failed = 0;
        try {
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                if (monitor.isCancelled()) break;
                File file = new File(out, String.format("%08x.c", f.getEntryPoint().getOffset()));
                if (!force && file.exists()) { kept++; continue; }
                DecompileResults r = dec.decompileFunction(f, 60, monitor);
                String text = r != null && r.decompileCompleted() ? r.getDecompiledFunction().getC() : null;
                if (text == null) { failed++; continue; }
                String head = "/* " + f.getName(true) + " @ " + f.getEntryPoint() +
                              (f.getComment() != null ? "; " + f.getComment() : "") + " */\n";
                Files.writeString(file.toPath(), head + text, StandardCharsets.UTF_8);
                if (++done % 2000 == 0) println("decompiled " + done);
            }
        } finally {
            dec.dispose();
        }
        println(String.format("decompiled %d, kept %d, failed %d", done, kept, failed));
    }
}
