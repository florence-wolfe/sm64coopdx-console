#!/usr/bin/env bash
# trace.sh NAME ROM BUILD_DIR FRAME[,FRAME...]: frames of a ROM (its build's ELF and map in BUILD_DIR; it can have packs
# after it) traced for the placing tools and rep.py: run in Ares, its RAM and registers taken as each FRAME begins (snap.py),
# and a few frames from there run by n64sim, all in build/icache: NAME-FRAME.itrace, .dtrace and .tree.
# PLAYERS=3 AFTER=REGEX WAIT=6: so many consoles linked (n64/tools/link_test.sh), and WAIT seconds after the host's log has a
# line that matches, the link cut and one snapshot of each: NAME-host, NAME-join1...
# FRAMES: how many frames of each (6); WARM: those before, not counted (2). Uses sm64-splitscreen-online's Ares launcher
# (ARES_RUN) as link_test.sh does. TRACE_PORT: the debug server's.
# e.g.: n64/tools/icache/trace.sh bob build/n64-autoplay-f3dex3/sm64coopdx.us.z64 build/n64-autoplay-f3dex3 500,1100
#       python3 n64/tools/icache/rep.py bob-500 top 40
#       python3 n64/tools/icache/place.py n64/code_places.txt bob-500 bob-1100
set -euo pipefail
name=$1 rom=$2 build=$3 frames=${4:-1}
here="$(cd "$(dirname "$0")" && pwd)" dir=build/icache port=${TRACE_PORT:-9470}
run=${ARES_RUN:-$HOME/projects/sm64-splitscreen-online/tools/run_ares.sh}
mkdir -p "$dir"
for kind in elf map; do cp "$build/sm64coopdx.us.$kind" "$dir/$name.$kind"; done
cp "$rom" "$dir/$name.z64"
[[ $dir/n64sim -nt $here/n64sim.c ]] || cc -O2 -o "$dir/n64sim" "$here/n64sim.c" -lm

traces=()
if [[ -n ${PLAYERS:-} ]]; then
    grep -oE "^ +0x[0-9a-f]+ +gN64LinkMailbox$" "$dir/$name.map" | sed -E 's/ +0x0*([0-9a-f]+) +/\1 B /' > "$dir/$name.mailbox" # as nm has it
    out=$dir/$name-link
    CONSOLES=$PLAYERS LINK_PORT=$port n64/tools/link_test.sh "$dir/$name.z64" "$dir/$name.mailbox" 300 "$out" > /dev/null 2>&1 & pid=$!
    until grep -aqE "$AFTER" "$out/host/ares.log" 2>/dev/null; do kill -0 $pid; sleep 0.5; done
    sleep "${WAIT:-6}"
    pkill -f "relay.py $dir/$name.mailbox"
    sleep 1.5
    for ((k = 0; k < PLAYERS; k++)); do
        who=$([[ $k == 0 ]] && echo host || echo "join$k")
        python3 "$here/snap.py" $((port + k)) "$dir/$name.elf" 1 "$dir/$name-$who"
        for kind in snap syms; do mv "$dir/$name-$who-1.$kind" "$dir/$name-$who.$kind"; done
        traces+=("$name-$who")
    done
    kill $pid 2>/dev/null || true
    pkill -f "$out/" || true
else
    ARES_SETTINGS="--setting DebugServer/Enabled=true --setting DebugServer/Port=$port" "$run" "$dir/$name.z64" 300 "$dir/$name-run" > /dev/null 2>&1 &
    until nc -z localhost "$port" 2>/dev/null; do sleep 0.25; done
    sleep 1
    python3 "$here/snap.py" "$port" "$dir/$name.elf" "$frames" "$dir/$name"
    pkill -f "ares.*$dir/$name.z64" || true
    for frame in ${frames//,/ }; do traces+=("$name-$frame"); done
fi
for trace in "${traces[@]}"; do
    DTRACE=$dir/$trace.dtrace "$dir/n64sim" "$dir/$trace.snap" "$dir/$name.z64" "$dir/$trace.syms" "$dir/$trace.tree" \
        "${FRAMES:-6}" "${WARM:-2}" "$dir/$trace.itrace" > /dev/null 2>&1 && echo "$dir/$trace.itrace"
done
