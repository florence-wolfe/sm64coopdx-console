#!/usr/bin/env bash
# A game as players would play it, on this computer: the same ROM in CONSOLES (default 2) Ares instances
# at real-time speed, an app (netplay/app) for each, and the room server (netplay/worker) running locally
# (`npx wrangler dev`, which fetches Wrangler from npm the first time). The first app hosts and accepts
# everyone (--yes); the others join with its room code. Logs go to OUTDIR/host, OUTDIR/join1 and on
# (ares.log, app.log, screenshots at the SHOT seconds) and OUTDIR/rooms.log. Uses
# sm64-splitscreen-online's Ares launcher (ARES_RUN, tools/run_ares.sh). APP_OPTIONS adds options to
# every app (say "--sim-latency-ms 40 --sim-loss 0.02"), HOST_OPTIONS to the host's (say "--pack PATH": the
# guests take its packs, kept in OUTDIR/joinN/packs); GUEST_PACKS="PATH..." are packs or mods each guest has in that folder
# itself, as those with levels or mods' code must be the guest's own; JOIN_ROM=PATH is the guests' ROM, where another than the
# host's (with the packs that they have delivered: not characters' moves, say); JOIN_AFTER=N starts the guests' apps N seconds
# after the host's, to join a game that's going on. ROOM_SERVER=URL uses that room server instead of a local
# one (the apps' own: https://sm64-online-rooms.simbojimbo.workers.dev). Each window goes in a corner of the
# main display, in the consoles' order (n64/tools/ares_corner.swift).
# usage: [CONSOLES=3] n64/tools/online_test.sh ROM SYMS SECONDS OUTDIR [SHOT...]
set -euo pipefail

rom=$1 syms=$2 seconds=$3 out=$4
shift 4
here="$(cd "$(dirname "$0")" && pwd)"
netplay="$here/../../netplay"
run=${ARES_RUN:-$HOME/projects/sm64-splitscreen-online/tools/run_ares.sh}
consoles=${CONSOLES:-2}
rooms_port=8787
server=${ROOM_SERVER:-http://127.0.0.1:$rooms_port}

(cd "$netplay" && cargo build -q --release)
app="$netplay/target/release/sm64coopdx-console-online"
rm -rf "$out"
mkdir -p "$out"
syms="$(cd "$(dirname "$syms")" && pwd)/$(basename "$syms")"

pids=()
trap 'kill ${pids[*]} 2>/dev/null || true' EXIT
if [[ -z ${ROOM_SERVER:-} ]]; then
    (cd "$netplay/worker" && WRANGLER_SEND_METRICS=false exec npx --yes wrangler dev --port $rooms_port --ip 127.0.0.1) > "$out/rooms.log" 2>&1 &
    pids+=($!)
    for _ in $(seq 300); do
        curl -s -o /dev/null "$server/rooms" && break
        sleep 0.2
    done
fi

# Audio/Blocking: real time, as consoles play; Input/Defocus: the instances in the background keep running;
# Hotkey/ResetSystem: a key the user has it on, pressed in any app, restarted every console running.
debug="--setting DebugServer/Enabled=true --setting Input/Defocus=Allow --setting Audio/Blocking=true --setting Hotkey/ResetSystem=;;"
caffeinate -u -t 2 || true  # (it wakes the display; one that's on all day may refuse it)
caffeinate -d -t $((seconds + 30)) &
names=()
for ((k = 0; k < consoles; k++)); do
    name=host
    ((k > 0)) && name=join$k
    names+=($name)
    mkdir -p "$out/$name"
    from=$rom
    ((k > 0)) && from=${JOIN_ROM:-$rom}
    cp "$from" "$out/$name/rom.z64"
    ARES_SETTINGS="$debug --setting DebugServer/Port=$((9301 + k))" ARES_WINDOW_SLOT=$k \
        "$run" "$out/$name/rom.z64" "$seconds" "$out/$name" "$@" > /dev/null 2>&1 &
    pids+=($!)
done
ares=("${pids[@]:$((${#pids[@]} - consoles))}")
# each window in a corner, in the consoles' order, once the launchers have placed them (as link_test.sh does)
(
    sleep 8
    for ((k = 0; k < consoles; k++)); do
        ares_pid=$(pgrep -f "ares.app/Contents/MacOS/ares.*$out/${names[$k]}/rom.z64" | head -1 || true)
        [[ -n $ares_pid ]] && swift "$here/ares_corner.swift" "$ares_pid" "$k" > /dev/null 2>&1 || true
    done
) &

common=(--server "$server" --ares-symbols "$syms")
# shellcheck disable=SC2086
"$app" host "${common[@]}" --yes --name host --ares-port 9301 --port 46501 ${APP_OPTIONS:-} ${HOST_OPTIONS:-} > "$out/host/app.log" 2>&1 &
pids+=($!)
code=
for _ in $(seq 600); do
    code=$(sed -n 's/^Room code: \([0-9A-Z-]*\).*/\1/p' "$out/host/app.log" | head -1)
    [[ -n $code ]] && break
    sleep 0.1
done
if [[ -z $code ]]; then
    echo "online_test.sh: no room code: $(tail -1 "$out/host/app.log")" >&2
    exit 1
fi
sleep "${JOIN_AFTER:-0}"
for ((k = 1; k < consoles; k++)); do
    mkdir -p "$out/join$k/packs"
    # shellcheck disable=SC2086
    [[ -z ${GUEST_PACKS:-} ]] || cp -R $GUEST_PACKS "$out/join$k/packs/"
    # shellcheck disable=SC2086
    "$app" join "$code" "${common[@]}" --yes --packs-folder "$out/join$k/packs" --name join$k --ares-port $((9301 + k)) \
        --port $((46501 + k)) ${APP_OPTIONS:-} \
        > "$out/join$k/app.log" 2>&1 &
    pids+=($!)
done
wait "${ares[@]}"
