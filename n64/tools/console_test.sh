#!/usr/bin/env bash
# A real console on a SummerCart64 hosting, and an Ares instance joining, through their apps and the room
# server run locally (as online_test.sh: its Ares-only version). Build ROM (LINK=ares, the guest's) and the
# console's (LINK=sc64) with the same options, upload the console's (`sc64deployer upload --reboot --save-type
# sram`: it starts by itself where a test build runs, or reset it), then run this: the console's log (--isv-log) is OUTDIR/host/ares.log (join1's
# when it joins), the Ares instance's the other, so n64/tools/checks.py OUTDIR checks both. Stops when every
# log says "autoplay: checks done" (a tour's too, once back in the castle), or after SECONDS. GUESTS=2 has two Ares
# instances join the console (join1 and join2; the ROMs built with N64_AUTOPLAY_PLAYERS=3: they start 8 seconds
# apart, and a host that waits for one is picking its file as the other joins), GUESTS=0 none: the console
# alone, through its app as in a game. CONSOLE_ROLE=join has the console join an Ares host instead (one; the
# console, which runs at full speed, and the Ares instance, which doesn't, then differ in who is ahead).
# HOST_OPTIONS and GUEST_PACKS as online_test.sh's: "--pack PATH" has the host's app put a pack on the console over USB.
# usage: [GUESTS=2] n64/tools/console_test.sh ROM SYMS SECONDS OUTDIR [SHOT...]   (ROM, SYMS: the Ares instances')
set -euo pipefail

rom=$1 syms=$2 seconds=$3 out=$4
shift 4
here="$(cd "$(dirname "$0")" && pwd)"
netplay="$here/../../netplay"
run=${ARES_RUN:-$HOME/projects/sm64-splitscreen-online/tools/run_ares.sh}
rooms_port=${ROOMS_PORT:-8788} # not online_test.sh's and link_test.sh's ports: other runs may be going
ares_port=${ARES_PORT:-9401}
role=${CONSOLE_ROLE:-host}
guests=${GUESTS:-1}
if [[ $role == join && $guests != 1 ]]; then
    echo "console_test.sh: CONSOLE_ROLE=join is with one Ares instance" >&2
    exit 1
fi
udp_port=${UDP_PORT:-46601}
server="http://127.0.0.1:$rooms_port"

(cd "$netplay" && cargo build -q --release)
app="$netplay/target/release/sm64coopdx-console-online"
rm -rf "$out"
mkdir -p "$out/host"
for ((k = 1; k <= guests; k++)); do mkdir -p "$out/join$k"; done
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

# An Ares instance, in its directory (a guest's when the console hosts, the host's when it joins), with its
# debug server on its port.
ares=()
start_ares() {
    local dir=$1 port=$2
    shift 2
    cp "$rom" "$out/$dir/rom.z64"
    ARES_SETTINGS="--setting DebugServer/Enabled=true --setting Input/Defocus=Allow --setting Audio/Blocking=true --setting Hotkey/ResetSystem=;; --setting DebugServer/Port=$port" \
        ARES_WINDOW_SLOT=${#ares[@]} "$run" "$out/$dir/rom.z64" "$seconds" "$out/$dir" "$@" > /dev/null 2>&1 &
    ares+=($!)
    pids+=($!)
    sleep 8
}

# The room code in the host's app's log (the console's comes once it's reset, by hand: up to SECONDS)
wait_code() {
    local code=
    for _ in $(seq $((seconds * 10))); do
        code=$(sed -n 's/^Room code: \([0-9A-Z-]*\).*/\1/p' "$out/host/app.log" | head -1)
        [[ -n $code ]] && break
        sleep 0.1
    done
    if [[ -z $code ]]; then
        echo "console_test.sh: no room code: $(tail -1 "$out/host/app.log")" >&2
        exit 1
    fi
    echo "$code"
}

caffeinate -d -t $((seconds + 30)) &
pids+=($!)
if [[ $role == host ]]; then
    "$app" host --server "$server" --yes --name host --sc64 --isv-log "$out/host/ares.log" --port $udp_port \
        ${APP_OPTIONS:-} ${HOST_OPTIONS:-} > "$out/host/app.log" 2>&1 &
    pids+=($!)
    code=$(wait_code)
    for ((k = 1; k <= guests; k++)); do
        start_ares join$k $((ares_port + k - 1)) "$@"
        mkdir -p "$out/join$k/packs"
        # shellcheck disable=SC2086
        [[ -z ${GUEST_PACKS:-} ]] || cp -R $GUEST_PACKS "$out/join$k/packs/"
        "$app" join "$code" --server "$server" --yes --packs-folder "$out/join$k/packs" --ares-symbols "$syms" --name join$k --ares-port $((ares_port + k - 1)) \
            --port $((udp_port + k)) ${APP_OPTIONS:-} > "$out/join$k/app.log" 2>&1 &
        pids+=($!)
    done
else
    start_ares host $ares_port "$@"
    "$app" host --server "$server" --yes --name host --ares-symbols "$syms" --ares-port $ares_port --port $udp_port \
        ${APP_OPTIONS:-} > "$out/host/app.log" 2>&1 &
    pids+=($!)
    code=$(wait_code)
    "$app" join "$code" --server "$server" --name join1 --sc64 --isv-log "$out/join1/ares.log" --port $((udp_port + 1)) \
        ${APP_OPTIONS:-} > "$out/join1/app.log" 2>&1 &
    pids+=($!)
fi
# Whether every log has its test's end, after its last boot (its "settings:" but a save's, n64/src/settings.c): the
# cartridge's IS-Viewer buffer can still hold an earlier run's lines when the app starts reading it.
done_all() {
    local k
    for ((k = 0; k <= guests; k++)); do
        local dir=host
        ((k > 0)) && dir=join$k
        [[ -f $out/$dir/ares.log ]] || return 1
        tr -d '\0' < "$out/$dir/ares.log" \
            | awk '/^settings: / && !/^settings: saved/ { done = 0 } /^autoplay: checks done/ { done = 1 } END { exit !done }' \
            || return 1
    done
}
for _ in $(seq "$seconds"); do
    for p in "${ares[@]}"; do kill -0 "$p" 2>/dev/null || break 2; done
    done_all && break
    sleep 1
done
for p in "${ares[@]}"; do kill_tree "$p"; done
