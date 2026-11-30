#!/bin/bash
# tools/win.sh NAME|ADDR [-c]: the Windows (GOG 1.1.641) side of a port function, for daily use (phase 6h step 2).
#   NAME  a port or class name, matched as text (e.g. "cSC4ConstructionOccupant::Write", "DoMessage")
#   ADDR  a Windows address (hex, 0x optional): the transferred name, the port functions paired with it
# Prints, per match: the Windows address, the pairing method (re/names: S vtable slot, B BSim, F features, G call graph,
# s slot position; port table: name / addr / argc; C = confirmed by hand, re/names/confirmed.tsv), the Mac i386 address, the port file:line, the decompile file and
# the disassembly line range. -c also prints the decompile (the named one from tools/names/win-named.sh when made). Read-only. Inputs: re/names/{functions,port-windows}.tsv
# (re/ is gitignored) and the Windows export in scratch/downloads/sc4-research-win (local, never committed).
set -u
R="$(cd "$(dirname "$0")/.." && pwd)"
N="$R/re/names"; W="$R/scratch/downloads/sc4-research-win/artifacts/code/SimCity4-deep"
[ $# -ge 1 ] || { sed -n '2,8p' "$0"; exit 2; }
q=$1; show=${2:-}
for f in "$N/functions.tsv" "$N/port-windows.tsv" "$W/functions.tsv" "$W/instructions.asm"; do
  [ -f "$f" ] || { echo "win.sh: missing $f" >&2; exit 1; }
done
if [[ "$q" =~ ^(0x)?[0-9a-fA-F]{6,8}$ ]]; then
  a=$(printf '%08x' "0x${q#0x}"); short=${a#00}
  [ -f "$N/confirmed.tsv" ] && awk -F'\t' -v a="$a" '$1 == a { printf "C:      %s  %s  (%s)\n", $1, $2, $3 }' "$N/confirmed.tsv"
  awk -F'\t' -v a="$short" '$1 == a { printf "names:  %s  %s  (method %s, mac i386 %s)\n", $1, $2, $3, $4 }' "$N/functions.tsv"
  awk -F'\t' -v a="$a" -v s="$short" 'NR > 1 && ($4 == a || $4 == s) { printf "port:   %s:%s  %s  (%s)\n", $1, $2, $3, $5 }' "$N/port-windows.tsv"
  addrs=$a
else
  [ -f "$N/confirmed.tsv" ] && awk -F'\t' -v q="$q" '!/^#/ && index($2, q) { printf "C:      %s  %s  (%s)\n", $1, $2, $3 }' "$N/confirmed.tsv"
  awk -F'\t' -v q="$q" 'index($2, q) { printf "names:  %08x  %s  (method %s, mac i386 %s)\n", strtonum("0x" $1), $2, $3, $4 }' "$N/functions.tsv" | head -20
  awk -F'\t' -v q="$q" 'NR > 1 && index($3, q) { printf "port:   %s:%s  %s  windows %s (%s)\n", $1, $2, $3, ($4 == "" ? "-" : $4), $5 }' "$N/port-windows.tsv" | head -20
  addrs=$( { [ -f "$N/confirmed.tsv" ] && awk -F'\t' -v q="$q" '!/^#/ && index($2, q) { print $1 }' "$N/confirmed.tsv"
             awk -F'\t' -v q="$q" 'index($2, q) { printf "%08x\n", strtonum("0x" $1) }' "$N/functions.tsv"
             awk -F'\t' -v q="$q" 'NR > 1 && index($3, q) && $4 != "" { printf "%08x\n", strtonum("0x" $4) }' "$N/port-windows.tsv"; } | sort -u | head -8)
fi
for a in $addrs; do
  file="$W/functions/$a.c"
  # the named decompile (tools/names/win-named.sh) when made: names of the locked map applied
  [ -f "$R/scratch/win-named/functions/$a.c" ] && file="$R/scratch/win-named/functions/$a.c"
  [ -f "$file" ] || continue
  size=$(awk -F'\t' -v a="$a" '$1 == a { print $3 }' "$W/functions.tsv")
  end=$(printf '%08x' $(( 0x$a + ${size:-1} - 1 )))
  range=$(awk -F'\t' -v s="$a" -v e="$end" '$1 >= s && $1 <= e { if (!f) f = NR; l = NR } END { if (f) printf "%d-%d", f, l }' "$W/instructions.asm")
  echo "win:    $a  ${size:-?} bytes  decompile ${file#$R/}  asm lines ${range:-?}"
  [ "$show" = "-c" ] && grep -v '^ *$' "$file"
done
exit 0
