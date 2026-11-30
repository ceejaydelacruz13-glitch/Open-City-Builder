#!/bin/bash
# tools/names/truth-check.sh: the hand-confirmed pairs (re/names/confirmed.tsv) against the port <-> Windows table
# (re/names/port-windows.tsv): agree / disagree / missing per pair; exit 1 on any disagreement (phase 6h steps 1 and 4: a
# pairing pass that makes a confirmed pair disagree is not kept). Read-only.
R="$(cd "$(dirname "$0")/../.." && pwd)"; N="$R/re/names"
awk -F'\t' '
  FNR == NR { if ($0 !~ /^#/ && NF >= 2) { want[$1] = $2; order[++n] = $1 } next }
  FNR > 1 && $4 != "" { a = sprintf("%08x", strtonum("0x" $4)); got[a] = (a in got) ? got[a] "|" $3 : $3 }
  END {
    for (k = 1; k <= n; k++) {
      a = order[k]; w = want[a]
      if (!(a in got)) { missing++; printf "missing   %s  %s\n", a, w; continue }
      split(got[a], names, "|"); ok = 0
      for (i in names) if (names[i] == w) ok = 1
      if (ok) agree++; else { bad++; printf "DISAGREE  %s  confirmed %s, table %s\n", a, w, got[a] }
    }
    printf "truth set: %d pairs, %d agree, %d disagree, %d not in the table\n", n, agree, bad, missing
    exit bad > 0
  }' "$N/confirmed.tsv" "$N/port-windows.tsv"
