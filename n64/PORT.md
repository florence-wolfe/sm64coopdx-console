# sm64coopdx on the N64

A port of [sm64coopdx](https://github.com/coop-deluxe/sm64coopdx) (upstream: the `upstream` remote; this
work is on the `console` branch) to the Nintendo 64, one player per console, the consoles linked through
SummerCart64 USB and a computer app, as in [sm64-splitscreen-online](../../sm64-splitscreen-online). The
point is coopdx's model: each console runs its own player with no input delay, and coopdx's object
sync keeps the shared world close.

## Milestones

1. **coopdx single player as an N64 ROM**: the decomp's N64 platform under coopdx's game code, PC-only
   systems stubbed, two players and a 240-object pool. Done when it boots and plays the castle at 30 fps,
   with sound, saving to the EEPROM, on a console within 8 MB. This milestone decides whether the port
   is feasible: stop if stubbing turns into rewriting large parts of the game, or it won't fit in RAM or
   30 fps.
   - **The courses at 30 fps**, before the link: the third milestone needs one with enemies, coins and a
     star. Stop and decide what to cut if it takes rewriting large parts of coopdx's drawing.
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

## Building and testing

```sh
docker run --rm -v "$PWD":/src sm64coopdx-n64:latest make -f n64/Makefile -j10
```

makes `build/n64/sm64coopdx.us.z64` (8.1 MB; it needs an Expansion Pak). Options: `N64_AUDIO=1` for sound
(see below), `N64_AUTOPLAY=1` for a test build whose controller 1 plays a script (`n64/src/autoplay.c`):
the intro, into the castle, Mario walked into each of its first area's 16 doors (each logged: opened, the
dialog of a locked one, or not reached; two aren't), each course (and PSS, twice) for 600 frames as its
painting leads there, Mario running in circles and the camera turned all around, each logging the most
of the frame's gfx pool and of the heap it used and its Mario objects, then out of the front door and
back every 300 frames, with the heap logged. It also logs a checksum of each segment it decompresses, to check against another
MIO0 decoder.

In Ares, the game logs to the IS-Viewer every 60 frames where a frame's time went (the game's logic,
drawing, the wait for the screen, and the RSP and RDP's time with a frame). `N64_PROFILE=1` adds a
sampling profiler (`n64/src/profile.c`): `python3 n64/tools/profile.py SYMBOLS LOG "autoplay: to course"`
lists the functions taking the CPU's time in each part of the test build's tour, with their callers and,
for one function, its hottest addresses (its build has line numbers for `mips-linux-gnu-addr2line`). When the game stops,
it says why on the screen as well as in the log (`n64/src/report.c`), so a photo of a freeze is enough to
find its cause: a fault (the thread, where, the address it read), a hang (no frame for 3 seconds: the
RSP's and RDP's status and every thread's place) or a fatal error (`n64_fatal`, with the heap's map and
its big blocks). Each gives the return addresses found on the stack, innermost first (stale ones
included); `mips-linux-gnu-nm -n` of the ELF names them.

## How the console build works

- **Memory** (`n64/sm64.ld`, `n64/regions.h`). coopdx uses an asset's address as a plain pointer, but
  vanilla's assets don't all fit in 8 MB at once. Each segment number has a fixed region of RAM that its
  assets are linked at, and a level's `LOAD_MIO0`s fill it (`n64/src/segments.c`), so the pointers are
  right while the level is loaded. A segment decompresses straight from the ROM, read as three streams:
  vanilla reads it whole into memory first, a buffer (229 KB for the castle) that the heap, split by
  what lives across levels (coopdx's surface and display list pools grow to the biggest level's), can't
  always find. The code and what coopdx keeps in RAM (behaviors, level scripts, geo
  layouts, Mario's animations) load at boot: the boot code copies the first megabyte, `n64/asm/entry.s`
  the rest. Between them and the regions, a 1.28 MB heap (`n64/src/libc.c`). From the bottom: code and
  data 2.4 MB, bss 0.7 MB, buffers 0.7 MB, heap, regions 2.5 MB, frame buffers.
- **Rendering**. The console's `gbi.h` is the decomp's, for Fast3D: coopdx's is its PC renderer's.
  Matrices stay floats for the game's math; `gSPMatrix` hands the RSP a fixed-point copy
  (`n64/src/gu.c`). coopdx draws each frame as the frame before and patches it toward this one for every
  frame a PC shows; on the console `rendering_graph_node.c` draws only the current frame, and the other
  patches run once at delta 1 (`n64/src/frame.c`).
- **Drawing as the PC does**. coopdx's PC renderer accepts things the RSP and RDP don't, and coopdx's
  changes rely on some. Where they're in its engine, `TARGET_N64` blocks: the near plane (vanilla's,
  for the depth precision decals need), the light count where models copy lights (`n64/port.h`). Where
  they're in models, the build rewrites them (`n64/tools/rdp_models.py`): one-cycle combines reading a
  second texture, 64x64 textures loaded whole (twice TMEM), Toad's 63-vertex loads. Everything else in
  `gfx_pc.c` that departs from the RDP is a coopdx extension the console's code doesn't use.
  `n64/tools/check_display_lists.py` finds those in display lists, for coopdx's next changes:
  `fd -e c . actors levels bin src -E src/pc | xargs python3 n64/tools/check_display_lists.py` finds
  only the models the build rewrites, whose rewritten copies (`fd model.inc.c build/n64/n64gen`) it
  passes. It reads only display lists in source, not those the game's code builds.
- **The FPU**. coopdx's code is written on PC, where a NaN just goes through. The VR4300 traps on an
  operation on a NaN or a denormal, or a conversion to an integer that doesn't fit, and those traps can't
  be turned off. FPU exceptions are off, and a fault thread does those operations in software the way a
  PC would (`n64/src/fpu.c`), logging the first few with their PCs so their sources can be fixed
  (`atan2_lookup`'s 0/0 was one).
- **coopdx's PC systems**. Lua, DynOS, the menus and networking are stubs that behave as coopdx does with
  nothing loaded or connected (`n64/src/stubs.c`), declared by coopdx's own headers; DynOS's model
  manager is redone in C (`n64/src/models.c`); coopdx's local player, synced objects, dialog table and
  model and object lookups are built from its own sources. The console hosts its own game, as coopdx's
  single player does (`n64/src/n64_main.c`).
- Changes to coopdx's own files are `TARGET_N64` blocks.

## Milestone 1: where it is

Checked in Ares (the Expansion Pak's 8 MB): it boots into the castle grounds with a fresh save, plays the
intro (Peach's letter, Lakitu's flight and dialog), and Mario runs and jumps. 30 fps (two vblanks a
frame) in the grounds and inside the castle, dialog text included; a castle frame is 2-14 ms of game
logic and 6-9 ms of drawing, and the RSP and RDP take 11-14 ms with it. The pause menu pauses, resumes
and exits a course; a saved star is in the EEPROM at the next start (the test build saves one: delete
the `.eeprom` Ares keeps next to its ROM for a fresh save). Ares's timing is only close to a console's.
Not yet tried on a console.

Open:
- **Sound** is off. The RSP audio task is restored (`src/audio/external.c`, `N64_AUDIO=1`). coopdx made
  `wait_for_audio_frames` return at once (on PC it would wait forever), so `audio_reset_session`
  repurposed the audio memory under frames still being made and played: it waits again in audio
  builds. The audio thread still faults in its first second (the test build: `reclaim_notes`, a note's
  layer pointer bad, at frame 20). Audio also costs about 3.5 ms of CPU a frame.
- **The RSP and RDP** take longer than a frame where a course draws the most (in Ares, BOB 40-57 ms,
  DDD 54, TTM 43; the castle 11-14), as the CPU's drawing does there: both scale with what's drawn.
  Ares's RDP timing is approximate, so this wants measuring on a console before changing what's sent.
- **The courses' frame rate.** In the tour, in Ares: the castle 29 fps on average, BOB, WF, JRB, CCM,
  LLL, DDD, TTM and THI 24-25 (their worst seconds 50-60 ms a frame), the rest 27-30. Done so far, each
  measured with the profiler: vanilla's level bounds (coopdx's 64x64 collision cells, cleared every
  frame, took 10-17% of the CPU), each node's matrix made fixed point once from the matrix stack
  instead of a float copy converted at each load, vanilla's affine `mtxf_mul`, no copying or scaling by
  1 in `mtxf_scale_vec3f`. What's left is spread out: the scene graph (objects, coopdx's bones, the
  master list), collision (`find_floor`, coopdx's in floats), object updates. A frame's gfx pool is
  192 KB, twice the most a course used in the tour (DDD's 97 KB).
- RR fills the object pool (240, as vanilla's): what spawns past it doesn't.
- coopdx's `OSContPad` has PC fields, so libultra's controller reads land shifted for controllers 2-4:
  player 2 needs that fixed.
- The Rumble Pak is untested, and the file select (the game starts in file 1).
