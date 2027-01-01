# sm64coopdx console online

Online play for this repository's N64 port of sm64coopdx: the app each player runs next to their
console, and the room server that introduces them. Forked from
[sm64-splitscreen-online](https://github.com/florence-wolfe/sm64-splitscreen-online)'s `netplay/` (its 70186a1).

One player hosts: their app opens a room and gets a short code; the others type it in, and the host
accepts each. The room is a lobby: up to eight players (a game takes as many as the ROM's `MAX_PLAYERS`),
and guests can join a game that's going on.
Each guest's app connects to the host's directly (UDP, through both routers); the guests don't connect
to each other, as coopdx's own sockets don't. The apps then relay the consoles' packets: coopdx's,
unreliable and unordered as UDP is, since coopdx's network sends again what must arrive.
What guests tell each other, the host's console passes on, but for where their players are and their pings
of each other, which the host's app passes on itself (`app/src/passing.rs`).

- `app`: the program (`sm64coopdx-console-online`): its window, for a console on a SummerCart64, or its
  command line, which links to Ares for tests.
- `proto`: the UDP packets between apps (`proto/src/lib.rs`).
- `worker`: the room server, a Cloudflare Worker (`worker/src/index.ts` documents its requests). Game
  traffic never goes through it.

## The console link

The app and its console exchange datagrams, each with a peer: on the host's console, the guest it's
from or for (a number the host's app gives each); on a guest's, the host (0); and 0xFE for the control
messages between the console and its app: the console's hello (every second, with the link's protocol
version, which the app checks), host or join (with the player's name), the room's code (which the console's
player list shows), a peer gone, the chat's lines (one its player types in the window's Chat, a mod's command or something to
say to everyone, and those its console's chat has, for them to read there; on the command line, whatever is typed that isn't an
answer), and the packs the app put in the cartridge's memory for the
game to read (`app/src/packs.rs`; the console answers with what it has): in the window those a host
ticks, of the pack files in the folder Settings names and those the app makes of the mods in it (folders or zips) into
the folder's `converted/`, removed with the mod (`app/src/convert/`, `app/src/library.rs`;
`sm64coopdx-console-online convert MOD OUTDIR` for one mod): of a Character Select mod a pack a character, each with a
far model too (its body with fewer triangles (the heaviest's about a third), drawn from 600 units from the camera,
`app/src/convert/model/far.rs`), and one more with its characters' own moves or animations, if its scripts give them any (`_moves.pack`,
those scripts compiled, in the game with any of its characters; a guest has it only of its own copy of the mod, and plays
without if it has none); of any other its game, one pack of its scripts, compiled for the console, and its
levels, off until its player switches it on in the pause menu's Mods; mods added by their pages' addresses are among them
(downloaded into the folder, a mods.sm64coopdx.com page's at its newest version's own address, each one's SHA-256 kept, `app/src/download.rs`), and
what of a mod the console can't use is struck out, why on hover; on the command line each `--pack PATH`. A guest's are
the host's: its app asks the host's for them as it connects, its player says yes
to the list (unless it has them all), and it gets those it hasn't, keeps them in its packs folder's `received/`
and puts them in its console before the console joins, telling the host's app how far it is, which its player
list shows (`app/src/sync.rs`; on the command line `--packs-folder DIR`, and `--yes` says yes). The window lists
received packs for hosting too, each with a button that deletes it (a host's pack made of a mod it downloaded comes
with the mod's address and SHA-256, and a guest's app makes its own of the same file from mods.sm64coopdx.com instead,
`app/src/sync.rs`'s `make_own`), and each pack with what its heaviest character
costs the console, the triangles a frame draws of its body and its size in the console's memory for characters,
orange past twice Mario's triangles or half that memory (`app/src/packs.rs`'s `weight`). The console's
side is `n64/src/link.h` and `n64/src/net.c`; in Ares it's a mailbox in RAM (`n64/src/link_ares.c`)
the app reads and writes through Ares's debug server, found by the ROM's symbols.

On a console it's the SummerCart64's USB: the app's side is `app/src/sc64.rs` (and `app/src/ftdi.rs` on
a Mac), the console's `n64/src/link_sc64.c`.

## The compiler in the app

A mod's scripts are compiled for the console by GCC (`app/src/convert/lua_c.rs`), the same version in everyone's app, so
that each makes the same pack of a mod: consoles in a game compare them. Each system's is built by
`.github/workflows/compiler.yml` and is in that system's app, zipped (13 to 16 MB); the app puts it in its own folder
(on a Mac `~/Library/Application Support/sm64coopdx-console-online/`) as a mod first needs it
(`app/src/convert/compiler.rs`). GCC and binutils are GPL-3.0 programs of their own that the app runs; their sources are
in each release beside the app (`mips-gcc-sources.tar`).

An app built with `cargo build` alone has none and says so of each mod with a game: `MIPS_GCC_ZIP=PATH` in the build's
environment puts one in it (a zip of `compiler.yml`'s), and `MIPS_GCC=PATH` in the app's own has it run that `mips-elf-gcc`.

## Building and testing

Rust 1.92 or newer: `cargo build --release`. The program goes to `target/release/`. On Windows it is a
window program, which a terminal doesn't wait for: for its command line, `start /wait` it in cmd, or pipe
what it prints (`| Out-Host` in PowerShell).

`n64/tools/online_test.sh ROM SYMS SECONDS OUTDIR` (from the repository's root) plays a game on one
computer: the ROM in two Ares instances (`CONSOLES=3` for three), an app for each, and the room server
running locally (`npx wrangler dev` in `worker`, which fetches Wrangler from npm the first time). The
first app hosts and accepts everyone; the others join with its code. `HOST_OPTIONS="--pack PATH"` gives the host's
console a pack, one the ROM has `deliver`ed (`n64/tools/characters.py`), as Ares has no cartridge to write; one with a
mod's game must be each guest's own too, `GUEST_PACKS=PATH`.

No room server of our own is deployed yet: the window uses sm64-splitscreen-online's unless Settings
names another (it takes the same requests, but a room there takes eight join requests in all); the
command line always takes one, with `--server`.

## Releases

`n64/tools/release.sh VERSION` (like `v0.0.1`, the version in `Cargo.toml`) publishes one: the ROM as a
patch for the player's own Super Mario 64 (USA), and the tag it pushes has GitHub build the app for
macOS (`packaging/macos-app.sh`'s app bundle), Windows and Linux (`.github/workflows/app.yml`).

The app looks for a newer release as its window opens and offers it on the menu (`app/src/update.rs`,
from sm64-splitscreen-online's), with a link to the release for its ROM, which each player still patches
and puts on the SD card. It downloads its platform's build and checks it against the release's
`SHA256SUMS`. On macOS and Linux a script puts it in place once the app has quit, and opens it. On
Windows the app does that itself: the release has the program bare as well (`...-windows-x64.exe`),
which is downloaded beside the one running; that one is renamed (a program that's running can be), the
new one started, and the old one removed as the new one starts. Builds run from `target` don't update.
`cargo test -p sm64coopdx-console-online update:: -- --ignored` runs the scripts (as the workflow does),
and a whole update but for the window with GitHub's latest release (`the_latest_release_installs`).
