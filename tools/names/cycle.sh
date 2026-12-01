#!/usr/bin/env bash
# Phase 6l: one round of every pairing pass, each followed by the ledger (a pass builds on the answers of the others).
#   bash tools/names/cycle.sh [ROUNDS=2]
# Order: hand verdicts and message cases first, then the passes that read the run-time calls (WIN_DYN=1 merges
# re/names/run-edges-*.tsv into winport.State), then the gap passes. A pass whose control falls under its bar writes
# nothing and says so. CPU: a quarter of the cores, niced.
set -u
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root" || exit 1
rounds="${1:-2}"
n=$(nproc --all); last=$(( n / 4 > 0 ? n / 4 - 1 : 0 ))
run() { WIN_DYN=1 taskset -c 0-$last nice -n 10 python3 -I tools/names/"$@" 2>&1 | grep -v '^control wrong' | tail -1; }
ledger() { taskset -c 0-$last nice -n 10 python3 -I tools/names/win_ledger.py 2>/dev/null | tail -2 | head -1; }
run win_hand.py >/dev/null
run win_msgcase.py >/dev/null
ledger >/dev/null
for (( r = 1; r <= rounds; r++ )); do
  for t in win_mac.py win_offsets.py win_file.py win_class.py win_likely.py win_vslot.py win_vcall.py win_layout.py win_up.py win_seq.py win_gapset.py "win_local.py --dyn" win_local.py; do
    out=$(run $t)
    case "$out" in *below*|*"nothing written"*) echo "round $r: $t: $out";; esac
    ledger >/dev/null
  done
  echo "round $r: $(ledger)"
done
