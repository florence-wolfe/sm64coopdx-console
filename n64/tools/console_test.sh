#!/usr/bin/env bash
# A real console on a SummerCart64 hosting, and an Ares instance joining, through their apps and the room
# server run locally (as online_test.sh: its Ares-only version). Build ROM (LINK=ares, the guest's) and the
# console's (LINK=sc64) with the same options, upload the console's (`sc64deployer upload --save-type
# eeprom16k`) and reset it, then run this: the console's log (--isv-log) is OUTDIR/host/ares.log, the
# guest's OUTDIR/join1/ares.log, so n64/tools/checks.py OUTDIR checks both. Stops when both logs say
# "autoplay: checks done", or after SECONDS.
# usage: n64/tools/console_test.sh ROM SYMS SECONDS OUTDIR [SHOT...]   (ROM, SYMS: the guest's)
set -euo pipefail

rom=$1 syms=$2 seconds=$3 out=$4
shift 4
here="$(cd "$(dirname "$0")" && pwd)"
netplay="$here/../../netplay"
run=${ARES_RUN:-$HOME/projects/sm64-splitscreen-online/tools/run_ares.sh}
rooms_port=${ROOMS_PORT:-8788} # not online_test.sh's and link_test.sh's ports: other runs may be going
ares_port=${ARES_PORT:-9401}
udp_port=${UDP_PORT:-46601}
server="http://127.0.0.1:$rooms_port"

(cd "$netplay" && cargo build -q --release)
app="$netplay/target/release/sm64coopdx-console-online"
rm -rf "$out"
mkdir -p "$out/host" "$out/join1"
syms="$(cd "$(dirname "$syms")" && pwd)/$(basename "$syms")"

pids=()
# Only what this script started: each of its processes and the ones they started (Ares under run_ares.sh,
# the room server under npx).
kill_tree() {
    local p
    for p in $(pgrep -P "$1" 2>/dev/null); do kill_tree "$p"; done
    kill "$1" 2>/dev/null || true
}
trap 'for p in "${pids[@]}"; do kill_tree "$p"; done' EXIT
(cd "$netplay/worker" && WRANGLER_SEND_METRICS=false exec npx --yes wrangler dev --port $rooms_port --ip 127.0.0.1) > "$out/rooms.log" 2>&1 &
pids+=($!)
for _ in $(seq 300); do
    curl -s -o /dev/null "$server/rooms" && break
    sleep 0.2
done

"$app" host --server "$server" --yes --name host --sc64 --isv-log "$out/host/ares.log" --port $udp_port \
    ${APP_OPTIONS:-} > "$out/host/app.log" 2>&1 &
pids+=($!)
code=
for _ in $(seq 600); do
    code=$(sed -n 's/^Room code: \([0-9A-Z-]*\).*/\1/p' "$out/host/app.log" | head -1)
    [[ -n $code ]] && break
    sleep 0.1
done
if [[ -z $code ]]; then
    echo "console_test.sh: no room code: $(tail -1 "$out/host/app.log")" >&2
    exit 1
fi

caffeinate -d -t $((seconds + 30)) &
pids+=($!)
cp "$rom" "$out/join1/rom.z64"
ARES_SETTINGS="--setting DebugServer/Enabled=true --setting Input/Defocus=Allow --setting Audio/Blocking=true --setting DebugServer/Port=$ares_port" \
    "$run" "$out/join1/rom.z64" "$seconds" "$out/join1" "$@" > /dev/null 2>&1 &
ares=$!
pids+=($!)
sleep 8
"$app" join "$code" --server "$server" --ares-symbols "$syms" --name join1 --ares-port $ares_port --port $((udp_port + 1)) \
    ${APP_OPTIONS:-} > "$out/join1/app.log" 2>&1 &
pids+=($!)
for _ in $(seq "$seconds"); do
    kill -0 $ares 2>/dev/null || break
    grep -q "^autoplay: checks done" "$out/host/ares.log" 2>/dev/null \
        && grep -q "^autoplay: checks done" "$out/join1/ares.log" 2>/dev/null && break
    sleep 1
done
kill_tree $ares
