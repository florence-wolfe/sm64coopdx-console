#!/usr/bin/env bash
# Two consoles in Ares on this computer, one hosting and one joining, linked by n64/tools/relay.py: the same
# ROM in two Ares instances (each its own copy, for its own EEPROM) at real-time speed, stacked on the
# second display. Logs go to OUTDIR/host and OUTDIR/join (ares.log, screenshots at the SHOT seconds) and
# OUTDIR/relay.log. Uses sm64-splitscreen-online's Ares launcher (ARES_RUN, tools/run_ares.sh).
# usage: n64/tools/link_test.sh ROM SYMS SECONDS OUTDIR [SHOT...]
set -euo pipefail

rom=$1 syms=$2 seconds=$3 out=$4
shift 4
here="$(cd "$(dirname "$0")" && pwd)"
run=${ARES_RUN:-$HOME/projects/sm64-splitscreen-online/tools/run_ares.sh}

rm -rf "$out"
mkdir -p "$out/host" "$out/join"
for p in host join; do cp "$rom" "$out/$p/rom.z64"; done
# Audio/Blocking: real time, as consoles play (unthrottled, Ares runs each as fast as it can); Input/Defocus:
# the instance in the background keeps running.
debug="--setting DebugServer/Enabled=true --setting Input/Defocus=Allow --setting Audio/Blocking=true"
caffeinate -u -t 2
caffeinate -d -t $((seconds + 30)) &
ARES_SETTINGS="$debug --setting DebugServer/Port=9301" ARES_WINDOW_SLOT=0 \
    "$run" "$out/host/rom.z64" "$seconds" "$out/host" "$@" > /dev/null 2>&1 &
host=$!
ARES_SETTINGS="$debug --setting DebugServer/Port=9302" ARES_WINDOW_SLOT=1 \
    "$run" "$out/join/rom.z64" "$seconds" "$out/join" "$@" > /dev/null 2>&1 &
join=$!
trap 'kill $host $join 2>/dev/null || true' EXIT
python3 "$here/relay.py" "$syms" 9301 9302 "$((seconds - 2))" > "$out/relay.log" 2>&1 || true
wait $host $join
