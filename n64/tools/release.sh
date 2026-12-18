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

An early release: up to eight players (five tried so far, in the emulator), and some courses run under 30 frames a second with five. Every console needs this release's ROM and app.

Characters from Character Select mods, such as [[CS] Extra Characters PLUS](https://mods.sm64coopdx.com/mods/official-cs-extra-characters-plus.1034/) (by the ULTRA BROS TEAM), with their palettes, life icons and voices, picked in the player menu (no Character Select needed). Put mods (their folders or zips, as coopdx's mods folder has them) in a folder and choose it in the app's Settings: the app makes each of their characters a character pack, and a host ticks those their game is to have. Each guest's app is sent the host's as they join (the guest sees the list and says yes first), so every console has the same characters; a guest needs a packs folder to join. Packs stay in the cartridge's memory until the console is switched off, and the app puts them back each game. A character too big for the console is struck out in the list, and movesets aren't in. Character packs are new and have mostly been tried in the emulator so far. Luigi, Toad, Waluigi and Wario have their voices too.

Characters are drawn simpler from a short way off, as Mario is, which is where they are most of the time: the app gives each a far model with fewer triangles (the heaviest, such as the Spongebob mod's, about a third), so heavy characters cost the frame much less. The packs list shows what each pack's heaviest character costs the console.

The player menu shows the whole name of the character and of the palette preset under their boxes, and in Mario cam the camera icon is a pack character's own head.

New: characters whose eyes are one texture drawn in two palettes are made too (the Triple Baka Pack's Luigi Teto, Shadow Teto, Silver Neru and Wario Neru). Fixed: far models keep small details such as eyes (Hatsune Miku's eyes no longer go blank from a short way off). This release's ROM is v0.0.8's game: a console with v0.0.8 needs only the new app.
EOF
)
if gh release view "$version" --repo "$repo" > /dev/null 2>&1; then
    gh release upload "$version" "$patch" --repo "$repo" --clobber
else
    gh release create "$version" "$patch" --repo "$repo" --title "$version" --notes "$notes" --generate-notes
fi
gh release view "$version" --repo "$repo" --json url --jq .url
