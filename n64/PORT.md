# sm64coopdx on the N64

A port of [sm64coopdx](https://github.com/coop-deluxe/sm64coopdx) (upstream: the `upstream` remote; this
work is on the `console` branch) to the Nintendo 64, one player per console, the consoles linked through
SummerCart64 USB and a computer app, as in [sm64-splitscreen-online](../../sm64-splitscreen-online). The
point is coopdx's model: each console runs its own player with no input delay, and coopdx's object
sync keeps the shared world close.

## Milestones

1. **coopdx single player as an N64 ROM**: the decomp's N64 platform under coopdx's game code, PC-only
   systems stubbed, two players and a 240-object pool. Done when it boots and plays the castle at 30 fps
   on a console within 8 MB. This milestone decides whether the port is feasible: stop if stubbing turns
   into rewriting large parts of the game, or it won't fit in RAM or 30 fps.
2. **The link**: coopdx's packets over the cart's USB through a computer app (sm64-splitscreen-online's,
   with rooms), replacing sockets and coopnet.
3. **Two consoles**: the castle first, then a course with enemies, coins and a star, checking the sync
   against coopdx on PC.
4. **What else to bring over** (HORSE, whose stars, the HUD) from sm64-splitscreen-online.

## What coopdx is now (upstream 8cd6e59, May 2026)

- The N64 build is gone: `lib/src` keeps 19 files of libultra, there's no RSP microcode or N64 linker
  script, and `src/game/main.c`, the N64 entry point, is marked deprecated. The Makefile still has a
  vestigial `TARGET_N64` branch.
- Its level and actor data hold no assets: 11,006 `ROM_ASSET_LOAD_*` lines (`src/pc/rom_assets.h`) give
  each array's place in the player's ROM (the segment's ROM address and size, the data's offset and
  size) and the PC game fills them at runtime. The console build can fill them at build time from
  `baserom.us.z64` instead, linking each level's data at its segment address as vanilla does.
- PC-only systems and how far they reach into `src/game` and `src/engine`: Lua 5.3.5 (61k lines, 251
  call sites), DynOS (32k lines of C++, 78), djui, the menus and chat (16k, 22), 60 fps interpolation
  (149). Mods, Discord and Mumble go too.
- The object sync is the part worth porting: `sync_object` appears 1192 times in the game and engine.
  The networking core is about 10k lines; its transport is sockets and coopnet.
- Sized for PC: 16 players, a 1200-object pool (vanilla: 240), 3000-byte packets.
- Nearly every file differs from the decomp (n64decomp/sm64 9921382): 305 of 324 game files, 1284 of
  1387 level files (renamed behaviors, `behParam` for `bhvParam`, the asset macros).

## Toolchain

`n64/Dockerfile` builds `sm64coopdx-n64:latest` on top of libdragon's image, adding Ubuntu's
`mips-linux-gnu` GCC 10.3, the compiler the decomp's GCC build is made for, and `hexdump`. coopdx's code
is modern C, so the port needs GCC; the decomp's original compiler (IDO) can't build it.

```sh
docker build -t sm64coopdx-n64:latest -f n64/Dockerfile n64
```

Checked so far: the plain decomp (`make VERSION=us COMPILER=gcc CC_CHECK=/src/n64/cc_check.sh`, the
check wrapper dropping `-m32`, which the container's arm64 GCC lacks) builds an 8 MB ROM that boots to
the title screen in Ares. Built with libdragon's `mips64-elf` GCC instead, the same source hung at boot:
the exception handler faulted on its own store in a loop (TLB miss on store, a zero base register).

## Next

Step 2 of milestone 1: an N64 Makefile for coopdx's tree (`n64/`), with the decomp's libultra, RSP
microcode, boot code and linker script, the asset macros filled at build time, and stub headers for the
PC systems; then an inventory of what doesn't compile.
