#!/usr/bin/env bash
# Traces frames of a build running alone in Ares, through its debug server (trace.py), for search.py: the
# build without the list of functions to place first (N64_HOT=0), and for the fps test (N64_AUTOPLAY_DO=fps
# N64_AUTOPLAY_PLAYERS=1), three frames of each course's measured ones, which an earlier run's log has (the
# test does the same in every run):
#   sed -n 's/.*fps level.*measuring, frame //p' ares.log | awk '{ print $1 + 60, $1 + 180, $1 + 300 }'
# A frame takes some seven seconds to step through. OUTDIR gets FRAME.bin of each, and Ares's log.
# usage: [TRACE_PORT=9470] n64/tools/icache/trace.sh BUILD_DIR OUTDIR FRAME...
set -euo pipefail

build=$1 out=$2
shift 2
here="$(cd "$(dirname "$0")" && pwd)"
run=${ARES_RUN:-$HOME/projects/sm64-splitscreen-online/tools/run_ares.sh}
port=${TRACE_PORT:-9470}

mkdir -p "$out"
rm -f "$out"/*.bin "$out"/rom.*
cp "$build/sm64coopdx.us.z64" "$out/rom.z64" # the ROM with a save of its own, which starts empty

# Ares under run_ares.sh.
kill_tree() {
    local p
    for p in $(pgrep -P "$1" 2>/dev/null); do kill_tree "$p"; done
    kill "$1" 2>/dev/null || true
}
ARES_SETTINGS="--setting DebugServer/Enabled=true --setting DebugServer/Port=$port" \
    "$run" "$out/rom.z64" 3000 "$out" > /dev/null 2>&1 &
pid=$!
trap 'kill_tree $pid; rm -f "$out"/rom.*' EXIT
for _ in $(seq 40); do
    nc -z localhost "$port" 2>/dev/null && break
    sleep 0.5
done
sleep 8
python3 "$here/trace.py" "$port" "$build/sm64coopdx.us.elf" "$out" "$@"
