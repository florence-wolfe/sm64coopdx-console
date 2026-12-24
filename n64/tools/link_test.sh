#!/usr/bin/env bash
# Consoles in Ares on this computer, one hosting and the others joining, linked by n64/tools/relay.py: the
# same ROM in CONSOLES (default 2) Ares instances (each its own copy, for its own EEPROM) at real-time
# speed, each in a corner of the main display in turn. Logs go to OUTDIR/host, OUTDIR/join1 and on (ares.log,
# screenshots at the SHOT seconds) and OUTDIR/relay.log. Uses sm64-splitscreen-online's Ares launcher (ARES_RUN,
# tools/run_ares.sh).
# usage: [CONSOLES=3] [LINK_PORT=9301] [JOIN_ROM=ROM2] n64/tools/link_test.sh ROM SYMS SECONDS OUTDIR [SHOT...]
# JOIN_ROM: the guests' ROM, if not ROM: the same build's (SYMS), other packs appended.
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
# Hotkey/ResetSystem: a key the user has it on, pressed in any app, restarted every console running.
debug="--setting DebugServer/Enabled=true --setting Input/Defocus=Allow --setting Audio/Blocking=true --setting Hotkey/ResetSystem=;;"
caffeinate -u -t 2 || true  # (it wakes the display; one that's on all day may refuse it)
caffeinate -d -t $((seconds + 30)) &
pids=() ports=()
for ((k = 0; k < consoles; k++)); do
    name=host
    ((k > 0)) && name=join$k
    mkdir -p "$out/$name"
    from=$rom
    ((k > 0)) && from=${JOIN_ROM:-$rom}
    cp "$from" "$out/$name/rom.z64"
    ports+=($((port + k)))
    ARES_SETTINGS="$debug --setting DebugServer/Port=$((port + k)) ${LINK_ARES_SETTINGS:-}" ARES_WINDOW_SLOT=$k \
        "$run" "$out/$name/rom.z64" "$seconds" "$out/$name" "$@" > /dev/null 2>&1 &
    pids+=($!)
done
trap 'kill ${pids[*]} 2>/dev/null || true' EXIT
# each window in a corner of the main display, in the consoles' order (top left, top right, bottom left, bottom
# right, then the middle: n64/tools/ares_corner.swift), once every window is up and the launchers have placed
# them as they do (its ares_place_window.js moves the first Ares's window, whichever instance it's for)
(
    ares_pids=()
    for ((k = 0; k < consoles; k++)); do
        name=host
        ((k > 0)) && name=join$k
        ares_pid=""
        for _ in $(seq 150); do
            ares_pid=$(pgrep -f "ares.app/Contents/MacOS/ares.*$out/$name/rom.z64" | head -1 || true)
            [[ -n $ares_pid && -n $(osascript -l JavaScript "$(dirname "$run")/ares_window_id.js" "$ares_pid" 2>/dev/null) ]] &&
                break
            sleep 0.2
        done
        ares_pids+=("$ares_pid")
    done
    sleep 3
    for ((k = 0; k < consoles; k++)); do
        [[ -n ${ares_pids[$k]} ]] && swift "$here/ares_corner.swift" "${ares_pids[$k]}" "$k" > /dev/null 2>&1 || true
    done
) &
python3 "$here/relay.py" "$syms" "$((seconds - 2))" "${ports[@]}" > "$out/relay.log" 2>&1 || true
wait "${pids[@]}"
