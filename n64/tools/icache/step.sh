#!/usr/bin/env bash
# step.sh OUT PLAYERS ROM SYMS [GUESTS_ROM GUESTS_SYMS]: linked consoles in n64sim, all in step (its STEP), so that a game with several players
# is the same each time, however busy the computer is: test ROMs built with LINK=ares and N64_AUTOPLAY_PLAYERS=PLAYERS (packs may be after
# them) and their `nm -n`; the host's log in OUT/0.log, the others' in OUT/1.log and on. Until the host's has UNTIL ("^autoplay: checks done"),
# or MOST seconds (900) have gone by. DELAY: how many 2 ms a datagram takes (4): another, and it's another game.
# QUICK=64: on a clock so fast that no frame's late: the same game for every build that does the same in each frame, to compare what they take.
# PROFILE=TEXT=NAME: where the host's time goes in the FRAMES (240) after each place its log has TEXT: build/icache/NAME-h-1.tree and on (rep.py);
# WHO="0 1": the first guest's too (NAME-j1-1). TRACE=16:48 with it, and MAP, the build's link map: one frame in 16 of theirs, of the data's one
# in 48, for place.py and dplace.py. PLAYERS 1: one console by itself.
# e.g., of two versions' test builds of Flood with three players, what a frame of the host takes in each level, and why it's more:
#       for v in old new; do QUICK=64 UNTIL='fps level 28: ' PROFILE=": measuring=$v" n64/tools/icache/step.sh build/step/$v 3 $v.z64 $v.syms; done
#       python3 n64/tools/icache/rep.py old-h new-h
set -euo pipefail
out=$1 players=$2 roms=("$3" "${5:-$3}") syms=("$4" "${6:-$4}")
here="$(cd "$(dirname "$0")" && pwd)" dir=build/icache
mkdir -p "$dir" "$out"
rm -f "$out"/*.log "$out/room"
[[ $dir/n64sim -nt $here/n64sim.c && $dir/n64sim -nt $here/rdpsim.c ]] || cc -O3 -mcpu=native -Wno-everything -DRDPSIM_IN -o "$dir/n64sim" "$here/n64sim.c" "$here/rdpsim.c" -lm
address() { awk -v name="$1" '$3 == name { print substr($1, length($1) - 7) }' "$2"; }
profile=${PROFILE:-} pids=()
unset PROFILE
name=${profile##*=}
[[ -n $profile ]] && rm -f "$dir/$name"-[hj]*
trap 'kill "${pids[@]}" 2>/dev/null || true; rm -f "$out/room" "$dir/$name"-[hj]*.ram' EXIT
for ((k = 0; k < players; k++)); do
    of=$((k > 0)) vars=(COSTS=console)
    [[ $k == 0 ]] && vars+=(RDP=1)
    [[ $players -gt 1 ]] && vars+=("STEP=$out/room:$k:$players" "MAILBOX=$(address gN64LinkMailbox "${syms[of]}")")
    polls=$(address n64_net_meanwhile "${syms[of]}")
    [[ -n ${QUICK:-} && -n $polls ]] && vars+=("POLLS=$polls")
    if [[ -n $profile && " ${WHO:-0} " == *" $k "* ]]; then
        vars+=("PROFILE=${profile%=*}=$dir/$name-$([[ $k == 0 ]] && echo h || echo "j$k")" "PROFILE_SYMS=python3 $here/names.py ${syms[of]}")
    fi
    env "${vars[@]}" perl -e 'alarm shift; exec @ARGV' "${MOST:-900}" nice "$dir/n64sim" boot "${roms[of]}" > "$out/$k.log" 2> "$out/$k.err" &
    pids+=($!)
done
while kill -0 "${pids[0]}" 2>/dev/null; do
    grep -aqE "${UNTIL:-^autoplay: checks done}|^(HANG|FAULT|FATAL)" "$out/0.log" && { sleep 1; break; }
    sleep 0.5
done
if [[ -n ${TRACE:-} && -n $profile ]]; then cp "$MAP" "$dir/$name.map"; fi
