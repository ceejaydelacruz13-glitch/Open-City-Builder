#!/usr/bin/env bash
# One coverage run of the original program, start to report:
#   tools/cover/run.sh NAME [ACTIONS_FILE] [MAX_SECONDS=240]
# 1. builds build/cover/version.dll when tools/cover/cover.c is newer;
# 2. writes the list of open functions no earlier run reached (each run watches less than the one before);
# 3. runs the original behind its wall (tools/run-original.sh --hook --plain) with the action script. Without one the
#    run is "boot": no input at all, it waits until the game has reached nothing new for 8 seconds, marks, and ends.
#    In an action script: `settle N [MAX]` waits until nothing new was reached for N seconds, `mark STAGE` closes a
#    stage, `end` ends the session; `wait`, `shot` and `input` as before (tools/original-session.sh);
# 4. imports every stage as NAME:STAGE (first reach wins) and prints the report.
# A run lasts as long as the game keeps reaching new functions, not a fixed time; MAX_SECONDS is only the ceiling.
# COVER_ALL=1 watches every listed function, not only those no earlier run reached (for the call sites: each run's
# ob-cover-edges.txt is kept as scratch/cover/runs/NAME.edges, tools/names/run_edges.py). COVER_DRY=1 stops before step 3 (checks everything but the game). COVER_PAIRED=1 also watches the functions the map pairs
# with port code (for tools/names/port_cover.py's list of what retail runs and the port does not).
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
# A run takes many minutes and bash reads its script as it goes: an edit to this file during a run would shift what it
# executes next (it once started the game twice). So the run executes from a private copy of the script.
if [[ -z "${COVER_FROM_COPY:-}" ]]; then
  mkdir -p "$root/scratch/cover"
  copy="$root/scratch/cover/run.sh.$$"
  cp "$0" "$copy"
  COVER_FROM_COPY=1 COVER_ROOT="$root" bash "$copy" "$@"; rc=$?
  rm -f "$copy"
  exit $rc
fi
root="${COVER_ROOT:-$root}"
name="${1:?usage: tools/cover/run.sh NAME [ACTIONS_FILE] [MAX_SECONDS]}"
actions="${2:-}"
# the session runs in the game's folder: the action file must be named by its full path
[[ -n "$actions" ]] && { [[ -f "$actions" ]] || { echo "no action file $actions" >&2; exit 2; }; actions="$(cd "$(dirname "$actions")" && pwd)/$(basename "$actions")"; }
max="${3:-240}"
work="$root/scratch/cover"
logs="$root/scratch/testbed/logs"
mkdir -p "$work/runs"
if [[ ! -f "$root/build/cover/version.dll" || ! -f "$root/build/cover/obinput.exe" || "$root/tools/cover/cover.c" -nt "$root/build/cover/version.dll" ]]; then
  bash "$root/scratch/s77/hostwall.sh" bash "$root/tools/cover/build.sh"
fi
python3 -I "$root/tools/names/win_cover.py" --list "$work/ob-cover.txt" $([[ -n "${COVER_ALL:-}" ]] || echo --new-only) ${COVER_PAIRED:+--paired}
if [[ -z "$actions" ]]; then
  actions="$work/runs/$name.actions"
  printf 'settle 8 %s\nmark boot\nend\n' "$(( max - 20 ))" >"$actions"
fi
grep -q '^end' "$actions" || echo "note: $actions has no 'end' line: the run lasts the full $max s" >&2
grep -q '^input' "$actions" && echo "note: this action script sends input to the game (inside its own nested session)" >&2
if [[ -n "${COVER_DRY:-}" ]]; then echo "dry run: stopping before the game starts"; exit 0; fi
pgrep -x "SimCity 4.exe" >/dev/null && { echo "an original is already running: not starting another" >&2; exit 1; }
rm -f "$logs"/cover-*.txt "$logs/ob-cover-hits.txt" "$logs/actions.txt"
start=$(date +%s)
# The test bed's settings file is reset to a known one before every run (the action positions assume its 800x600
# window): COVER_CFG, default the one saved in scratch/testbed/saved-cfg.
cfg="${COVER_CFG:-$root/scratch/testbed/saved-cfg/SimCity 4.cfg}"
docs="$root/scratch/testbed/prefix/drive_c/users/$(id -un)/Documents/SimCity 4"
if [[ -f "$cfg" ]]; then mkdir -p "$docs"; cp -f "$cfg" "$docs/SimCity 4.cfg"; else echo "note: no settings file at $cfg: the game's own is used" >&2; fi
OB_HOOK_DLL="$root/build/cover/version.dll" OB_COVER_LIST="$work/ob-cover.txt" OB_ACTIONS="$actions" \
  OB_INPUT_EXE="$root/build/cover/obinput.exe" \
  "$root/tools/run-original.sh" --hook --plain --seconds "$max" -- -Intro:off >"$work/runs/$name.log" 2>&1 || true
echo "run took $(( $(date +%s) - start )) s: $(cat "$logs/lifetime.txt" 2>/dev/null || echo 'no lifetime recorded')"
grep -E '^cover:|audio wall|FAILED|no lifetime' "$work/runs/$name.log" || true
args=()
# the stages in the order the action script marked them, then whatever was reached after the last mark
while read -r _ verb stage _; do
  [[ "$verb" == mark && -s "$logs/cover-$stage.txt" ]] && args+=("$logs/cover-$stage.txt" "$name:$stage")
done <"$logs/actions.txt" 2>/dev/null || true
[[ -s "$logs/ob-cover-hits.txt" ]] && args+=("$logs/ob-cover-hits.txt" "$name:rest")
if (( ${#args[@]} == 0 )); then echo "no function was reached: see $work/runs/$name.log and $logs/game.out" >&2; exit 1; fi
for (( i = 0; i < ${#args[@]}; i += 2 )); do cp -f "${args[i]}" "$work/runs/${args[i+1]//:/-}.hits"; done
python3 -I "$root/tools/names/win_cover.py" --import "${args[@]}"
hitfiles=(); for (( i = 0; i < ${#args[@]}; i += 2 )); do hitfiles+=("${args[i]}"); done
python3 -I "$root/tools/names/win_callers.py" --import "${hitfiles[@]}" && python3 -I "$root/tools/names/win_callers.py"
[[ -s "$logs/ob-cover-edges.txt" ]] && cp -f "$logs/ob-cover-edges.txt" "$work/runs/$name.edges"
python3 -I "$root/tools/names/win_ledger.py" >/dev/null || echo "note: the ledger refused some answers (python3 -I tools/names/win_ledger.py lists them)"
python3 -I "$root/tools/names/win_cover.py" --top 25
