#!/usr/bin/env bash
# Phase 6k: one round of every pass over the locked name map, in order, each map change checked before it is locked
# (the key pairs and the hand truth set must not disagree; a round that makes them disagree stops with the map as it
# was, re/names/locked.tsv untouched). Run it again until the ledger's open count stops falling.
#   tools/names/pass6k.sh
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root"
py() { nice -n 10 python3 -I "$@"; }
check_and_lock() {  # "keep" = lock functions.tsv as the pass left it (callee_order.py appends to it itself)
  [ "${1:-}" = keep ] || py tools/names/merge.py | tail -1
  key="$(py tools/names/key-check.py | tail -1)"; echo "$key"
  py tools/names/port_windows.py >/dev/null
  truth="$(bash tools/names/truth-check.sh | tail -1)" || { echo "STOP: $truth"; exit 1; }
  echo "$truth"
  case "$key" in *"disagrees 0,"*) ;; *) echo "STOP: the key check disagrees; not locked"; exit 1;; esac
  py tools/names/merge.py --lock
}
py tools/names/graph_pairs.py 2>/dev/null | tail -2
check_and_lock
py tools/names/callee_order.py | tail -1
check_and_lock keep
py tools/names/derived_tables.py | tail -2
check_and_lock
py tools/names/slot_answers.py | tail -3
check_and_lock
py tools/names/portmade.py | tail -1
py tools/names/port_windows.py >/dev/null
py tools/names/ledger.py | tail -2
