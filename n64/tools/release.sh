#!/usr/bin/env bash
# Publishes a release on GitHub, as sm64-splitscreen-online's tools/release.sh: builds the release patch
# (which needs the game's ROM, so it can't be built on GitHub), checks it turns Super Mario 64 (USA) into
# the cartridge's ROM (LINK=sc64 N64_F3DEX3=1), tags HEAD as VERSION and pushes the tag, then creates the
# release with the patch. The tag has GitHub Actions build the app for each platform and add it to the
# same release (.github/workflows/app.yml). A release has no Character Select pack built in: players add
# characters through the app (mods in its packs folder), Extra Characters PLUS like any other.
# usage: n64/tools/release.sh VERSION    (like v0.0.1)
set -euo pipefail

version=${1:-}
[[ $version =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "usage: n64/tools/release.sh VERSION (like v0.0.1)" >&2; exit 2; }
cd "$(dirname "$0")/../.."
[[ -z $(git status --porcelain) ]] || { echo "release.sh: commit your changes first" >&2; exit 1; }
[[ -z ${N64_CHARACTERS:-} ]] || { echo "release.sh: a release has no pack built in (characters come through the app): unset N64_CHARACTERS" >&2; exit 1; }
# The app shows its version, which the workflow checks against the tag too.
app_version=$(cd netplay && cargo metadata --no-deps --format-version 1 | jq -r '.packages[] | select(.name == "sm64coopdx-console-online") | .version')
[[ "v$app_version" == "$version" ]] || { echo "release.sh: $version isn't the app's version, v$app_version (netplay/Cargo.toml)" >&2; exit 1; }
# F3DEX3's assembler, which the build doesn't provide yet (n64/PORT.md).
[[ -x n64/tools/armips-f3dex3 ]] || { echo "release.sh: n64/tools/armips-f3dex3 is missing" >&2; exit 1; }

docker run --rm -v "$PWD":/src sm64coopdx-n64:latest make -f n64/Makefile -j10 LINK=sc64 N64_F3DEX3=1 patch
patch=build/n64-f3dex3-sc64/sm64coopdx-console.bps
check=$(mktemp)
trap 'rm -f "$check"' EXIT
python3 n64/tools/bps.py apply baserom.us.z64 "$patch" "$check"
cmp -s "$check" build/n64-f3dex3-sc64/sm64coopdx.us.z64 || { echo "release.sh: the patch doesn't make the ROM" >&2; exit 1; }

git tag -a "$version" -m "$version"
git push origin "$version"
# origin's repository: gh would pick the upstream remote's, coopdx's own.
repo=$(git remote get-url origin)

notes=$(cat <<'EOF'
**To play**, each player needs a Nintendo 64 with an Expansion Pak and a SummerCart64, the app for their computer, and their own Super Mario 64 (USA) ROM in `.z64` format (SHA-1 `9bef1128717f958171a4afac3ed78ee2bb4e86ce`).

1. Apply `sm64coopdx-console.bps` to the ROM with any BPS patcher, such as [ROM Patcher JS](https://www.marcrobledo.com/RomPatcher.js/) or Floating IPS, and put the result on the SummerCart64's SD card.
2. Download the app: `sm64coopdx-console-online-macos-arm64.zip` (Apple Silicon Macs: unzip it and open sm64coopdx console online; the first time, macOS refuses: allow it with Open Anyway under System Settings > Privacy & Security), `sm64coopdx-console-online-windows-x64.zip` (the `.exe` beside it is the same program, for the app's own updates), or `sm64coopdx-console-online-linux-x64.tar.gz` (also the Steam Deck).
3. Start the game from the SD card with the cartridge's USB plugged into the computer, open the app, and host or join: the host gets a room code, the others type it in.

**If you played an older release**

- Everyone in a game needs the same release, of both the ROM and the app.
- From v0.1.0, your save goes on if you give the new ROM the old one's file name.
- From an older release, your save starts over: the game keeps it in the cartridge's 32 KB of SRAM since v0.1.0, and older saves aren't read. If the new ROM has the old one's file name, delete the old `.sav` from the SD card first (in the `saves` folder next to the ROM), or the SummerCart64's menu won't start the game. The app makes its packs of your mods again by itself; a `.pack` file you put in the folder yourself has to be made again.

**New in v0.2.0**

- Whole ROM hacks play on the console, alone or together. The first is Super Mario 74 with its Extreme Edition (by Lugmillord; brought to sm64coopdx by PeachyPeach, jesusyoshi54 and djoslin0): its 60 levels, its texts and its music. How to add it is under "ROM hacks" below.
- A hack has a save of its own with four files, so its stars never end up among yours. While it's on, the file select shows the hack's files, with its name under them.
- Fixed: a crash. Switching a mod on in the file select could stop the game later, in every release since v0.1.0.
- Fixed: a guest could have 0 stars, if the host had opened a star door since the game last saved.
- Fixed: after a game of Hide & Seek, guests no longer lose the stars collected since they joined.
- Fixed: after a mod such as Flood, the file select could show wrong star counts.
- A mod that changes many of the game's texts no longer stops the game for some seconds as it loads.
- The app makes its packs of your mods again by itself, the first time you open it.
- All of this was tested in emulators. This release hasn't run on a real console yet.

**sm64coopdx mods.** The app makes a mod's scripts, levels, models, textures, sounds and music into a pack for the console, from your own copy of the mod. [Flood Expanded](https://mods.sm64coopdx.com/mods/flood-expanded.23/) (by birdekek) plays whole: all 32 levels, alone or together.

1. Choose a folder for mods in the app's Settings. Put the mod in it (its folder or zip), or paste the address of its mods.sm64coopdx.com page in the app, which downloads it.
2. Tick the mod, then host.
3. Switch it on in the game: pause, press R, then Mods. A mod always starts switched off. Its own options and commands, if it has any, open with a C button there.

Everyone in the game needs the same version of the mod. If the host added it by its page's address, the guests' apps download it themselves; otherwise each player puts it in their own folder. The console has nearly all of sm64coopdx's functions for mods; besides Flood, [Coop's Usamune](https://mods.sm64coopdx.com/mods/coops-usamune.905/) (by Manolommm), [GeoGuessr / Scavenger Hunt](https://mods.sm64coopdx.com/mods/geoguessr-scavenger-hunt.188/) (by EmilyEmmi) and Super Smash Bros. Co-op were tried: alone on a real console, and with three consoles in an emulator. Not everything works yet: point lights and shader effects are left out, Usamune's ghosts load for runs up to about 45 seconds, Flood's heaviest levels (gm_construct and Hazy Maze Cave) still stutter at times for the host, and the app lists what else a mod is missing. A mod never changes your own save file, so Usamune can't give you stars or take them away.

**ROM hacks** are mods too. Super Mario 74 comes with sm64coopdx for the PC: copy the `sm74` folder from sm64coopdx's `mods` folder into your mods folder, then tick it and switch it on as above. Every player needs their own copy. Switched on, it takes everyone to its hub; switched off, everyone is back at the castle. Its command `/swap`, in its own options there, changes to the Extreme Edition and back. HORSE and Hide & Seek can't be on together with a hack. Its levels run at 28 to 30 fps alone, in an emulator so far, but for a few: Ombru-Sphere and the last Bowser at 27, and in the Extreme Edition Triarc-Bridge at 26 and the last Bowser at 17. With four players, the host had 26 to 30 in the five levels tried. Star Road, the other hack that comes with sm64coopdx, can't be converted yet, and the app says so.

**Characters** from Character Select mods, such as [[CS] Extra Characters PLUS](https://mods.sm64coopdx.com/mods/official-cs-extra-characters-plus.1034/) (by the ULTRA BROS TEAM), go in the same folder: tick those your game is to have, and pick one in the player menu, with its palettes, life icon and voices (no Character Select needed). Each guest's app is sent the host's as they join (the guest sees the list and says yes first), so a guest needs a mods folder to join. A character too big for the console is struck out in the list. Packs stay in the cartridge's memory until the console is switched off, and the app puts them back each game.

**Characters' own moves**, such as Sonic's spin dash and homing attack, or just animations: the app's list says "moves" or "animations" beside a character that has any. Each player switches them on for each character in the Player menu, under its name; some mods give Mario, Luigi, Toad, Waluigi and Wario moves too. A host can keep them off for everyone, in the last row of Mods, and while Flood or another Lua game mode is on, nobody has any. Guests have them only with the same version of the mod in their own folder, or if the host added the mod by its page's address. Without it they can still join, and everyone plays on; they just don't have or see the special moves. [CS] Extra Characters Plus, [CS] Supersponge Spongebob V3 and [CS] Triple Baka Pack run at about 30 fps with them on, in an emulator so far, and Extra Characters Plus's Sonic on a real console too. Mega Man X's are still heavy: on a real console X runs at about 29 fps as he uses them, Zero at 18 to 30 and Axl at 16.

An early release: up to eight players, five tried so far, one of them on a real console and the others in an emulator.

`mips-gcc-sources.tar` has the sources of the compiler that's in the app (GCC and binutils). You don't need it to play.
EOF
)
if gh release view "$version" --repo "$repo" > /dev/null 2>&1; then
    gh release upload "$version" "$patch" --repo "$repo" --clobber
else
    gh release create "$version" "$patch" --repo "$repo" --title "$version" --notes "$notes" --generate-notes
fi
gh release view "$version" --repo "$repo" --json url --jq .url
