# sm64coopdx on the N64

A port of [sm64coopdx](https://github.com/coop-deluxe/sm64coopdx) (upstream: the `upstream` remote; this
work is on the `console` branch) to the Nintendo 64, one player per console, the consoles linked through
SummerCart64 USB and a computer app, as in [sm64-splitscreen-online](https://github.com/florence-wolfe/sm64-splitscreen-online). The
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
2. **The link**: coopdx's packets over the cart's USB through a computer app (a fork of
   sm64-splitscreen-online's, with rooms), replacing sockets and coopnet. First in Ares, two consoles on
   one computer through a relay (done: [Milestone 2](#milestone-2-where-it-is)); then the app, then USB.
   The app, USB on a console and releases followed in December 2026 ([The app](#milestone-2-where-it-is));
   a room server of its own is still to deploy.
3. **Two consoles** (done, December 2026: two and three in Ares, and a console with an Ares guest through
   the app, the `goomba` and `coop` tests in BOB sharing an enemy, coins and King Bob-omb's star; left is
   their speed, the current work, measured on a console: [Speed with three
   players](#milestone-2-where-it-is)): the castle first, then a course with enemies, coins and a star. Console to console
   only, every one running this build: no coopdx on PC in the same game, so the console may play by
   vanilla's rules where coopdx's cost too much (PORT.md's benchmark), as long as the consoles agree.
4. **Lobby, settings and mods** (done, December 2026): a 16 kbit EEPROM, with each player's
   settings kept (done); vanilla's title screen and file select as the lobby, the host picking the file and
   the others watching (done); the room code on the player list (done); the host's settings and mods, built-in ones in C
   on coopdx's hook points (Lua's too big for the console; the hooks, Faster Swimming, and the host's
   Settings and Mods panels, synced to the others, done; mods' shared values, messages and storage, done);
   then mods: a personal star count (sm64-splitscreen-online's whose stars, done), HORSE (done), Hide & Seek
   (Hide & Seek DX v2.5's, done).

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

makes `build/n64/sm64coopdx.us.z64` (10.9 MB; it needs an Expansion Pak), with sound. Options:
`N64_AUDIO=0` for none, `N64_AUTOPLAY=1` for a test build whose controller 1 plays a script (`n64/src/autoplay.c`):
the intro, into the castle, Mario walked into each of its first area's 16 doors (each logged: opened, the
dialog of a locked one, or not reached; two aren't), each course, then Bowser's courses and fights, the cap
levels, WMotR, the aquarium and PSS (twice), for 600 frames each as its painting or entrance leads there, Mario running in circles and the camera turned all around, each logging the most
of the frame's gfx pool, of the heap and of the object pool it used, the objects that didn't spawn (the
pool full, and on the first, what fills it) and its Mario objects, then out of the front door and
back every 300 frames, with the heap logged, and a check that the heap's fullest, the castle's load after the last course, left 64 KB. It also logs a checksum of each segment it decompresses, to check against another
MIO0 decoder. That takes about 20 minutes in Ares; for a test of a few levels, `N64_AUTOPLAY_LEVELS="17 30"`
visits only those, straight from the boot, and `N64_AUTOPLAY_DO=metal` (or `star_exit`) does that 300 frames
into each; `N64_AUTOPLAY_DO=star`, in BOB, gets King Bob-omb's star as a player does (him beaten, his dialog,
the star's cutscene, the star, the dance, the save and the castle); `N64_AUTOPLAY_DO=klepto`, in SSL's first
act, logs the sync objects owned and punches Klepto, who should drop his star. `N64_AUTOPLAY_CHARACTER=1` plays as Luigi (2 Toad,
3 Waluigi, 4 Wario, 5 on the packs' characters in the order found, Mario where there's none), which linked consoles
see too.

The game logs to the IS-Viewer (Ares shows it; a SummerCart64 can pass it to a computer, the ROM's
`0x03FF0000`) every 60 frames where a frame's time went (the game's logic, drawing, the wait for the
screen, the RSP and RDP's time with a frame and the RSP's part of it, and the audio tasks') and how the
sound was fed: buffers queued with the AI already out of samples (`dry`), made by a task that hadn't
finished (`late`), not queued (`full`), frames whose sample DMAs weren't done (`dma late`) and audio tasks
the scheduler dropped. Any of those is a crackle. It also logs a frame over half a second (`long frame`)
and a sound reset that waited that long for its notes (vanilla's waits up to 4 seconds). `N64_PROFILE=1` adds a sampling profiler (`n64/src/profile.c`): `python3
n64/tools/profile.py SYMBOLS LOG "autoplay: to course"` lists the functions taking the CPU's time in each
part of the test build's tour, with their callers and, for one function, its hottest addresses (its
build has line numbers for `mips-linux-gnu-addr2line`); `PROFILE_TAG=d` counts only the game's drawing,
`PROFILE_TAG=g` the rest of its thread (the logic). When the game stops,
it says why on the screen as well as in the log (`n64/src/report.c`), so a photo of a freeze is enough to
find its cause: a fault (the thread, where, the address it read), a hang (no frame for 3 seconds, nor a mod's script
loaded: the RSP's and RDP's status, every thread's place and, in the log, the RDP's commands where it stopped) or a fatal error (`n64_fatal`, with the heap's map and
its big blocks). Each gives the return addresses found on the stack, innermost first (stale ones
included); `mips-linux-gnu-nm -n` of the ELF names them.

Consoles in Ares on one computer: `[CONSOLES=3] [LINK_PORT=9301] n64/tools/link_test.sh ROM SYMS SECONDS OUTDIR
[SHOT...]` (LINK_PORT the first console's debug server port: runs at once need their own)
runs the same ROM in two (or more) Ares instances at real-time speed and links them with
`n64/tools/relay.py`, which has the first host and the others join, in a room it gives a code; SYMS is the build's
`mips-linux-gnu-nm -n`, for the mailbox's address. An instance closed is gone for the others, as a player's
app tells them when its player quits (`LINK_PEER_GONE`), and the rest carry on; `RELAY_LATE=join2=70` has
a console told to join only 70 seconds in, a player joining a game under way. Three instances run at a
quarter to a half of real time on a laptop. The relay serves each console from a thread of its own (polled in
turn, five busy instances let the host's ring fill); a console whose ring is full drops what it sends, which its
log counts (`link: N datagrams dropped`). `N64_NETLOG=1` puts coopdx's own log (every join step, level sync and error) in the
console's, and `N64_AUTOPLAY_DO=goomba` (with `N64_AUTOPLAY_LEVELS=9`) checks an object across them: the
two that joined stand by a goomba, the console owning it (the nearest player's) squishes it, and the
others (the host too far for its copy to run, the other through the host) log it following the owner's and
dying. `N64_AUTOPLAY_DO=djui` (likewise) checks
coopdx's menus and HUD text: the players stand in sight of the host's camera (nametags), then each holds L
(the player list), pauses, opens the pause panel (R) and the player panel, switches to Luigi (right on
the box: left and right step a box's choices on the console), opens the palette editor, picks the shirt
(left, wrapping to the last part, then right twice), raises its green for 40 frames more for each player than the last's, toggles the
cap (Z) and closes them; it logs the panels' state, every player's character and shirt (each console
should see the others' once they leave the editor) and cap (in hand after Z, back on after the panels).
`N64_AUTOPLAY_DO=fps` with `N64_AUTOPLAY_LEVELS="9 24 12 5 22 23 11 36 13 15"` (BOB, WF, JRB, CCM, LLL, DDD,
WDW, TTM, THI and RR, the tour's slowest) measures the frame rate in each course's heaviest views, its first
seconds with the whole course in sight, the camera turned all around, every player running in circles in
the host's sight; `n64/tools/fps_check.py OUTDIR` fails a run where a console's course averages under 27
fps or has a second under 20 (`--min-average`, `--min-slowest`), or one didn't measure a course.
`N64_AUTOPLAY_DO=coop` (in BOB, likewise) checks what players share: the second and third collect a yellow
and a red coin, then the host beats King Bob-omb (from beside him, so its console owns him) and collects
his star, which takes it out of the course; no console's frame is 100 ms long in the 30 after the star is
in its save (written to the EEPROM when saved, it stopped the host's game for 0.4 s); at the course's end
each console checks the coins gone, the star in its save and its count, the host gone and the others still
there, and logs its coin count, which `n64/tools/checks.py OUTDIR` compares (and fails on a failed check,
or a console that didn't finish); then the others leave, and each checks its own save: the host's has the
star, and so has its save (read from the chip, the file whole), the others' haven't (a guest saves into
the host's, in memory).
`N64_AUTOPLAY_DO=leave` (likewise, `checks.py`) has players leave as coopdx's do (`network_shutdown`): the
third once it sees all three, the host when it sees the third gone, which ends the second's game too; each
console checks it's alone in a game of its own, on its own save, and the first two that they saw the third
go. `N64_AUTOPLAY_DO=vanish` is the same with the players going offline instead (a test message on the link
has `relay.py` stop passing a console's datagrams and tell each side its peers are gone, as their computers
would), and `N64_AUTOPLAY_DO=kick` has the host kick the third as coopdx's kick command does: the third
checks it's alone in a game of its own on its own save, with no room code on its player list, the first two
that they're still together, the code still on theirs. The
relay makes the network worse with `RELAY_LOSS` (a fraction of the datagrams lost), `RELAY_DELAY_MS` and
`RELAY_JITTER_MS` (each held that long, give or take, so some arrive out of order), for any of these.
`N64_AUTOPLAY_DO=bubble` (in RR, `N64_AUTOPLAY_LEVELS=15`, likewise) puts the others in coopdx's bubble,
whose model is the console's copy in Mario's group (RR doesn't load the water bomb's): each checks it was in
it, with its bubble. `N64_AUTOPLAY_DO=characters` (one console, in BOB, `N64_AUTOPLAY_LEVELS=9`, with packs after the ROM or without) plays as
every character in turn, each loaded into the character pool as a player picking it would have it: standing turned to
the camera (a pack's in its own palette), running a circle, then in its metal cap, its vanish cap, and up close (the
palette editor's camera), checking each is the one drawn, not Mario's model for one that didn't load, and shows at
once, and that a pack character's "yahoo" sounds from its own voices (a note playing one of its samples);
`SHOT_ON='autoplay: characters: shot'` screenshots each, the game held 2.5 seconds at each line for it (in Ares
a stutter, on purpose). Then it pauses, opens the player panel and presses right on its character box every 8
frames, three times through every character, as a player cycling through them would, checking each is drawn
before the next press (and that the game doesn't hang).
`N64_AUTOPLAY_DO=lobby` (one console, `run_ares.sh`) boots into the title screen and
file select, as a console not built for a test does, and checks that Start and Start start the game on file A
(the single console tours start in the castle grounds on file 1, as coopdx does after its own menu); then
the castle's intro with nothing pressed through Peach's letter, which ends on its own (A for Lakitu's dialog
after), until Mario stands (a player once saw the letter stay up for a minute, music playing, frames still
coming: not seen again, in this test as each character or by hand).
`N64_AUTOPLAY_DO=swim` (one console, in JRB, `N64_AUTOPLAY_LEVELS=12`) checks the Faster Swimming mod: Mario
swims the same 60 frames from the same deep water with it off and then on, and goes twice as far.
`N64_AUTOPLAY_DO=hostmods` (in BOB, consoles linked) checks the game's settings: the host has Faster Swimming
on and nametags off before anyone joins, and the players check they joined with those; each player presses
A on the mod in its own Mods panel, which changes nothing; the host switches the mod off and nametags on in
its panels, through the pause menu, and everyone checks it has the change.
`N64_AUTOPLAY_DO=actselect` (one console, in BOB) checks coopdx's head of a player in an act, over its number
in the act selector: back into BOB from the castle, as if in act 1, the head's two triangles each have the
head's pixels in the picture (without the fix, 12 in the upper left against 106).
`N64_AUTOPLAY_DO=stars` (in BOB, consoles linked) checks Personal Star Count: the host has it off as the
players join; player 1 gets BOB's third star (put on Mario), which stalls no console's frame (as `coop`'s),
and no player list has a count; then the host switches the mod on, and every console's player list counts
the star as player 1's and no one else's (the owners are kept while the mod is off); then everyone goes back
into BOB through the act selector, which shows player 1's head over star 3 (its screenshots are to see), and
the host's save has the star and the mod's storage (read from the chip).
`N64_AUTOPLAY_DO=menus` (in BOB, consoles linked) checks Return to Menu: a player's own does nothing; the
host's, from its pause panel, takes everyone back to the menus, where R opens everyone's pause panel and
Resume closes it; then the host starts its file again, and everyone is back in a game on it. The Mario head
starts `gGlobalTimer` again (`src/engine/level_script.c`), so the tests count the tour's frames themselves.
`N64_AUTOPLAY_DO=horse` (in BOB, consoles linked) checks HORSE's start: the host has it on before anyone joins;
its Return to Menu, then its file select's HORSE button, whose setup every console shows; the host makes
its timer stop Grab and MARIO's first letter an N, and everyone gets both; its Start: everyone in a game on file
A on HORSE's save
(every cap switch pressed, 120 stars); its Return to Menu again: everyone in the menus on the save from before
(a new one's, no cap switch pressed), which none of it reached.
`N64_AUTOPLAY_DO=horsegame` (consoles linked) plays a game of HORSE with the word A (one letter out), from the
file select's HORSE button: the setters pick in their panels, the host BOB's third star, player 1 TTC's as star 1
with its clock random and, on its Data button's panel, its DATA's Cap On (each console checks its run's course is
so), and each run's star is put on its runner at a time of the run (another star for the host's second). BOB's
are grabbed in the air, off a jump, under the timer stop as it's made, GrabX: every console's shown time stops
at the grab's and holds until the landing, whose time the run's is. Everyone sees the setter's panel, its
choice as it goes; everyone's in a run's course from its start and still for its star's dance; each console
checks, watching a run, that it's in its course, hidden, its camera on the runner; each run starts from its
runner's Start on its ready panel, no one in the course before. First the warm-up: its first star vetoed
two to one, its second accepted two to one, everyone running it, the host fastest and setting first. Round
one: the host sets, player 1 beats it (the next setter), player 2 is slower (out), and each console's player
list (L held) has everyone's letters; round two: the host gets another star (out); player 1 wins and
everyone is back in the menus on the save from before.
`N64_AUTOPLAY_DO=horseroutes` (two consoles linked) plays HORSE with the word AB and the timer stop Grab: the
host picks BITDW's route with its DATA's Cannon Open and Cap Off, which each console's save has in its runs;
each runner walks a circle from the start, is put by the pipe and then on it, which ends the run and keeps it in
the course, player 1 slower (a letter), the watcher checking its camera's focus (`gLakituState`) is on the runner
walking and a second after it's put by the pipe (and logging both, for `SHOT_ON` screenshots); then the host
picks THI's 100 coins then star 1 with one retry and its DATA's Cannon Close (the caps' switches pressed again),
each runner takes a pipe to the tiny island (the watcher follows it there, its camera on the runner a second
after), the host gets both stars, the second off a jump, its run over at the grab, still falling (Grab), and
is asked to save after the 100 coins' only; player 1 pauses its run and takes its pause menu's second line,
which reads Retry (a miss, no letter), then in its retry, getting star 1 first, fails and is out.
`N64_AUTOPLAY_DO=horselate` (three consoles, `RELAY_LATE=join2=70`) has player 2 join while the host and
player 1 play (word A, the timer stop XCam): it plays HORSE out of its turns, is "watching" in everyone's player
list, never picks or runs, and watches a run hidden in its course; the warm-up's stars are grabbed in the air,
each run's time its landing's and no one's shown time stopped at the grab (XCam); on the host's pick panel B
does nothing and Start pauses the game, the panel back once it's unpaused; in its run the host is put by King
Bob-omb, a 1-up and the chain chomp's gate, which its console and player 1's, watching, both draw, and its star
spawns as a boss's does, its cutscene playing on both, the runner still, with no save dialog after; the host
pauses its run three seconds (its clock stopped, the others' shown time held, player 1 seeing it paused),
player 1 gives up (Exit Course: a miss); back in the menus the host starts another game, which all three are
in, and the test stops there, the consoles left at its warm-up's vote (its steps again would play that game as
the first, its late-joiner checks failing).
`N64_AUTOPLAY_DO=flood` (alone, or consoles linked; Flood Expanded, made by the app of the player's own copy, and its
levels' pack after the ROM) plays its rounds in the levels `N64_AUTOPLAY_LEVELS` numbers, as its `gLevels` does: in each,
its act, flag and flood where they should be, every player where its round starts, then 300 frames measured as the fps
test does (`fps_check.py`); then its pause menu and settings; to the flag, the host last, the others flying about as they
watch; the next round as its countdown ends, everyone drowned in it; its voting stage, and the level voted for; and no
error in its scripts. With `RELAY_LATE=join2=40` a player joins a round under way.
`N64_AUTOPLAY_DO=hideseek` (three consoles, `N64_AUTOPLAY_PLAYERS=3`) plays a round of Hide & Seek, the host
with the mod on before anyone joins (Touch tags, one starting seeker, ten seconds to split up): once everyone has
been in the waiting room three seconds, the host opens the mod's panel (Start), Start Game, steps its stage box
to BOB (C-Left showing its help on the way) and presses Start; every console checks it has the same stage and roles (one seeker, at random, and two
hiders), the mod's save (120 stars) and settings (no nametags or bubbles; the host's own nametags kept). Each
hider is put to a side of BOB's start; the seeker, held in the air while they split up, pushes its stick and
doesn't move, and as the round begins its stick takes it away; then it's put on the first hider until that one
seeks (a touch, judged on the hider's console), then on the second: every console has both tags, the seeker's,
in the host's events, and "Seekers Win!", and ten seconds later is back in the waiting room, everyone hiding;
the host's own save is untouched in its save (file A never written).
The linked consoles' tests start as a room does (`n64/src/autoplay.c`'s `lobby_phase`): each boots into the
menus; the host waits on the title until no one has joined for 5 seconds, then Start, and Start on file A; the
guests press Start and A and push the stick all along, which must do nothing (their file and cursor are
checked to be the host's), and each holds L a while (the player list shows, everyone in it at the "Main
Menu", with the relay's room code); then everyone goes through the castle's intro, pressing A at any dialog, until Mario has
stood a second, and on to the course. That takes about a minute; `checks.py` checks it in any of these
runs (the goomba's and DJUI's own results are their logs'). Ares's CPU
and RSP times are a console's and its RDP takes none, so a console can only be slower.

### On a console, by itself

A test build starts the next ROM when the computer asks (`n64/src/restart.c`: the SummerCart64's AUX messages, answered by the thread
that watches for hangs, so a stopped game's console does too): `sc64deployer upload --reboot --save-type sram --save BLANK ROM`, then
`sc64deployer debug --no-writeback --isv 0x03FF0000 > LOG` (its input kept open) for a console alone, or `console_test.sh` for one hosting
others, which can be in the simulator (`ARES_RUN=n64/tools/icache/boot.sh`, at a console's speed with no windows). The first ROM is started by
hand. What Ares doesn't show (24 December 2026):
- **The CPU**: `N64_AUTOPLAY_DO=costs` there. An addition of floats takes 3 cycles (Ares: 5), a comparison 1 (3), a word written past the cache
  20 when many follow each other (5), a line of code not in the cache some 50 wherever it's come to; a miss of the data cache 41, 77 with
  a line to write back, as in Ares. `COSTS=console` has `n64sim` count so. A frame's work is then what the console's is but for what the
  RDP and the RSP hold the memory up: 5% more where they do little, 20-28% where they're busy.
- **The cartridge**: a ROM's header has the PI read it as any cartridge could take it, 368 ns for 2 bytes. A SummerCart64 has the next
  8 bytes read ahead, and `link_sc64.c`'s `read_faster` gives it the shorter pulses that libcart has for it, 256 ns: a page of 4 KB comes
  in 0.64 ms, not 0.88, a level some 30 ms sooner. `N64_AUTOPLAY_DO=cart` reads 24 MB again and again at each: 288 MB of them right, and
  so they were at a third of that pulse, with the first of 1,536 blocks of 16 KB wrong at a quarter. `sc64deployer info` says
  whether the console ever read before the bytes were there (`PI FIFO flags`: none, but "Read wait, Read failure" once that test had
  gone past the limit).
- **The RDP**: Ares's takes no time, the console's 20-45 ms a frame of Flood's at first, more than a frame has in a third of its levels.
  `N64_RDP_TRY=1` with `N64_AUTOPLAY_DO=flood` measures a still scene drawn several ways by the RDP's own counter (`n64/src/rdp_try.c`), and
  `n64/tools/icache/rdpsim.c` says what a frame's list gives it, from a dump of the simulator's, and about how long that takes: a
  microsecond for each row of each triangle however short, three for a triangle, 3.5 cycles a pixel drawn and 2 a pixel tried in a mode that
  reads the picture, whether it's seen or not.

### The benchmark, against vanilla

`N64_AUTOPLAY=1 N64_AUTOPLAY_LEVELS="9 24 5 22 23 36 17"` tours BOB, WF, CCM, LLL, DDD, TTM and BitDW, 600
frames each, the same input each time. `n64/bench/vanilla.patch` gives the decomp (`build/decomp-check`, built
with IDO as vanilla was: `make VERSION=us COMPARE=0`) the same log and tour, from the boot through the file
select. On a console, `sc64deployer upload --save-type sram ROM` (vanilla's: `eeprom4k`), reset, and `sc64deployer debug --isv
0x03FF0000 > LOG`; `python3 n64/tools/bench.py LOG` averages each course: fps, the CPU's logic and drawing, the
RSP's time and the RSP and RDP's, and the RDP's counters (pipeline, TMEM loading, command buffer, on a console
only). Ares's CPU times are close to a console's, its RDP takes no time. Its input counts from each course's start, so both builds
run the same path (they lose the same lives). `N64_DLCOUNT=1`, and `n64/bench/vanilla-dlcount.patch` on top
of the other, count what each frame's display list gives the RSP (`n64/src/dlcount.c`, every 4th frame):
`n64/tools/dlsum.py OURS VANILLA` sets the courses side by side, `n64/tools/dltop.py LOG SYMS LEVEL` names a
course's lists that change the most state. Counts don't depend on timing: Ares is enough.

On a console, December 2026, the same path in both (ms a frame, vanilla / this port, after the fixes below):

| Course | fps | Logic | Drawing | RSP | RSP + RDP | TMEM |
|---|---|---|---|---|---|---|
| BOB | 28.9 / 25.3 | 7.3 / 11.0 | 10.8 / 15.1 | 20.3 / 27.4 | 21.4 / 27.9 | 1.4 / 2.3 |
| WF | 28.4 / 29.8 | 7.4 / 7.6 | 10.1 / 12.5 | 14.9 / 18.9 | 19.2 / 23.8 | 1.3 / 1.7 |
| CCM | 29.1 / 29.2 | 5.6 / 5.8 | 11.6 / 13.5 | 18.6 / 22.7 | 21.2 / 24.8 | 1.3 / 1.7 |
| LLL | 28.9 / 29.7 | 7.0 / 8.9 | 8.2 / 11.3 | 13.5 / 17.5 | 17.7 / 22.6 | 1.1 / 1.7 |
| DDD | 28.6 / 24.5 | 4.9 / 10.0 | 8.3 / 16.8 | 14.3 / 20.5 | 21.1 / 27.1 | 1.3 / 2.5 |
| TTM | 28.3 / 28.5 | 7.6 / 9.4 | 10.8 / 14.9 | 15.0 / 20.9 | 18.9 / 23.4 | 1.0 / 1.6 |
| BitDW | 30.0 / 29.9 | 4.0 / 5.6 | 6.3 / 8.9 | 11.9 / 13.4 | 13.9 / 15.0 | 0.6 / 1.0 |
| Castle | 30.0 / 29.9 | 3.6 / 4.3 | 8.3 / 6.2 | 11.9 / 13.2 | 19.4 / 20.0 | 0.6 / 0.7 |

Before them (a slightly different path), this port ran BOB at 23.4 fps, WF 25.0, CCM 25.8, LLL 24.8, DDD 22.2,
TTM 24.1. What closed most of it: the master list set its layer's render mode again before every display
list, not only around those that change it; coopdx keeps every coin formation's coins from a level's start,
where vanilla spawns them near a player; it runs every hidden object in full (InfiniteRenderDistance); and
it draws every object's nearest level of detail at any distance (ProcessLODs). In display list calls and
state changes a frame the courses are within half again of vanilla's now (from two to three times), in
triangles still a quarter to three quarters more (DDD the most).

Then, from comparing each course's objects in both builds (`objdiff.py`, its census) and the CPU's functions
(`aresprof.py`, sampling Ares through its debugger, for any ROM): fish schools and cannons as vanilla's (coopdx
keeps every school from a level's start, and a cannon under every closed lid, drawn); vanilla's view culling
(coopdx's is a third wider); Mario's levels of detail (vanilla's medium poly body, made each player's colors,
`n64/tools/mario_lod.py`); floor searches in integers; no timing of each matrix. In Ares the courses' triangles
a frame are vanilla's now (-5% to +11%), the RSP within 1-3 ms of vanilla's, and the CPU's drawing 2-4 ms more.
Still coopdx's: the synced objects it spawns at a level's start that vanilla spawns near Mario (goombas,
Bub, chain chomp's chain, LLL's bridge platforms and flames, TTM's clouds, BitDW's platforms): spawning them
near a player would need coopdx's network spawning, so their ids agree between consoles.

## How the console build works

- **Save**: the cartridge's 32 KB of SRAM, which the ROM's header asks for (the homebrew header's game ID `ED`,
  save type 3 in its version byte; a SummerCart64's menu and Ares take it from there), in the 8-byte blocks of
  the 16 kbit EEPROM it was until v0.1.0 (a breaking change: no save of before is read).
  Vanilla's save is its blocks 0-63; from 64, the console's own settings (`n64/src/settings.c`): the player's
  character and colors, read at boot and written when the player's panels close; from 72, the mods' storage
  (`n64/src/mods.c`), Lua mods' own files (`n64/src/mod_files.c`) and ROM hacks' saves (`n64/src/hack_save.c`), to the SRAM's end.
  This libultra has no DMA for SRAM (its PI manager's reaches the ROM
  only), so the save is read and written a word at a time through the PI (`n64/src/save.c`), holding the PI's
  access as the manager's DMAs do, domain 2 at commercial games' timings: a write takes microseconds (the
  EEPROM's 12 ms a block, 22 a save, had a star stop the host's game for 0.4 s, until a block a frame went to
  the chip), and a SummerCart64 saves the SRAM to its SD card a second after the last. The game checks as it
  starts that the cartridge keeps what's written; on one that doesn't (a flashcart told another save type),
  nothing lasts past power-off.
- **Code and data paged from the cartridge** (`n64/src/paging.c`, `n64/asm/paging.s`; as GoldenEye's were, from
  boot: Mario's animations, 569 KB, and the title screen's Mario head's code and the data it only reads, 290 KB, which
  the heap has now; and mods' compiled Lua, below): linked at a window no RAM has (`0x7F000000`, `n64/sm64.ld`'s `paged`
  segment), which the CPU's TLB maps, read-only, each 4 KB page of it copied from the cartridge into one of
  64 frames of RAM (`n64/src/n64_main.c`, 256 KB of the heap's) when it's first run or read (libultra's refill vector and
  general one's first ours, anything else its exception as before). The TLB has 32 entries of two pages, which what a round of
  Flood's runs and reads is more than: one more takes any's place, but a page whose entry's gone stays in its frame until
  another page takes that (the next of those the TLB hasn't), and a list has where each page is (`gN64PagePlaces`), from which
  the TLB miss's vector makes its entry again, 29 instructions, some 2 microseconds where a copy takes 640. It was the C that
  did it until 27 December 2026, which looked through the entries and the frames for it: 25 to 50 microseconds, 7 to 11 times a
  frame of a round's host and 40 of a big mod's, and as much again for what that put out of the caches: 0.74 ms of the host's.
  (An entry had a pair of frames of its own at first, 20 of them: what a frame uses lies on pairs with one page wanted, so a
  quarter of them held nothing.)
  The copy waits for the PI's DMA going on, polls its own with interrupts off, and clears the PI's
  interrupt only if no DMA of libultra's PI manager left one first; the caches' lines the frame's last page was read
  through are invalidated first, as they're indexed by the address a line was read at (the caches whole at first, all
  the game's lines with them). Paged code calls the game's long (`-mlong-calls`), and
  the game calls the head's long (`src/goddard/renderer.h`'s `long_call`s). Mario's animations have their pointers
  made by the build (`tools/mario_anims_converter.py --absolute`), not in place by `load_patchable_table`. The tour
  copies 114 pages in all, at most 5 a second (0.93 ms each); the head some 150 as it comes up (`N64_AUTOPLAY_DO=lobby`),
  then none; the test builds log them each second (`paging:`), and the tour's state sums take the paged
  segment's addresses for addresses too.
  What the title screen's frames draw takes some 30 frames. Put in the segment before the head's code, coopdx's names
  for Lua (below) moved it by part of a page, and it took a few more than the 32 there were then, the one filled longest
  ago always the next wanted: 840 copies a second, 37 ms of each frame. So there were 40 (64 since Flood's rounds), one is
  taken from any (half the copies, in the same place),
  what's new goes after the head's, and the lobby test checks that the title's
  pages stay in memory. In Ares with a debugger (the linked tests' relay, the app's link) each page's TLB miss also
  halts the console until it's told to go on (S0b, as the FPU's S08): the relay and the app do so at once
  (`relay.py`'s `HANDLED`, `gdb.rs`'s `STOPS_HANDLED`), where the relay waited 0.3 s each time and the app took it for a
  reset.
  `N64_AUTOPLAY_DO=paging` (BOB, its music playing): four functions in page pairs of their own, each reading a table
  in another, through four frames; each right, frames that had others' code running the new, nothing copied for
  what's mapped, 300 frames of calls each copying with the music on, and last a read past the code paged, the log's
  FAULT with its address (the crash screen). In Ares 0.80 ms a page (0.90 at most); on a console (SummerCart64) 0.85 ms
  (0.94; 1.51 for a pair, as it first copied), its audio never dry, late or dropped meanwhile.
- **Mods' Lua compiled to C** (run from the paged window): `n64/lua` is Lua 5.3.6's
  runtime as lua.org releases it, changed only behind `LUA_AOT` (`luaconf.h`): no interpreter or parser, each
  function's prototype given its compiled code (`Proto.aot`), which `luaV_execute` runs; `luaV_aotload` makes a
  script's strings (kept by the collector: `global_State.aotstrings`, marked with its roots) and loads its prototypes
  (its bytecode without instructions, constants or debug information), giving each its code; text chunks aren't
  loaded; `ldebug.c` reads no instructions. The app's `convert/lua_c.rs` makes each of a script's functions (read by
  `convert/luac.rs`) one C function doing what the interpreter did for each instruction (`laot.h` has its macros),
  its operands, jumps and constants worked out (numbers in the code, strings the script's array, a key that's a
  constant short string or integer looked for as `luaH_get` would); calls are C calls (`luaD_call`), so Lua calls nest
  200 deep at most and a tail call keeps its caller's frame. Errors keep no line or variable names. Its test compiles
  our own Lua programs (every instruction's every way, constants of each kind) with the runtime for the machine it
  runs on and compares what they print with Lua's own (mlua's 5.3.6). Flood's 48 scripts compile with the app's GCC
  (`-Os`, freestanding): 780 KB of code, 116 KB of data; loaded, 229 KB of Lua's memory on a 64-bit PC (373 KB with
  each function's constants), about 150 KB on the console.
  What an instruction does is mostly the runtime's (`lvm.c`'s `luaV_aot*`: a table's get and set, whole, arithmetic,
  loops, closures), in RAM and shared, each site only its call: written out in each function's code, Flood's was 2.40 MB
  (three times the pages to copy, and slower in every test), 4,200 of its values' copies calls of memcpy, which GCC makes
  of a 16-byte struct's for size (`setobj` copies its two fields). Compiled code names nothing of the game's: it calls
  the runtime through a table of jumps at an address that never moves (`laottable.h`, 0x80000500; `laot.h`'s
  `LAOT_FUNCTIONS`, only ever added to), and finds its script's strings through its prototype (`Proto.k`, which has no
  constants), in Lua's memory. So a pack's block is only read, all its relocations its own, which the app can work out
  as it makes the pack.
  A mod's scripts are one block of a pack's (`convert/code.rs`'s `paged`, a mod's row with `paged` set;
  `n64/lua/laotmod.h`'s list of them in it), which stays in the cartridge: the game gives it an area of the paged window
  after its own, at a multiple of 64 KB (`n64_paging_add`), and as each page comes in adds the area's place to its
  addresses' high halves (the low ones are the same wherever it is), four a page on average in Flood's, their places
  all the heap it takes (736 bytes for the Lua test's 406 KB). Code goes about in itself by branches, which reach 128 KB: in a
  longer function (a script whose tables are its animations' 18,000 numbers is one of 320 KB) those that don't are jumps, whose word
  has a quarter of the address in it, and that's made right so too (its place is odd). A pack delivered over USB has its mod so too, until its
  computer is about to put others where it is ("delivered" below).
  It has a C library of its own (`n64/lua/laotlib.c`, wherever it's compiled, so that the test below is of it too): the
  game's maths is single precision even for doubles, and libultra's `%g` inexact and its infinities PC's not, and
  neither can change (the game's state is exact). Its maths is msun's (within an ulp of glibc's but for tan, sinh, cosh
  and tanh, 7 at most), its formatting exact (3.5 million random formats the same as glibc's), its reading of numbers
  exact to 15 digits; `math.random` starts the same on every console, as `pairs`' order is (no seed of the time's).
  `n64/src/lua_host.c` makes its states: the heap's memory, its blocks of 1 KB or less from 4 KB ones without the
  heap's 16 bytes each. Lua's calls nest on the game thread's stack, 32 KB now (8 KB before; the deepest Lua test takes
  22 KB): `luaD_call` raises "C stack overflow" with 6 KB left (`LUAI_CSTACKLOW`). The compiler's conversions between
  doubles and 64-bit integers are `n64/src/libc.c`'s, and libultra's `__moddi3` divides signed now (it was wrong for a
  negative number; the game had none). The console's FPU takes denormals as zero, and so Lua does there.
  Each function has a second, typed form (`convert/typed.rs`), which is the one that's run: its values are C's, an int, a
  float, an address of one of the game's objects, as far as the script says what they are, and what isn't so is seen as it
  runs: then the function goes on in its other form, from that instruction on (`luaV_aotbail`; a function that does so 200
  times is only run in its other form from then on, half of its times forgotten every few seconds). What the app knows for
  that is `n64/tools/lua_known.txt`: where each field of coopdx's objects is on the console and its type, and which 1,062 of its
  functions can be called as C's, with what they take (made by `make -f n64/Makefile N64_F3DEX3=1 N64_AUTOPLAY=1 lua_known`,
  `n64/tools/lua_known.py`, of the console's own build: none of them reaches Lua, a mod's hook that is, nor does the part of one
  that's rarely run, which the build puts elsewhere, `NAME.cold`: up to v0.1.5 those weren't looked at, and 105 did); a pack's
  number for it must be the ROM's, or its functions are run in their other forms. An argument is taken for the kind of object that has the fields it's looked in for
  (a player's Mario if several do); a script's own `local m = gMarioStates[0]` for what it was made. A global that's one of
  coopdx's constants or functions, or a mod's own that's set once to a number, is taken for that: looked at once the scripts
  have run, and as such a name gets another value (`luaV_aotready`, `luaV_aotwrites`). `m.pos.y + 100 > gLevelValues.x` so is a
  dozen instructions where it was as many calls: a round of Flood's scripts took 14.1 ms of a host's frame before, 9.5 since.
  Its tests: random scripts, each compiled so and run by the console's runtime on the machine they're on, against Lua's own
  (`SEED`, `SCRIPTS`; some 1,000 of a seed's functions' runs, a tenth of which go on in the other form).
  A global's name was looked for in the mod's `_ENV`, then by its metatable in coopdx's `_G`, each time: now a script keeps,
  by each global it names, the slot it was found in last (`lvm.c`'s `luaV_aotglobal`). As one of those tables has a name more,
  or some of it moves, those of them that are elsewhere now are found again (`luaV_aotreplace` and those by it), no others: with
  all forgotten, each name of coopdx's a script used for the first time was a few frames of 100 ms and more. A script's strings, over half of what the
  collector went through, are out of its way once all are loaded (`luaC_fixaot`), and it starts again only as half of
  what Lua's chunks have free and of what the heap has to spare is garbage, 192 KB at most, or a quarter of the first if the
  heap has none to spare (`n64_lua_garbage`): with
  50 KB, every 7 frames of a round, 2 ms of each. Lua's state and stack have places of their own, not the heap's
  (`lua_host.c`), a table's entries start a line of the data cache, and a hook's call is one function (`n64/src/lua_hooks.c`,
  with `ldo.c`'s `luaD_handledcall`), its error handler not on the stack; an event's functions are protected from an error
  together, by one `setjmp` (`n64/tools/lua_hook_events.py`): one that fails is logged and the next goes on.
  A function that only draws needn't run each frame for its picture (`n64/src/draws.c`). The app finds those of a mod that do
  nothing else, whatever they're called with: `convert/draws.rs` follows each through all its paths and all that it calls, and
  takes for not what it isn't sure of (Flood's scoreboard, its rankings, its pause menu and its HUD's parts are). One that
  draws all it did where it did the last time (its texts may be others) isn't run for the next 6 frames, or 30, the longer it
  takes: what it drew is kept as a list and drawn. All of it is in that list: with calls of its texts' own (`hud_kept.c`, below)
  one of those that went, for another text of the HUD, took the whole with it, and late in a game Flood's scoreboard ran every
  frame, 9 ms of it. What the app took for granted, that the globals it calls are what the scripts or the console made
  them, is looked at each time it runs. `n64/tools/lua_tests/draws`. One whose list can't be kept (over 16 KB, the heap full, a
  function that it calls is another now) runs each frame, but each of what it draws is kept by itself, and its own list is tried
  again 8 frames later, then 24, 56 and so on (31 December 2026): it was tried in each frame, with nothing kept. Twelve lines of
  text took 3.9 ms of each frame so, 1.4 now.
  `N64_AUTOPLAY_DO=lua` (BOB): the test's programs, compiled by the app into a pack (`LUA_TEST_OUT=build/lua_test
  MIPS_GCC=.../mips-elf-gcc cargo test programs_for_the_console -- --ignored`, in `netplay/app`; then the ROM built, and
  `n64/tools/characters.py append ROM build/lua_test/lua_test.pack OUT`), run paged on the console, each in a state of
  its own: each prints what Lua does and gives the heap back.
- **Lua mods** (compiled in packs, above): coopdx's own Lua layer runs them, its files as they are but for a few
  `TARGET_N64` branches (`src/pc/lua/smlua*.c`: starting and stopping, `require`, its objects, sync tables, hooks, its
  39,000 lines of generated bindings), its code and tables paged from the cartridge. The game calls it by coopdx's names
  through `n64/src/lua_calls.c`, which gives what it does with no mods while there's none on, and else calls coopdx's
  (named otherwise by `n64/src/lua_names.h`), long. A pack's Lua mod is one of the console's mods (the Mods panel, its
  id): Lua starts again with those on as a game starts and as they change, `gActiveMods` made of them
  (`n64/src/lua_host.c`), each script run in its path's order as coopdx does, `require`'s found among the mod's files.
  In the menus a mod has only what the network brings; as the game starts, within a frame, its first `HOOK_UPDATE` comes
  before the frame's other hooks, as each does on PC (`n64_lua_playing`).
  coopdx's names (4,205 constants and 2,027 functions, all globals from the start on PC, which would be 400 KB here) stay
  in the cartridge, looked for as a script first uses one (`n64/tools/lua_globals.py`'s hashed table,
  `n64/src/lua_globals.c`: `_G`'s metatable's `__index`), so any mod has all of them. The app's test
  `the_console_has_coopdx_s_constants` has each the same as coopdx's own Lua makes it, but for the four the console's
  headers have otherwise (`MAX_PLAYERS`, `OBJECT_POOL_CAPACITY`, `PACKET_LENGTH`, `MAX_RX_SEQ_IDS`: the console's). What
  of coopdx's names is Lua, not C (`math.clamp`, the tweens, read-only tables), the app compiles into every mod's block
  (`lua_c.rs`'s `prelude`). The functions the console has are `n64/tools/lua_functions.txt`'s,
  1,970 of 2,001, each coopdx's own by its generated binding, paged: most are the game's, which is here anyway, and with
  all of them the heap has 32 KB less than with the 218 that Flood uses. The others are stand-ins, which say so in the log once
  and give nothing: what sets the PC renderer's shaders (what reads them gives what it is with none set), its
  lighting engine's lights, another level's skybox, a texture in place of the game's, a list or vertices made longer, and the
  menus' own objects. The app names those a mod uses. What the console has otherwise:
  - `n64/src/warps.c`: the warps to a node, into a level again, out of one and to where a game starts, and what reads a
    level's script (`level_script_parse`) and collision. Another level's own data is in the cartridge, compressed: its
    areas and objects are given, its macro objects and collision aren't.
  - `n64/src/mod_storage.c`: what a mod keeps by name (`mod_storage_save`), an entry of the save's list beside its files'
    (`n64/src/mod_files.c`), written within a second of a change. A text of 1,024, the most there can be, comes back without its last, as on a
    PC, where its end takes that place: Usamune keeps a ghost in pieces of as many, and counts on it (up to 41 seconds of one were loaded in the
    simulator; one of 51 has no room while it's made, an error and no ghost).
  - `n64/src/mod_text.c`: the names of courses, acts and the pause menu's texts, and dialogs, that mods replace. coopdx has
    a table of all of them, twice each, 112 KB, and each dialog's text for Lua, 136 KB: here only those replaced or read.
  - `n64/src/mod_menu.c` (paged): a mod's own menu, which a C button opens on its row in the pause menu's Mods, on a guest's
    console too; the pause panel's Mod Menu has every mod's at once. In it are what the mod adds to coopdx's (texts,
    buttons, boxes, sliders and text to type, `hook_mod_menu_*`), and its chat commands, as the console has no keyboard: one
    picked runs with the menu closed (Usamune's own menu opens by one, `/usm`, only). One that takes words has them in a list
    after it: those of its description's `[on|off]`, as coopdx's chat box completes them, and those its mod answers with when
    it's run without, as coopdx's own mods and most others do: `/flood start [ level_id | random ]`, `/flood speed number`.
    Any others are typed with the D-pad or the stick, letters up and digits down. `N64_AUTOPLAY_DO=modmenu` presses all of it
    (`n64/tools/lua_tests/menu`), on one console or on some linked.
  - `n64/src/chat.c` (paged): what a player types in the app (`LINK_CHAT`, `n64/src/link.h`), done as coopdx's chat box does it:
    a mod's command, or coopdx's own but for those of the lists the console hasn't (the banned's, the moderators'); anything else is
    said to everyone in the game. What mods and players say shows in popups (`n64/src/djui_n64.c`), as Hide & Seek's lines do,
    three at a time at most, and in the app. A popup over a menu's row doesn't take its press. `RELAY_SAY="join1=40:/players"`
    types a line in a linked test, whose `relay.log` has what each chat has.
  - `n64/src/stubs.c`: no window, chat box, coopdx's console, free camera or lights, and what each gives then.
  What a mod sets by them is as it was once Lua stops (`undo_changes`: coopdx does so as a game ends). On a PC that's the end of the
  game, and a mod isn't switched off in one; here it is, in the pause menu's Mods, and what it did to the game may not stay (27 December
  2026: Smash Bros. Co-op's menu was a level of its own without its objects then, black, Mario in the colors it had given him). So:
    - from a level of a mod's, and as a game mode goes off (its `-- incompatible:` says `gamemode`), the player goes to where a game starts, as
      by a mod's own `warp_to_level`, with the save's stars (`over`). Any other mod leaves the player where they are.
    - the players have their own character and colors again; time that a menu had stopped goes on, and the level's music, if the mod had songs of
      its own; and Mario, in an action of the mod's, which nothing would ever end, stands or falls.
    - the server settings are the host's own (`gServerSettings.bubbleDeath = 0`, as Flood has it, was the host's from then on, and saved as theirs).
      `host_settings.c` keeps what they'd be without Lua's mods. What the host chooses in the pause menu meanwhile is their own; its players are
      sent both.
  `n64/tools/lua_tests/leaves` and `mode` do all that in `N64_AUTOPLAY_DO=luamod`, and `luasync` does it with consoles linked. A mod writes the save
  only in its file's other copy (coopdx's backup slot), never the player's own (`n64/src/lua_calls.c`'s `may_write_save`):
  Flood sets flags before it goes to that copy, and Usamune's menu gives and takes stars, which on PC stay in the player's
  file. A message of coopdx's with no text for a name (`%s` of NULL) says `(null)`, as on a PC (`n64/lib/src/_Printf.c`).
  `n64/tools/lua_tests/functions` is a mod that calls them and checks what each gives, for `N64_AUTOPLAY_DO=luamod`
  (which checks the player's save too, in memory and in the cartridge); what draws, acts on the current object or sends
  waits for the hooks and messages.
  The game's objects (`gMarioStates[0].pos.y`): coopdx's tables of their fields are made again for the console by
  `n64/tools/lua_fields.py`, as its generator writes each type as a PC's: seven of 2,122 had another size here
  (`Object.bhvStack`, `Mod.size` and a display list's words 4 bytes, a vertex's x, y and z `s16`s), and each is checked
  against the compiler's as it's built. coopdx's way, a call for each read or write that looks the name up and finds the
  Lua object of what it gives, was 25 to 33 us; so Lua's runtime does them itself (`n64/src/lua_fields.c`): where each
  field is and its type, by the name's string and the object's type, and the Lua objects lately pushed, are kept as
  coopdx's functions find them (6 KB of heap while Lua's on), and what isn't kept or isn't a number, a boolean or an
  object goes coopdx's way. The first time, a field is found by 48 bits of its name's hash in one table of all 2,158
  (`n64_lua_field_find`): coopdx's search reads the names themselves, for each some pages of the cartridge, which was most of
  a mod's first frame. Each row it looks at is read by itself (`n64_paging_peek`: ten of them some 100 microseconds, where they
  were on two or three pages to copy). The luamod test does every such field of 17 of the game's structures both ways, 11,834 reads
  and writes, the same. An object no script has is freed (coopdx keeps each it ever gave a script).
  In Ares (`n64/tools/lua_tests/speed`): a table's field 1 us, `m.action` 3 (27 before), an object's field 3 (33),
  `gMarioStates[0].pos.x` 11 (73), a Lua function's call 5-6, a C function's 7-9 (`sins(1)`; 9 and more before:
  `luaD_call` calls a plain one itself, and coopdx's functions' arguments are read with one call, not four to six),
  a function's or global's name 7 more unless it's a local, a string field or a pointer (`o.behavior`) 20,
  `gGlobalSyncTable.x` 5-6 (32 by its metatable's function), set to something else 210 (coopdx's way whole, its hook and
  packet). Most of each is the caches' misses (the code's and variables' places in them: Speed of Flood's rounds, below).
  The numbers that coopdx's functions take from a script's tables and put into them, a vector's or a color's, are found by where the
  name was in the last such table (`smlua_get_number_field` and the like), and a matrix is read and written in one pass over its
  nodes: coopdx gives one under thirty-two names, two for each number, and the table they go into is a copy of the last one's nodes
  if it was the same before. `mtxf_mul` of three tables took 88,000 cycles, and 25,000 so.
  `n64/tools/lua_tests/objects` checks what a mod sees of them: the same object each time, a table's key too, its own
  fields (`define_custom_obj_fields`), and C functions' odd arguments and results.
  `level_register` finds the packs' level of that name (`dynos_get_level_script`), its number as registered.
  The app's `convert-lua OUT.pack MOD` compiles a mod's folder or zip: Flood's 48 scripts in 3
  seconds, 930 KB. `N64_AUTOPLAY_DO=luamod` (BOB, the ROM's packs' first Lua mod): on, off, on and off again; Flood's 48
  scripts all load and run with no error, in 1.6 s, 509 KB of the heap once what loading left is collected; off, all of it back.
  Hooks: the game's dispatchers (`n64/tools/mod_hooks.py`'s, and those written by hand in `n64/src/mods.c`) call the
  built-in mods', then coopdx's own for Lua's, if a mod has hooked the event (`gN64LuaHooked`'s bit, all one costs
  otherwise). `n64/tools/lua_tests/hooks` has each that Flood uses but `HOOK_ON_PACKET_RECEIVE`, a behavior and an action of
  its own and a function on one of the game's: most as BOB and a warp to PSS call them, the rest called by the test, with
  what they give back. An error or warning is in the log once, not each frame (`n64/src/lua_log.h`), which took 42 KB of
  coopdx's 109 KB of bindings too.
  What a mod shares (`gGlobalSyncTable`, `gPlayerSyncTable`, `network_send`) is coopdx's own
  (`smlua_sync_table.c`, `src/pc/network/packets/packet_lua_*.c`), with these its console's. A mod is named in a packet by
  its id and the number of the game of Lua's it's of (`n64_lua_mod_key`), not its place in a list, each console's own; the
  host's number goes with its mods that are on (the join, `PACKET_N64_HOST_SETTINGS`), one more each time its Lua starts
  again, and its players' start again with it, then ask for the tables as one that joins does: here mods can be switched in
  a game, and what a console still sends of the last one is no one's. One that joins in the very frame the host's mods are
  switched on is told the number they're about to have: told the last, it started them for the join and again for the new
  one, Flood's 1.6 seconds twice in a frame, and the hang's screen came and went. (A table's fields are numbered from its start: one
  from before would keep out all those after.) The host's settings are numbered too: an older one sent again came last. A
  frame's fields go in one packet, not one each: a reliable packet is some of the heap for each player until it's had (as much
  as is in it; 1 KB, before), and a player that joins gets every field.
  A message is 1 KB at most (3 on PC), an error past it. A packet's read in a protected
  call, so that one that isn't as it should be leaves nothing on Lua's stack, nor stops the console; coopdx never freed a
  message's strings. A player that's stopped answering (coopdx keeps it 15 seconds) is sent no more once 64 are waiting,
  nor does the host pass on to it what the others change, and it's sent every field as it is once it has had those. (At first
  16, and the others' were passed on: with one of them changing a field each frame, a player 0.6 seconds away never had them
  all, and so none of the host's own either: it stayed in the last round's course.) Two of coopdx's reliable packets' faults
  that lost or doubled them, on a bad network (`RELAY_LOSS=0.1`): a packet to several players is one number, and any's ack
  dropped the first one waiting, another's (`network_receive_ack`); and one sent to many, sent again, had another
  destination in it, so another hash, and was taken twice (`network_send_to`; the console's own, since v0.0.4).
  And until the answer to its join is here, a guest takes nothing else, nor acknowledges it, so that it's sent again (`ns_update`,
  `n64/src/net.c`). With that answer lost or late, a list of the players sent as another joined came first, and the answer was
  ignored, or the host's settings did, which it then set back: a player in the game without its save, settings and mods, 3 of 12 joins
  at the same moment with a tenth of the datagrams lost and the others up to 80 ms late (up to v0.1.0).
  The runtime does the tables' metamethods itself (`lvm.c`'s `synctable` and `syncsame`: a read is of the table in `_table`,
  and a field set to what it is does nothing), if they're coopdx's own.
  `N64_AUTOPLAY_DO=luasync` (consoles linked, `n64/tools/lua_tests/sync`'s pack appended): every kind of value, a field set
  each frame, a hundred at once, messages to all and to one, popups to all, on each console what the others set; then the host switches the
  mod off and on, and all of it again; with `RELAY_LATE=join2=130` and `N64_AUTOPLAY_PLAYERS=2`, one that joins once it's over has the tables too (but a field gone since is as its script set it: coopdx sends the
  fields there are). The mod
  alone (`luamod`) has what's local, and what coopdx doesn't let: an error in the log and its popup, "has script errors!".
  (They show while a mod has the game's popups off too, as GeoGuessr has: `n64_popup`, `n64/src/djui_n64.c`.)
  A mod that wants more memory than there is (`lua_host.c`) has an error too, "not enough memory", and the popup "ran out of memory!",
  as a PC that had none would give it, and the game goes on. Most of the game's code doesn't look whether the heap had room for what it
  asks: with a mod's list of 16,384 tables, 2.9 MB (GeoGuessr's places for its Bob to hide), the next object's 2 KB weren't there, and
  the console stopped. So what a mod's call asks of the heap (by Lua or by a function of the game's it calls, `n64/override/stdlib.h`)
  it doesn't get if that left the game less than its biggest level takes as it's loaded, with a menu open, less what it has now, or
  than 32 KB; and what it asks past 32 KB in one frame, not the last 32 KB before that, for it to have some to go on with. What Lua has
  and doesn't use goes back to the heap first, and its garbage is looked for. Pieces of 512 bytes and less aren't refused, nor what the
  menus are made of, so that nothing's left half made; and a function of coopdx's that has an error so mustn't have given up what it had
  before (`free`, then `strdup`, had a text freed twice). `n64/tools/lua_tests/memory` asks for all there is, in each way.
  A frame with Flood on took 145-280 ms at first: some 100 pages of 4 KB used in each, 160 KB kept, so nearly all were
  copied again each frame, 0.85 ms each (`N64_PAGES=1`, `n64/tools/pages.py`: the pages and functions each frame uses).
  What a frame runs was 51 of Flood's functions, 90 KB on 53 pages, and 100 of coopdx's and Lua's libraries', 47 KB on 40.
  So a mod's functions that run are kept in RAM (`n64/src/lua_code.c`: each in a piece of the heap of its own size,
  at its top, 192 KB of them at most, while 44 KB are left; one not run for 90 frames is given back, and the one run longest
  ago of those not running when there are less than 32 KB left or something finds no room): read from the cartridge by itself as it's
  first run, if its page isn't there (`n64_paging_function`: 170 microseconds for 1 KB, where each page with any of it takes 640), or once
  it has run in a few frames if it is. (At first all of them after a few frames, by their pages: as Mega Man X's moves began
  each of nine frames wanted some 110 pages of the 64 there are, 495 copies of 159 pages, a third of a second.) Those of 12 to 64 KB too,
  while 256 KB are left: GeoGuessr's menu runs three each frame, and copied 30 pages in each, 63-70 ms a frame, 36-39 without. And
  coopdx's are together in the paged
  segment, with their strings (`n64/lua_paged_functions.ld`, by frames of rounds, `n64/tools/icache/paged.py`;
  coopdx's Lua's strings and its libraries'
  aren't merged with others', `n64/Makefile`, which doesn't make a file again as that option changes: "texture" was the
  end of `djui_hud_render_texture`'s name, a page of its own; nor may such a file have a function with an `optimize`
  attribute, with which GCC merges them all the same: `n64/src/lua_names.h`). Lua's libraries and what loads a script and tells its errors are paged too (`n64/sm64.ld`'s
  `LUA_COLD`), 30 KB of every ROM's RAM, with the hooks' tables, as long as what's hooked.
  Lua's own data: a table's node is 24 bytes (32 in Lua's, its key's tag and next in what pads its value,
  `n64/lua/lobject.h`), 57 KB of Flood's 494; its collector starts again at 110% of what was left (Lua's own 200%), and
  each new course has it all collected and the empty 4 KB blocks given back (`n64_lua_collect`). Lua's blocks of up to 1 KB
  are from those: with 256 bytes, the tables' outgrown nodes left the heap 80 holes too small for anything else. Those of up to 96 are
  from others than bigger ones: cut from what the matrices of a mod's moves had left as garbage, 768 bytes each, they had the next
  matrices take 4 KB more, and more, each kept by two or three small ones for minutes. Lua's 860 KB were 1,030 so, which left no room for the
  copies of its functions (above): Mega Man X's Axl copied 106 pages a frame from the cartridge, 90 ms. While the scripts load
  they are from any: what growing tables have outgrown by then would be nobody's else, 40 KB of Flood's 539, and the host of three then
  had less room for those copies in a game's later levels, 27 fps where it had 28.
  A list of whole numbers that a script writes out (an animation's values, thousands of them) stays in the cartridge, 1, 2 or
  4 bytes a number, as each is 16 in the heap: Extra Characters' scripts have 452,000 of them, 7 MB. The table has its place
  there (`n64/lua/lobject.h`), and becomes one of the heap's as something's put in it (`ltable.c`).
  So does any table written out whole of constants, those in it too (`{ [0] = { r = 1, g = 2 } }`), of eight or with a table in
  it (the app's `convert/literals.rs`): a function that makes one makes it each time it's called, and looks into one entry of
  it (Mega Man X's moves made 81 a frame, 6.5 ms of it with their collection). It's made as Lua would as soon as something's looked
  for in it, a table in it as soon as that's looked into; and what one that's looked into again was is kept, 8 KB of them at
  most, and copied, a tenth of the time. A table whose names are known and not its values (`{ x = a, y = b }`) is made with all its
  nodes, and each value put straight into its name's (`luaV_aotrecord`, `luaV_aotput`): Lua looks for the name, finds it isn't
  there and makes a place for it, 500 cycles each. The names are where Lua would have them after all, so that `pairs` gives them in the
  same order (one that's given nil keeps its place, which Lua may give to a later name). `lua_c.rs`'s and `typed.rs`'s tests have such
  tables looked into in each way, and with the memory out at any point of it.
  A long list is packed while nobody looks into it (`n64/lua/lrows.c`, 27 December 2026). A mod that keeps a record of each frame puts a
  small table of numbers in a list: Usamune's ghost 11 of them, 232 bytes in the heap, 15 times a second, so that its memory was full after
  four minutes without a reset, and all its scripts ended. A list that grows past 128 elements, all tables of plain values or all plain values,
  is kept in blocks of 32; the collector packs those that nobody has looked into for a cycle, a column at a time (the least of its numbers, and
  0, 1, 2 or 4 bytes each past it; those with some places after the point as whole ones, once doubled as often; floats of 32 bits, if that's all
  they are): 10 to 15 bytes for one of Usamune's, 25 for one of the ghost it makes of them, which has the mean of each two in between. A block that's looked into
  is unpacked, 1.5 ms. It's done in the collector's last step, when it's known what else has any of the 32 tables: if anything has,
  they stay, so that a script can't tell that a table was gone, and nobody can have changed it meanwhile. Nor does one go that a script was told
  the name of (`tostring`: it'd have another), or that had a finalizer. The list grows once all the memory for that is there: a script that
  gets an error for want of it has the list as it was. Eight blocks of a list a cycle (0.6 ms
  each, all in one frame), all that can be when the heap has less than 256 KB: a script may make all of a list in one call, as GeoGuessr does the
  16,384 places of a level that its Bob may hide in, 2.5 MB as Lua has them. It took 4,096 of them before, and an error; now all of them are
  in some 80 KB. It then takes them out by chance, up to 128 a frame, and Lua moves all that come after each: here a block has one less.
  A list that's looked into all the time is an array again after two cycles. What `#` and `pairs` say of a list with holes in it comes of its
  array's size, and mustn't come of when the collector ran, which isn't the same on all consoles of a game: so such a list grows, and is
  searched, just as the array that it isn't. What the game's own code looks into outside a mod's call, a sync table as a player who joins is sent
  it, is never packed (`n64_lua_never_packed`): a look takes memory, and with none left there'd be no call for the error to end, but the console.
  All of it is in the cartridge, and nothing of it runs without such a list. A script that asks for
  small tables without end has its error later: after 65,536 of them and five seconds, not 4,096 and one. `lua_c.rs`'s tests do
  all that a script can to such lists, by chance (`long_lists.lua`), against Lua itself, with a whole collection at each allocation, with
  a little of one at each, with each use of memory looked at, and with the memory out at any point of it. (Coop's Usamune, by the simulator at a console's costs: 1,136 KB
  of the heap in use after two minutes, 1,383 after 28; v0.1.8 had none left after four. A real console was the same for the five it ran.)
  A `for` over `pairs`, `ipairs` or `next` takes a table's next without a call (`lvm.c`'s `luaV_aottforcall`), which was ten
  times as long. A mod may give `_G` a metatable (Extra Characters does, `{ __index = charSelect }`). The console's `_G` has one
  already, by which coopdx's names are found, so the mod's is looked in after it (`lua_globals.c`'s `n64_lua_global_metatable`):
  coopdx's names come first, as on PC, where they're in `_G` itself.
  A hook that fails (coopdx's too: a script's error each frame) left the error on Lua's stack, until it ran past its end
  into the heap: some 100 frames of Flood's HUD. It's popped now, on PC too.
  A mod's own textures (its `textures/*.tex`, a name and a PNG): the app makes each one cells that TMEM takes
  (`netplay/app/src/convert/textures.rs`), 2 KB: 256 colors and a byte a texel, or what's white with soft edges (a font, a
  circle) its alpha alone, 8 bits or, a big sheet's, 4. The screen is 320x240, so those of up to 128x128 are 64x64 here, the
  bigger ones 128x128, a font's sheet 256x256; scripts are told the size their mod has them in, which they place them by.
  They stay in the cartridge (Flood's 90 are 408 KB): `n64/src/mod_assets.c` reads a cell into the heap when it's
  first drawn, 0.4 ms, and gives it back once it hasn't been for 60 frames. `n64/src/djui_gfx.c` draws a texture as a
  rectangle for each of its cells, a part of one too, turned or not. `n64/tools/lua_tests/textures` draws one of each kind.
  Flood's HUD (its timer, the rank, the XP bar) draws and runs to its end with them, 42-44 ms a frame in BOB and 41-42 in
  the castle. That's as a course's surfaces and their nodes, up to 6,000, are now in blocks of 2 KB of their own
  (`src/game/memory.h`'s `struct GrowingArray`), where each had the heap's 16 bytes too: some 120 KB of the heap in every
  game, without which the castle ran out (99-111 ms).
  Vanilla's textures that mods ask for by name (`mod_assets.c`'s `sGame`): three that Flood does, in the game's paged segment,
  and the health meter's, which are in RAM anyway, by Character Select's names for its own too.
  A mod's own models (its `actors/*.bin`) and collisions (`*.col`), by their files' names as DynOS has them: a model is made
  a block as a character's (`netplay/app/src/convert/models.rs`, `model.rs`), its textures smaller until they're 48 KB at most, all
  of them (Flood's 20 are 1-27 KB, one 53; a fighter of Smash Bros. Co-op's 103, most of it its triangles), and stays in the cartridge. Its row's address in the mod's paged data is what DynOS's
  geo layout is on PC: `n64/src/models.c` has `n64_mod_model_geo` read the block into the heap and link it as an object
  first has the model in a level, and its graph nodes made; all of a level's go with its models. With no room for one it's
  tried again half a second on. A collision (Flood's eight are 2 KB) is in the mod's paged data, read there each frame.
  A display list that the mod's scripts name (any string of theirs) may be read and changed by them
  (`n64/src/mod_gfx.c`, paged: coopdx's `gfx_*` and `vtx_*`), so it keeps coopdx's commands in their places: one that's
  several on the console is a call to a list of them, one it hasn't a no-op (`Converter::for_lua`). Its model stays loaded
  while the mod is on, and its vertices are its own. A texture that Lua puts in one (`gfx_set_command`, which takes that, a
  combiner, a primitive or environment color, a call to another list and the end of one) is made 16-bit colors of the size of
  the tile that reads it, at least 32x32 where the model had
  a smaller one. A geo function of the mod's Lua is called by its name, which its geo layout has. Nodes that a mod marks
  (`hookProcess`) have its `HOOK_BEFORE_GEO_PROCESS`, `HOOK_ON_GEO_PROCESS` and `HOOK_ON_GEO_PROCESS_CHILDREN`
  (`src/game/rendering_graph_node.c`'s `hooked_node`), and where Mario's hands, feet and other parts are drawn
  (`get_hand_foot_pos_x`, `get_mario_anim_part_pos`) is kept while a mod's on whose scripts name what reads it
  (`n64_lua_collect`); it was always 0 before. Lists that Lua made and
  models it changed are kept, once it stops, until the level goes, as they're still drawn.
  The UV scroll library many mods have (`lib/uv-scroll.lua`) is the console's own instead
  (`netplay/app/src/convert/uv_scroll.lua`): its tables for a flood's 537 vertices took 270 KB, and some 1,000 steps a frame;
  in C it's 9 KB, and a callback that gives two of the vertices what it did last is asked for no more. So is the part of the
  BmFont library (`lib/bmfont-private.lua`) that has a Lua function in the place of each of the HUD's font functions
  (`bmfont_private.lua`, over `n64/src/mod_gfx.c`'s): with the game's own fonts they're the game's still.
  A mod's HUD is laid out for a PC's screen, most often one of 1080 lines.
  The console's video never shows a line's first 4 pixels and
  its last 3 and a half, so a mod's screen is the 312 between (`src/pc/djui/djui_hud_utils.c`'s `gN64HudHidden`), what it puts
  at an edge there to be seen; and by DJUI's units 1404 by 1080 (by the console's own menus' 480 lines Flood's pause menu ran
  off the screen, at 960 its longest settings still did). Its text would be letters of 4 pixels by 8 with half their strokes
  gone: where a font's glyphs would be smaller than they are, it's in one of two fonts of the console's own, a texel a pixel
  (`n64/small_font.txt`, `n64/small_font_bold.txt`, `n64/src/djui_gfx.c`'s `n64_djui_small_text`), as near as can be to where
  the mod has it; a menu's, 14 pixels a line for 16, in its own font as big as it is.
  A text, box or picture that's been the same for two frames is a call of the list it made then (`n64/src/hud_kept.c`),
  its key all that its commands come from: some 100 us each before, 36 of them in a round of Flood's. So are DJUI's own texts
  since 31 December 2026: a popup's took half a millisecond of each frame that it was there for, most of its six seconds as it was.
  A mod's `warp_to_level` (`n64/src/warps.c`) is DynOS's: to an area by its entry's warp node, in an act, from wherever the
  player is, but for how the level's left: on PC the next one's script goes on at once, here the frame being drawn still reads
  this one's data, so it ends as any level does. `n64/tools/lua_tests/warps`.
  A mod's own files (coopdx's `mod_fs`, a zip in the player's folder on PC: Flood's progress and settings) are in the save's
  32 KB, among the packs' mods' storage (`n64/src/mod_files.c`), read as the mod first asks for them; written as a PC writes
  them. `n64/tools/lua_tests/files`.
  A mod's own animations (`smlua_anim_util_register_animation`: Flood's flag's and its spectators', 5 KB of the heap) are
  coopdx's (`src/pc/lua/utils/smlua_anim_utils.c`, paged). As a mod can be turned off in a level here, what has one of its
  animations then has none, and Mario his own again before he's next drawn; the objects of its own behaviors go, and one of
  the game's that it only hooked is the game's again (`smlua_unhook_objects`, `src/pc/lua/smlua_hooks.c`). A frame of one who watches is 40-43 ms in BOB,
  its functions placed with the others of each frame (48-59 with them where their files have them).
  Those of vanilla's objects (`gObjectAnimations`, for an object of a mod's own: GeoGuessr's Bob, Smash's bob-omb) are a PC's levels'
  own, all in memory. A console's levels are there one at a time: a mod's are copies in the cartridge (`n64/tools/object_anims.py`, 56 lists,
  447 KB), paged as Mario's are, so that each is there in any level and takes the memory of what's read of it. Their shapes to
  collide with (`gGlobalObjectCollisionData`) aren't there. `n64/tools/lua_tests/objects`.
  A mod's own sounds (its `sound/` files, Ogg Vorbis, MP3 and AIFF), whole songs too: the app makes each ADPCM as a character's
  voices are, at up to 32 kHz (`netplay/app/src/convert/sounds.rs`), which stays in the cartridge. A stereo one of more than 5 seconds
  whose two sides differ has both, by one codebook, in twice the room, while the mod's sounds have that; any other is one
  channel, its sides mixed. As a stream it plays as two layers of its voice, the left side on the left and the right on the right,
  each a note, started and moved together (a voice's script has them, `n64/tools/characters.py`); as a sample, both at its place. A song takes a
  megabyte a minute, and all of a mod's sounds 16 at most: where they'd take more, those of more than 20 seconds are at 22, 16 or
  11 kHz, and if they still would the longest are silent, and the app says so. They play as the voices do, by the same script, on
  three of the sound player's channels that vanilla's leaves unused (`n64/src/mod_sounds.c`): three at once, another
  taking the channel of the sample started first (a stream's only if all three are), each with a bank of its one instrument.
  They're as loud as on PC, where a sound's samples play as they are and the game's own sounds at .7 of theirs at most. A stream
  plays as a sample, but once at a time and in no place, and round (from its end, or by its loop points), on from anywhere, and
  faster or slower, as its mod asks (`n64/src/mod_audio.c`, paged: coopdx's functions). To go on from somewhere the RSP wants the 16
  samples there, and each is worked out of the two before it: so after its ADPCM a sound has the two before every 512th, from which
  the console works out those there exactly. A stream goes on through a level's load, which ends every note, as on a PC. What
  the app makes of a file is the same on every system, or a guest's own pack of a mod wasn't its host's: the Ogg Vorbis decoder's
  tables are made with the app's own sines (`netplay/app/src/convert/sines.rs`), not each system's, which differ in their last digit,
  and the far models' C++ isn't let fuse two steps of its math into one on a Mac's processor (`netplay/.cargo/config.toml`). The
  songs that a mod gives only to Character Select's menu, which the console hasn't, are left out.
  Flood's 23 sounds are 2.2 MB, a song of 88 seconds among them. `n64/tools/lua_tests/sounds` and `songs` play tones,
  and the console's side of the test measures each in the buffers that the sound chip is sent (in Ares; the simulator makes no sound).
  A mod's own music (`smlua_audio_utils_replace_sequence`, `n64/src/mod_audio.c`; Flood's 140 sequences, 761 KB) is in the
  cartridge as its `.m64` files are, read into the heap as a player starts one and given back as it starts another, coopdx's
  or the game's. With it are the instruments it uses of the bank it's given, put together in one block, 6 KB in the middle
  of Flood's and 10 the most: the sound engine's own memory, which vanilla's music fits, hasn't room for coopdx's bank 42,
  which most mods' music is for. What counts as used is what follows any byte that may be one of the two commands that
  set an instrument, which finds some it doesn't use and none too few (Flood's 140 read by all that their scripts can
  reach). That bank's samples are all vanilla's: only its table is in the ROM, 20 KB, paged (`n64/tools/extended_bank.py`,
  from coopdx's sound data; the same as vanilla's own banks for each of its 193 instruments). coopdx starts its whole sound
  again when a sequence that's been replaced is again: here only what plays it stops. As a mod can be turned off in a level
  here, the level then has its own music. At most 16 notes are played at once, as vanilla does (128 on PC), so some of a
  busy piece's may be missing. With a piece of Flood's lobby playing, the castle, silent before, has 47-49 ms a frame, 5
  of them the sound thread's. `n64/tools/lua_tests/music`: the notes' samples and pitches, and each bank put together as it is.
  Before its textures a frame of Flood's was 35-36 ms in BOB and 33-34 in the castle (`N64_AUTOPLAY_DO=luarun`), its HUD failing for
  want of its textures; with stand-ins for them, so that it draws, 42-43 in BOB, nothing copied in most: 35 of the CPU's, 19
  of them the game's own, some 18 the 30 or so functions Flood has hooked, a dozen of those its HUD's. The castle, the
  fullest, has 41 then until its last 16 KB of heap are gone and with them a block of the copies: 50. Three consoles linked,
  35-44 in BOB. In the menus (the title screen, the file select: the console's own, before a game) mods' hooks aren't
  called, but for the network's (`n64_lua_playing`): with the Mario head's, Flood's pages were 58 a frame, 86 ms. (The profiler's samples in
  Ares fall at the starts of blocks of code, so that short ones, as the table of jumps, seem more than they are.)
- **A mod loaded as the game goes on** (`n64/src/apart.c`, `n64/asm/apart.s`; December 2026): a mod's scripts take up to a second
  and a half to load, a third of it pages copied from the cartridge and a fifth Lua's collector. The game stood still for it, and
  a host's for everyone, as it passes on what its players tell each other. So a mod switched on in a game and characters' moves
  are loaded in the time that each frame has left before the screen takes its picture, or 3 ms of one that has none, on a stack of
  their own in the heap. It's the game's thread that does both, by turns, and the work is
  left only where it says it may be (`n64_apart_pause`): between two calls of the script that's loading (`ldo.c`, by a bit of the
  state's `hookmask`, which costs a script that isn't nothing), as its strings and names are looked for, and between two steps of
  the collector; never in one of the game's functions, which may have something half done. Until all of it is there the game has
  Lua as it was: what's one's and the other's of what they both have is changed as they take turns (`n64/src/lua_calls.c`'s
  `VIEWED`), the new mod's hooks are passed over (`gN64LuaApartFrom`), and packets for mods wait for it, 128 at most, to be taken
  in as they came. A popup says that a mod's loading.
  Extra Characters' moves were a stop of 1.25 s; they come 3.3 s after they're asked for now, a frame meanwhile 33.6 ms in the
  middle and 44 at most (in the simulator, a console's costs). The first frame that has them was 191 ms, for want of all it runs in RAM:
  what the new mod's hooks need is read there first (`n64_lua_code_warm`), and it's 80. As a game starts or is joined all is
  still loaded at once, with nothing going on yet.
  `N64_AUTOPLAY_DO=movesapart` has the moves tests' mods and `n64/tools/lua_tests/apart` loaded with the work left at every
  point there is, some 660, stopped in the middle, and beside a mod that's on: no errors, and nothing of the heap lost.
- **Boot**: vanilla's title screen (the logo, the Mario head) and file select, the console's lobby
  (`levels/entry.c`), where coopdx goes straight to the castle grounds under its own menu. Goddard's Mario
  head gets its 900 KB in the regions of the segments the game loads when it starts (3 to 6, free until
  then; `src/engine/level_script.c`), not from the heap of 1.1 MB, and its display list comes as a
  physical address, which `PHYSICAL_TO_VIRTUAL` takes back as vanilla's does (`include/macros.h`). The
  head's skin, hair and cap are the player's palette's, as coopdx has them, but a part with Mario's default
  color keeps the head's own, vanilla's (his model's are lighter and yellower). A console that joins a game has its own
  palette until the host answers, as coopdx's PC clients do: a title that came up meanwhile had a black head. No demo
  on the title (it would take a room into a course); the file select's cursor starts on the file being
  played, as vanilla's (coopdx centers it).
- **Lobby** (`n64/src/lobby.c`): a game's host uses the menus as it would alone, and its players watch.
  The host sends its screen (when it leaves the title, so the players' transitions start with its own),
  its file select's cursor each frame, and each press its file select took, with the frames since the
  last; a player's menus take each press once as many frames have gone by, so the buttons' animations,
  which take a click only when done, are as far along as the host's were. The host's pick comes with its
  save, which the players start on whatever their menus did; a player's own presses do nothing there,
  but for L, the player list. One joining a host that's playing goes through its menus to the host's
  file. In the menus a player's location is the "Main Menu" (`LEVEL_NONE`, `src/game/level_info.c`), and
  the console is in them before it has a player (`n64_game_init`): a join answered in the first frame's
  network update, ahead of the level script's first step, was listed at the castle grounds; an
  area loaded there isn't a level to announce (`network_on_loaded_area`), and there's no player, object
  or nametag to send or draw. coopdx takes the first level pool's models for the permanent ones; on the
  console those are `level_main_scripts_entry`'s, after the menus' (`src/engine/level_script.c`), or
  Mario's model would go with the castle's level. The player list shows the room's code at its top right
  (its header's), which each console's app sends it (`LINK_ROOM`, `n64/src/link.h`), until the console
  leaves the game or the host's app closes the room. On the title the host also sends its controller and
  the Mario head's hand each frame, which a player's head takes for its own, so everyone sees the host's
  hand. In a game, the host's pause panel has Return to Menu, which takes the room back to the title (the
  Mario head, as a game over does), the game's pause menu and any dialog closed; in the menus, R opens
  the pause panel (the player's own, and the game's settings and mods).
- **Built-in mods** (`n64/src/mods.h`, `n64/src/mods/`): coopdx's mods are Lua, which the console has no
  room for, so its mods are C, built in. A mod has a function for any of coopdx's hooks
  (`src/pc/lua/smlua_hook_events.inl`), with the game's own C signature, in a struct the same list
  declares; the game's calls to the hooks, where PC coopdx calls its Lua mods', go to dispatchers generated
  from that list (`n64/tools/mod_hooks.py`) that call the enabled mods' in turn, by coopdx's rules (all of
  them, or up to the first that sets its outputs). Of the hooks coopdx dispatches by hand, the HUD's call the
  mods' (`n64/src/mods.c`; the console's DJUI render calls `HOOK_ON_HUD_RENDER`, its network update
  `HOOK_UPDATE`, where PC coopdx's code the console doesn't build does), and nametags' and collision's none
  yet. Which mods are on is a bit each in `gBuiltinModsEnabled`. As a Lua mod has gGlobalSyncTable,
  network_send and mod_storage, a built-in mod can have values the host shares (its players' copies are the
  host's, sent when they change and to anyone joining, `PACKET_N64_MOD`, numbered: reliable packets aren't
  ordered, and an older one sent again after a loss is dropped), messages to the host's copy, and
  storage in the save (from block 72, after the console's settings: a block of header each, then its data;
  written by the 8-byte block, only those that changed, and all of them the first time). A mod's `keep` is
  called each frame whether the mod is on or off, and the host takes its messages then too, for what a mod
  only shows (Personal Star Count's owners). The player list shows coopdx's description column
  (which only mods set) when a player has one, the names, locations and acts narrower to make room.
- **Personal Star Count** (`n64/src/mods/personal_star_count.c`): sm64-splitscreen-online's whose stars for
  up to four: each save file remembers, by its players' names (up to 8), who first got each star. A console
  collecting a star tells the host, which gives it to that player's name if no one has it; the owners go
  with the save, so they're the host's, in its save, shared with its players for the file played. The L
  player list shows each player's "Stars: N" (as grubshine's Lite Personal Starcount does) and the act
  selector the owner's head over each collected star's number. A file's stars from before the host first
  played it are the host's; starting a file that doesn't exist (new, or erased) forgets its owners; a copied
  file keeps the owners its place had. While the host isn't on its own save (HORSE's), it keeps no owners.
  The owners are kept whether the mod is on or off (its `keep`, and the game's own call where a star is
  collected, `src/game/interaction.c`): the mod only shows them, as nametags show names, so switched on in
  the middle of a game it has every star's since the file began.
- **HORSE** (`n64/src/mods/horse.c`): sm64-splitscreen-online's HORSE, for a room's players. With the mod on,
  the file select's sound button is HORSE's: it opens HORSE's setup, the host's to change and the others'
  showing it as it goes, a box for each letter of the word (MARIO unless the host picks another, up to 8
  letters A to Z), the timer stop (when a run's time stops, below; GrabX unless the host picks another) and
  Start (focused, so A starts straight away; it opens once the click's button is up, or that would; B goes
  back to the file select); the word and the timer stop are kept in its save (the stop its storage's ninth
  byte: a word saved before it is kept) and shared. Its Start starts a game for the
  room on a save of HORSE's own in file A's place, in memory only (120 stars, every cap switch pressed, every
  key and door: no course intros, nor most dialogs). The host makes it just before its start, which sends it
  to the players as it sends its save for a file (the lobby's file 5, `N64_HORSE_FILE`); a player keeps the
  host's save it had. Back in the menus each console's save from before comes back. The game is the host's
  (its shared values: the turns, the star, the times and letters); the setter's pick and each run's result
  come to it as messages. A game starts with a warm-up (sm64-splitscreen-online's): a random star, one of the
  15 courses' six act stars, that everyone in votes on (a panel's Accept or Veto: a majority of them accepting
  it; half or more vetoing, another comes up), which each then runs in turn, no letters; the fastest sets the
  first star (a tie, or no one getting it: one of them at random). The setter picks a course (the 15, the
  Bowser courses and the secret ones) and a star (a main course's six and its 100 coins, with optionally
  another to get after them, which grabbed first fails; a Bowser course's red coins, or its route, without
  them, to its pipe, BITFS's warp, which ends the run and takes the runner nowhere; PSS's box and
  under-21-seconds star; a secret course's red coins), for a main course the act it loads as (Stage as: the
  star's own unless changed, WF as star 1 for its star 3 without the cannon, the bird and the fortress) and,
  for TTC, WDW, THI and DDD, what entering through their paintings would have set (TTC's clock, WDW's water,
  THI's island; whether DDD has Bowser's sub, which the save's Fire Sea key and upstairs door take away),
  applied on every console before its warp in; the retries each runner has (0 to 9, 0 unless changed: one who
  misses the star, failing or slower than the setter, runs it again, from the castle and its ready panel,
  before any letter; the setter too, whose miss otherwise passes the pick on); and, on its Data button's
  panel, the star's DATA (Usamune ROM's: Cannon Normal, the course's cannons as HORSE's save has them, the 15
  courses' open, or Close, or Open; Cap Normal or On, the three caps' switches pressed, as HORSE's save has
  them, or Off, none), set in the save on every console before each run's warp in; all in a panel, which everyone
  sees, the setter's choice as it goes (B does nothing on it; Start pauses the game, as on the vote and ready
  panels, and the panel is back once it's unpaused); the runner goes straight into the star's act
  (`HOOK_USE_ACT_SELECT`, no act selector), timed from when the course has loaded to the star's grab, which
  doesn't take it out of the course (`INT_SUBTYPE_NO_EXIT`) nor asks to save (`gBehaviorValues.ShowStarDialog`,
  on for the 100 coins' star only, as in the game). A star grabbed in the air ends the run by the host's timer
  stop (Usamune ROM's): Grab, at the grab; XCam, as Mario lands with it; GrabX likewise, its time the
  landing's, everyone's shown time stopped at the grab's until then (the runner tells the host of the grab).
  One grabbed on the ground or in water ends it at once. Another star (any, in a route), a
  death or leaving the course (the pause menu's Exit Course: giving up; it reads Retry while the runner has a
  retry left, `src/game/ingame_menu.c`) fails; the clock stops while the
  runner's game is paused, as the game's own course timer (some tricks buffer inputs in a pause), and the
  others', counting on from the runner's last sent time, never run more than its sends' interval past it, with
  "NAME paused" at their screen's top (the pause menu is the runner's own). If the setter fails, the next
  player sets; otherwise each other player runs it in turn, and one slower or failing gets the word's next
  letter (matching it gets none); the round's fastest sets next. The word's letters put a player out, and the
  last one in wins, after which (its winner's message three seconds) the room goes back to the menus. Everyone
  watches the runs: a run's course loads fresh for it (a new star; coopdx keeps a level's state while anyone's
  in it), so the host waits for it to be empty; then, everyone in the castle, the runner gets a ready panel
  (the star, the time to beat, its retries or which of them the run is, its DATA, and Start; the others' shows
  whose run it is), and its
  Start takes everyone into the course at once, for a fair start, the others' Marios hidden on every console
  (`ACT_DISAPPEARED`, the graph node's invisible flag after each update, as coopdx shows a player and fades
  one arriving in) and unseen by the objects (`visibleToObjects`), their cameras and the room drawn the
  runner's (`gPlayerCameraState`, `set_room_override`), and their view the runner's (`gViewPlayerIndex`,
  `src/game/object_list_processor.c`: what a console shows or hides by its distance from its player, the
  objects' drawing distances (`cur_obj_update`'s, and `load_object_collision_model`'s for those with
  collision, as LLL's bridge), King Bob-omb, the piranha plants, the whirlpool, goes by the runner's, and a
  star's spawning plays its cutscene and its time stop as on the runner's console:
  without them a watcher's went on moving the runner, frozen on its own, and each packet snapped it back), the
  camera moved with the runner's warps as the game
  moves the runner's own (`warp_camera`, as the runner goes further in a frame than Mario does: approaching,
  its height takes seconds); the watchers follow the runner into the course's other areas, by the node its
  warp took it to (`HOOK_ON_WARP`, through the host), and their cameras are put on it under the warp's fade
  in; everyone stays for the star's dance (or the runner's death) and comes out together once the runner says
  it's done; between runs everyone's in the castle and its grounds, and players going in and out of courses
  make no popups. A player who leaves is out; one joining a game under way only watches it (out of its turns,
  "watching" in the player list), until the next game, which everyone's in. The HUD is mostly in the game's
  fonts, as sm64-splitscreen-online's: a run's time in its HUD's by the camera's icon, for everyone (the
  runner sends it every half second, the others count on from it), the player's own letters at the bottom left
  (the player list, L, shows everyone's), and a few seconds of each run's result, or the winner, in its text's
  on a translucent box at the top; the time to beat, the one line that stays, is in DJUI's font on its own box
  in the bottom left corner. The others' pick panels say who picks. So far the turns go in the players' order,
  the host first.
- **Hide & Seek** (`n64/src/mods/hide_and_seek.c`): Hide & Seek DX v2.5's (a Lua mod, mods.sm64coopdx.com), its
  rules for up to four. Between rounds everyone is in the castle grounds, the waiting room. The host starts a
  round from the mod's panel (Start, in place of the game's pause menu): a stage (the full game, one of its three
  regions, a level, or one at random), or with Autohost one after another by itself; everyone goes to its start
  (muted), the starting seekers (Custom, Scaled: one, two above four players, or 1 to 7) held in the
  air while the hiders have the Split Up Time, then the seekers have the stage's time (Round Time) to tag the
  hiders, each tag giving them more; a tagged hider seeks (with Elimination, is out). The hiders win when it's up
  (the last one, by name; with Last Hider Wins as soon as one's left), the seekers once none is, and ten seconds
  later everyone's back in the waiting room. A tag is a touch (Touch), an attack (Attack, the game's PvP), either
  but for a few cases (Hybrid), or anyone's attack (Friendly Fire). Hiders have Hider Exits (a count, or a wait
  after each warp), and a hider dying without one seeks, as does one stalling with invincibility or warps (Attack,
  Friendly Fire); seekers are metal, with Seeker Wing Caps winged; lives never run out; the vanish and metal caps
  don't work, the wing cap, shells, cannons and backward long jumps only with their settings; a cannon fires by
  itself after three seconds; a seeker standing still a minute sits out (Inactivity Detection). The game is the
  host's (its shared values: the round, stage, timer, each player's role and its settings), and what everyone's told
  (splashes, "X tagged Y!" lines, a respawn) goes out as a few numbered events among them, in order, a player's
  console showing those it hasn't (a joiner none from before). A player's console reports what happened to its own
  player (tagged, by whom: judged on the tagged player's console, as the Lua's; dead; stalling; sitting out or back
  in), which the host checks against the round, its number and the roles. The host's settings are in its save
  (the mod's storage) and its panels: Start Game, Game Settings (its twelve in two panels, the second through More
  Settings: the console's 480 lines don't fit them), Seeker Settings, Presets (the Lua's three), Sit Out in the
  waiting room; in a round, Exit Course and Exit to Castle (by the Lua's rules), Join Back In, and the host's Force
  Seeker and Stop Round (three presses each); and the game's pause panel (the Lua's R). C-Left on the panels shows
  what the selected option does, in a box at the screen's bottom, until C-Left again. The Lua's chat lines
  are popups, and players' moves between courses make none (they'd give hiders away), nor does the player list (L)
  show where everyone is but in a level's round or between rounds (`gServerSettings.enablePlayerList`, as the Lua
  sets it, which the console's L now honors). While it's on the mod sets some of the game's settings, as the Lua's: no bubbles on
  death, nametags or bouncy bounds, the star's collection nonstop, no intro, interactions by the tag type; what it
  set is the console's own again once it's off, and is never what the host keeps or sends (`host_settings.c` reads
  what's under it). Its save is the Lua's, every door, cap switch and star (120), the cannons open or closed by the
  Cannons setting, made the same on every console as bytes in memory (a player's own save would go to the host),
  in place from the game's start (`lvl_n64_game_begin`, before the castle's load reads it), out when the mod is
  off, the room back in the menus, or a HORSE game on; the console's own save is never touched, and a player
  joining gets the host's from under it. Not as the Lua's: a player sitting out or out by Elimination is hidden
  (`ACT_DISAPPEARED`, unseen by objects, invisible on every console), as HORSE's watchers, where the Lua's sleeps in
  a bubble (the console has no hook to change an action's); doors, HMC's elevator, cannon lids and the castle
  grounds' grill stay vanilla's, and DDD's sub, the Big Boo's balcony and the star and Bowser cutscenes too (the
  console's mods have no behavior hooks); no romhacks' stages; a starting seeker's screen black from the start
  (the Lua's fades to black over its first 4 seconds, the hiders seen splitting up).
- **Characters** (`n64/src/characters.c`): the characters but Mario, coopdx's other four and a Character Select
  packs', are each a block in the ROM that's loaded when a player picks it, into the 389 KB that held coopdx's four
  all the time (`REGION_1B` on, `n64/regions.h`), where there's room: its pointers made to point there (the build
  lists them: each block is linked twice, at 0 and at 0x01000000, and the words that differ by that are its
  pointers into itself; its uses of the game's functions are placeholders the game fills by their names,
  `gN64Exports`, so no block needs the game's addresses), its body's and caps' geo layouts made into graph nodes
  right after its data (in the room its row says they take: `characters.py`'s `graph_nodes` counts the nodes its
  geo layouts make, each struct's bytes as `GRAPH_NODES` has them, which the game's table asserts; a pack's from
  before rows said, a quarter of its data),
  and registered under its characters' model ids. A character is used while a player has it
  (`network_player_update_model` asks for it as each frame begins, offline too, `src/pc/network/network.c`: the
  player panel's pick, made while DJUI draws, waits for it, as a character let go then would still be drawn by the
  frame being made) or an object is drawn with one of its models (a cap in a box, on the ground); one that isn't
  is kept until its room is wanted, then let go, its models forgotten (and the
  Marios drawn again from last frame's lists, `body_again`), and its memory reused once the RSP and RDP have drawn
  the frames sent (the scheduler's display tasks, waited for up to 100 ms; after that, three frames on), so a player
  switching goes straight from one character to the next. One that doesn't fit while the others are in use is
  drawn as Mario, tried again every 8 frames and when something's let go. A load takes 20-80 ms (Ares; the graph
  nodes 14-57 KB, the most with a far model), one long frame where a player changes character. The packs' characters come
  after coopdx's in the character list (`CT_N64_PACK`, `src/game/characters.h`), which the game makes as it starts,
  as long as the characters its packs have: `CT_MAX` is that count on the console (`gCharacterCount`) and
  `gCharacters` a table from the heap, coopdx's five copied into it, or coopdx's own five where no pack adds any.
  Each one listed is about 2 KB of the heap's room, loaded or not (its entry, its row, its icon), so the packs add
  64 at most (`MAX_PACK_CHARACTERS`; the game at its fullest leaves about 260 KB). Each is its base
  character's (`forceChar`: sounds, animations) but for its name and models (ids from 5000,
  `N64_PACK_MODEL_ID`; a cap it hasn't is Mario's). Each character's palette is a preset (coopdx's five, then each
  pack character's first, or its base's colors under its name), and
  a preset's colors follow the character a player picks; colors the player made stay (`n64/src/djui_panels.c`). The
  player panel's character and preset boxes show their choice's place in the list, its whole name under each (a box
  has room for a name's start only), and the camera HUD's Mario-cam head is a pack character's life icon, as
  Character Select shows it (`src/game/hud.c`).
  The characters come in packs (`n64/src/characters.h`): a header, a row for each character, the names of the
  game's functions its blocks use, the life icons, the blocks and the voices' ADPCM, every place an offset in the
  pack. The game reads them from the ROM's addresses as it starts (`n64_characters_init`): its own, coopdx's four,
  the ROM image's last segment, then each pack put after it, up to an end mark. A pack isn't read by a game it
  wasn't made for (the header's word, `gN64PackAbi`: the row's layout, the microcode's vertex buffer, the voices'
  sound ids and the functions' names), and a mod's has nothing else of the ROM in it; coopdx's four's is its
  ROM's, as their models use Mario's textures where his segment has them. The header has the pack's checksum too
  (the CRC-32 of its bytes): what tells a pack from another and from a damaged copy, which `characters.py append`
  refuses; the game prints it as it starts and doesn't read a pack through to check it.
  The player's computer puts packs too, while the game runs (`netplay/app/src/packs.rs`: the app's `--pack PATH`,
  or in its window those a host ticks of the pack files in the folder its Settings name, `netplay/app/src/gui.rs`;
  a guest's are the host's, which its app is sent as it joins once its player says yes (unless it has them all),
  `netplay/app/src/sync.rs`,
  tested through the apps with `HOST_OPTIONS="--pack PATH" n64/tools/online_test.sh` on a ROM with it `deliver`ed):
  in the cartridge's memory 32 MB from the ROM's start (`N64_PACKS_DELIVERED`), past any ROM of the game's, which
  a SummerCart64 takes over USB during a game without the game noticing. The ROM on the SD card isn't written,
  and they're gone when the console is switched off. Nothing tells what's there otherwise, so the game reads it
  only on the app's word (the link's `LINK_PACKS`, `n64/src/net.c`): its tables are made again with those packs'
  characters after the ROM's, or without them (`n64_characters_deliver`), once nothing of a character that goes
  is drawn or heard, and a player who had picked one is Mario. A delivered pack's mod in Lua is listed as the ROM's are,
  off until the player switches it on in the pause menu's Mods, as they may have ticked several that can't be on together.
  There one that can't be beside one that is is greyed, as coopdx's (a word of their `-- incompatible:` the same,
  `n64_mod_clashes`, `n64/src/mods.c`; the game's HORSE and Hide & Seek are gamemodes to those in Lua, and leave each other
  be: `N64_AUTOPLAY_DO=modspanel`). It goes with its pack, whose place in the cartridge has its code: a game that had it
  on, or is in a level of the pack's, starts over at the castle's grounds first, as when a console leaves another's game (a
  level's objects may have the mod's behaviors, models and collision), and once that level and the mod's sounds are gone
  its pages, its textures' cells and its place in the lists are given back (`delivered_left`, `n64/src/characters.c`; 3 to
  5 frames in the test). `N64_AUTOPLAY_DO=luapacks` has two mods there in turn, twice (`characters.py deliver ROM
  textures.pack -- sounds.pack OUT`, the app's `convert-lua`'s of `n64/tools/lua_tests`): each runs where the other was, and
  nothing of either is kept. Through the apps, with Flood: a round on linked consoles, and the host's app started again in
  the middle of one. It answers with the checksum of each pack it has
  from there (not one with a mod it had no room for), which the app checks are those of the packs it put. The app puts only packs it has checked
  (`netplay/app/src/check.rs`, as it reads them): the game trusts a pack's every byte (it adds a block's place at
  each relocation, writes the game's functions at its imports, runs its geo layouts and has the RSP draw its display
  lists), so a pack made elsewhere (a host's, one downloaded) must be what the app's converter makes of a character:
  its geo commands, display list commands and their operands, its player colors' table and voices as the converter
  writes them; every pointer into the block at a relocation or to what the game gives (segments 0x0D-0x0F, its geo
  functions by name, the held object's only from a held object's node); within the geo layout's stacks, the master
  list's 8 layers, F3DEX3's 56 vertices and its display list stack; and a relocation or import only at such a
  pointer, so that linking doesn't change what was checked. A host's pack with levels or mods' code isn't read so: the
  player's own of its checksum goes in its place, or they don't join (`sync.rs`'s `own_code`). The game itself skips a
  relocation or import past its block or of a name the packs haven't, and a row whose character or base isn't one of
  coopdx's; and the geo functions that set the node after theirs (the torso's and head's rotations, the wings', the
  hand and foot scaler's scale) set it only if it's of that kind. Every player in a game has the same release: each
  app's hello says its own (the apps' protocol 3), a host lets a guest of another go and a guest leaves another's
  host, saying whose is which; the game's version is coopdx's and the console's release (`netplay/Cargo.toml`'s,
  `src/pc/network/version.c`), which a joining console's must be, as coopdx's join checks it; and the link's protocol
  4 keeps a ROM that runs packs' levels and code from an app that doesn't check them. `N64_AUTOPLAY_DO=packs` tests that in Ares,
  which has no cartridge to write: its ROM has the pack there already (`characters.py deliver ROM PACK... OUT`).
  A pack is made with `N64_CHARACTERS=n64/characters/PACK.json N64_CHARACTER_PACK=DIR` (the pack's
  directory, with its `actors/*.bin`; under the repository, which the container sees) and put after the ROM built
  (`BUILD_DIR/PACK.pack`; `n64/tools/characters.py append ROM PACK... OUT` puts packs after any ROM of the same
  microcode and voices), its voices decoded first on
  the computer, which has ffmpeg (`n64/tools/characters.py voices PACK.json DIR`, into `DIR/voices/*.aiff`): its
  manifest lists each character as its Lua gives it to Character Select (name, base, model, caps, life icon,
  voices, first palette; the caps and the palette if it has them), or why it's omitted. `n64/tools/characters.py` converts its models (`n64/tools/dynos_to_c.py`: DynOS's display lists back
  into the GBI's macros, textures into their formats and TMEM (one loaded as a rectangle that doesn't fit cut to
  the texels its triangles read, Donkey Kong's tongue's atlas cell, or, grey, made IA 8-bit, Spike's logo), vertex
  loads into the RSP's buffer, fast64's skinned
  joints kept, two-texture combines in two cycles with the layer's mode set again after, `gsSPN64LayerMode`;
  triangles laid on others, as fast64's eyes on a face, in the RDP's decal mode, which coopdx's PC renderer's
  depth test doesn't need (not the same triangles drawn again in another material, nine in ten of them the same:
  Sandy's glass helmet's dome on its highlights, which the alpha test cuts out, was drawn only where those were); a CI palette no longer than its TLUT load, the PNG's transparent colors one; a switch
  a Lua function picks for only its first case, which is all the console draws, and what nothing draws left out),
  makes the blocks and the pack, and its life icons
  (16x16, RGBA16, a PNG or DynOS's `.tex` of one: the HUD's and the player list's head, `hudHeadTexture`). Extra Characters
  PLUS (`n64/characters/extra-characters-plus.json`): all 11, 91-224 KB each, every one drawn standing, running,
  metal, vanish and up close in the `characters` test (Sonic was 399 KB, more than the pool, until his spin ball,
  spin dash, mouths and hands past the first were left out).
  The app makes packs too, without the build (`netplay/app/src/convert/`): of the Character Select mods (folders
  or zips) in its window's packs folder, a pack a character, kept in that folder's `converted/`, made again when
  a mod changes and removed when it goes (`netplay/app/src/library.rs`), or of one mod with `sm64coopdx-console-online convert MOD OUTDIR`.
  A mod can come by its page's address too (`netplay/app/src/download.rs`): a mods.sm64coopdx.com page's mod is
  the version its history lists first, by that version's own download address, so that it's the same file whenever
  it's got again; it's put in the folder under a name its address gives it (`flood-expanded.23-v2212.zip`), and the
  folder's `downloaded.json` keeps each one's addresses and SHA-256. A mod that adds no characters is its game: its scripts,
  compiled by the GCC that's in the app (`netplay/README.md`; Flood in 4 seconds), and its levels (its `levels/*.lvl`), one
  pack, listed and ticked for hosting as a character is, the same bytes in every player's app of the same mod, whatever its
  zip is called: its folder's name is in it, the one in the zip. What the console leaves out of it is listed, first coopdx's
  functions that it uses and the console hasn't (`n64/tools/lua_functions.txt`); one it can't be made of, or a mod with
  nothing for the console, is struck out, why on hover. A host's pack made of a mod it downloaded is offered with the mod's version's address and SHA-256 (the
  apps' list, 4 a page): a guest's app that hasn't it downloads that file (from mods.sm64coopdx.com, the only
  address of a host's naming it goes to; into the guest's packs folder), checks its SHA-256 is the host's, makes its
  packs, the host's among them by its checksum, and puts its own in its console (`netplay/app/src/sync.rs`'s
  `make_own`; tested through two apps and Ares with Flood's levels, the guest's made of the site's file).
  It runs a mod's scripts in a Lua of their own (coopdx's 5.3, without files, programs or loading code but the
  mod's scripts as text; coopdx's functions doing nothing but those the loading needs; Character Select's calls
  recorded) to find its characters, which a manifest gave, and does what `dynos_to_c.py`, `rdp_models.py`, the
  compiler and linker, `tabledesign`, `vadpcm_enc` and `characters.py pack` do, the same byte for byte (its ignored
  tests rebuild a build's blocks and Extra Characters PLUS's pack from the same clips), but the clips' decoding
  (lewton's of the Ogg, a sample's last bit from ffmpeg's). Where those tools would stop, it goes on: a texture
  DynOS has empty (its PNG wasn't there) drawn grey, one of vanilla's own that a model takes by its name (as a recolored
  bob-omb's eyes) left out, as the app hasn't the game's, a list that loads through tiles another list sets put together with
  it, and textures loaded one after another through one tile given each its own (both as vanilla's lists are, and mods'
  copies of them), a bigger square life icon made 16x16, each costume a character
  of its own, a texture loaded as a rectangle that still doesn't fit TMEM halved until it does (its loads, tiles'
  lines, masks, shifts and sizes with it, as a block's are), a CI texture read through two palettes a copy for each
  (on PC a mod's texture is drawn in its PNG's colors whatever palette is loaded: the Triple Baka Pack's Luigi Teto,
  Shadow Teto, Silver Neru and Wario Neru), and is read through it whatever mode the lists have by its triangles, which a PC
  never looks at (some of fast64's undo a material before them: Mega Man X's face was black as he blinked; `Converter::palettes`);
  and a character whose block doesn't fit the pool is
  made again with every texture at most 4 KB, then 2 KB and so on to 256 bytes, or, still too big (its vertices
  and display lists alone), not made, struck out in the window's list. The Spongebob mod's 10 characters: 9 made,
  each drawn in the `characters` test.
  The app gives each character a far model besides (`netplay/app/src/convert/model/far.rs`, meshoptimizer's
  simplifier, the `meshopt` crate), as Mario has his medium poly body: from 600 units from the camera, where a
  player's own character was in 96% of the fps test's frames and the others in 93% (a scratch build's count of
  Mario's level of detail, three consoles in Ares), its body's lists under each switch's first case drawn with fewer
  triangles, the heaviest's about a third (each of a list's runs a material, a vertex's copies in a file's array
  joined, the error 8 of its units, about a pixel there, as 2% of its biggest part's size had made Brian's head a
  box with no ears, the triangles that read a parent's vertices kept, a list of fewer than 32 kept whole, as merging
  an eye patch's few vertices smeared its texture), loaded from arrays of their own, a batch at once; lists in
  decal mode, and those they lie on, as they are. The pack's block gets 9-19 KB more (and
  its graph nodes, a second skeleton, 13-24 KB). A character it doesn't fit with has none (the Spongebob mod's THE
  QUICKSTER, 349 KB without; made fitting with their textures smaller still, Spongebob's face was a blur up close),
  nor one that would keep more than 80% of its triangles (Patrick, Plankton). In the 3-console fps test (`N64_AUTOPLAY_CHARACTER=5`, a pack appended), each Spongebob in
  view cost the RSP 10-12.5 ms a frame more than a Mario, Susie 4-5.5, WaPeach 2-4.5; Spongebobs took BOB, JRB and
  CCM to 22-26 fps in Ares, whose RDP takes no time. With far models: Spongebob 0.6-7, Susie about a Mario's (-0.8
  to 2.3), WaPeach 1-3; Spongebobs' BOB and CCM 29.9 fps, JRB 27.3-29.6. A switch's other cases (a blink, a look
  aside, the metal cap) are the near model's from afar too.
  coopdx's player color commands, which set the primitive or environment color but its alpha
  (`gsSPCopyPlayerPartToColor`, `gsDPSetEnvRGB`), are calls to the player's colors in segment 0x0E
  (`gsSPN64PlayerColor`), made with its lights from the model's table (`n64_color_sites`) and the player's alpha,
  so the vanish cap fades every part (`src/game/mario_misc.c`). A geo layout has them set for some layers; a part in another
  (Extra Characters' Daisy's, a decal) read those of the player drawn before, and past their end if that one has fewer: with
  Sonic beside her the RSP was lost and both consoles hung. They're set now in each layer that a player has a part in
  (`src/game/rendering_graph_node.c`'s `player_colors_in`); and a mod's object that asks for a player's, for which nothing sets
  them, has Mario's (`model.rs`). coopdx's switch functions set a case only on a
  switch: a mod calling one from a GEO_ASM (the Triple Baka Pack's, `geo_switch_mario_cap_on_off` for its wings)
  wrote past the smaller node, on the console into the next node's flags, its head not drawn. Their Lua geo
  functions are a switch's case 0 (a name the game hasn't in C is `lua_geo`, `n64/src/characters.c`), unless the character
  has its moves on, whose scripts have them (below).
  Voices: vanilla's sound player, the console's (its sound data is vanilla's), has no channel for coopdx's
  characters' voice banks, so coopdx's other four had none on the console; they and a pack's characters now have
  theirs, each character's a bank of the sound engine's in its block (`voice.inc.c`: an instrument for each sound
  id, the samples' codebooks; about 8 KB), their ADPCM in its pack after the blocks (each character's once:
  Waluigi's are Luigi's). A pack's clips are decoded on the computer (above) and coopdx's are its own samples
  (`sound/samples/sfx_custom_*`, Wario's 44.1 kHz as coopdx has them): each is given a codebook and encoded as the
  game's samples are (`tabledesign`, `vadpcm_enc`). coopdx's are as its sound player plays them on PC
  (`n64/tools/characters.py coopdx_voices`: each sound id's script, `include/seq_*.inc`, and its bank's instrument):
  its first note's sample, pitch (snoring, panting and coughing are lower) and velocity, the panting's and
  coughing's repeats and slides one note, and the punches' swing (vanilla's bank 0) not played. Extra Characters
  PLUS: 509 clips, 3.6 MB; coopdx's: 2.5 MB, in every build. They play on `SOUND_BANK_LUIGI_VOICE`'s channel: the
  build adds one to a copy of the sound player, after its end, where none of its offsets moves
  (`n64gen/sequences.bin`), and the game starts it (`src/audio/external.c`). Its script is 51 bytes for every
  voice: as a voice starts, the channel gets the bank of the character whose Mario it's at (in the bank table's
  slot past the ROM's banks, and `get_instrument` takes instruments in the character pool), and the voice's id,
  length and velocity, which the script writes into its own commands (`chan_writeseq`). The persistent sequences'
  memory, which vanilla's sound player and its three jingles fill but for 16 bytes, is 64 bytes bigger in a build
  with voices (`src/audio/heap.c`): checked in the `characters` and `credits` tests. A character is used while a
  note plays one of its samples. Each CharacterSound is a sound id, the three the game plays as one of the next few
  (yah-wah-hoo, panting, yahoo-waha-yippee) as many, each a clip of the voice's in turn; those a pack character
  hasn't are its base's.
- **Characters' own moves** (`n64/src/moves.c`, paged; December 2026): what a Character Select mod's scripts give its
  characters, their moves and animations, with their balls and health meters, for each player who has them on. The app compiles
  the mod's scripts as a game mod's into a pack beside its characters', `_moves.pack` (`netplay/app/src/convert/mod.rs`'s
  `moves_pack`), with a list of whose they are (`n64/lua/laotmod.h`'s `laot_Character`). Which have any it finds by running the
  scripts (`sandbox.lua`). Moves are what one plays otherwise with: hooks given to a character (`character_hook_moveset`), or,
  in a mod that gives them to none, scripts that have Mario do something, an action of their own, or set his or his speed (their
  bytecode's read, `lua.rs`'s `moves_mario`), if they look which character a player is: else that's everyone's. Animations
  alone (`character_add_animations`) are a model's. A health meter, sounds, eyes or objects are neither, and a mod whose characters
  have no more (Bone Bros, Fazbear 64) has no such pack, so nothing of it is loaded. A character's row in the app's window says
  "moves" or "animations", with what was left out, or why they couldn't be made.
  Character Select itself isn't converted: its functions are Lua of our own (`character_select.lua`, in each such pack and run
  once), which keeps the characters and their costumes as the scripts give them, and does nothing for what the console has its
  own way of (the menu, colors, voices). What a mod's health meter leaves out, in most the pie, is the game's. A character's hooks
  are the console's (`character_hook_moveset`, a hook's number beside each, `src/pc/lua/smlua_hooks.c`), called for its players only.
  Such a mod isn't in the pause menu's Mods: it's loaded beside those that are on, while the game goes on (above), once a player in the
  game is one of its characters with its moves on; until then they play as before. For the one
  who plays here that's as the Player menu closes, so none's loaded for a character only passed by in it, here or on the others'
  consoles; and it stays till no one's had any for ten seconds, or Lua starts again. With no room for it, it goes, and its
  characters play as before.
  A player's switch for a character is under its name in the Player menu, off at first; those on are kept in the save, among what
  mods keep there (`n64/src/mod_files.c`'s, 64 of them by their names' hashes). The last row of the host's Mods
  has them off for everyone, and a Lua game mode has too (its memory, and its fairness). Each console tells the others whether
  its player has them on (`packet_player_settings`), and only if it has that mod: a player who hasn't the mod sees one who does
  as any other Mario, moving as told. `sync.rs`'s `without`: a guest's app makes a mod's moves only of its own copy of it,
  the same version, and says so if it has none.
  A mod numbers its actions, objects and models in the order they're made, and the consoles tell each other of them by those
  numbers, but one who joins later loads the mods in another order: so the host's console numbers each as it loads it and tells
  the others (`struct Numbers`, with the mods that are on, `n64/src/mods.c`), who load it with those, after the host. An object
  that comes for a mod that isn't here is left out (`packet_spawn_objects.c`, `packet_area.c`).
  A body's switches that Lua picks from (Sonic's ball, his mouths, hands) have their first cases in the character's block, and
  the others in the moves' pack (`netplay/app/src/convert/model/shapes.rs`), each read into the heap as it's first drawn and
  given back 300 frames after it last was (`n64_moves_shape`): in the block they'd make Sonic too big for the characters' memory.
  A mod that moves its models' nodes about itself (`sharedChild`, Mega Man X) has them as they were, all in the block, and no far
  model. Lua has 495 KB of the heap once Extra Characters' moves are loaded and up to 771 as they're used, which leaves 335 KB
  in BOB. In the simulator the busiest frames of Sonic and all his moves take 33 to 35 ms, those of Extra Characters' others
  and the Triple Baka Pack about 33; Mega Man X's scripts are too much for the console, 41 to 270 ms a frame, and fill its memory.
  A mod's `add_option` settings are each a row of its mod's menu (`n64/src/mod_menu.c`, from the pause menu's Mod Menu, or a C button
  on "Characters' own moves" in Mods): pressed, it goes to its next value, kept as the mod's data is unless it says not to; a locked one
  says why (Sonic's "Slow Down Boots" on a guest's console: "Host Only"). What it does is under the rows.
  `N64_AUTOPLAY_DO=moves` presses a character's buttons (`N64_AUTOPLAY_CHARACTER=5`, with any mod's packs); `movestest` checks
  the console's side on a mod of our own (`n64/tools/lua_tests/moves`), its menus' switches too, and `moveslink` on linked ones,
  with two mods, one joining late, or one without them.
- **The world's light, colors and fog as mods set them** (`n64/src/tint.c`): `set_lighting_color`, `set_lighting_color_ambient`,
  `set_lighting_dir`, `set_vertex_color`, `set_fog_color` and `set_fog_intensity`, as coopdx's PC renderer has them
  (`gfx_pc.c`), from the start of the world's drawing to its end, not the HUD's: Flood's levels have a light of their own, and it's
  dark at night with Day Night Cycle DX. F3DEX3 does it (`n64/rsp/f3dex3/f3dex3.s`), in the place of its occlusion plane, ambient occlusion
  and ninth light, which nothing here uses: a vertex with a color of its own is drawn as if lit by the tint alone; the lights' colors are
  multiplied once as they're loaded, both copies (the second is the light of every other vertex, not a spare one); each fog
  color as its command comes. With nothing set the vertices go the way they did. What's drawn flat here, its texture as it is,
  where coopdx has it lit (`vanilla_dls.py`'s 135 lists: trees, bob-ombs, signs), the RDP multiplies: texel times 1 less a chroma key
  constant, 0 with nothing set, and so the same to the bit (`n64/port.h`'s `G_CC_DECALRGBA_LIGHT` and `_VERTEX`); for a lit one that's how bright a
  surface facing the camera would be. Left out: `set_shading_fullbright_enabled`, and coopdx's lighting engine (`le_*`), whose
  lights it works out for each vertex. `N64_AUTOPLAY_DO=tint` (Ares: it reads the picture) sets each, and all of them red, when nothing
  in the world may keep any green or blue.
- **Levels from packs** (`n64/src/levels.c`, the app's `netplay/app/src/convert/level.rs`; a first step towards a
  mod's game modes from the app, December 2026): a mod's level (its `levels/NAME.lvl`, DynOS's) made a block in a
  pack, `sm64coopdx-console-online convert-level LEVEL.lvl OUT.pack` (then `characters.py append` or `deliver`).
  Its display lists, textures and geo layouts are converted as a character's (with the area's screen, camera and
  background geo commands; its meshes in pieces, below), its collision, macro objects, objects'
  paths and moving textures are the game's 16-bit words, and its level scripts are each command's words packed as
  the console's macros pack them (a PC packs a command's fields in another order), pointers into the block made
  relocations and the game's own (`bhvMario`, the camera's geo functions, `lvl_init_or_update`) imports from
  `gN64Exports`; DynOS's segment loads, which have no addresses (a PC has every segment), become no-ops of the same
  length, so what points into a script still points to the same command. An object placed by Lua names
  (`E_MODEL_*`, `id_bhv*`) gets coopdx's numbers for them in the app, which the console's interpreter takes as they
  are (`src/engine/level_script.c`); one of the mod's own (a name coopdx hasn't) keeps its name, which the console looks for
  among the mod's as it places the object (`find_lua_param`), as coopdx does. A pack's
  header's last word counts its levels, whose rows follow its characters' (a pack made before has none); the game
  numbers them from coopdx's `CUSTOM_LEVEL_NUM_START` (50) on, in the order found, and the level table's first test
  (`levels/scripts.c`) sends a warp to one there: its block is read into the level region (REGION_07, a vanilla
  level's data's) and linked as a character's (`n64_block_load`), and its script run. A level with no object at a
  warp node has Mario at its `MARIO_POS` (`src/game/level_update.c`), as DynOS does.
  What a vanilla level's script loads and a DynOS level's has empty (a PC has every segment) the converter puts back
  after its `ALLOC_LEVEL_POOL` (what points past moves along): its skybox (its area's background drawn by
  `geo_skybox_main`), the effect segment for its weather (`geo_envfx_main` with a mode), and the actors' segments its
  objects' models are in (common0, a group of 1-11 and one of 12-17, the app's build script finding each `E_MODEL_*`'s
  from coopdx's sources) with their models' scripts (`script_func_global_N`), each the game's to give by name.
  A level is one mesh, or a few that are each as long as it is, and the RSP went through all of it each frame, most of it
  behind the camera (CO's 17,000 vertices, 34 ms). So its lists of triangles are made lists of those near each other, two or
  three loads of vertices each, which are only gone through if the box they're in is on the screen (`G_CULLDL`; model.rs's
  `Pieces`): CO's 14-19 ms, with 160 bytes a piece. In the layers drawn through, where which comes first shows, a piece is of
  triangles that follow each other. A level whose block then leaves no room for its collision's cells in the level region has
  bigger ones (level.rs's `made_with`).
  Display lists: fast64's `G_CULLDL` left out; fog and coopdx's fresnel words, and its packed normals and fresnel
  geometry modes, as F3DEX3 has them (coopdx copied them from it, under other bits); its lighting engine, light map
  and inverted culling left out (F3DEX3 hasn't them, and their bits are others of its). The RSP has 16 bits for where the camera
  has a corner: Flood's flood, 49152 from its middle to its edge, came up across the screen as the camera turned. A list whose
  triangles reach so far says how far in its first command (`n64/port.h`'s `N64_LIST_REACH`, the app's `model.rs`), and its
  matrix is made smaller by a power of 2, all of it alike, which leaves it where it was (`reach_shift`,
  `src/game/rendering_graph_node.c`). And as a mod's lists leave the RSP's and RDP's state as they like, that state is set
  again after each run of them.
  Collision: coopdx's levels reach ±32768 (its extended bounds), the console's vanilla ±8192, outside which nothing
  collides (CTT's start is at y -11963, UP's at z 9077). The console's cells are now as many and as big as a level
  needs (`gN64Cells`, `gN64CellShift`, `src/engine/surface_load.h`; a vanilla level's vanilla's, its searches the same),
  and a pack's level's floors are searched with coopdx's float tests (the console's integer ones are exact only
  within vanilla's bounds). A surface is a node in each cell it touches: coopdx's 64 cells of 1024 made Competition's
  347 big floors 17,000 nodes, and each of the heap's allocations costs about twice a node's 16 bytes, so a pack's
  level's static surfaces and nodes come from the memory it doesn't use (the level region's rest, the regions of the
  segments it doesn't load: up to 1.3 MB), then the heap (`n64_surface_arena`; a vanilla level's too, from what its segments leave of their
  regions, `n64_vanilla_arena`), and the app picks its cells, of those
  that reach its farthest x or z, for the shortest longest list of floors that fits (cells of 4096 had AP's logic at
  12 ms, of 1024 at 4.6). Flood Expanded's 11 in Ares (`N64_AUTOPLAY_LEVELS="50 ... 60"
  N64_AUTOPLAY_DO=level`, its levels in one pack, Flood's floor limits and collision fixes set as its scripts set them):
  every one loaded (7-96 ms), Mario on its floor (CTT's at y -12534) and staying, 30 fps (logic 2.4-7.3 ms, RSP and
  RDP 4-14), and whole in its pictures, counted by his red. Competition's far plane is at 37856, less than 0 in the 16 bits
  a frustum has it in (on PC, with coopdx's "infinite" draw distance, it's not what's drawn to): the projection's
  normalization was then the highest there is, and its far ground was drawn over Mario, with holes. It's read as more than
  0 on the console (`geo_process_perspective`).
  A level's lists are put in order once its surfaces are all there, each one first at its list's head: one surface
  at a time, add_surface walking each list, CO's (a thousand floors in a cell) took 3.7 s, past the watchdog's 3 (the
  crash screen came and went); now 1.0. Its surfaces' pool is as long as there are (the row's count), not doubling as it
  grew; its nodes have no list but the cells' (a pointer each, 86 KB in one of Flood's). In every level, a surface is 56
  bytes, not 76 (none of the last frame's corners, which only a PC's frames between two of the game's draw); a level's small
  allocations, 1,500 graph nodes mostly, are in blocks of 2 KB, not each with the heap's 16 bytes and a list's; and its
  terrain's data isn't copied, 100 KB in some (CO's heap at its fullest, in the levels' test: 885 KB at first, 767 now).
  Objects whose models are another vanilla level's (Bowser courses' seesaws, TTC's hexagon, RR's swinging platform),
  their data in that level's data, in the level region: a segment of copies of them
  (`n64/segments/vanilla_objects.c`, their textures from their levels' texture bins), in the texture bins' region,
  which a pack's level doesn't otherwise load, their symbols the originals' with `n64_copy_` before them; while a level
  that loads it is loaded, the copies stand in for the originals (`n64_vanilla_copy`, n64/src/levels.c) as a model
  loads (`dynos_model_load_geo`), and their models are forgotten as the next level loads. FCS, MC and UP have theirs. What
  vanilla's objects collide with, and the paths they go, is there in every level: copies of all of it stay in the cartridge
  (`n64/tools/anywhere.py`, 46 KB), each at an address of its own, and the game's code has those for the originals. Not
  yet: textures bigger than TMEM drawn in pieces (shrunk instead: Wansion's 512x512 skies to 32x64), a level's name.
- **ROM hacks** (December 2026, coopdx's own Super Mario 74, `mods/sm74`: 30 levels, each with an area for each of its two
  editions). A level whose script has a vanilla level's name (`level_bob_entry`) stands in for that one while its mod is
  on, as in coopdx: its row says which (`instead`), and `n64_level_asset` has it for that number. The mods with such levels
  are worlds of their own (`n64/src/lua_calls.c`'s `is_world`): one switched on in a game starts it over in its hub
  (`gLevelValues.entryLevel`), and off, in the castle's grounds; a game begun with it on starts in the hub too
  (`n64/src/lobby.c`'s `lvl_n64_game_begin`), its opening scene as on a PC, whose letter's paper is in the castle grounds' data
  (`n64/src/letter.c`). One that's a hack by coopdx's word for it (`-- incompatible: romhack`) has a save of its own
  (`n64/src/hack_save.c`), where on a PC its stars are among the player's own for good, unless they pick an empty file first: while
  it's on, the save in use is an entry of the mods' in the cartridge's save (520 bytes: four files, each with its other copy, where
  Super Mario 74 has its second edition's stars), found by its folder's name, read and written there by the game's own code
  (`gN64SaveAt`). The file is the one with the letter that's being played; back in the menus with the hack on, the file select has the
  hack's files, its name under them. Personal Star Count's owners of the hack's stars are an entry beside it. A hack for which the
  save has no room is played in memory, and says so. A guest gets the hack's save with the host's settings that switch it on, and
  has it as it comes to that world, up to three seconds before the host does, whose scripts load in what time its frames have left:
  so a star or a door in a packet says whose save it's for, and the host puts one for another than the one in use where it belongs.
  HORSE and Hide & Seek, which are played in the game's own levels, can't be on with a hack.
  Such a level was made of the original ROM: what it has of the game's is much more than Flood's levels have, vanilla's
  behaviors, functions, geo layouts, collision and macro lists by their names (`n64/tools/builtin_names.py`, a table in the
  cartridge; in a pack such a name has a `@` before it). It calls the actors' groups' scripts itself, each loaded before its
  call, for each area what that area's way calls (`JUMP_AREA_EXT`; level.rs's `groups_called`): a level has room for one
  group of 1-11 and one of 12-17 at a time. Those that kept a vanilla level's own scenery (the castle's grounds, Bowser's)
  load that level's data, and their own block is in the heap.
  Both areas' data are in the level's file. Where they don't fit at once (three of the 30), each area's own part is loaded
  as it's gone to, over the last one's (`struct N64LevelArea`, `n64_level_area`), and so is its sky, where they differ.
  A level's mesh is one flat display list: the converter makes each run of triangles a list of its own (model.rs's `runs`), so
  that it's drawn in pieces as Flood's are. The hacks' water is squares that a mod's Lua names (`movtexqc_register`), some so
  long that they say how far they reach. A mod's Lua finds the hack's paths and vanilla's collision by name
  (`get_trajectory`, `smlua_collision_util_get`), and its geo layouts named as vanilla's objects' are drawn for those.
  Speeds, one player, in the simulator at the console's costs: 28 or more in 56 of the 60 areas; the others RR (27.1) and
  Bowser 3 (27.6), and of the Extreme Edition the Secret Aquarium (26.3) and Bowser 3 (16.7, the RDP's: twelve
  flamethrowers at once around the player). `N64_AUTOPLAY_DO=world` plays through it on one console (started twice with its save kept,
  the second time ends without room for the hack's), `worldlink` on three.
- **Mods' code from packs** (`n64/src/characters.c`'s `add_mod`, the app's `netplay/app/src/convert/code.rs`; the
  way a mod compiled by the app will come, Flood's first). A pack's mod row has a block of code: a MIPS object
  (`.o`) laid out at 0, its instructions, read-only data and data padded to 16, then its zeroed bytes, and its
  relocations, each its place (offset and kind: a word, a jump's 26 bits, a HI16 or a LO16), what it points to
  (the block's start or one of its pack's names) and its addend, whole (the app pairs each HI16 with its LO16).
  As it reads a pack (the ROM's as the game starts, a delivered one's as it's delivered) the game reads each of
  its mods into the heap, links it there, zeroes its bss, writes back the data cache and invalidates the
  instruction cache, and adds its `struct BuiltinMod` (its `gMod...`) to the game's after the game's own
  (`gBuiltinMods`, now a list with room for 32); one that uses a name the game doesn't give isn't added. Each is
  added once (by its pack's checksum and its row), and kept, its pack delivered or not, until the game restarts:
  its code may be running, its objects' behaviors may be its (the packs test checks that, a delivered Faster
  Swimming kept and not added again, and the heap back but for its code). The names a mod's code may use are `n64/tools/code_exports.txt` (the four built-in
  mods' 142, in the game's export table after the characters' and levels'); the build makes each built-in mod a
  pack's object too (`build/.../pack_mods/NAME.o`, `-G 0`: no small data, which only the game's `$gp` reaches)
  and fails if one uses a name not in the list. `N64_PACK_MODS="faster_swimming"` leaves that mod out of the game
  (the game's mods are weak references), and `sm64coopdx-console-online convert-mod OUT.pack NAME.o...` makes the
  pack: the swim test passes with Faster Swimming from one (718 units to 359). The app's linking is checked
  against the linker's (`make pack-mod-tests`, the app's ignored test): all four built-in mods, Hide & Seek's 1,881
  relocations among them, byte for byte (the reference with the merging of equal strings off, as the app places
  sections whole). Consoles in a game can have different mods in different orders (a guest's delivered before
  it joined, the host's after), so each has an id, its name's hash and then its pack's checksum's (the game's own,
  0): the host sends the mods on by their ids (the join, each change), a guest turning on those it has (a line in
  its log for one it hasn't), and the mods' shared values and messages to the host go by id too (the hostmods test
  with the guest's own pack's Faster Swimming before the host's). A mod's storage: the game's mods' where they were
  (from block 72, each in turn, as releases saved them), then packs' mods' one after another, each under a header
  with its name's hash, found wherever it is when a mod of that name comes (as its pack's delivered, or its next
  version), kept there while it fits, else moved past the others (the modstorage test). A guest's app never puts a
  host's mod code in its console: for a pack of the host's with mods in it, it puts the player's own pack of that
  checksum (one in their folder, made there of their own copy of the mod), and without one they don't join
  (`netplay/app/src/sync.rs`'s `own_code`). Not yet: the game calling a mod but through
  its hooks (Personal Star Count, HORSE and Hide & Seek are called by name, so they stay the game's).
- **The game's settings** (`n64/src/host_settings.c`): coopdx's server settings and the mods on are the
  host's choice. The pause menu's Settings and Mods panels (`n64/src/djui_panels.c`, coopdx's host's) change
  a console's own, which its save keeps with the player's (`n64/src/settings.c`, version 2; a version 1
  record still gives the character and colors) and which it sends its players when it hosts. A player gets
  the host's with the join (coopdx's join packet, the mods added) and each change after it
  (`PACKET_N64_HOST_SETTINGS`); its panels show them but can't change them, and leaving the game gives it its
  own back.
- **Memory** (`n64/sm64.ld`, `n64/regions.h`). coopdx uses an asset's address as a plain pointer, but
  vanilla's assets don't all fit in 8 MB at once. Each segment number has a fixed region of RAM that its
  assets are linked at, and a level's `LOAD_MIO0`s fill it (`n64/src/segments.c`), so the pointers are
  right while the level is loaded. A model coopdx loads in every level must be in a group every level
  loads: its player bubble, vanilla's water bomb (group 3), is a copy in Mario's group 0
  (`n64/bubble_player_model.inc.c`); from group 3, levels without it ran another group's data as its
  display list, and the RDP hung. A segment decompresses straight from the ROM, read as three streams:
  vanilla reads it whole into memory first, a buffer (229 KB for the castle) that the heap, split by
  what lives across levels (coopdx's surface and display list pools grow to the biggest level's), can't
  always find. The code and what coopdx keeps in RAM (behaviors, level scripts, geo
  layouts) load at boot: the boot code copies the first megabyte, `n64/asm/entry.s` the rest; Mario's animations and
  the Mario head are paged in from the cartridge as they're read (above). Between them and the regions, a 1.9 MB
  heap (`n64/src/libc.c`). From the bottom: code and data 1.8 MB, bss 0.6 MB, buffers 0.9 MB, heap, regions 2.5 MB,
  frame buffers. A region is as big as its biggest segment, which few levels have: what a level's leave of theirs (640 KB
  in the castle, 390 in BOB) has its static surfaces and their nodes (`n64/src/levels.c`'s `n64_vanilla_arena`), 250 KB of
  the heap at its fullest, in every game; without it Flood's music left no room in the castle for all of the copies of its
  code. Not the level region's: the act select loads its own there while the last level's surfaces are still listed.
  An object is 1168 bytes, 300 of them, 1696 at first: coopdx has room for a pointer by each of its 144 fields, the console
  for the 11 that there are (`include/object_fields.h`'s `OBJECT_POINTER_AT`: another field's doesn't compile until it has a
  place). With that, a buffer nothing used, and the frames' display lists' two pools 160 KB each, not 192 (92 the most that
  any test's frame uses), 277 KB more of the heap in every game: with Flood on, CO had left none for the copies of its code,
  which came from the cartridge each frame: 10 fps alone, 29.7 now.
- **Rendering**. The console's `gbi.h` is the decomp's, for Fast3D: coopdx's is its PC renderer's.
  Matrices stay floats for the game's math; `gSPMatrix` hands the RSP a fixed-point copy
  (`n64/src/gu.c`). coopdx draws each frame as the frame before and patches it toward this one for every
  frame a PC shows; on the console `rendering_graph_node.c` draws only the current frame, and the other
  patches run once at delta 1 (`n64/src/frame.c`).
- **Drawing as the PC does**. coopdx's PC renderer accepts things the RSP and RDP don't, and coopdx's
  changes rely on some. Where they're in its engine, `TARGET_N64` blocks: the near plane (vanilla's,
  for the depth precision decals need), the light count where models copy lights (`n64/port.h`). Where
  they're in models, the build rewrites them (`n64/tools/rdp_models.py`): one-cycle combines reading a
  second texture, 64x64 textures loaded whole (twice TMEM), Toad's 63-vertex loads (past the microcode's vertex
  buffer, F3DEX3's 56). coopdx also changed the
  render state of 144 of vanilla's display lists in 83 models (most a decal combine made a modulating one,
  which its renderer lights and fogs itself): on the RSP a fogged one's shade alpha is the fog, 0 up close,
  so BOB's Chain Chomp gate drew nothing, and lit ones come out shaded. The build uses vanilla's display
  lists there (`n64/vanilla_dls.txt`, made from the decomp's sources by `n64/tools/vanilla_dls.py
  generate`), all but Mario's, their decals still colored by what a mod sets for the light or the vertices (below). Everything else in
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
- **Sound effects** go through vanilla's sound player sequence (the console's sound data is vanilla's,
  from the ROM), which has one channel a sound bank; coopdx's has more, so the console uses vanilla's one
  (`src/audio/external.c`), and a pack's characters' voices one more (Characters, above). The sound's settings are vanilla's too (`src/audio/data.c`), and so are its
  sample DMAs' size (`src/audio/load.c`): coopdx's are four times it, and each reads its whole size from
  the cartridge, more each frame than the bus carries, so notes were mixed from buffers not yet filled
  (in BitDW and PSS, 38 DMAs behind on average): the crackling.
- **Loading.** A level's MIO0 segments are decompressed straight from the ROM, read ahead a buffer at a
  time while the last is decompressed (`n64/src/segments.c`), 32 of their steps at a time and a copy by four bytes: of a
  level's 550 KB it was 130 ms, and is 70. A segment that the last level had too, the common objects' 163 KB always, stays if nothing has
  written over it, as its sums say. Another level's music has the sound engine start anew (`src/audio/heap.c`), which
  waits for the notes to end, the reverb and what's being played, seven of its frames, 117 ms at least. They begin as the level's area
  starts to load now, if its music is another's (`src/game/sound_init.c`'s `n64_music_ends`), and are over by then; but not while something's
  being said ("Let's-a go!") or a jingle played, which would be cut short. A mod that puts its own music in place of a level's as it's told of
  it (`HOOK_ON_WARP`: Flood) had that twice, and the level's own heard in between: the sound waits for it now, as on PC, where it's all
  between two of the sound's frames, and the second time takes none (Flood's levels: 0.6 to 0.9 s before all this, 0.35 to 0.5 since). While it waits what the last level left of
  Lua's is collected (`n64_lua_meanwhile`, `n64/src/lua_calls.c`), 40 to 150 ms that were in the next level's first frame. (In
  what time its frames had left it was no good: a slow level's have none, and with the collector's own steps stopped meanwhile
  90 KB more of the heap were taken.) The frame a level's end draws (the screen in
  its transition's color) is shown as soon as it's drawn (`src/game/game_init.c`): the next frame is the
  next level's load, which the screen would otherwise show the transition's last frame through (Mario's
  head not quite closed).
- **DJUI** (coopdx's menus and HUD text, `src/pc/djui`): its elements, panels, player list, popups and
  nametags, with the console's top level (`n64/src/djui_n64.c`, in place of `djui.c`, which makes every PC
  menu), its own pause and player panels (`n64/src/djui_panels.c`: coopdx's, less names and hex codes typed
  in, palette files and the menus it doesn't have) and its drawing in Fast3D's commands
  (`n64/src/djui_gfx.c`). DJUI's units are half a pixel, so the normal font's 8x16 glyphs draw at their
  size; its quads are unit squares that matrices move and scale, the glyphs' in 1/32 units for their half
  widths, each glyph at a whole pixel (`src/pc/djui/djui_text.c`: on a half pixel one samples its texels'
  edges, and the matrices' rounding moves some of a line's a pixel over, onto their neighbours). The fonts
  are 4-bit intensity atlases of their ASCII glyphs (`n64/tools/djui_fonts.py`), the
  strings the code names are compiled in from `lang/English.ini` (`n64/tools/djui_lang.py`), and the text
  is ASCII (no tables of other characters' glyphs). Elements are clipped by the RDP's scissor; a rect draws
  at its clipped rectangle with the whole screen's. The pause screen opens the pause panel with R, as on
  PC; L held shows the player list (a key on PC); the controller's selection shows as the highlighted
  element (the PC's hand cursor isn't drawn); its stick, within coopdx's deadzone (`configStickDeadzone`, 16:
  about 12 of an N64 stick's 80), is centred, as the PC's controllers' are (`src/game/game_init.c`), as
  DJUI takes any other for a direction; a held direction's next step comes after so many frames, not so much time, or a press in a
  frame that takes long, as one that loads something, would be two. Where coopdx's code assumed a PC: libultra's
  `osContGetReadData` fills a pad for each controller port (into DJUI's one pad, it overwrote the flag
  after it), the HUD's patching each frame (`n64/src/frame.c`) frees its interpolation records, and the
  console joins with its game running, so nametags wait for the local player; HUD text
  (`djui_hud_print_text`) loads its line's alignment matrices before it fills them in, which on the console,
  whose `gSPMatrix` converts a matrix as the load's written, drew every HUD line through an empty matrix: each
  has its fixed-point copy right after it, which the load reads and the filling writes
  (`src/pc/djui/djui_hud_utils.c`, `n64_mtx_fixed_into`).
- **coopdx's PC systems**. Lua (but for its hooks, the built-in mods'), DynOS, the rest of the menus and networking are stubs that behave as
  coopdx does with nothing loaded or connected (`n64/src/stubs.c`), declared by coopdx's own headers; DynOS's model
  manager is redone in C (`n64/src/models.c`); coopdx's local player, synced objects, dialog table and
  model and object lookups are built from its own sources. The console hosts its own game, as coopdx's
  single player does (`n64/src/n64_main.c`), and does what coopdx's network update does for a player
  alone: an area is synced 10 frames after it loads, and the area timer counts frames but in a pause.
  Without that, objects on coopdx's area timer never moved (WF's bomps, rotating and tower platforms,
  exclamation boxes, Koopa the Quick). Objects get sync IDs as on PC (coopdx's debug contexts are counted,
  `n64/src/frame.c`): many behaviors take an ID of 0 for a sync event (Bowser's bombs exploded at once),
  and a sync object's packet is 8 bytes, not 3000, since the console sends none. Each frame, as
  coopdx's object update does but for sending, a sync object whose object is gone is forgotten and each
  one's owner set (`n64/src/stubs.c`): behaviors do what only the owner does when they own their object
  (`sync_object_is_owned_locally`), and a player alone owns them all (unset, Klepto dropped his star and
  still held it). A level's entry dialog
  stops the level as vanilla's does (`src/game/level_update.c`), where coopdx only takes Mario's input.
- Changes to coopdx's own files are `TARGET_N64` blocks.

## Milestone 1: where it is

Checked in Ares (the Expansion Pak's 8 MB): it boots into the castle grounds with a fresh save, plays the
intro (Peach's letter, Lakitu's flight and dialog), and Mario runs and jumps, with sound. 30 fps (two vblanks a
frame) in the grounds and inside the castle, dialog text included; a castle frame is 2-14 ms of game
logic and 6-9 ms of drawing, and the RSP and RDP take 11-14 ms with it. The pause menu pauses, resumes
and exits a course; a saved star is in the save at the next start (the test build saves one: delete
the `.ram` Ares keeps next to its ROM for a fresh save). Ares's timing is only close to a console's.

On a console (December 2026): the courses slow where they do in Ares, so Ares is a fair measure of the frame
rate. The sound crackled more than in Ares (the sample DMAs, fixed since); the iris after a star stayed
open through the load (fixed since); the hang report flashed once and the game went on (a frame of over
3 seconds); and the game froze after King Bob-omb's star, which Ares doesn't (`N64_AUTOPLAY_DO=star`).

Open:
- **The CPU's drawing and logic, left for later** (December 2026). In Ares, the same path as vanilla, BOB's
  frames take 14.2 ms of drawing to vanilla's 11.3 and 7.8 ms of logic to its 5.1, DDD's 12.7 to 9.0 and
  4.8 to 4.3 (the RSP within 1-3 ms of vanilla's, the triangles within -5 to +11%). Sampled
  (`aresprof.py`, BOB): coopdx's scene graph walk and matrices (geo_process_node_and_siblings and what it
  inlines, mtxf_mul, to_fixed: some 25% of the time, vanilla's drawing 20%); Mario's per-layer lists
  (player colors made three times a frame, geo_mario_get_player_color, and a revert list a layer);
  zeroed allocations (alloc_display_list, growing_pool_alloc: 2% in memset); more exceptions and thread
  switches (6.5% to 4.5%: the RSP's longer tasks yield to audio more); per object, coopdx's nearest-player
  lookups (is_player_active) and model id lookups in behaviors (smlua_model_util_load); and the synced
  objects coopdx spawns at a level's start (BOB's 9 goombas more), which spawning near a player would
  need coopdx's network spawning for.
- **The freeze after King Bob-omb's star, and the flash of the hang report, on a console**: not seen
  since the sound's DMAs were fixed. A level's load is 0.5-0.6 seconds on a console.
- **The hang with sound, fixed** (December 2026): in Ares one tour in two to four, and every profiler tour
  (`N64_PROFILE=1`), a ROM at the same frame each run. The graphics task, asked to yield before Fast3D ran,
  is stopped by the RSP's boot code (`rsp/rspboot.s`), which clears the request; asked again at a later
  vblank before the scheduler had handled the stop, libultra's `osSpTaskYielded` saw a request and took it
  for one Fast3D had saved, and the task was resumed from the yield buffer, an earlier frame's state: Fast3D
  sent that frame's commands again, behind the RDP, and waited forever for room. The scheduler now asks a
  task once (`src/game/main.c`'s `interrupt_gfx_sptask`), which vanilla's didn't. It needs the scheduler's
  thread a vblank late (in the profiler build, behind the profiler's thread), so a console could hang the
  same way. Found by reading Fast3D's state from the yield buffer and the RSP's DMEM at each yield.
- **The courses' frame rate.** Alone, the fps test (December 2026) has the ten slowest courses' opening
  views at 29-30 fps. Before the fixes below, in the tour, in Ares, with sound: the castle 29 fps on
  average; BOB, WF, CCM, DDD and TTM 24, JRB, LLL, WDW, THI and RR 25-26, the rest 28-30. The heavy views are each
  course's first seconds, the whole course in sight (230-440 objects' and parts' matrices, 50 ms a
  frame); the rest is mostly 30 fps. There the CPU's drawing takes 22-28 ms and its logic 13-24, and the
  RSP 30-40 ms (it ends within tens of microseconds of the RDP, so the RSP is what takes the time).
  Done so far, each measured with the profiler: vanilla's level bounds (coopdx's 64x64 collision cells,
  cleared every frame, took 10-17% of the CPU), each node's matrix made fixed point once from the
  matrix stack, vanilla's affine `mtxf_mul`, no copying or scaling by 1 in `mtxf_scale_vec3f`, no
  per-object state lists (coopdx's reset of the RSP's and RDP's state for each object, in every layer:
  700 of BOB's 935 matrix loads), a shadow's trigonometry once. What's left is spread out, mostly
  memory stalls on scene graph nodes and objects: the scene graph's walk and matrices, shadows (a floor
  search and vertices for each, 20% of drawing), object updates, `find_floor`. A frame's gfx pool is
  192 KB, twice the most a course used in the tour (DDD's 97 KB).
- The object pool holds 300 (vanilla's 240; 1.6 KB each): what spawns past it doesn't (no hang; an
  unimportant object, a particle, is unloaded first if there's one). RR peaks at 171 alone; with three
  players spread out (falling, bubbled), 240 filled, mostly with coin formations' coins (coopdx spawns a
  formation's coins for any player near it), and coins went unspawned (some 246 wanted).
- coopdx's `OSContPad` has PC fields, so libultra's controller reads land shifted for controllers 2-4:
  player 2 needs that fixed.
- The Rumble Pak is untested.

## Milestone 2: where it is

In Ares, two and three consoles on one computer (December 2026): coopdx's network runs on the console over a
link to a computer (`n64/src/link.h`; in Ares a mailbox in RAM that `n64/tools/relay.py` moves datagrams
between, through Ares's debugger, which does a request of exactly 2, 4 or 8 bytes as aligned 2- or 4-byte
accesses, so the relay and the app split those that aren't aligned). A console hosts a game of its own until its computer has it join
another's: it sends coopdx's join request, gets the host's save and players, loads the host's level state
(level, area, spawn info and sync valid), and plays; its host gone, it's back in a game of its own, "Disconnected:
Server closed" shown once that's up (its load and fade in would have taken the popup's six seconds). Both Marios
show on both consoles; an object's owner
(the nearer player's console) runs it and the other follows its packets, and its death reaches the other
(`N64_AUTOPLAY_DO=goomba`). With three, as with coopdx's sockets, the clients send only to the host, which
passes on what's for the others (as its console loads a level too, half a second to a second, in which the others had nothing of each
other: `n64_net_meanwhile`, `n64/src/net.c`, reads what comes, answers it and passes it on, and keeps it to be taken in once the level's
there; `N64_AUTOPLAY_DO=passon`, three consoles: never 8 frames without a packet, 19 before); the link gives each datagram a peer, the
host's computer numbering its guests. A host's packet for several players (its own broadcasts, and each it passes on) goes to its computer once,
for those peers (`LINK_PEER_MANY`), which sends each its copy: coopdx made and sent a copy a player, 12-14 a frame
for a host of five in Ares, now 4-5 (its network 0.5-0.9 ms less a frame). Alone, a console plays as before: the same frames (with a third player's slot, a third hidden Mario,
0.1-0.25 ms more logic a frame).

Two things the host's app passes on itself (1 January 2027, `netplay/app/src/passing.rs`): where the guests' players are, which was most
of what a host's console passed on, and the guests' pings of each other. It sends a guest the positions of those in its area, as the
console did, by where the guests' consoles say they are or go; the host's console gets each too, for itself, with the flag that had it pass
it on taken out. So the host has 0.13 ms less to do in a frame with three players, 0.28 with five; and a guest takes another's position 35 ms after
it was sent, not 46, the latest twentieth 41, not 69 (`n64sim`, a network of 16 ms, the consoles' frames apart as real ones' are).
The console still passes on the rest: what must arrive, as it knows who hasn't had it and sends it again, and objects: an object's state
that came sooner than an event before it, as a boss's hit, would have that taken for an older one and dropped (`packet_object.c`).
The pings were wrong with three or more players, in every release (and in coopdx's direct connections, by its code): a guest's ping of another guest went to
it by the host, but its answer went to the host's console, which took the time in it, by the guest's clock, for its own. Consoles
switched on at different times had a host with its guests at 720 to 1000 ms where 50 to 70 was right, and the guests each other at the 50 they
begin with. It's by the ping that what was lost is sent again (after 1.25 s then, not 0.1), that a hit of another's is looked at where its
player saw the one here (up to a second ago then, `lag_compensation.c`), and that the player list has its bars. Ares and the simulator have all
consoles start together, their clocks the same, which hid it. `relay.py` and `n64sim`'s linked consoles pass on what the app does, or with
`RELAY_PASS=0` and `PASS=0` what it did before.

`MAX_PLAYERS` is 8, as the app's rooms, tested with five consoles at most: five Ares instances run at half
of real time on the 8-core laptop. Each slot is 4 KB of tables and, while empty, a hidden Mario (coopdx spawns
one for every slot, a joining player's ready). The loops over players that cost each frame skip an empty slot
(`network_player_slot_empty`, src/pc/network/network_player.h): its Mario isn't updated, nor counted by the
objects that look for players (their nearest, whether one's near, whose room), nor near enough to load a
platform's collision, which every slot's hidden Mario was where they're kept. Eight slots cost 0.9 ms a frame of
logic alone before (four more hidden Marios, four 0.24-1.65 ms); with the skips the eight's frames take less
than four's did (0.1-0.35 ms less), and the tour's pictures, Marios, camera and random numbers are four's, frame
for frame; objects' sums differ, the hidden Marios no longer near any of them (a platform's collision loaded for
one, an object's nearest player); the tour's state sums leave an empty slot's Mario out, whatever MAX_PLAYERS. The slots cost heap: in the three-console tests
the host's fullest left 68-70 KB with eight against 90-91 with four, 11.5 KB of per-slot tables and 9.6 KB of the
player list's rows (each slot's, made at boot). coopdx's per-player record was 2 KB a slot; the console's keeps
128 of a player's last reliable packets to spot one sent again, not 256, and 32 bytes of a Lua mod's location
for it, not 256 (`network_player.h`), 1 KB.

What players cost, in BOB's opening stretch (the Marios running circles in sight of one another), with
the log's `net` (coopdx's network update, before each frame's logic): a second player some 3.5 ms of
logic, mostly the bigger world that's running (the objects near the other player, its Mario's physics
and collisions), and 1.4-1.6 ms of network update (alone 0.6); a third 1 ms more of each, and its
Mario's drawing. Two players' frames there are 33-40 ms, three players' 34-48 ms. Made cheaper for them
(December 2026), all giving the same results: coopdx's ownership test gets what it needs of the players
once a frame instead of for each object, compares squared distances, and skips objects whose behaviors
never sync; the console's map remembers its last lookup (sending an object looks it up a dozen times);
the link copies datagrams in runs; objects' collisions with each other and the nearest player compare
squared distances; each player's color lights are made again only when they change (three times a
frame for each Mario before). With two players the network update went from 2.2-3.7 ms to 1.4-1.6 and
the heaviest frames from 41-46 ms to 35-40; with three, from 2.4-4.4 ms to 1.6-2.1, and frames from
45-50 ms to 34-48. Alone they save up to 0.2 ms of logic and 0.3-0.8 ms of drawing a frame.

A Mario's drawing (December 2026): the log's stages line has the players' Marios' (`marios N, D drawn, A again`:
us a frame, how many were in view, how many drawn again), and the profiler tags samples taken drawing one
(`PROFILE_TAG=m`). One Mario is 1.9-2.5 ms a frame in the tour, a quarter to a third of the scene: his bones'
matrices and animation some 40%, his shadow 19% (ten floor searches, its own and each of its nine vertices'),
the player's colors and index 4.5%, the rest his object's and nodes' own. A remote Mario more than 1000 units
from the camera has his body (what `geo_mirror_mario_set_alpha`'s node has under it: not his shadow, colors or
nametag) made anew every other frame, each Mario on his own frames; in between its parts are drawn as last made,
their matrices copied into the frame's pool and multiplied on the RSP by how his object's matrix moved since
(`body_again`, `src/game/rendering_graph_node.c`): where he is, in last frame's pose, 15 poses a second. Not the
local player's, one holding something, a character with an animation offset, or one within 1000 units of the
local player's Mario (the game reads back what their drawing writes: `heldObjLastPosition`, `minimumBoneY`, and
`torsoPos`, which the players' collisions and attacks read within a few hitboxes). His nametag's place, his
head's, is moved with his object on a frame drawn again (a nametag is drawn only when its head was this frame). The game the same: with the player's own Mario drawn so
(`N64_AUTOPLAY_BODY_AGAIN=2`, test builds) the tour's milestones are, and a Mario's drawing goes from 2258 to
1775 us a frame, a frame drawn again some 1300; drawn anew every 8th frame (`=8`), its pictures show him whole and
in his place. In the three-console tests the Marios stay near one another, and a console drew one again 0.03-0.04
times a frame.

Found on the way, coopdx's code assuming a little-endian CPU that takes unaligned loads: byte fields
written from wider variables (every packet's type and course, objects' extra field counts), now written
from variables of their size (and on the console, a constant length smaller than its variable doesn't
compile), and two casts into the packet buffer, now copies.

Open:
- **The app** (`netplay/`, December 2026): sm64-splitscreen-online's, forked: a room on the room server
  is a lobby of up to eight players (a console's game takes `MAX_PLAYERS` of them), each guest's app connected to the host's, and the apps relay the
  consoles' datagrams (`netplay/README.md`). Two and three consoles play the goomba test through it in
  Ares (`n64/tools/online_test.sh`, the room server run locally). The SummerCart64's side on the
  console is `n64/src/link_sc64.c` (datagrams over USB; `make LINK=sc64`, in `build/n64-sc64`; from
  sm64-splitscreen-online's). Tried on a console in December 2026: `n64/tools/console_test.sh` has a console and an Ares
  instance play the `coop` test through their apps and the room server (the console hosting, or with
  `CONSOLE_ROLE=join` joining), and the lobby, file select, star and saves agree. The console keeps its save: start
  it from a blank one (`sc64deployer upload --save` of 2048 bytes of 0xFF), or the star's already taken and King
  Bob-omb doesn't spawn. Ares's debug server stops for each FPU exception the game handles (S08, many in a long
  run), which the app resumes. The console runs at full speed and Ares, with other Ares instances going, at about
  half, so a console hosting leaves BOB before the guest collects the coin and `same coins` fails (host 0, guest 2:
  the packet is level-scoped); with the console as the guest it passes. Level loads: the `fps` test's three courses
  (BOB, JRB, LLL), the console hosting and joining, lost nothing (its loads 533-832 ms). The cartridge drops what
  the console doesn't read within a second (the app logs each): `N64_AUTOPLAY_STALL=1` stops the game's thread for
  2.5 seconds every 180 frames (the console's watchdog calls 3 a hang), and in the `coop` test, the console hosting,
  17 stalls lost 15 packets, which coopdx's resends brought back: every check passed (but the red coin, a third
  player's), the coins too. With three players (the console hosting two Ares guests, the `fps` test's ten courses) the
  console's link died every minute or two, on a Mac: its serial ports, FTDI's driver's and Apple's alike, stop
  passing on what the cartridge sends partway through a burst of it, and only closing the port starts them again
  (`bursts_from_a_real_cartridge_arrive`, `netplay/app/src/sc64.rs`, shows it with a cartridge alone). The app
  there now talks to the cartridge's USB chip itself (`netplay/app/src/ftdi.rs`, the nusb crate; sc64deployer does
  the same with libftdi) unless a port is chosen by name, and opens the cartridge again when a write blocks for a
  second: the ten courses then ran through, nothing dropped in their loads. The link's cost on the console
  (the same test): the cartridge's commands take some 300 us each, so a thread of the link's own does them,
  above the game's. A packet from the computer was three of them, and a host with two others in Flood had four a
  frame: 18 commands with 40 naps and wakes, 4-5 ms of its game's 33 (24 December 2026: BOB 25.4 fps on a console, where Ares, whose
  link is a mailbox in RAM, had 29.7). So the app writes the datagrams in the cartridge's memory itself, a ring at 0x13BC0000 (where a
  64DD's IPL would be; `INBOX`, `n64/src/link_sc64.c` and `netplay/app/src/sc64.rs`) with the count of the bytes ever written, and the
  console copies what's new there once a frame, shortly before the game reads: no command, one DMA. The other way is one
  packet a frame as before, two commands neither of which is waited for. 1.3 ms of the link's thread a frame, not 10.3,
  its waits with it; BOB 27.7. What the console hasn't read when the ring comes round, 128 KB on, is lost, where the cartridge dropped what
  wasn't taken in a second. Two
  faults found there. libultra's timers: one due a few counts after another's interrupt had the CPU's
  compare register set behind its count, and no timer came for the 91 seconds the count takes to come round:
  the link's thread stood in a nap, the watchdog and the EEPROM's waits with it. The later libultra's least
  time to an interrupt ends it (`__osSetTimerIntr`, `n64/lib/src/osTimer.c`; the decomp has it under
  `VERSION_CN`), and the test builds try 2048 pairs of timers as they start (`timers come`: on a console 7
  and 4 pairs' second didn't in two runs without it, none with it). And a packet the computer isn't taking
  (no app has the cartridge open; one can be left from before a reset): the thread asked the cartridge on
  and on, 2000 commands and 4000 naps a second, the naps on end that the timers' fault took; from 50 ms on
  it asks once a frame (`sTxStuck`, `n64/src/link_sc64.c`), and the link comes back within a frame of
  the app's opening the cartridge. Releases (December 2026), as
  sm64-splitscreen-online's: `n64/tools/release.sh` publishes the ROM (`LINK=sc64 N64_F3DEX3=1`) as a patch
  for the player's own Super Mario 64 (`make patch`, `n64/tools/bps.py`), and the tag it pushes has GitHub
  build the app for macOS, Windows and Linux (`.github/workflows/app.yml`). The app's room server is
  sm64-splitscreen-online's for now, whose rooms take eight join requests in all. The app offers a newer
  release on its menu and installs it (`netplay/app/src/update.rs`, from sm64-splitscreen-online's,
  though on Windows the app swaps its program itself, without a hidden PowerShell script), with a link to
  that release's ROM, which stays the player's to patch. Windows Defender's antivirus has taken the
  unsigned Windows build for malware on players' computers: the program is a window program now, not a
  console program that closes its console, which isn't known to change that. Still to do: the mailbox out
  of the console build (32 KB of RAM); a room server of its own deployed; an icon of its own; the Windows
  build signed, or each release's reported to Microsoft as a false alarm.
- **Tested with three consoles in Ares** (December 2026; `coop`, `leave`, `vanish`, `kick`): coins and a star
  shared, one player leaving the course while the others stay, a guest's saving, players leaving, going
  offline and kicked, and the first two with a tenth of the datagrams lost and 100 ms of delay, give or
  take 40 (`RELAY_LOSS=0.1 RELAY_DELAY_MS=100 RELAY_JITTER_MS=40`).
- **Memory**: the network takes 109 KB before the heap (60 KB of code, the mailbox, coopdx's 16 KB table
  of removed sync IDs, which the console's 300 objects would fit in 1 KB); DJUI 75 KB (61 KB of code, the
  fonts 14 KB), and its panels 3-10 KB of heap while open. The heap's headroom at the courses' peaks was
  160 KB before DJUI; the link now leaves out the code and data nothing uses (`--gc-sections`, 42 KB:
  coopdx's for its PC menus and Lua mods, vanilla's unused) and the course and act names mods replace
  aren't kept (a 112 KB table), 154 KB more heap, of which 98 KB went to 60 more objects. A second player adds a few KB of packets. What's left is
  in [Later](#later).
- **The heap's fullest** is a level's load after another's, the castle's above all (361 KB of surfaces
  and 336 KB of its level pool, in 10,500 blocks): coopdx frees a level's sync objects ten network
  updates after it's left (`sync_objects_clear`, `src/pc/network/sync_object.c`), so they're still there
  as the next loads, 69 KB of them after RR with three players. That left 2.7 KB of 1,080 KB in an Ares
  test build and nothing in the console's, whose heap is 5.8 KB smaller: a console hosting two Ares
  guests faulted in the castle after the `fps` test's ten courses (`sync_object_set_id` writes to what
  `calloc` returned before checking it). The tours' heap figures ended with the last course and the
  frames' is read once a second, so the logs seldom showed it. The dialogs' text as ASCII isn't kept now (`dialog_table_init`: 136 KB that only Lua
  mods read, four times what the text needs, as the console's `realloc` doesn't shrink a block), which
  leaves 139 KB at that moment in Ares, 130 on the console (the same test again, passing). `gHeapPeak` is the most of the heap
  used, counted at each allocation: the tours' "heap peak" now, and what a tour's last check reads. An
  allocation that fails logs its size and its caller (`heap: no room for`).
- **DJUI**: checked in Ares with three consoles (`N64_AUTOPLAY_DO=djui`). The player panel and the palette
  editor, coopdx's left-side panels (532 units wide, of the screen's 640), are 352 on the console, and the
  editor's camera moves to Mario's right so he stands in the middle of the rest. Not yet: DJUI's CPU cost
  (each glyph is a tile load and a quad; the frame's gfx pool peaked at 126 KB with three players and the
  player list, of 192). Its sizes are coopdx's in DJUI's units, made to fit the console's 640 by 480 where
  they didn't (the player list's rows, the centered theme's panel width).
- coopdx logs its sound allocations that fail as errors (`Tried to alloc 1440 bytes ... (752 free)`,
  `N64_NETLOG=1` builds), but these are vanilla's: its sample DMA buffers are allocated until the pool is
  full (vanilla too gets 48 small and 7 of 16 large ones, 119,648 of 120,400 bytes, read from the decomp's
  ROM in Ares), and a sequence or bank that the persistent pool hasn't room for goes to the temporary one.
- **Speed with three players** (the target: as close to one player's as can be). The fps test
  (December 2026, Ares, `N64_AUTOPLAY_DO=fps`, built with `N64_F3DEX3=1`), host / second / third console,
  average and slowest second: 29.8-29.9 in all ten courses on all three, and no second under 29.1, in
  two runs. That is with the code's order, below, which v0.0.1 hasn't. v0.0.1's: BOB, WF, CCM, LLL, TTM
  and THI 29.8-29.9 and 29.5-29.8 on all three; JRB
  29.9, 29.0, 29.8 (slowest 28.9, 25.6, 29.0); DDD 29.8, 29.6, 29.9 (28.5, 28.3, 29.2); WDW 29.4, 28.9,
  29.2 (26.7, 26.0, 26.7); RR 29.0, 29.0, 29.3 (27.2, 26.6, 27.2). A run of it differed from the next by up to
  2 fps in WDW (26.9-28.7 on the host over four runs of one ROM). A console is slower than Ares shows
  (v0.0.1's, hosting two Ares guests, the same test, average and slowest second): BOB 26.8 and 24.7, WF 29.8 and
  28.9, JRB 25.7 and 18.8, CCM 27.3 and 24.4, LLL 28.2 and 27.1, DDD 29.2 and 24.3, WDW 23.9 and 21.2,
  TTM 29.2 and 27.1, THI 29.8 and 28.7, RR 25.1 and 22.5: the current work (a second run of it: BOB 25.1
  and 21.2, CCM 29.8 and 28.8, DDD 27.8 and 22.3, WDW 22.5 and 19.7, TTM 28.6 and 25.3, RR 28.5 and
  24.0, the others within 1 fps; and with the link's thread as it is now, above: BOB 26.5 and 25.3, WF
  29.4 and 27.4, JRB 26.8 and 19.8, CCM 29.7 and 28.3, LLL 29.7 and 28.9, DDD 27.6 and 22.0, WDW 24.6 and
  22.3, TTM 29.6 and 26.6, THI 29.9 and 28.8, RR 27.4 and 23.7, the link's thread 3.1 ms a frame from its
  waking to its work's end, naps and all, none of its commands failing, nothing dropped). With what came
  after v0.0.1, below, which v0.0.2 has (one run): BOB 29.9 and 28.7, WF 29.9 and 29.0, JRB 26.0 and
  19.8, CCM 29.9 and 29.0, LLL 29.8 and 28.8, DDD 28.1 and 23.6, WDW 28.7 and 26.0, TTM 29.9 and 28.9,
  THI 29.9 and 29.0, RR 29.7 and 28.1, the guests in Ares 29.7 or more in each. The console's ten
  courses' mean, from v0.0.1's last run to this one: logic 11.5 to 10.3 ms a frame, drawing 12.7 to 9.0,
  the RSP 10.3 to 8.8. What keeps JRB, DDD and WDW under 30 there is the time the RSP and RDP take for a
  frame's list: 35.1, 30.1 and 30.3 ms on average, of the 33.3 a frame has (v0.0.1's: 35.5, 28.5 and
  33.0; Ares's RDP takes none), where the CPU's logic and drawing take 22.8, 18.5 and 25.7. Before this
  work, with
  Fast3D: 20-25 (BOB 21, JRB 22-24, DDD 20, WDW 19.5, RR 20-21), the slowest seconds 20 (WDW 18). What
  did it, all giving the same game (the tour's 275 picture sums are the same before and after the last
  two; the `coop` and `djui` tests pass with three consoles):
  - F3DEX3 (`N64_F3DEX3=1`, `n64/rsp/f3dex3`, github.com/HackerN64/F3DEX3, its `F3DEX3_BrZ_NOC`) in place
    of Fast3D, for the RSP's time. Its clipping is changed here: F3DEX3 clips at the camera's plane
    (W=0) only, which drew wrong here where Fast3D didn't, so the near and far planes are clipped as
    Fast3D's (`CLIP_NEARFAR`, `clip_z` in `f3dex3.s`; the far plane's shift is set in the code, there
    being no byte free in `clipCondShifts`). `gSPViewport` and `gSPLookAt` hand it what it reads
    (`n64/src/gu.c`, `n64/lib/src/guLookAtRef.c`). It needs a current armips (`n64/tools/armips-f3dex3`,
    not provisioned by the build yet).
  - The frames' schedule (`display_and_vsync`, `src/game/game_init.c`): a frame ends two vblanks after
    the last one was due to. Vanilla waits for the next vblank whenever a frame ends, so a frame a
    millisecond late was three vblanks long and so was each one after it that took over two: 20 fps
    through a stretch that averaged under two vblanks. No more than a vblank is made up for.
  - The pictures (`src/game/game_init.c`, 27 December 2026). The scheduler's thread shows each four vblanks after its
    frame was due to begin, or as soon as it's drawn if that's later. The next frame's end did, which is when it's shown
    still if all goes well, but a frame a few milliseconds late held up the picture before its own, long since drawn. And the
    RSP begins on a frame's scene once that's made, while the CPU makes the HUD's list, the mods' and DJUI's: it waits at the
    end of what there is of the list, a branch to itself, until the CPU has the rest there and takes the branch out. So the
    CPU's time and the RCP's for a frame have four vblanks together, and a mod's HUD that takes 15 ms once a second doesn't
    show. Pictures that were on the screen for other than two vblanks, three rounds of Flood of a host and two guests
    (`step.sh`): a host's 14.5% in v0.1.7, 9.3% now, a guest's 10.4% and 0.8%; what's left is mostly CO, whose pictures take
    the RDP 35 to 45 ms. The tour's 90 picture sums in Ares are the same.
  - The controllers' read (1.8 ms on their bus, which the game waited out) goes on during the network
    update; the EEPROM or the Rumble Pak takes the read first when it needs the bus.
  - The console's model and asset lookups remember what they found (`n64/src/models.c`,
    `smlua_model_utils.c`): some 3 ms of WDW's 28-29 of logic and drawing.
  - A new object's 1152 bytes of fields are zeroed without being read into the data cache first (the
    CPU's Create Dirty Exclusive, `n64_zero_new` in `n64/src/libc.c`; the frame's display lists
    likewise, `src/game/memory.c`): 0.3 ms a frame in WDW. On a console, whose cache it is, it ran in
    the run of what came after v0.0.1, above (no fault, the test's checks passing); what it gains there
    wasn't measured.
  - After v0.0.1, the code's order (`n64/hot_functions.ld`, which `n64/sm64.ld` places first in the
    code). The instruction cache holds 16 KB of the 380 KB a frame runs, each 32 bytes of code in the one
    place it shares with the code 16 KB before and after, so where the linker happens to put two
    functions decides whether they keep replacing each other. The 236 functions a frame runs most
    (126 KB) are now in the order that misses least: the code that three frames of each of the ten courses
    run was traced in Ares (its debug server, one player), the cache simulated over the traces, and the
    order searched against that. The same code with and without the list, one player, the ten courses'
    mean: logic 7.49 to 6.84 ms a frame, drawing 7.94 to 6.78 (WDW's 0.87 and 1.54 less), every picture
    sum the same. With three players it is the fps above: the same code without the list gave WDW 29.2,
    25.7, 28.4 (slowest 27.4, 22.5, 25.5) and RR 28.8, 29.7, 29.0 (26.5, 28.2, 27.2). By the simulation,
    an order searched with five of the courses gives some 85% of its gain in the other five. What it
    gives on a console wasn't measured by itself (Ares counts 48 cycles for every miss, a console takes
    what its memory takes): with the smaller ones below, it is the console's run above. libultra's code
    isn't in a section for each function and can't be listed. (Since Flood it's each function's place, not an order, and the
    variables' too: Speed of Flood's rounds, below.)
  - With it, smaller ones. They were measured before the order was fixed, when a change's own gain and
    where it happened to move the code couldn't be told apart (the first two together: logic 0.14 ms
    less, drawing 0.18, the ten courses' mean with one player); with the order, over the tour's every
    level with one player: logic 6.43 to 6.01 ms a frame, drawing 7.44 to 5.99.
    - A surface list's node holds what the searches turn most surfaces down by (a floor's or ceiling's
      bounds in x and z, a wall's lowest and highest y), in the cache line the node already is, where the
      surface's own were two more misses each (`struct SurfaceNode`, `src/engine/surface_load.h`). A wall
      is added to its list without each one before it being read, and a frame's new surfaces and nodes
      are zeroed as a new object is.
    - A shadow uses the floor that `create_shadow_below_xyz` found, where it searched for it again
      (`src/game/shadow.c`).
    - The scene's walk (`src/game/rendering_graph_node.c`): each kind of node's processor is a function
      of its own, as vanilla's (inlined, they gave every level of the walk a 288-byte stack frame and 17
      registers to save); `gSPLookAt` is issued once for a frame's lists, where each list appended and
      object held issued it, hundreds of times a frame; an object's `throwMatrix` is written only when
      set.
    - The built-in mods' hook calls end at the last mod that's on (`n64/tools/mod_hooks.py`), and each
      object starts a cache line (`gObjectPool`).
    - The players' models (fast64's: `actors/mario/model.inc.c`, the other four's and their caps') ended
      each material by loading a texture from address 0 into both halves of TMEM: on a console 2 KB
      twice, of the exception vectors and the game's first code. Left out on the console, the tiles
      still set.
    - Two registers for what's used most (December 2026, as Kaze Emanuar's engine has them): `gDisplayListHead`
      in `$fp`, which no other code uses (`-ffixed-fp`, `src/game/game_init.h`), and each file's own variables
      of 8 bytes or less in small data, reached from `$gp` in one instruction, not two (`-G 8
      -mno-extern-sdata`; `n64/sm64.ld`'s `_gp`, in every thread's context: `osCreateThread`, `entry.s`). Not
      other files' small variables: coopdx declares assets in other segments as small (an AnimationTable is 4
      bytes), which `$gp` can't reach. The tour's sums the same; drawing 0.55-0.74 ms a frame less, logic
      within the code order's noise (the same code without them, with the order and without). A change of the
      compiler's flags makes every object again (the build directory's `cflags.txt`): one made with other
      flags than the rest's breaks the game. Tried and left out: the object header's fields that only PC's
      interpolation reads moved after the ones drawing reads (13 data cache lines an object to 9), no gain.
      The order, searched on older code, then cost logic 0.22 ms a frame against no order at all; searched
      again on this code (the same thirty frames), the tour against the old order, every sum the same: logic
      0.34 ms a frame less on average (up to 1.5), drawing 0.53 less (up to 1.3; Bowser's stages 0.1-0.2 more).

  The ones after v0.0.1 give the same game by the tour's sums (`n64/src/autoplay.c`'s `state_sum`, one
  player, against v0.0.1's code with the same test code): every frame's (the random seed, the Marios, the
  camera) the same over 50,400 frames, and each 300 frames every object whole, 168 of 168 the same. Of
  the 168 pictures one differs, by 4 pixels: BOB's star behind the Chain Chomp's gate, far off. That is
  the models' load from address 0 gone. coopdx's star loads 32 rows of its texture into a tile that
  wraps over 64 (vanilla loads 64, the eyes' texture with it), so a few of its texels are what TMEM
  holds past them: the game's code before, which changed with the code's order, and now the texture
  loaded there last. The `coop` and `djui` tests pass with three consoles.

  A hang found on the way: the RDP's end can be handled before the RSP's, when a short frame's task ends
  as a vblank asks it to yield; marked finished then, the audio task waited a vblank and the sound
  thread wrote its next commands over the ones running (`src/game/main.c`).

  What was left in WDW's first seconds at v0.0.1 (a frame there was at the 33.3 ms limit, and one over it costs a
  vblank): no one thing over 0.3 ms. Logic: object updates (16%, cache misses on objects' fields),
  floor searches (7.5%; of 27,000 in 360 frames a quarter were shadows', which searched twice at the same
  place, `create_shadow_below_xyz` then `init_shadow`: since done, above), walls 4%, water levels 3%, the ownership test
  2.5%. Drawing: bones' matrices, `mtxf_mul` 8%, fixed-point copies 5%, display list memory 5%,
  animations 7%. Not done, as it would change the game: deciding each object's owner less often than
  every frame, or simulating the other Marios less (drawing distant ones less, which doesn't, is: a Mario's
  drawing, above). `-Os` was tried: 9% less code, logic a
  little faster and drawing slower, no gain.

- **Speed of Flood's rounds** (December 2026, `N64_AUTOPLAY_DO=flood`, Ares, average fps):

  | | At first | Now |
  |---|---|---|
  | Alone: BOB, AP, Casino, CO | 24.3, 22.1, 24.0, 10.0 | 29.9, 29.7, 29.9, 29.7 |
  | Alone: all 32 levels | | 29.8 or more (`n64sim`) |
  | Three players, the host and the guests: BOB | 13.2, 13.6 | 29.7, 29.9 |
  | AP | 11.0, 11.7 | 29.7, 29.7 |
  | WF; CO | | 29.9, 29.9; 29.8, 29.7 |
  | HMC; BitFS; CCM's slide, the three slowest | | 28.0, 28.6; 28.5, 29.2; 28.6, 29.3 |
  | All 32, the slowest console's | | 29.5, their mean; 29 or more in 27, the others these three, JRB 28.6 and TTC 28.9 (the seven above in Ares, the rest in `n64sim`) |
  | Five players: BOB; CO; HMC (`n64sim`) | | 25.0, 26.8; 25.5, 27.7; 23.5, 24.6 |

  And on a console (24 December 2026; the host's, its guests in the simulator: `n64/tools/console_test.sh`), whose RDP and link take their
  time too:

  | | At first | Now |
  |---|---|---|
  | Alone: BOB, WF, HMC, CO, AP | 29.8, 29.8, 28.7, 27.3, 24.0 | 29.8, 29.8, 29.8, 29.8, 29.7 |
  | Alone: all 32 levels | | 29.8, their mean; 29.6 or more in all but JRB, 28.1 |
  | Three players: BOB, WF, HMC, CO, AP | 25.4, 26.0, 22.9, 23.7, 20.8 | 29.7, 29.9, 27.9, 29.3, 29.2 |
  | Five players | | 26.2, 28.6, 24.0, 25.8, 25.9 |

  (Alone each run is the same, to 0.1 ms of a frame. With others it depends on what they do: the means of two runs, which differ by up to
  half a frame a second with three and by four with five. What one drawn Mario takes, or the network, compares two versions better.)

  What did that is drawing less, in ways that look the same, and fetching the computer's packets another way (the app, above):
  - No opaque surface, nor texture cut out by its alpha, reads the picture it's drawn over (`n64/include/PR/gbi_f3dex3.h`: `RM_AA_ZB_OPA_SURF`
    and its like without `IM_RD`, as Nintendo's own `RM_RA` ones): the RDP reads each pixel it tries, seen or not. 3-8 ms a frame.
    An edge inside a model is a little rougher; one against what's behind it the VI smooths as before.
  - The CPU's memory and the RDP's are one, and each waits for the other (`N64_AUTOPLAY_DO=costs` measures it): while a frame of BOB's is
    drawn, a load past the data cache takes the CPU 48 cycles, not 42, a line of code 60, not 52, a changed line written back 96 with
    what's loaded in its place, not 80, a write past the cache 31, not 20 (8 bytes take what 4 do); and that frame takes the RSP and the
    RDP 21 ms with the CPU idle, 28-38 with it doing nothing but those. In the RDP's own megabyte, its depths', a load takes 54. So
    what's mostly written as it was, an object's flags or where it's drawn, is written only if it isn't (`include/macros.h`'s
    `SET_CHANGED`): two lines in five that the data cache wrote back, 3,400 a frame in HMC, had what was there before. 0.4-1.1 fps
    with three players.
  - What's hidden isn't drawn (`n64/src/hidden.c`): CO had 2,800 of its 3,400 triangles behind others. The RDP copies every 8th pixel of a
    frame's depths, and two frames on the CPU leaves out the pieces of a pack's level (the app's `Pieces`) whose boxes were behind all of
    them, by the command that begins a piece's list; what a turn of the camera brings in is drawn. 5-15 ms of the heaviest seconds,
    for some 0.4 ms of the CPU's. A frame with them left out has the same picture (5 of CO's 76,800 pixels in Ares).
  - Nor are the big triangles of a piece that's seen, if they're behind what was: a command, one or two of them, at a time. The console
    finds those of 500 units or more as a level is first drawn (CO 2,082 of 4,996 commands, AP 1,417 of 1,810; 16 bytes each), looks at
    those that face the camera, a piece's every 8th frame and half of them each time, and makes the hidden ones that would take the RDP
    25 us or more a command that does nothing. AP has 10 to 40 out at once, for 2 to 6 ms of the RDP's in its heaviest seconds, CO as many
    in its first four. Alone on a console, frame for frame the same: the RDP 0.9 ms less a frame in CO, 1.2 in AP, 0.8 in CS.
  - What that takes: the farthest depth of each block of 4 by 4 of those copied is found first, 0.2 ms, and most boxes are told by those
    alone, however big; the sky's sides and the flood's are too, which took as long before. One that's hidden is looked at every other
    frame unless the camera's quick. With all of it the CPU has 0.2 ms less to do than before in CO and AP.
    Two frames late, as it is, what the camera's way uncovers was at most 18 pixels of a frame's 76,800, in 20 moments of rounds as they
    were played, with the camera turning up to 88 pixels in two frames; and 15 of those were the pieces'.
  - A mod's sea, Flood's flood, lies under most of a level: it's drawn where it was in front of anything, by the same depths, and not at all
    where it's nowhere (`n64_hidden_sea`). 2-4 ms a frame, in every level.
  - The sky was drawn over all of the screen, and then the level over most of that: 1.5 ms. It's drawn where nothing was, by the same
    depths, most often nowhere.
  - The depths are in a megabyte of RAM that the CPU has little of (`n64/regions.h`'s `REGION_ZBUFFER`): 0.3-0.8 ms.
  - DJUI's texts are rectangles, a glyph each, as mods' (`n64/src/djui_gfx.c`'s pen), in the same pixels: a popup's took 5 ms of a frame, and
    a round begins with one for each player, 6 seconds long. 2 ms now.
  - And a line of a text that stays as it is, is one rectangle (31 December 2026, `n64/src/djui_gfx.c`'s `lines_draw`): as its list is made to be
    kept, its letters are put beside each other in a texture of the line's own. The RDP takes as long for a row of 8 pixels as for one of a
    hundred, so the letters of a popup, 40 with its shadow's, took it what 40 lines would. Three rounds of Flood with three players, the same
    game in both builds: 134 rectangles of text a frame, 35 now, and by `rdpsim.c`'s costs 1.3 ms of the RDP's, 0.45 now; with two popups up 2.2-2.5
    ms, 0.4 now. (Those costs are right for the HUD: without it a console's RDP took 1.1-1.7 ms less in AP, CO and HMC, `N64_RDP_TRY`, by them
    1.5; but no less in BOB.) The pixels are the same: in Ares (1 January 2027), v0.2.0's pictures
    and these in the same frames, in 23 pages of every font, size and color, in the menus, in Flood's rounds and menus, and with GeoGuessr and Usamune on, but for the
    noise that the RDP puts in what's see-through, another with whatever was drawn before it, two of a color's 31 steps at most. What
    isn't the same is which pixels around the letters the RDP takes for covered (a line's rectangle has its spaces, not its empty rows), by which the
    video output smooths the edges of what's behind them: nothing to see in those mods, and in a page of twelve lines of text straight
    over the scenery 2% of its pixels at the very most. A console is still to show it. What's another in each frame, as a clock, is still a letter at a time: to put a line together takes the CPU
    twice what its letters' rectangles do. So is what's too big for a list with its lines' textures, as more than 20 letters each in a color of
    its own are: kept, but a letter at a time. With the heap's lists (below), nine rounds at a console's pace in `n64sim`, hosting two: 29.0 frames
    a second to 29.3, the slowest second 26.7 to 27.4.
  Not done: a better order, near before far, would save the RDP 1-4 ms of the pixels it draws twice (`rdpsim.c`); 8 lines at the top and
  the bottom left black, as vanilla has them, 1 ms, but they're seen. What's left of a frame with three is the CPU's, 20-28% more of
  it than in Ares where the RDP is busy.

  Every mode's, all but Flood's on 22 December, before most of what's below, the slowest console's average in each of five levels, their mean (and
  the slowest level's), Hide & Seek's in rounds as they're played (`N64_AUTOPLAY_DO=fps`, `N64_AUTOPLAY_MOD`: BOB, JRB, DDD, WDW, RR; Flood's BOB, WF, HMC, CO, AP):

  | | 1 player | 3 players | 5 players |
  |---|---|---|---|
  | The courses | 29.9 | 29.9 | 29.4 (WDW 27.9) |
  | HORSE | | 29.9 | 29.9 |
  | Hide & Seek | | 29.9 | 29.3 (DDD 28.4) |
  | Flood | 29.9 | 29.4 (HMC 28.0) | 25.1 (HMC 23.5) |

  And vanilla's ten slowest courses with three: 29.9 on each console, no second under 29.7. Other mods' frames
  are shorter too (the host's work a frame, BOB, WDW and JRB with three): HORSE's 23.9 ms, 20.0 now, Hide & Seek's 28.8, 23.5
  now; alone in BOB, coopdx's Lua mods Arena 35.1, 25.8 now, and Hide & Seek 26.1, 20.6 now.
  Some 70% of a frame is spent waiting for memory, and what's left is spread over 1,500 functions, none of them much. What
  did it, all giving the same game (the tour's sums, every frame's, against the code before):
  - Each function's and variable's place in the caches (`n64/code_places.txt`, `n64/data_places.txt`), 1,400 and 1,000 of
    them, those frames run and read, both one player's courses and Flood's rounds with several: 7.6 ms a frame of BOB's alone
    (26.6 fps without them).
    The build links the game twice (`n64/Makefile`): the first link says how big each function and variable is, from which
    `n64/tools/icache/order.py` writes the linker's lists that put each at its place in the cache, what has none between them;
    a function that grows so moves only what's between. The least used give up their places where the gaps they'd leave come to
    more than 16 KB.
  - What frames don't run of a function, out of the way of what they do (`n64/tools/icache/cold.py`): 1,000 of the game's have
    some, 190 KB of them, an object's other states or what fails, which had been in the lines of what's run. As a file is
    compiled the assembler's is taken apart, each function that `n64/cold_code.txt` names in two sections; `order.py` has the
    second within a branch's reach of the first, a turn of the cache of them at a time. It's what frames ran that says which,
    from builds with `N64_WHOLE=1`; a function that has changed since is left whole, and what one does is the same however that
    file is (`cold.py check`, and the tour's sums).
  - An object's fields in the order of what's read together (`include/types.h`, `include/object_fields.h`), Lua's tables'
    too (`n64/lua/lobject.h`), and a sound's channel's and layer's (`src/audio/internal.h`).
  - Lua: its functions' typed forms, its globals remembered, functions that only draw not run, a frame's garbage let be (Mods'
    Lua, above); what a mod shares read with no call, and set to what it is already with none either (`n64/lua/lvm.c`'s
    `synctable`, `syncsame`).
  - A mod's HUD's elements kept as lists (above).
  - The heap's free blocks in a list for each power of two (`n64/src/libc.c`): one list of them all had 50 to 75 in a round of Flood, and as
    hardly any is just as big as what's asked for, nearly each malloc went past every one. 0.05 to 0.16 ms of a host's frame with three players,
    0.15 to 0.26 with five.
  - An object's surfaces, which are made anew each frame, in one function that does what four did (`load_dynamic_surface`,
    `src/engine/surface_load.c`): 23 us each to 12. And as they go each frame, Lua's objects are only looked through for what
    Lua may have had (`n64/src/lua_fields.c`'s `n64_lua_object_may`): 6 us each. A big object's (32 or more: Dorrie's 152 from
    wherever Mario is in HMC, 3 ms) are left till something looks at a cell they may be in, and then are as they'd have been:
    their places in the pool kept for them, the object's matrix too, and those left before them, or put in those cells after
    them, in the same order (`leave_for_later`, `n64_surfaces_look`).
  - Floors, ceilings and walls (`src/engine/surface_collision.c`). Flood turns coopdx's `fixCollisionBugs` on, with which a
    search looks through all of a cell's list for the highest floor, not for the first. So a list's node says how high anything
    from it on goes (`reach`), and the search ends once that's lower than what it has. It also has its box in the cell, a wall's
    too, in 4 bytes, and a pack's level's lists are turned down by it as vanilla's are; its tests there are in floats, which
    a sliver may pass outside its box by their rounding, so one that could has all of the cell (`box_holds`, `wall_box_holds`).
    And a level's own floor under a point is kept, 128 of them, as half of those looked for had just been (`level_floor`):
    forgotten when a surface comes, goes or is written to, by Lua too (`gN64FloorsChanged`).
  - What only the RCP reads, written past the data cache: a frame's commands and matrices and the sound's commands, 40 KB a
    frame where the cache has 8, put out what the game had there, and each 16 bytes were read in and written back (`N64_PAST_CACHE`,
    `src/game/memory.h`). 2 to 3 ms a frame. What reads one back (a HUD's part kept as a list, `reach_shift`) has it from the
    memory (`n64_read_back`); `n64sim boot` says when something reads, or writes back, a line older than its memory (`CACHE:`).
  - The players' hitboxes against every object's from a list of what most of them need for it, 16 bytes each, made as the
    collisions of the last frame are cleared (`src/game/object_collision.c`).
  - The network, whose work for a host grows with each player that all the others' packets go to. One that must arrive is kept once for
    all it was sent to, and each player has a list of those it hasn't acknowledged, the oldest first, looked at only once one of them may be
    due again (`n64/src/reliable.c`): coopdx keeps a copy for each player, all in one list, gone through for every packet of
    acknowledgements and in every frame. The answers to what came go together (`network_send_acks`). A packet is read from the link into
    the one it's received as, passed on to the others as it is, and written once for the link, where there were five copies (`ns_update` and
    `n64_net_send_many`, `n64/src/net.c`; `packet_send_on`); its hash is taken by whole words; and of a player's Mario as he was, what's asked
    for is read, not a packet's 495 bytes. A host's network in BOB (traced frames): 5.0 ms with five players, 3.5 now; with three 3.1 and 2.3.
    On a console, a round's own scripts in it: 7.9 ms with five, 7.1 now with a few more packets; with three 6.3 and 5.7. And 39 KB more of
    a host of five's heap is left at its fullest. Where the guests' players are, its app passes on itself since 1 January 2027: 0.13 ms less with three, 0.28 with five.
  - A body's limbs, one part under the other, in one loop (`geo_process_animated_part`), a part that's turned about one axis, as elbows and
    knees are, 7 of a Mario's 20, by a short way (`turned_part`); a matrix made fixed point only once something's drawn with it, as a third of
    them have nothing (`fixed_matrix`); a Mario's colors made once for his three layers. With five players in BOB 4.2 ms of a host's frame,
    2.7 now, with three 2.8 and 2.0 (traced); on a console a drawn Mario, his shadow and all, 1.27 ms and 1.17, and alone 0.4 ms less to do
    in a frame, the mean of Flood's 32 levels, 0.9 at most.
  - The nops that guard against a fault of the first consoles' CPUs, a multiplication wrong right after a floating-point one, only where
    one is (`n64/tools/icache/cold.py`): the compiler has one after each, 3,500 of 4,500 of them before something else, 10,000 in a frame. 0.1 ms.
  - The network's packets not zeroed whole nor kept whole (`PACKET_NEW`, `src/pc/network/packets/packet.h`), the sound
    player's channels looked at as far as there have been any (`src/audio/internal.h`), a shadow's corners' floor the one its
    middle has if it's under them (`src/game/shadow.c`; its height the same).
  To place them again, once the code has changed a lot: `n64/tools/icache/trace.sh` runs a ROM in Ares, takes its RAM and
  registers as some frames begin (`snap.py`) and runs a few frames from there in `n64sim.c`, the console's CPU with its caches
  and times as Ares v148 has them, whose rounds of Flood come out within 1 fps of Ares's: a load or store that's in the cache is
  a cycle more, an addition of floats 5 cycles, and a line of code that a branch goes to the middle of isn't waited for. A
  console's own are others (`COSTS=console` has what's known of them); `N64_AUTOPLAY_DO=costs` measures each kind of
  instruction wherever it's run (`n64/src/costs.c`). `rep.py` says where the frames' time goes, function by
  function, and `place.py`, `dplace.py` and `paged.py` make the three lists (`n64/lua_paged_functions.ld` the last) from as many
  such frames as they're given; `cold.py learn` its own first, from builds with `N64_WHOLE=1`.
  `n64sim boot ROM` runs one from its start, with no window, picture or sound, as fast as it goes or at a console's speed, and
  answers what the tests' tools ask of Ares's debug server: `ARES_RUN=n64/tools/icache/boot.sh` in front of `trace.sh`,
  `link_test.sh` or the others has it in Ares's place, linked consoles too. What looks at pictures or listens needs Ares.
  Its save's empty, unless `SAVE=FILE` keeps it in a file, for a second run to find.
  Each frame's display list is walked as the RSP does it, and what can't be right in one, which hangs a console, is a `FAULT` in its log
  (`lists_check`); in Ares it hangs, as the RSP's own program runs there.
  With `RDP=1` each frame's list is drawn by `rdpsim.c`, whose estimate of a console's RDP is how long its task takes, and which gives
  `hidden.c` the depths it asks for: what's hidden is left out as on a console, which it isn't in Ares, whose RDP takes no time.
  With `COSTS=console` too a round's frames are a console's to within a millisecond or two. The places are learned with it.
  `step.sh` runs a game with several consoles so, all in step (`STEP`): it's the same each time, to the last line of the logs, half a
  minute for a round's four levels. With `QUICK=64` it's the same for any two builds that do the same in each frame, whatever they take
  for it, so what they take can be compared to a hundredth of a millisecond; `PROFILE` has where the host's time goes in all of it,
  function by function, `rep.py OLD NEW` why one build takes more than another, and `TRACE` frames from all of it for the placing tools.
  What's the best place for a variable depends on what else is in the cache, and much of that is another in the next game (the heap's, the
  objects') or in the next build (a variable with no place): `place.py` and `dplace.py` have those somewhere else by chance in each stretch
  of a trace, and give a place to all that's used much, however big. Learned from things as they lay, the places were the frames traced's: 5%
  fewer misses in those, 2% more in the next build.
  Made again on 1 January 2027, as 97 of the functions that are in two parts had changed since and were whole: the code's places and what's apart
  of it, for 0.2 ms less of a frame of Flood's with one player, three or five, as much as before in vanilla's courses, and 0.1 more of Hide & Seek's 18. Not the variables'
  places, which stay those of 27 December 2026: made again they had 3% fewer misses by the model, and a frame of Hide & Seek took 0.3 ms more. So a list
  is taken only once each kind of game has been timed with it. Two builds with the same lists are still up to 0.2 ms apart, by where what has no place lies.
- **What each version takes** (27 December 2026): a host of three, in rounds of Flood in BOB, WF, HMC and CO, the same game but for what the
  versions do (`step.sh`, `QUICK=64`, a console's costs), ms of its work a frame:

  | v0.1.1 | v0.1.4 | v0.1.5 | v0.1.6 | v0.1.7 | v0.1.8 |
  |---|---|---|---|---|---|
  | 29.5 | 29.4 | 29.7 | 31.2 | 31.5 | 30.1 |

  On 1 January 2027, in the same way but with that day's simulator and app's pack: v0.1.8 29.3, v0.2.0 29.4, 0.2.1 29.0 (0.1 of it by what its app passes on itself).

  On a console a host lost some 1.5 fps in HMC and CO from v0.1.1 to v0.1.6, a little with each, which went unseen as each was compared with the
  one before, by averages of games that differ by as much. What v0.1.6 has more isn't slower code: its players don't fall behind as levels load,
  so half a Mario more is on the screen, and more in the HUD. The rest was the caches, code and variables that each version's had moved. So a
  version is compared with the best there's been, in the same game, before it's released.
  And an average hides what's seen: a frame that's late shows the one before for three of the screen's sixtieths, not two. On a console the test's
  rounds had one each second in BOB, Flood's scoreboard made anew (10 ms, `draws.c`), and in HMC and CO as many as one in five, where the RSP and the RDP take 34
  to 43 ms. So the pictures have a schedule of their own now (above).
  Not done: under 30 fps the game runs slower, as vanilla does. Drawing every second frame when it's behind would keep its
  speed (three players: some 28 of the game's frames a second, 14 pictures).

## Later

Noted in December 2026, to come back to after milestone 3.

Next to coopdx on PC:
- No way for a player to leave a game from the console: the pause panel has Player, Settings, Mods and
  Resume, and the host's Return to Menu, which takes the room with it (`n64/src/djui_panels.c`); the
  computer's app joins and leaves, and names the player.
- The host's settings are coopdx's but its Lua mods' dev mode, in the pause menu's Settings panel.
- coopdx's five palette presets only (no saved ones); a player says something to the others from the computer's app
  only (no keyboard); the Rumble Pak untested.
- Not coming: DynOS's model packs, Discord, coopnet.

Small:
- Memory: coopdx's 16 KB table of removed sync IDs (`packet_area.c`), which the console's objects would
  fit in 1 KB; the audio's 151 sequence channels (coopdx's; vanilla's 48 for its three sequence players),
  some 31 KB.
