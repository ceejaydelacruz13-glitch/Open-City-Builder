#!/bin/bash
# tools/names/truth-check.sh: the hand-confirmed pairs (re/names/confirmed.tsv) against the port <-> Windows table
# (re/names/port-windows.tsv) and, for a pair the port has no row for (a function the port does not contain, or one its
# scanner cannot see), against the name map itself (re/names/functions.tsv, name up to '('): agree / disagree / missing
# per pair; exit 1 on any disagreement (phase 6h steps 1 and 4: a pairing pass that makes a confirmed pair disagree is
# not kept). Read-only.
R="$(cd "$(dirname "$0")/../.." && pwd)"; N="$R/re/names"
awk -F'\t' '
  FILENAME ~ /confirmed/ { if ($0 !~ /^#/ && NF >= 2) { w = $2; sub(/\(.*/, "", w); want[$1] = w; order[++n] = $1 } next }
  FILENAME ~ /port-windows/ { if (FNR > 1 && $4 != "") { a = sprintf("%08x", strtonum("0x" $4)); got[a] = (a in got) ? got[a] "|" $3 : $3 } next }
  { a = sprintf("%08x", strtonum("0x" $1)); nm = $2; sub(/\(.*/, "", nm); map[a] = nm }
  END {
    for (k = 1; k <= n; k++) {
      a = order[k]; w = want[a]; src = "port"
      if (!(a in got)) {
        if (!(a in map)) { missing++; printf "missing   %s  %s\n", a, w; continue }
        got[a] = map[a]; src = "map"
      }
      split(got[a], names, "|"); ok = 0
      for (i in names) if (names[i] == w) ok = 1
      if (ok) { agree++; if (src == "map") bymap++ }
      else { bad++; printf "DISAGREE  %s  confirmed %s, %s %s\n", a, w, src, got[a] }
    }
    printf "truth set: %d pairs, %d agree (%d by the map alone), %d disagree, %d not paired\n", n, agree, bymap, bad, missing
    exit bad > 0
  }' "$N/confirmed.tsv" "$N/port-windows.tsv" "$N/functions.tsv"
