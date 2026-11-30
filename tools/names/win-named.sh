#!/usr/bin/env bash
# The named Windows decompile (phase 6h step 3): a copy of the Ghidra project (re/ghidra) gets the locked names
# (tools/ghidra/ApplyNames.java), then every function is decompiled into scratch/win-named/functions/<addr>.c
# (tools/ghidra/DecompileAll.java; a stopped run resumes). tools/win.sh -c shows these files when they exist.
#   tools/names/win-named.sh [--apply-only]
# Local only: re/ and scratch/ are never committed. One Ghidra, 4 GB heap, two GC threads, niced.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root"
out=scratch/win-named
mkdir -p "$out"
rm -rf "$out/ghidra" && cp -a re/ghidra "$out/ghidra"
run() { GHIDRA_HEADLESS_MAXMEM=4G nice -n 10 /opt/ghidra/support/analyzeHeadless "$root/$out/ghidra" OpenBuilder \
  -process "SimCity 4.exe" -noanalysis -scriptPath "$root/tools/ghidra" "$@" -log "$root/$out/ghidra.log"; }
run -postScript ApplyNames.java "$root/re/names/functions.tsv" "$root/re/names/vtables.tsv" "$root/re/names/globals.tsv" \
  2>&1 | grep -E "applied|ERROR" || true
[[ "${1:-}" == --apply-only ]] && exit 0
run -readOnly -postScript DecompileAll.java "$root/$out/functions" force 2>&1 | grep -E "decompiled|ERROR" || true
