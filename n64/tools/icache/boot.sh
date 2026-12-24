#!/usr/bin/env bash
# boot.sh ROM SECONDS OUTDIR [SHOT...]: for ARES_RUN, in place of sm64-splitscreen-online's launcher of Ares: the ROM in n64sim,
# with no window, picture or sound, its log in OUTDIR/ares.log; with ARES_SETTINGS' debug server, if it has one, and then at a
# console's speed, else as fast as it goes. e.g.: ARES_RUN=n64/tools/icache/boot.sh n64/tools/link_test.sh ...
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)" sim="$(cd "$(dirname "$0")/../../.." && pwd)/build/icache/n64sim"
[[ $sim -nt $here/n64sim.c && $sim -nt $here/rdpsim.c ]] || cc -O3 -mcpu=native -Wno-everything -DRDPSIM_IN -o "$sim" "$here/n64sim.c" "$here/rdpsim.c" -lm
mkdir -p "$3"
port=$(sed -nE 's/.*DebugServer\/Port=([0-9]+).*/\1/p' <<< "${ARES_SETTINGS:-}")
exec perl -e 'alarm shift; exec @ARGV' "$2" "$sim" boot "$1" "${port:-0}" > "$3/ares.log" 2>&1
