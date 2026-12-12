#!/usr/bin/env bash
# Consoles in Ares on this computer, one hosting and the others joining, linked by n64/tools/relay.py: the
# same ROM in CONSOLES (default 2) Ares instances (each its own copy, for its own EEPROM) at real-time
# speed, stacked on the second display. Logs go to OUTDIR/host, OUTDIR/join1 and on (ares.log, screenshots
# at the SHOT seconds) and OUTDIR/relay.log. Uses sm64-splitscreen-online's Ares launcher (ARES_RUN,
# tools/run_ares.sh).
# usage: [CONSOLES=3] [LINK_PORT=9301] n64/tools/link_test.sh ROM SYMS SECONDS OUTDIR [SHOT...]
# LINK_PORT: the first console's debug server port, the others' the next ones (runs at once need their own).
# LINK_ARES_SETTINGS: more Ares settings for every instance ("--setting General/ForceInterpreter=true" for a
# profile build: Ares's recompiler takes interrupts only between blocks, so the profiler's samples land after
# calls instead of in them; all of them, as guests faster than the host leave it behind).
set -euo pipefail

rom=$1 syms=$2 seconds=$3 out=$4
shift 4
here="$(cd "$(dirname "$0")" && pwd)"
run=${ARES_RUN:-$HOME/projects/sm64-splitscreen-online/tools/run_ares.sh}
consoles=${CONSOLES:-2}
port=${LINK_PORT:-9301}

rm -rf "$out"
# Audio/Blocking: real time, as consoles play (unthrottled, Ares runs each as fast as it can); Input/Defocus:
# the instances in the background keep running.
debug="--setting DebugServer/Enabled=true --setting Input/Defocus=Allow --setting Audio/Blocking=true"
caffeinate -u -t 2
caffeinate -d -t $((seconds + 30)) &
pids=() ports=()
for ((k = 0; k < consoles; k++)); do
    name=host
    ((k > 0)) && name=join$k
    mkdir -p "$out/$name"
    cp "$rom" "$out/$name/rom.z64"
    ports+=($((port + k)))
    ARES_SETTINGS="$debug --setting DebugServer/Port=$((port + k)) ${LINK_ARES_SETTINGS:-}" ARES_WINDOW_SLOT=$k \
        "$run" "$out/$name/rom.z64" "$seconds" "$out/$name" "$@" > /dev/null 2>&1 &
    pids+=($!)
done
trap 'kill ${pids[*]} 2>/dev/null || true' EXIT
python3 "$here/relay.py" "$syms" "$((seconds - 2))" "${ports[@]}" > "$out/relay.log" 2>&1 || true
wait "${pids[@]}"
