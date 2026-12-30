# The console build of sm64coopdx (n64/PORT.md): coopdx's game code on the decomp's N64 platform.
# Run from the repository root, with baserom.us.z64 (Super Mario 64 (USA)) there:
#   docker run --rm -v "$PWD":/src sm64coopdx-n64:latest make -f n64/Makefile -j8
# Based on the decomp's Makefile (n64/Makefile.decomp, n64decomp/sm64 9921382).

include util.mk

default: all

#==============================================================================#
# Options                                                                      #
#==============================================================================#

VERSION  := us
GRUCODE  := f3d_old # Fast3D, the only microcode the decomp has
TARGET   := sm64coopdx.$(VERSION)
N64      := n64
BASEROM  := baserom.$(VERSION).z64

DEFINES := VERSION_US=1 NON_MATCHING=1 AVOID_UB=1 _FINALROM=1 USE_EXT_RAM=1
# N64_F3DEX3=1: the F3DEX3 microcode (n64/rsp/f3dex3, github.com/HackerN64/F3DEX3) instead of Fast3D.
ifeq ($(N64_F3DEX3),1)
  DEFINES += N64_F3DEX3=1 F3DEX_GBI_2=1
else
  DEFINES += F3D_OLD=1
endif

# N64_CHARACTERS=n64/characters/PACK.json N64_CHARACTER_PACK=DIR: a Character Select pack's characters made a pack
# file and put after the ROM, from the pack's directory (its actors/*.bin, and its voices, which
# n64/tools/characters.py voices decodes on the computer first; Characters, below).
# N64_PACK_MODS="faster_swimming ...": those built-in mods (n64/src/mods/NAME.c) left out of the game, for a pack's
# (each one's code made a block by the app's convert-mod from build/.../pack_mods/NAME.o) to have instead.
# Sound, the RSP audio task (src/audio/external.c); N64_AUDIO=0 for none.
N64_AUDIO ?= 1
ifeq ($(N64_AUDIO),1)
  DEFINES += N64_AUDIO=1
endif
# N64_AUTOPLAY=1: controller 1 plays a script (n64/src/autoplay.c), for testing in an emulator. For a test
# of a few levels, N64_AUTOPLAY_LEVELS="17 30" visits only those, from the boot (no intro or door tour), and
# N64_AUTOPLAY_DO=metal|star_exit|credits does that 300 frames into each (credits: the credits' scenes, from their first; star: King Bob-omb's, in BOB; klepto: hit Klepto, in SSL; coins: coin formations' coins, in BOB; goomba: a goomba's moves and death on two linked consoles, in BOB, n64/tools/link_test.sh; djui: the menus, player list, nametags and popups, likewise; fps: the frame rate in each course's heaviest views, likewise, checked by n64/tools/fps_check.py; coop: coins and a star shared, in BOB, likewise, checked by n64/tools/checks.py; leave: players leaving, likewise; vanish: going offline instead, likewise; kick: the host kicking one, likewise; menus: the host's Return to Menu, then R in the menus, likewise; horse: HORSE's word and timer stop, its game's start and save, likewise; horsegame: a game of HORSE, likewise; horseroutes: a Bowser course's route, a 100 coins' star's second, a star's DATA and retry, and a watcher following its runner to another area, likewise (two consoles); horselate: a player joining a HORSE game under way, to watch it, likewise (RELAY_LATE=join2=70); hideseek: a round of Hide & Seek, started from its panel, likewise (three consoles); bubble: coopdx's bubble in RR, likewise; characters: every character in turn, loaded into the character pool, standing, running and metal, one console, in BOB (9); packs: the packs a computer delivers had and no longer, one console, in BOB (9), its ROM made by n64/tools/characters.py deliver; moves: a character's own moves, its mod's, with each button in the log, one console, in BOB (9), with N64_AUTOPLAY_CHARACTER=5 (append ROM CHARACTER.pack _moves.pack OUT, the app's convert's of any Character Select mod); movestest: the same checked with a mod of our own, and the menus' switches for them, likewise (append ROM "Test Hopper.pack" "Test Plain.pack" _moves.pack OUT, its convert's of n64/tools/lua_tests/moves); moveslink: such characters of two mods on linked consoles, in BOB, checked by n64/tools/checks.py (append ROM "Test Hopper.pack" "Test Plain.pack" "Test Dropper.pack" and both mods' _moves.pack, n64/tools/lua_tests/moves's and moves2's); luapacks: Lua mods in packs a computer delivers, each where the one before was, likewise (deliver ROM textures.pack -- sounds.pack OUT, the app's convert-lua's of n64/tools/lua_tests); world: a ROM hack played through, coopdx's Super Mario 74 (append ROM _game.pack OUT, the app's convert's of mods/sm74), one console, in the castle grounds (16); worldlink: the same with others, on three linked consoles, checked by n64/tools/checks.py; modspanel: the pause menu's Mods panel, where a mod that can't be on beside one that is is greyed, likewise (append ROM textures.pack OUT); modmenu: a Lua mod's own menu, from the pause menu's Mods and its Mod Menu, its entries and commands pressed in it, likewise, or linked (append ROM menu.pack OUT); modstorage: packs' mods' storage in the save, mods coming as they do from packs, one console, in BOB (9), its save blank; paging: code paged in from the cartridge through the TLB as it's run, one console, in BOB (9); costs: what the CPU takes for each kind of instruction, in the log, one console, in BOB (9); lua: Lua programs compiled by the app, a pack's (its test programs_for_the_console, LUA_TEST_OUT=build/lua_test; the pack put after the ROM by n64/tools/characters.py append), run by the console's Lua, one console, in BOB (9); flood: Flood Expanded's rounds, a pack's put after the ROM, alone or linked, in the levels its gLevels numbers, their frame rates checked by n64/tools/fps_check.py; lobby: the title screen and file select, which only this boots into, one console, checked by n64/tools/checks.py); N64_AUTOPLAY_CHARACTER=1 plays as Luigi (2 Toad,
# 3 Waluigi, 4 Wario). N64_AUTOPLAY_STALL=1 stops the game's thread 2.5 seconds every 180 frames from frame 1000, a
# long level load for the link (a SummerCart64 drops what the console doesn't read within a second).
# N64_AUTOPLAY_PLAYERS=3: the linked tests' host starts once three players are in (by default two; 1 alone; the fps
# test's is then one console by itself, with no link). N64_AUTOPLAY_AREA=2: the tests go to that area of each level.
# N64_AUTOPLAY_FRAMES=90: the fps test's, in each level (360 by default).
# N64_AUTOPLAY_MODON=300 (with N64_AUTOPLAY_LEVELS): the ROM's packs' first Lua mod is switched on, that many frames before the first level;
# in a linked test, before anyone joins.
# N64_AUTOPLAY_MOD=hideseek|horse: the fps test with that mod's game on, which takes everyone to each course: a
# Hide & Seek round on its stage, the hiders running off and the seekers after them, or a HORSE run of its first star, the
# host running and the others watching.
# N64_AUTOPLAY_HORSE_STALE=1 (with N64_AUTOPLAY_MOD=horse): the second player's console has the first course's
# run back at its ready once, as a value of the host's coming out of order would have it.
ifeq ($(N64_AUTOPLAY),1)
  DEFINES += N64_AUTOPLAY=1
  comma := ,
  empty :=
  space := $(empty) $(empty)
  AUTOPLAY_CFLAGS := $(if $(N64_AUTOPLAY_LEVELS),-DN64_AUTOPLAY_LEVELS=$(subst $(space),$(comma),$(strip $(N64_AUTOPLAY_LEVELS)))) \
                     $(if $(N64_AUTOPLAY_DO),-DN64_AUTOPLAY_DO_$(N64_AUTOPLAY_DO)=1) \
                     $(if $(N64_AUTOPLAY_CHARACTER),-DN64_AUTOPLAY_CHARACTER=$(N64_AUTOPLAY_CHARACTER)) \
                     $(if $(N64_AUTOPLAY_STALL),-DN64_AUTOPLAY_STALL=1) \
                     $(if $(N64_AUTOPLAY_STILL),-DN64_AUTOPLAY_STILL=$(N64_AUTOPLAY_STILL)) \
                     $(if $(N64_AUTOPLAY_AREA),-DN64_AUTOPLAY_AREA=$(N64_AUTOPLAY_AREA)) \
                     $(if $(N64_AUTOPLAY_MODON),-DN64_AUTOPLAY_MODON=$(N64_AUTOPLAY_MODON)) \
                     $(if $(N64_AUTOPLAY_FRAMES),-DN64_AUTOPLAY_FRAMES=$(N64_AUTOPLAY_FRAMES)) \
                     $(if $(N64_AUTOPLAY_PLAYERS),-DN64_AUTOPLAY_PLAYERS=$(N64_AUTOPLAY_PLAYERS)) \
                     $(if $(N64_AUTOPLAY_MOD),-DN64_AUTOPLAY_MOD_$(N64_AUTOPLAY_MOD)=1) \
                     $(if $(N64_AUTOPLAY_HORSE_STALE),-DN64_AUTOPLAY_HORSE_STALE=1) \
                     $(if $(N64_AUTOPLAY_BODY_AGAIN),-DN64_AUTOPLAY_BODY_AGAIN=$(N64_AUTOPLAY_BODY_AGAIN))
endif
# N64_PROFILE=1: where the CPU is, sampled 1000 times a second, in the log (n64/src/profile.c,
# n64/tools/profile.py).
ifeq ($(N64_PROFILE),1)
  DEFINES += N64_PROFILE=1
endif
# N64_PAGES=1: the pages paged in that each frame uses, in the log (n64/src/paging.c, n64/tools/pages.py).
ifeq ($(N64_PAGES),1)
  DEFINES += N64_PAGES=1
endif
# N64_BOUNDS=1: each index looked at as it's used, and one past its array's end in the log, once for each place (GCC's -fsanitize=bounds,
# n64/src/report.c). Slower and bigger, and else the same game. What it found first: a word past gN64CellsUsed's end, written since v0.1.0.
ifeq ($(N64_BOUNDS),1)
  DEFINES += N64_BOUNDS=1
endif
# N64_DLCOUNT=1: what each frame's display list gives the RSP, in the log (n64/src/dlcount.c).
ifeq ($(N64_DLCOUNT),1)
  DEFINES += N64_DLCOUNT=1
endif
# N64_RDP_TRY=1 (with N64_AUTOPLAY_DO=flood, on a console): what the RDP takes for each part of a picture (n64/src/rdp_try.c).
# N64_RDP_TRY=3: the N64_AUTOPLAY_STILLth frame of the level's measuring (150) stays on the screen, to compare pictures of two builds.
ifneq ($(N64_RDP_TRY),)
  DEFINES += N64_RDP_TRY=$(N64_RDP_TRY)
endif
# N64_NETLOG=1: coopdx's log, the network's every step, in the console's (n64/override/pc/debuglog.h).
ifeq ($(N64_NETLOG),1)
  DEFINES += N64_NETLOG=1
endif
# LINK=sc64: the link to the computer is the SummerCart64's USB (n64/src/link_sc64.c), not Ares's mailbox
# (n64/src/link_ares.c, the default; n64/tools/link_test.sh).
LINK ?= ares
ifeq ($(LINK),ares)
  LINK_OUT := sc64
else ifeq ($(LINK),sc64)
  LINK_OUT := ares
else
  $(error LINK must be ares or sc64)
endif

#==============================================================================#
# Tools                                                                        #
#==============================================================================#

TOOLS_DIR := $(N64)/tools
PYTHON    := python3

ifeq ($(filter clean print-%,$(MAKECMDGOALS)),)
  DUMMY != $(MAKE) -s -C $(TOOLS_DIR) all-except-recomp >&2 || echo FAIL
  ifeq ($(DUMMY),FAIL)
    $(error Failed to build tools)
  endif
  DUMMY != $(MAKE) -s -C $(TOOLS_DIR)/sm64tools >&2 || echo FAIL
  ifeq ($(DUMMY),FAIL)
    $(error Failed to build sm64tools)
  endif
endif

CROSS   := mips-linux-gnu-
AS      := $(CROSS)as
CC      := $(CROSS)gcc
LD      := $(CROSS)ld
AR      := $(CROSS)ar
OBJCOPY := $(CROSS)objcopy
CPP     := $(CROSS)cpp

MIO0TOOL       := $(TOOLS_DIR)/sm64tools/mio0
N64CKSUM       := $(TOOLS_DIR)/sm64tools/n64cksum
N64GRAPHICS    := $(TOOLS_DIR)/sm64tools/n64graphics
N64GRAPHICS_CI := $(TOOLS_DIR)/sm64tools/n64graphics_ci
TEXTCONV       := $(TOOLS_DIR)/textconv
RSPASM         := $(TOOLS_DIR)/armips
F3DEX3_RSPASM  := $(TOOLS_DIR)/armips-f3dex3
ROM_ASSETS     := $(PYTHON) $(TOOLS_DIR)/rom_assets.py

#==============================================================================#
# Sources                                                                      #
#==============================================================================#

# Builds with options have their own directory: make doesn't rebuild objects when flags change.
OPTIONS := $(if $(filter 0,$(N64_AUDIO)),-mute)$(if $(filter 1,$(N64_AUTOPLAY)),-autoplay)$(if $(filter 1,$(N64_PROFILE)),-profile)$(if $(filter 1,$(N64_PAGES)),-pages)$(if $(filter 1,$(N64_BOUNDS)),-bounds)$(if $(filter 1,$(N64_F3DEX3)),-f3dex3)$(if $(filter 1,$(N64_DLCOUNT)),-dlcount)$(if $(N64_RDP_TRY),-rdptry$(filter-out 1,$(N64_RDP_TRY)))$(if $(filter 1,$(N64_NETLOG)),-netlog)$(if $(filter 1,$(N64_WHOLE)),-whole)$(if $(filter sc64,$(LINK)),-sc64)
BUILD_DIR := build/n64$(OPTIONS)
ROM       := $(BUILD_DIR)/$(TARGET).z64
ELF       := $(BUILD_DIR)/$(TARGET).elf
LD_SCRIPT := $(N64)/sm64.ld
MIO0_DIR  := $(BUILD_DIR)/bin
ACTOR_DIR := actors
LEVEL_DIRS := $(patsubst levels/%,%,$(dir $(wildcard levels/*/header.h)))

# coopdx's game code and data, without its PC platform (src/pc), and the console platform (n64/).
SRC_DIRS := src/engine src/game src/audio src/menu src/buffers actors levels bin assets \
            $(N64)/src $(N64)/src/mods $(N64)/asm $(N64)/lib $(N64)/lua
BIN_DIRS := bin
ULTRA_SRC_DIRS := $(N64)/lib/src $(N64)/lib/src/math $(N64)/lib/asm $(N64)/lib/data
GODDARD_SRC_DIRS := src/goddard src/goddard/dynlists

include Makefile.split

# Not in the console build: coopdx's PC menus' font. Its extra HUD textures (custom_textures) go into
# segment 2 with the HUD's (below). Nor coopdx's characters' group (zcustom0): each character is a block of its
# own (Characters, below).
SEGMENTS := $(filter-out custom_font custom_textures,$(SEGMENTS))
ACTOR_GROUPS := $(filter-out zcustom0,$(ACTOR_GROUPS))
SEG_FILES := $(SEGMENTS:%=$(BUILD_DIR)/bin/%.elf) $(ACTOR_GROUPS:%=$(BUILD_DIR)/actors/%.elf) \
             $(LEVEL_FILES:%=$(BUILD_DIR)/levels/%.elf) $(BUILD_DIR)/bin/vanilla_objects.elf
MIO0_FILES := $(SEGMENTS:%=$(BUILD_DIR)/bin/%.mio0) $(ACTOR_GROUPS:%=$(BUILD_DIR)/actors/%.mio0) \
              $(LEVEL_FILES:%=$(BUILD_DIR)/levels/%.mio0) $(BUILD_DIR)/bin/vanilla_objects.mio0
MIO0_OBJ_FILES := $(MIO0_FILES:.mio0=.mio0.o)

# Each asset segment is linked at its RAM region (n64/regions.h), by its segment number. coopdx's error model
# (custom0) gets its own, which it shares with nothing.
$(foreach d,$(shell sed -nE 's/^#define (REGION_[0-9A-F]+) +(0x[0-9A-F]+).*/\1:=\2/p' $(N64)/regions.h),$(eval $(d)))
REGION = $(REGION_$(patsubst 0x%000000,%,$(SEGMENT_ADDRESS)))
$(BUILD_DIR)/actors/custom0.elf: SEGMENT_ADDRESS := 0x1A000000

LEVEL_C_FILES   := $(wildcard levels/*/leveldata.c) $(wildcard levels/*/script.c) $(wildcard levels/*/geo.c)
# The parts of coopdx's PC platform the game needs on the console too: the players and their network
# (its packets but for mods and Lua: n64/src/stubs.c, and those that must arrive: n64/src/reliable.c), its chat's
# commands, synced objects, dialog text, and the model and object lookups its behaviors use.
# coopdx's menus and HUD text (DJUI), but its top level and its drawing, the console's (n64/src/djui_n64.c,
# n64/src/djui_gfx.c), and nametags.
DJUI_C_FILES    := $(addprefix src/pc/djui/djui_,base.c root.c rect.c text.c font.c unicode.c popup.c hud_utils.c \
                     language.c interactable.c cursor.c image.c flow_layout.c button.c checkbox.c selectionbox.c \
                     slider.c three_panel.c theme.c paginated.c panel.c panel_menu.c \
                     panel_playerlist.c chat_message.c) src/pc/nametags.c
NETWORK_PACKETS := $(filter-out $(addprefix src/pc/network/packets/packet_,mod_list.c download.c lua_custom.c \
                     lua_sync_table.c command_mod.c custom.c reliable.c), \
                     $(wildcard src/pc/network/packets/*.c))
# coopdx's Lua (its runtime is n64/lua's, its constants n64/tools/lua_globals.py's), its code paged (n64/sm64.ld)
LUA_C_FILES     := $(addprefix src/pc/lua/smlua,.c _require.c _utils.c _functions.c _functions_autogen.c _cobject.c \
                     _sync_table.c _hooks.c) $(BUILD_DIR)/n64gen/smlua_cobject_autogen.c $(BUILD_DIR)/n64gen/lua_natives.c \
                   src/pc/lua/utils/smlua_anim_utils.c src/pc/lua/utils/smlua_deprecated.c \
                   $(addprefix src/pc/network/packets/packet_lua_,custom.c sync_table.c)
PC_C_FILES      := src/pc/network/network.c src/pc/network/network_player.c src/pc/network/network_utils.c \
                   src/pc/network/version.c src/pc/network/sync_object.c src/pc/chat_commands.c $(NETWORK_PACKETS) \
                   $(DJUI_C_FILES) src/pc/dialog_table.c src/pc/lua/utils/smlua_model_utils.c src/pc/lua/utils/smlua_obj_utils.c \
                   $(LUA_C_FILES) src/pc/mods/mods_utils.c $(addprefix src/pc/lua/utils/smlua_,level_utils.c misc_utils.c camera_utils.c collision_utils.c \
                     gfx_utils.c)
C_FILES         := $(filter-out src/menu/ingame_text.c $(N64)/src/link_$(LINK_OUT).c actors/zcustom0.c actors/zcustom0_geo.c,$(foreach dir,$(SRC_DIRS),$(wildcard $(dir)/*.c))) \
                   $(LEVEL_C_FILES) $(PC_C_FILES) data/behavior_data.c data/behavior_table.c $(BUILD_DIR)/n64gen/ingame_text.c $(BUILD_DIR)/n64gen/djui_lang.c $(BUILD_DIR)/n64gen/mod_hooks.c \
                   $(BUILD_DIR)/n64gen/extended_bank.c $(BUILD_DIR)/assets/mario_anim_data.c $(BUILD_DIR)/assets/demo_data.c $(BUILD_DIR)/n64gen/character_table.c
S_FILES         := $(foreach dir,$(SRC_DIRS),$(wildcard $(dir)/*.s)) $(BUILD_DIR)/n64gen/lua_globals.s
ULTRA_C_FILES   := $(foreach dir,$(ULTRA_SRC_DIRS),$(wildcard $(dir)/*.c))
ULTRA_S_FILES   := $(foreach dir,$(ULTRA_SRC_DIRS),$(wildcard $(dir)/*.s))
GODDARD_C_FILES := $(foreach dir,$(GODDARD_SRC_DIRS),$(wildcard $(dir)/*.c))

# libultra's matrix functions make the console's float matrices (n64/src/gu.c), so they're built with the
# game; the ones that write fixed point directly aren't used. Its string functions are n64/src/libc.c's.
GU_C_FILES    := $(addprefix $(N64)/lib/src/,guOrthoF.c guPerspectiveF.c guRotateF.c guScaleF.c guTranslateF.c \
                   guLookAtRef.c)
ULTRA_C_FILES := $(filter-out $(GU_C_FILES) $(N64)/lib/src/guMtxF2L.c $(N64)/lib/src/string.c,$(ULTRA_C_FILES))
ULTRA_S_FILES := $(filter-out $(addprefix $(N64)/lib/asm/,guMtxF2L.s guScale.s guTranslate.s),$(ULTRA_S_FILES))
C_FILES       += $(GU_C_FILES)

O_FILES := $(foreach file,$(C_FILES),$(BUILD_DIR)/$(file:.c=.o)) \
           $(foreach file,$(S_FILES),$(BUILD_DIR)/$(file:.s=.o))
O_FILES := $(patsubst $(BUILD_DIR)/$(BUILD_DIR)/%,$(BUILD_DIR)/%,$(O_FILES))
# The asset segments' objects go into their own ELFs (below), the rest into the game's.
ASSET_O_FILES := $(SEG_FILES:.elf=.o) $(BUILD_DIR)/bin/custom_textures.o
MAIN_O_FILES  := $(filter-out $(ASSET_O_FILES),$(O_FILES))
# The program's functions and variables each in a section of its own, which the link leaves out when nothing
# refers to it (--gc-sections, below; n64/sm64.ld keeps what it places by file): coopdx's for its PC menus
# and Lua mods, vanilla's unused ones.
$(MAIN_O_FILES): GAME_CFLAGS += -ffunction-sections -fdata-sections
# Lua's that aren't called often: paged (n64/sm64.ld's LUA_COLD), so what they call is long.
$(patsubst %,$(BUILD_DIR)/$(N64)/lua/%.o,lstrlib laotlib lauxlib lbaselib ltablib lmathlib lutf8lib lundump ldump ldebug lrows): GAME_CFLAGS += -mlong-calls
# Lua's (n64/lua): its square roots the FPU's alone, with no C library's errno for a negative one's.
$(filter $(BUILD_DIR)/$(N64)/lua/%,$(MAIN_O_FILES)): GAME_CFLAGS += -fno-math-errno
# What the Lua test's programs print (N64_AUTOPLAY_DO=lua); they're a pack's, put after the ROM (characters.py append).
ifeq ($(N64_AUTOPLAY)$(N64_AUTOPLAY_DO),1lua)
  ifeq ($(wildcard build/lua_test/lua_test.c),)
    $(error N64_AUTOPLAY_DO=lua needs its programs: LUA_TEST_OUT=build/lua_test, the app's test programs_for_the_console)
  endif
  MAIN_O_FILES += $(BUILD_DIR)/lua_test/lua_test.o
endif
MAIN_O_FILES += $(BUILD_DIR)/object_anims.o $(BUILD_DIR)/n64gen/builtin_names.o $(BUILD_DIR)/n64gen/anywhere.o
# A built-in mod made a pack's instead (N64_PACK_MODS, above) is left out of the game.
MAIN_O_FILES  := $(filter-out $(N64_PACK_MODS:%=$(BUILD_DIR)/$(N64)/src/mods/%.o),$(MAIN_O_FILES))
# Each built-in mod's code as a pack's (n64/src/mods.h), for the app to make a block of (its convert-mod): made as
# the game's is but with no small data (-G 0: $gp reaches the game's only).
PACK_MOD_O_FILES := $(patsubst $(N64)/src/mods/%.c,$(BUILD_DIR)/pack_mods/%.o,$(wildcard $(N64)/src/mods/*.c))
ULTRA_O_FILES   := $(foreach file,$(ULTRA_S_FILES),$(BUILD_DIR)/$(file:.s=.o)) \
                   $(foreach file,$(ULTRA_C_FILES),$(BUILD_DIR)/$(file:.c=.o))
GODDARD_O_FILES := $(foreach file,$(GODDARD_C_FILES),$(BUILD_DIR)/$(file:.c=.o))

DEP_FILES := $(O_FILES:.o=.d) $(ULTRA_O_FILES:.o=.d) $(GODDARD_O_FILES:.o=.d) $(BUILD_DIR)/sm64.ld.d \
             $(PACK_MOD_O_FILES:.o=.d) $(BUILD_DIR)/$(N64)/segments/vanilla_objects.d $(BUILD_DIR)/n64gen/object_anims.d

#==============================================================================#
# Flags                                                                        #
#==============================================================================#

C_DEFINES := $(foreach d,$(DEFINES),-D$(d))

# coopdx's game code: n64/override first (console versions of its PC headers), its own include/,
# then the decomp's headers it no longer has (n64/include: PR/os.h, R4300.h, rcp.h, ...).
GAME_INCLUDE_DIRS := $(N64)/override include $(BUILD_DIR) $(BUILD_DIR)/include src . sound include/libc \
                     $(N64)/include $(N64)/lua
GAME_INC := $(foreach i,$(GAME_INCLUDE_DIRS),-I$(i)) $(C_DEFINES)
# libultra: the decomp's headers only.
ULTRA_INCLUDE_DIRS := $(N64)/include $(N64)/include/libc $(BUILD_DIR) $(N64)/lib/src .
ULTRA_INC := $(foreach i,$(ULTRA_INCLUDE_DIRS),-I$(i)) $(C_DEFINES)

# -nostdinc keeps the host's C library out; GCC's own freestanding headers (stdint.h, stdbool.h) come
# after the project's.
GCC_INCLUDE := $(shell $(CC) -print-file-name=include)
TARGET_CFLAGS := -nostdinc -isystem $(GCC_INCLUDE) -DTARGET_N64 -D_LANGUAGE_C
# -ffixed-fp: $fp is gDisplayListHead's (src/game/game_init.h), no other code's. -G 8: variables of 8 bytes or
# less in small data (.sdata, .sbss), reached in one instruction from $gp (n64/sm64.ld's _gp), not two, as Kaze
# Emanuar's engine has them; from their own file only (-mno-extern-sdata): coopdx declares assets in other
# segments as small (an AnimationTable is 4 bytes), which $gp can't reach.
ARCH_CFLAGS := -G 8 -mno-extern-sdata -mno-shared -march=vr4300 -mfix4300 -mabi=32 -mhard-float -mdivide-breaks \
               -fno-stack-protector -fno-common -fno-zero-initialized-in-bss -fno-PIC -mno-abicalls \
               -fno-strict-aliasing -fno-inline-functions -ffreestanding -fwrapv -fno-builtin -ffixed-fp
OPT_FLAGS := -O2
# profiling: line numbers for n64/tools/profile.py's addresses (the code is the same)
ifeq ($(N64_PROFILE),1)
  OPT_FLAGS += -g
endif
# Undeclared functions are errors: one returning a float or a 64-bit value would read the wrong registers.
GAME_CFLAGS  = $(OPT_FLAGS) $(TARGET_CFLAGS) $(ARCH_CFLAGS) -std=gnu11 -Werror=implicit-function-declaration \
               $(GAME_INC) -include $(N64)/port.h
ULTRA_CFLAGS = $(OPT_FLAGS) $(TARGET_CFLAGS) $(ARCH_CFLAGS) -std=gnu90 -w $(ULTRA_INC)

ASFLAGS := -march=vr4300 -mabi=32 $(foreach i,$(GAME_INCLUDE_DIRS),-I$(i)) -I$(BUILD_DIR) $(foreach d,$(DEFINES),--defsym $(d))
ULTRA_ASFLAGS := -march=vr4300 -mabi=32 $(foreach i,$(ULTRA_INCLUDE_DIRS),-I$(i)) $(foreach d,$(DEFINES),--defsym $(d))
CPPFLAGS := -P -Wno-trigraphs -D_LANGUAGE_ASSEMBLY $(GAME_INC)
RSPASMFLAGS := $(foreach d,$(DEFINES),-definelabel $(subst =, ,$(d)))

LIBGCC := $(shell $(CC) -mabi=32 -march=vr4300 -print-libgcc-file-name)

export LANG := C

define print
  @printf "%s %s -> %s\n" "$(1)" "$(2)" "$(3)"
endef
PRINT := printf

#==============================================================================#
# Targets                                                                      #
#==============================================================================#

all: $(ROM)

clean:
	$(RM) -r $(BUILD_DIR)

ALL_DIRS := $(BUILD_DIR) $(addprefix $(BUILD_DIR)/,$(SRC_DIRS) $(GODDARD_SRC_DIRS) $(ULTRA_SRC_DIRS) $(dir $(PC_C_FILES)) \
            $(N64)/segments \
            $(BIN_DIRS) $(TEXTURE_DIRS) $(addprefix levels/,$(LEVEL_DIRS)) data sound rsp include text/us \
            rom_assets n64gen n64gen/actors pack_mods lua_test) $(MIO0_DIR)
DUMMY != mkdir -p $(ALL_DIRS)
# Every object made again when the compiler's flags change (or n64/cold_code.txt), which make doesn't see: one made with others than the
# rest's (-ffixed-fp's register, -G's small data) breaks the game.
CFLAGS_STAMP := $(BUILD_DIR)/cflags.txt
COLD := $(if $(filter 1,$(N64_WHOLE)),/dev/null,$(N64)/cold_code.txt)
COMPILED_WITH := $(OPT_FLAGS) $(ARCH_CFLAGS) $(shell cat $(COLD) $(TOOLS_DIR)/icache/cold.py | cksum)
DUMMY != echo '$(COMPILED_WITH)' | cmp -s - $(CFLAGS_STAMP) || echo '$(COMPILED_WITH)' > $(CFLAGS_STAMP)
$(O_FILES) $(ULTRA_O_FILES) $(GODDARD_O_FILES): $(CFLAGS_STAMP)
N64_RELEASE := $(shell sed -n 's/^version = "\(.*\)"/\1/p' netplay/Cargo.toml | head -1)
RELEASE_STAMP := $(BUILD_DIR)/release.txt
DUMMY != echo '$(N64_RELEASE)' | cmp -s - $(RELEASE_STAMP) || echo '$(N64_RELEASE)' > $(RELEASE_STAMP)

$(BUILD_DIR)/$(N64)/lib/rsp.o: $(BUILD_DIR)/rsp/rspboot.bin $(BUILD_DIR)/rsp/$(if $(filter 1,$(N64_F3DEX3)),f3dex3,fast3d).bin $(BUILD_DIR)/rsp/audio.bin
$(BUILD_DIR)/$(N64)/asm/boot.o: $(BUILD_DIR)/ipl3.bin
# The boot code (IPL3), as the ROM has it (n64/asm/boot.s).
$(BUILD_DIR)/ipl3.bin: $(BASEROM)
	$(V)dd if=$< of=$@ bs=1 skip=$$((0x40)) count=$$((0x1000 - 0x40)) status=none
$(BUILD_DIR)/levels/scripts.o: $(BUILD_DIR)/include/level_headers.h
$(BUILD_DIR)/bin/segment2.o: $(BUILD_DIR)/text/us/define_text.inc.c
# coopdx's own textures (vanilla's come from the ROM), converted before anything compiles.
COOPDX_TEXTURES := $(patsubst %.png,$(BUILD_DIR)/%.inc.c,$(shell find textures actors levels -name '*.png'))
$(O_FILES): | $(COOPDX_TEXTURES)

#==============================================================================#
# Data from the ROM                                                            #
#==============================================================================#

# Vanilla's sound: the four parts of its sound data are slices of the ROM.
$(BUILD_DIR)/sound/sound_data.ctl: $(BASEROM)
	$(V)dd if=$< of=$@ bs=1 skip=$$((0x57B720)) count=97856 status=none
$(BUILD_DIR)/sound/sound_data.tbl: $(BASEROM)
	$(V)dd if=$< of=$@ bs=4096 skip=$$((0x593560)) count=2216704 iflag=skip_bytes,count_bytes status=none
$(BUILD_DIR)/sound/sequences.bin: $(BASEROM)
	$(V)dd if=$< of=$@ bs=1 skip=$$((0x7B0860)) count=114112 status=none
$(BUILD_DIR)/sound/bank_sets: $(BASEROM)
	$(V)dd if=$< of=$@ bs=1 skip=$$((0x7CC620)) count=160 status=none
$(BUILD_DIR)/$(N64)/src/sound_data.o: $(BUILD_DIR)/sound/sound_data.ctl.inc.c $(BUILD_DIR)/sound/sound_data.tbl.inc.c \
                                 $(BUILD_DIR)/n64gen/sequences.bin.inc.c $(BUILD_DIR)/sound/bank_sets.inc.c

# coopdx's menu text arrays have a placeholder initializer and are filled from the ROM at runtime; the
# console's copy leaves them uninitialized so that their ROM asset lines define them.
$(BUILD_DIR)/n64gen/ingame_text.c: src/menu/ingame_text.c
	$(V)sed -E 's/ = \{ 0xFF \};/;/; s|#include "ingame_text.h"|#include "menu/ingame_text.h"|' $< > $@

# DJUI's strings the console's code names, compiled in (n64/tools/djui_lang.py); its fonts, 4-bit atlases of
# their ASCII glyphs, the first 3 rows of 16 (n64/tools/djui_fonts.py, bin/custom_font.c).
DJUI_LANG_SOURCES := $(filter-out $(BUILD_DIR)/%,$(C_FILES))
$(BUILD_DIR)/n64gen/djui_lang.c: lang/English.ini $(TOOLS_DIR)/djui_lang.py $(DJUI_LANG_SOURCES)
	$(V)$(PYTHON) $(TOOLS_DIR)/djui_lang.py $< $@ $(DJUI_LANG_SOURCES)
# coopdx's hooks' dispatchers, calling the built-in mods' (n64/tools/mod_hooks.py, n64/src/mods.h).
$(BUILD_DIR)/n64gen/mod_hooks.c: src/pc/lua/smlua_hook_events.inl $(TOOLS_DIR)/mod_hooks.py
	$(V)$(PYTHON) $(TOOLS_DIR)/mod_hooks.py $< $@ $(BUILD_DIR)/n64gen/lua_event_names.h
# The animations of vanilla's objects for mods' own (coopdx's gObjectAnimations): copies that stay in the cartridge (n64/sm64.ld's paged
# segment), none of their names but their table's for others: those are the originals', in their segments.
$(BUILD_DIR)/n64gen/object_anims.c: src/pc/lua/utils/smlua_anim_utils.c $(TOOLS_DIR)/object_anims.py
	$(V)$(PYTHON) $(TOOLS_DIR)/object_anims.py $@
$(BUILD_DIR)/n64gen/object_anims.o: GAME_CFLAGS += -G 0
$(BUILD_DIR)/object_anims.o: $(BUILD_DIR)/n64gen/object_anims.o
	$(V)$(OBJCOPY) --keep-global-symbol=gGlobalObjectAnimations $< $@
# What vanilla's objects collide with and the paths they go, copies in the cartridge too, which the game's code has for the originals.
$(BUILD_DIR)/n64gen/anywhere.c: data/dynos_mgr_builtin.cpp src/game/hardcoded.c $(wildcard levels/*/leveldata.c actors/*.c) $(TOOLS_DIR)/anywhere.py
	$(V)$(PYTHON) $(TOOLS_DIR)/anywhere.py $@ $(BUILD_DIR)/n64gen/anywhere.h
$(BUILD_DIR)/n64gen/anywhere.h: $(BUILD_DIR)/n64gen/anywhere.c ;
$(MAIN_O_FILES): GAME_CFLAGS += -include $(BUILD_DIR)/n64gen/anywhere.h
$(MAIN_O_FILES) $(BUILD_DIR)/n64gen/object_anims.o: $(BUILD_DIR)/n64gen/anywhere.h
# The names of the game's that a mod's level may have, in the cartridge too.
$(BUILD_DIR)/n64gen/builtin_names.c: data/dynos_mgr_builtin.cpp data/behavior_table.c $(wildcard levels/*/script.c) $(BUILD_DIR)/n64gen/anywhere.h $(TOOLS_DIR)/builtin_names.py
	$(V)$(PYTHON) $(TOOLS_DIR)/builtin_names.py $(BUILD_DIR)/n64gen/anywhere.h $@
$(BUILD_DIR)/n64gen/builtin_names.o $(BUILD_DIR)/n64gen/anywhere.o: GAME_CFLAGS += -G 0
# and coopdx's own calls of its Lua mods' (n64/src/lua_hooks.c)
$(BUILD_DIR)/n64gen/lua_hook_events.inl: src/pc/lua/smlua_hook_events_autogen.inl $(TOOLS_DIR)/lua_hook_events.py
	$(V)$(PYTHON) $(TOOLS_DIR)/lua_hook_events.py $< $@
# coopdx's bank of instruments for mods' music (n64/src/mod_audio.c)
$(BUILD_DIR)/n64gen/extended_bank.c: $(TOOLS_DIR)/extended_bank.py $(wildcard sound/sound_data_compressed.*) sound/samples_offsets.h sound/samples_assets.c
	$(V)$(PYTHON) $(TOOLS_DIR)/extended_bank.py $@
# coopdx's objects' fields for Lua, as the console's structures have them, each checked.
$(BUILD_DIR)/n64gen/smlua_cobject_autogen.c: src/pc/lua/smlua_cobject_autogen.c $(TOOLS_DIR)/lua_fields.py
	$(V)$(PYTHON) $(TOOLS_DIR)/lua_fields.py $< $@
# coopdx's names for Lua, looked for as they're used (n64/src/lua_globals.c).
LUA_BIND_FILES := $(addprefix src/pc/lua/smlua_,functions_autogen.c functions.c hooks.c cobject.c) $(N64)/src/mod_gfx.c
$(BUILD_DIR)/n64gen/lua_globals.s: src/pc/lua/smlua_constants_autogen.c $(TOOLS_DIR)/lua_functions.txt $(LUA_BIND_FILES) $(TOOLS_DIR)/lua_globals.py
	$(V)$(PYTHON) $(TOOLS_DIR)/lua_globals.py $< $(TOOLS_DIR)/lua_functions.txt $@ $(LUA_BIND_FILES)
# What a mod's compiled code takes for granted of the game (n64/tools/lua_known.txt, n64/lua/laot.h), the console's half of
# it, each checked; and that list made anew (make lua_known, after a build), as coopdx's functions or objects change.
LUA_KNOWN_FILES := $(BUILD_DIR)/n64gen/smlua_cobject_autogen.c src/pc/lua/smlua_functions_autogen.c $(TOOLS_DIR)/lua_functions.txt
$(BUILD_DIR)/n64gen/lua_natives.c: $(TOOLS_DIR)/lua_known.txt src/pc/lua/smlua_constants_autogen.c $(LUA_KNOWN_FILES) $(TOOLS_DIR)/lua_known.py
	$(V)$(PYTHON) $(TOOLS_DIR)/lua_known.py table $(TOOLS_DIR)/lua_known.txt src/pc/lua/smlua_constants_autogen.c $(LUA_KNOWN_FILES) $@
lua_known: $(LUA_KNOWN_FILES)
	$(V)$(PYTHON) $(TOOLS_DIR)/lua_known.py probe $(LUA_KNOWN_FILES) $(BUILD_DIR)/n64gen/lua_known_probe.c
	$(V)$(CC) -S $(GAME_CFLAGS) -Isrc/pc/lua -include $(N64)/src/lua_names.h -o $(BUILD_DIR)/n64gen/lua_known_probe.s $(BUILD_DIR)/n64gen/lua_known_probe.c
	$(V)$(PYTHON) $(TOOLS_DIR)/lua_known.py write $(LUA_KNOWN_FILES) src/pc/lua/smlua_cobject_autogen.h \
	    $(BUILD_DIR)/n64gen/lua_known_probe.s $(ELF) $(TOOLS_DIR)/lua_known.txt
.PHONY: lua_known
$(BUILD_DIR)/n64gen/custom_font_%.i4.inc.c: textures/custom_font/custom_font_%.rgba32.png $(TOOLS_DIR)/djui_fonts.py
	$(V)$(PYTHON) $(TOOLS_DIR)/djui_fonts.py $< 48 $@
# and the console's own small ones (n64/src/djui_gfx.c)
$(BUILD_DIR)/n64gen/small_fonts.inc.c: $(N64)/small_font.txt $(N64)/small_font_bold.txt $(TOOLS_DIR)/djui_small_fonts.py
	$(V)$(PYTHON) $(TOOLS_DIR)/djui_small_fonts.py $@ $(N64)/small_font.txt $(N64)/small_font_bold.txt
$(BUILD_DIR)/$(N64)/src/djui_gfx.o: $(BUILD_DIR)/n64gen/small_fonts.inc.c
$(BUILD_DIR)/bin/custom_font.o: $(BUILD_DIR)/n64gen/custom_font_normal.i4.inc.c $(BUILD_DIR)/n64gen/custom_font_special.i4.inc.c

# Mario's animations and the demos' inputs: coopdx's converters, their ROM data filled in. coopdx reads
# both from memory (gMarioAnims, gDemoInputs): the demos' are in the code segment, the animations paged in from
# the cartridge as they're read (n64/sm64.ld's paged segment), so their pointers are made by the build (--absolute),
# not in place.
$(BUILD_DIR)/assets/mario_anim_data.c: $(wildcard assets/anims/*.inc.c) tools/mario_anims_converter.py $(BASEROM)
	$(V)$(PYTHON) tools/mario_anims_converter.py --absolute > $@.raw
	$(V)$(PYTHON) $(TOOLS_DIR)/fill_struct_assets.py $(BASEROM) $@.raw $@
$(BUILD_DIR)/assets/demo_data.c: assets/demo_data.json tools/demo_data_converter.py $(BASEROM)
	$(V)$(PYTHON) tools/demo_data_converter.py assets/demo_data.json $(GAME_INC) > $@.raw
	$(V)$(PYTHON) $(TOOLS_DIR)/fill_struct_assets.py $(BASEROM) $@.raw $@

# Display lists whose render state coopdx changed for its PC renderer are vanilla's (n64/tools/vanilla_dls.py,
# n64/vanilla_dls.txt): a level's rewritten models are in $(BUILD_DIR), which the includes search before the
# sources (GAME_INCLUDE_DIRS); an actor's are rewritten with the models below.
VANILLA_DL_FILES := $(shell sed -n 's|^// path: \([^ ]*\) .*|\1|p' $(N64)/vanilla_dls.txt | sort -u)
VANILLA_LEVEL_MODELS := $(filter levels/%,$(VANILLA_DL_FILES))
VANILLA_ACTORS := $(patsubst actors/%/model.inc.c,%,$(filter actors/%,$(VANILLA_DL_FILES)))
VANILLA_GROUPS := $(shell for a in $(VANILLA_ACTORS); do grep -l "\"$$a/model.inc.c\"" actors/*.c; done | \
                    sed 's|actors/||; s|\.c$$||' | sort -u)
$(VANILLA_LEVEL_MODELS:%=$(BUILD_DIR)/%): $(BUILD_DIR)/%: % $(TOOLS_DIR)/vanilla_dls.py $(N64)/vanilla_dls.txt
	$(V)mkdir -p $(dir $@)
	$(V)$(PYTHON) -B $(TOOLS_DIR)/vanilla_dls.py rewrite $< $< $@
$(foreach f,$(VANILLA_LEVEL_MODELS),$(eval $(BUILD_DIR)/levels/$(word 2,$(subst /, ,$(f)))/leveldata.o: $(BUILD_DIR)/$(f)))

# Models coopdx changed in ways only its PC renderer draws, rewritten for the RDP (n64/tools/rdp_models.py):
# the groups that include them are compiled from copies next to the rewritten models.
RDP_MODELS := $(sort mario mario_cap luigi luigi_cap toad_player toad_cap wario wario_cap waluigi waluigi_cap \
              impact_smoke bowser_flame $(VANILLA_ACTORS))
RDP_GROUPS := $(sort group0 group12 common1 custom0 $(VANILLA_GROUPS))
RDP_GROUP_O_FILES := $(RDP_GROUPS:%=$(BUILD_DIR)/actors/%.o)
$(BUILD_DIR)/n64gen/actors/%/model.inc.c: actors/%/model.inc.c $(TOOLS_DIR)/rdp_models.py $(TOOLS_DIR)/vanilla_dls.py \
                                          $(N64)/vanilla_dls.txt
	$(V)mkdir -p $(dir $@)
	$(V)$(PYTHON) -B $(TOOLS_DIR)/rdp_models.py $< $@ $(CHAR_VERTEX_BUFFER)
$(RDP_GROUPS:%=$(BUILD_DIR)/n64gen/actors/%.c): $(BUILD_DIR)/n64gen/actors/%.c: actors/%.c
	$(V)cp $< $@
# coopdx's metal textures halved along their long side, to fit TMEM twice (rdp_models.py).
METAL_HALVES := $(patsubst actors/%.rgba16.png,$(BUILD_DIR)/actors/%,$(wildcard actors/mario/custom_mario_metal*.rgba16.png))
METAL_HALVES := $(foreach f,$(METAL_HALVES),$(f)$(if $(findstring _wing,$(f)),.halfh,.halfw).rgba16.inc.c)
$(BUILD_DIR)/actors/%.halfw.rgba16.inc.c: $(BUILD_DIR)/actors/%.rgba16.inc.c $(TOOLS_DIR)/halve_texture.py
	$(V)$(PYTHON) $(TOOLS_DIR)/halve_texture.py $< $@ w 64 32
$(BUILD_DIR)/actors/%.halfh.rgba16.inc.c: $(BUILD_DIR)/actors/%.rgba16.inc.c $(TOOLS_DIR)/halve_texture.py
	$(V)$(PYTHON) $(TOOLS_DIR)/halve_texture.py $< $@ h 32 64
# coopdx's Toad's 32-bit face textures 16-bit, to fit TMEM together (rdp_models.py).
FACES_16B := $(patsubst actors/%.rgba32.png,$(BUILD_DIR)/actors/%.rgba16.inc.c,$(wildcard actors/toad_player/*.rgba32.png))
$(FACES_16B): $(BUILD_DIR)/actors/%.rgba16.inc.c: $(BUILD_DIR)/actors/%.rgba32.inc.c $(TOOLS_DIR)/rgba16_texture.py
	$(V)$(PYTHON) $(TOOLS_DIR)/rgba16_texture.py $< $@
$(RDP_GROUP_O_FILES): $(RDP_MODELS:%=$(BUILD_DIR)/n64gen/actors/%/model.inc.c) $(METAL_HALVES) $(FACES_16B)
$(RDP_GROUP_O_FILES): GAME_INC += -Iactors
$(RDP_GROUP_O_FILES): $(BUILD_DIR)/actors/%.o: $(BUILD_DIR)/n64gen/actors/%.c
	$(compile_game)

#==============================================================================#
# Characters                                                                   #
#==============================================================================#

# The characters but Mario, each a block in the ROM that the game loads into its character pool when a player
# picks it (n64/src/characters.c): coopdx's other four (n64/characters/coopdx.json) and, with
# N64_CHARACTERS=MANIFEST N64_CHARACTER_PACK=DIR, a pack's: a Character Select pack's DynOS models
# (n64/characters/*.json, the pack's actors/*.bin), made C by n64/tools/dynos_to_c.py. Each is linked twice, at 0
# and at 0x01000000, the game's symbols it uses at placeholders, and n64/tools/characters.py makes a block from
# the two: its data and the places of its pointers. The blocks go into pack files (n64/src/characters.h), which
# the game finds as it starts: coopdx's four's is the ROM's last segment, and a pack's own file
# (BUILD_DIR/MANIFEST's name.pack) is put after the ROM (characters.py append, which puts one after any ROM of
# the same microcode and voices).
CHARACTERS_PY := $(PYTHON) -B $(TOOLS_DIR)/characters.py
CHAR_DIR      := $(BUILD_DIR)/characters
CHAR_BUILTIN  := luigi toad waluigi wario
CHAR_PACK     := $(if $(N64_CHARACTERS),$(shell $(CHARACTERS_PY) ids $(N64_CHARACTERS)))
CHAR_ALL      := $(CHAR_BUILTIN) $(CHAR_PACK)
ifneq ($(N64_CHARACTERS),)
  ifeq ($(wildcard $(N64_CHARACTER_PACK)/actors),)
    $(error N64_CHARACTERS needs N64_CHARACTER_PACK, the pack's directory (its actors/*.bin))
  endif
endif
# F3DEX3's vertex buffer holds 56, Fast3D's 16.
CHAR_VERTEX_BUFFER := $(if $(filter 1,$(N64_F3DEX3)),56,16)
DUMMY != mkdir -p $(CHAR_ALL:%=$(CHAR_DIR)/%)
# A block's objects are compiled as the program's are, each thing in a section of its own (MAIN_O_FILES, above).
# Said here because make hands a target's variables to what it needs made: the flags would otherwise come or not
# with whatever asked for the block, and its bytes with them.
$(CHAR_ALL:%=$(CHAR_DIR)/%/character.o): GAME_CFLAGS += -ffunction-sections -fdata-sections

$(CHAR_PACK:%=$(CHAR_DIR)/%/model.inc.c): $(CHAR_DIR)/%/model.inc.c: $(N64_CHARACTERS) $(TOOLS_DIR)/characters.py \
                                          $(TOOLS_DIR)/dynos_to_c.py $(TOOLS_DIR)/model_cost.py
	$(call print,Converting:,$(N64_CHARACTER_PACK)/actors/$*_*geo.bin,$@)
	$(V)$(CHARACTERS_PY) convert $(N64_CHARACTERS) $(N64_CHARACTER_PACK) $* $(CHAR_DIR) $(CHAR_VERTEX_BUFFER)
$(CHAR_DIR)/%/model.rdp.inc.c: $(CHAR_DIR)/%/model.inc.c $(TOOLS_DIR)/rdp_models.py $(TOOLS_DIR)/vanilla_dls.py
	$(V)$(PYTHON) -B $(TOOLS_DIR)/rdp_models.py $< $@ $(CHAR_VERTEX_BUFFER)
# Its voices: the pack's clips, which n64/tools/characters.py voices decodes into DIR/voices/*.aiff on the
# computer (with ffmpeg, which the container hasn't), each given a codebook and encoded as the game's samples are
# (tabledesign, vadpcm_enc), and each character's made a bank of the sound engine's in its block.
VOICE_CLIPS := $(if $(N64_CHARACTERS),$(shell $(CHARACTERS_PY) clips $(N64_CHARACTERS) $(N64_CHARACTER_PACK)/sound .ogg))
VOICE_DIR   := $(BUILD_DIR)/voices
VOICE_AIFCS := $(VOICE_CLIPS:%=$(VOICE_DIR)/%.aifc)
# coopdx's other four's, from its own samples (sound/samples/*/*.aiff), as its sound player plays them
VOICE_COOPDX_CLIPS := $(shell $(CHARACTERS_PY) clips $(N64)/characters/coopdx.json sound/samples .aiff)
VOICE_COOPDX_AIFCS := $(VOICE_COOPDX_CLIPS:%=$(VOICE_DIR)/coopdx/%.aifc)
DUMMY != mkdir -p $(VOICE_DIR) $(sort $(dir $(VOICE_COOPDX_AIFCS)))
$(N64_CHARACTER_PACK)/voices/%.aiff:
	$(error $@ is missing: decode the pack's voices on the computer, n64/tools/characters.py voices $(N64_CHARACTERS) $(N64_CHARACTER_PACK) (it needs ffmpeg))
$(VOICE_DIR)/%.table: $(N64_CHARACTER_PACK)/voices/%.aiff
	$(V)$(TOOLS_DIR)/tabledesign -s 1 $< > $@
$(VOICE_DIR)/%.aifc: $(VOICE_DIR)/%.table $(N64_CHARACTER_PACK)/voices/%.aiff
	$(V)$(TOOLS_DIR)/vadpcm_enc -c $^ $@
$(VOICE_DIR)/coopdx/%.table: sound/samples/%.aiff
	$(V)$(TOOLS_DIR)/tabledesign -s 1 $< > $@
$(VOICE_DIR)/coopdx/%.aifc: $(VOICE_DIR)/coopdx/%.table sound/samples/%.aiff
	$(V)$(TOOLS_DIR)/vadpcm_enc -c $^ $@
$(CHAR_BUILTIN:%=$(CHAR_DIR)/%/voice.inc.c): $(CHAR_DIR)/%/voice.inc.c: $(N64)/characters/coopdx.json \
        $(TOOLS_DIR)/characters.py src/game/characters.c $(wildcard include/*_sounds.h include/seq_*.inc) \
        sound/sequences.json $(VOICE_COOPDX_AIFCS)
	$(V)$(CHARACTERS_PY) voice $(N64)/characters/coopdx.json $* $(VOICE_DIR)/coopdx $(CHAR_DIR)
$(CHAR_PACK:%=$(CHAR_DIR)/%/voice.inc.c): $(CHAR_DIR)/%/voice.inc.c: $(N64_CHARACTERS) $(TOOLS_DIR)/characters.py \
                                          $(VOICE_AIFCS)
	$(V)$(CHARACTERS_PY) voice $(N64_CHARACTERS) $* $(VOICE_DIR) $(CHAR_DIR)
$(CHAR_PACK:%=$(CHAR_DIR)/%/character.o): $(CHAR_DIR)/%/character.o: $(CHAR_DIR)/%/model.rdp.inc.c $(CHAR_DIR)/%/voice.inc.c \
                                          $(CFLAGS_STAMP)
	$(call print,Compiling:,$(@D)/character.c,$@)
	$(V)$(CC) -c $(GAME_CFLAGS) -MMD -MP -MT $@ -MF $(@:.o=.d) -o $@ $(@D)/character.c
# coopdx's: its models as the console draws them (Models, above), and its geo layouts, each compiled on its own
# (n64/characters/NAME.c, NAME_geo.c).
CHAR_BUILTIN_O := $(foreach c,$(CHAR_BUILTIN),$(CHAR_DIR)/$(c)/models.o $(CHAR_DIR)/$(c)/geo.o)
$(CHAR_BUILTIN_O): GAME_INC += -I$(BUILD_DIR)/n64gen/actors -Iactors
$(CHAR_BUILTIN_O): $(CFLAGS_STAMP) | $(COOPDX_TEXTURES)
$(CHAR_BUILTIN:%=$(CHAR_DIR)/%/models.o): $(CHAR_DIR)/%/models.o: $(N64)/characters/%.c \
        $(RDP_MODELS:%=$(BUILD_DIR)/n64gen/actors/%/model.inc.c) $(METAL_HALVES) $(FACES_16B)
	$(compile_game)
$(CHAR_BUILTIN:%=$(CHAR_DIR)/%/geo.o): $(CHAR_DIR)/%/geo.o: $(N64)/characters/%_geo.c
	$(call print,Compiling:,$<,$@)
	$(V)$(CC) -c $(GAME_CFLAGS) -MMD -MP -MT $@ -MF $(@:.o=.d) -o $@ $<
$(CHAR_BUILTIN:%=$(CHAR_DIR)/%/voice.o): $(CHAR_DIR)/%/voice.o: $(CHAR_DIR)/%/voice.inc.c $(CFLAGS_STAMP)
	$(V)$(CC) -c $(GAME_CFLAGS) -x c -o $@ $<
$(CHAR_BUILTIN:%=$(CHAR_DIR)/%/character.o): $(CHAR_DIR)/%/character.o: $(CHAR_DIR)/%/models.o $(CHAR_DIR)/%/geo.o \
                                             $(CHAR_DIR)/%/voice.o
	$(V)$(LD) -r -o $@ $^

$(CHAR_DIR)/%/provide-a.ld: $(CHAR_DIR)/%/character.o $(TOOLS_DIR)/characters.py
	$(V)$(CHARACTERS_PY) provide $< 0xF0000000 $@
$(CHAR_DIR)/%/provide-b.ld: $(CHAR_DIR)/%/character.o $(TOOLS_DIR)/characters.py
	$(V)$(CHARACTERS_PY) provide $< 0xF8000000 $@
$(CHAR_DIR)/%/a.elf: $(CHAR_DIR)/%/character.o $(CHAR_DIR)/%/provide-a.ld $(BUILD_DIR)/actors/group0.elf
	$(V)$(LD) -T $(N64)/asset.ld --section-start=.data=0 --just-symbols=$(BUILD_DIR)/actors/group0.elf -o $@ $< $(@D)/provide-a.ld
$(CHAR_DIR)/%/b.elf: $(CHAR_DIR)/%/character.o $(CHAR_DIR)/%/provide-b.ld $(BUILD_DIR)/actors/group0.elf
	$(V)$(LD) -T $(N64)/asset.ld --section-start=.data=0x01000000 --just-symbols=$(BUILD_DIR)/actors/group0.elf -o $@ $< $(@D)/provide-b.ld
$(CHAR_DIR)/%/a.syms: $(CHAR_DIR)/%/a.elf
	$(V)$(CROSS)nm $< > $@
$(CHAR_DIR)/%/character.json: $(CHAR_DIR)/%/a.bin $(CHAR_DIR)/%/b.bin $(CHAR_DIR)/%/a.syms $(TOOLS_DIR)/characters.py
	$(V)$(CHARACTERS_PY) block $(@D)/a.bin $(@D)/b.bin $(@D)/provide-a.ld $(@D)/a.syms $(@D)/character.blk $@
# The game's side of the packs: its functions their blocks may use, by name, and what a pack must have been made
# for (its microcode, its voices' sound ids).
$(BUILD_DIR)/n64gen/character_table.c: $(TOOLS_DIR)/characters.py $(TOOLS_DIR)/code_exports.txt src/game/characters.h \
                                       $(BUILD_DIR)/sound/sequences.bin
	$(V)$(CHARACTERS_PY) table $(CHAR_DIR) $(CHAR_VERTEX_BUFFER) $(BUILD_DIR)/sound/sequences.bin \
	    $(BUILD_DIR)/n64gen/sequences.bin $@
# vanilla's sequences, the sound player's with the characters' voices' channel added
$(BUILD_DIR)/n64gen/sequences.bin: $(BUILD_DIR)/n64gen/character_table.c ;
# The ROM's own pack, coopdx's four, and the pack's, a file.
$(BUILD_DIR)/n64gen/characters.bin: $(CHAR_BUILTIN:%=$(CHAR_DIR)/%/character.json) $(N64)/characters/coopdx.json \
                                    $(TOOLS_DIR)/characters.py src/game/characters.h
	$(call print,Packing characters:,$(CHAR_DIR),$@)
	$(V)$(CHARACTERS_PY) pack $(N64)/characters/coopdx.json "" $(CHAR_DIR) $(CHAR_VERTEX_BUFFER) $@
ifneq ($(N64_CHARACTERS),)
CHAR_PACK_FILE := $(BUILD_DIR)/$(basename $(notdir $(N64_CHARACTERS))).pack
$(CHAR_PACK_FILE): $(CHAR_PACK:%=$(CHAR_DIR)/%/character.json) $(N64_CHARACTERS) $(TOOLS_DIR)/characters.py \
                   src/game/characters.h $(wildcard $(N64_CHARACTER_PACK)/textures/*.png) \
                   $(wildcard $(N64_CHARACTER_PACK)/textures/*.tex)
	$(call print,Packing characters:,$(CHAR_DIR),$@)
	$(V)$(CHARACTERS_PY) pack $(N64_CHARACTERS) $(N64_CHARACTER_PACK) $(CHAR_DIR) $(CHAR_VERTEX_BUFFER) $@
endif
# The ROM is made again when the pack put after it is another, or none.
CHAR_STAMP := $(BUILD_DIR)/characters.txt
DUMMY != echo '$(N64_CHARACTERS)' | cmp -s - $(CHAR_STAMP) || echo '$(N64_CHARACTERS)' > $(CHAR_STAMP)
$(BUILD_DIR)/n64gen/characters.bin.o: $(BUILD_DIR)/n64gen/characters.bin
	$(V)$(LD) -r -b binary $< -o $@

# A binary file as a C list of bytes.
$(BUILD_DIR)/%.inc.c: $(BUILD_DIR)/%
	$(call print,Converting to C:,$<,$@)
	$(V)hexdump -v -e '1/1 "0x%X,"' $< > $@
	$(V)echo >> $@

#==============================================================================#
# Textures (coopdx's own; vanilla's come from the ROM)                         #
#==============================================================================#

TEXTURE_ENCODING := u8
$(BUILD_DIR)/%: %.png
	$(call print,Converting:,$<,$@)
	$(V)$(N64GRAPHICS) -s raw -i $@ -g $< -f $(lastword $(subst ., ,$@))
$(BUILD_DIR)/%.inc.c: %.png
	$(call print,Converting:,$<,$@)
	$(V)$(N64GRAPHICS) -s $(TEXTURE_ENCODING) -i $@ -g $< -f $(lastword ,$(subst ., ,$(basename $<)))
$(BUILD_DIR)/%.ci8: %.ci8.png
	$(V)$(N64GRAPHICS_CI) -i $@ -g $< -f ci8
$(BUILD_DIR)/%.ci4: %.ci4.png
	$(V)$(N64GRAPHICS_CI) -i $@ -g $< -f ci4

#==============================================================================#
# Compressed segments                                                          #
#==============================================================================#

# An asset segment at its region (each again as one moves), with the symbols of the segments it uses ($(1)), checked to fit.
define link_asset
	$(call print,Linking ELF file:,$<,$@)
	$(V)$(LD) -T $(N64)/asset.ld --section-start=.data=$(REGION) -Map $@.map $(addprefix --just-symbols=,$(1)) \
	    -o $@ $(filter %.o,$^)
	$(V)$(PYTHON) $(TOOLS_DIR)/check_region.py $(N64)/regions.h $@
endef

$(BUILD_DIR)/%.elf: $(BUILD_DIR)/%.o $(N64)/regions.h
	$(call link_asset)
.SECONDEXPANSION:
$(BUILD_DIR)/levels/%/leveldata.elf: $(BUILD_DIR)/levels/%/leveldata.o $(BUILD_DIR)/bin/$$(TEXTURE_BIN).elf $(N64)/regions.h
	$(call link_asset,$(BUILD_DIR)/bin/$(TEXTURE_BIN).elf)
# Segment 2 holds coopdx's extra HUD textures too (bin/custom_textures.c), which its HUD tables use.
$(BUILD_DIR)/bin/segment2.elf: $(BUILD_DIR)/bin/segment2.o $(BUILD_DIR)/bin/custom_textures.o $(N64)/regions.h
	$(call link_asset)
# coopdx's Mario cap model (segment 3) and characters use Mario's own textures, which his group keeps in
# segment 4 in every level, where vanilla had copies in segment 3.
$(BUILD_DIR)/actors/common1.elf: $(BUILD_DIR)/actors/common1.o $(BUILD_DIR)/actors/group0.elf $(N64)/regions.h
	$(call link_asset,$(BUILD_DIR)/actors/group0.elf)
$(BUILD_DIR)/actors/custom0.elf: $(BUILD_DIR)/actors/custom0.o $(BUILD_DIR)/actors/group0.elf $(N64)/regions.h
	$(call link_asset,$(BUILD_DIR)/actors/group0.elf)
# Copies of the vanilla objects a pack's level may place whose data is another level's (n64/segments/vanilla_objects.c):
# a segment of their own in the texture bins' region, their symbols the originals' with n64_copy_ before them.
$(BUILD_DIR)/bin/vanilla_objects.o: $(BUILD_DIR)/$(N64)/segments/vanilla_objects.o
	$(V)$(OBJCOPY) --prefix-symbols=n64_copy_ $< $@
$(BUILD_DIR)/bin/vanilla_objects.elf: SEGMENT_ADDRESS := 0x09000000
$(BUILD_DIR)/%.bin: $(BUILD_DIR)/%.elf
	$(V)$(OBJCOPY) -O binary --only-section=.data $< $@
$(BUILD_DIR)/levels/%/leveldata.bin: $(BUILD_DIR)/levels/%/leveldata.elf
	$(V)$(OBJCOPY) -O binary --only-section=.data $< $@
$(BUILD_DIR)/%.mio0: $(BUILD_DIR)/%.bin
	$(call print,Compressing:,$<,$@)
	$(V)$(MIO0TOOL) $< $@
$(BUILD_DIR)/%.mio0.o: $(BUILD_DIR)/%.mio0
	$(V)$(LD) -r -b binary $< -o $@

#==============================================================================#
# Text and level headers                                                       #
#==============================================================================#

$(BUILD_DIR)/charmap.txt: $(N64)/charmap.txt
	$(V)$(CPP) $(CPPFLAGS) -DBUILD_DIR=$(BUILD_DIR) -o $@ $<
# coopdx's dialog and course text arrays have a placeholder initializer and are filled from the ROM at
# runtime: the console's leave them declared only, which their ROM asset lines then define.
$(BUILD_DIR)/text/us/define_text.inc.c: text/define_text.inc.c text/us/courses.h text/us/dialogs.h $(BUILD_DIR)/charmap.txt
	$(V)$(CPP) $(CPPFLAGS) $< -o - -I text/us/ | sed -E 's/static (u8 [^=;]+\[[0-9]+\]) = \{ 0xFF \};/\1;/g' \
	    | $(TEXTCONV) $(BUILD_DIR)/charmap.txt - $@
$(BUILD_DIR)/include/level_headers.h: levels/level_headers.h.in
	$(V)$(CPP) $(CPPFLAGS) -I . $< | sed -E 's|(.+)|#include "\1"|' > $@

#==============================================================================#
# Compiling                                                                    #
#==============================================================================#

# coopdx's C: first a scan for its ROM assets (n64/override/pc/rom_assets.h), whose data
# n64/tools/rom_assets.py writes into a header that the compile includes first. What frames don't run of a function is put
# apart from the rest of it as it's assembled (n64/tools/icache/cold.py).
define compile_game
	$(call print,Compiling:,$<,$@)
	$(V)$(CC) -E $(GAME_CFLAGS) -DROM_ASSETS_SCAN -o $(BUILD_DIR)/rom_assets/$(subst /,_,$*).i $<
	$(V)$(ROM_ASSETS) $(BASEROM) $(BUILD_DIR)/rom_assets/$(subst /,_,$*).i $(BUILD_DIR)/rom_assets/$(subst /,_,$*).h
	$(V)$(CC) -c -wrapper $(PYTHON),$(TOOLS_DIR)/icache/cold.py,$(COLD) $(GAME_CFLAGS) $(if $(filter 1,$(N64_BOUNDS)),-fsanitize=bounds) -MMD -MP -MT $@ -MF $(@:.o=.d) \
	    -include $(BUILD_DIR)/rom_assets/$(subst /,_,$*).h -o $@ $<
endef

# The release (the app's, netplay/Cargo.toml's, which n64/tools/release.sh tags), in the game's version, which a
# joining console's must be (src/pc/network/version.c): C's alone, as the assemblers take only numbers; made again as
# it changes, as the flags' stamp has it. (make N64_RELEASE=0.0.8 makes another release's, for a test.)
$(BUILD_DIR)/src/pc/network/version.o: GAME_CFLAGS += -DN64_RELEASE=$(N64_RELEASE)
$(BUILD_DIR)/src/pc/network/version.o: $(RELEASE_STAMP)

# Code paged in from the cartridge (n64/src/paging.c) calls the game's long: its addresses aren't the game's 256 MB.
# The Mario head's (n64/sm64.ld); the mods' menus', the letter's, the hacks' saves', the chat's and the messages' to all.
$(BUILD_DIR)/$(N64)/src/paging_test.o $(GODDARD_O_FILES) $(addprefix $(BUILD_DIR)/,$(N64)/src/mod_menu.o $(N64)/src/chat.o \
    $(N64)/src/letter.o $(N64)/src/hack_save.o src/pc/chat_commands.o src/pc/network/packets/packet_chat.o src/pc/network/packets/packet_global_popup.o \
    src/pc/djui/djui_chat_message.o): GAME_CFLAGS += -mlong-calls
# coopdx's Lua's, and the functions it has that the game calls named for it (n64/src/lua_calls.c).
LUA_PAGED_O_FILES := $(patsubst $(BUILD_DIR)/$(BUILD_DIR)/%,$(BUILD_DIR)/%,$(LUA_C_FILES:%.c=$(BUILD_DIR)/%.o)) $(BUILD_DIR)/$(N64)/src/lua_globals.o $(BUILD_DIR)/$(N64)/src/mod_gfx.o $(BUILD_DIR)/$(N64)/src/mod_audio.o $(BUILD_DIR)/$(N64)/src/mod_files.o $(BUILD_DIR)/$(N64)/src/mod_storage.o $(BUILD_DIR)/$(N64)/src/mod_text.o $(BUILD_DIR)/$(N64)/src/moves.o \
                     $(BUILD_DIR)/src/pc/mods/mods_utils.o
$(LUA_PAGED_O_FILES): GAME_CFLAGS += -mlong-calls -include $(N64)/src/lua_names.h
# (some of whose functions call those)
$(BUILD_DIR)/src/pc/lua/utils/smlua_misc_utils.o: GAME_CFLAGS += -mlong-calls
$(LUA_PAGED_O_FILES): $(BUILD_DIR)/n64gen/mod_hooks.c
$(BUILD_DIR)/src/pc/lua/smlua_hooks.o: $(BUILD_DIR)/n64gen/lua_hook_events.inl
$(BUILD_DIR)/n64gen/smlua_cobject_autogen.o $(BUILD_DIR)/n64gen/lua_natives.o: GAME_CFLAGS += -Isrc/pc/lua
# These' strings (names, mostly) not merged with the others paged (n64/sm64.ld): a frame's "texture" was the end of
# one's "djui_hud_render_texture", on a page of its own.
$(LUA_PAGED_O_FILES) $(patsubst %,$(BUILD_DIR)/$(N64)/lua/%.o,lstrlib laotlib lauxlib lbaselib ltablib lmathlib): GAME_CFLAGS += -fno-merge-constants
# coopdx's C and the game's: what a mod's call has them ask of the heap (n64/override/stdlib.h).
$(BUILD_DIR)/src/%.o: GAME_CFLAGS += -DN64_SHARED_C
$(BUILD_DIR)/src/pc/djui/%.o: GAME_CFLAGS += -DN64_MENUS_C

$(BUILD_DIR)/%.o: %.c
	$(compile_game)
$(BUILD_DIR)/%.o: $(BUILD_DIR)/%.c
	$(compile_game)

$(BUILD_DIR)/lua_test/%.o: build/lua_test/%.c $(CFLAGS_STAMP)
	$(compile_game)

$(GU_C_FILES:%.c=$(BUILD_DIR)/%.o): $(BUILD_DIR)/%.o: %.c
	$(compile_game)
$(BUILD_DIR)/pack_mods/%.o: $(N64)/src/mods/%.c $(CFLAGS_STAMP)
	$(call print,Compiling:,$<,$@)
	$(V)$(CC) -c $(GAME_CFLAGS) -G 0 -MMD -MP -MT $@ -MF $(@:.o=.d) -o $@ $<
# Each name they use one the game gives (n64/tools/code_exports.txt), so that any of them can be a pack's.
$(BUILD_DIR)/pack_mods/imports.ok: $(PACK_MOD_O_FILES) $(TOOLS_DIR)/code_exports.txt
	$(V)$(CROSS)nm -u $(PACK_MOD_O_FILES) | awk 'NR == FNR { if (!/^#/) given[$$1] = 1; next } \
	    /^ +U / && !given[$$2] { print "n64/src/mods: " $$2 " is no name the game gives (n64/tools/code_exports.txt)"; bad = 1 } \
	    END { exit bad }' $(TOOLS_DIR)/code_exports.txt - && touch $@
# Each linked by the linker, for the app's test of its own linking (netplay/app/src/convert/code.rs): at 0x80400000, the
# Nth of the game's names at 0x80208000 + 0x1234 N; its strings and constants not merged with their likes, as the app
# places its sections whole. Made by `make pack-mod-tests`.
$(BUILD_DIR)/pack_mods/%.ref.bin: $(BUILD_DIR)/pack_mods/%.o $(TOOLS_DIR)/code_exports.txt $(TOOLS_DIR)/pack_mod_test.ld
	$(V)$(OBJCOPY) $$($(CROSS)readelf -SW $< | sed -n 's/.*\] \(\.rodata[^ ]*\) .* AMS\{0,1\} .*/--set-section-flags \1=alloc,load,readonly,data,contents/p') \
	    $< $(@:.bin=.whole.o)
	$(V)$(LD) -T $(TOOLS_DIR)/pack_mod_test.ld -e 0x80400000 -o $(@:.bin=.elf) $(@:.bin=.whole.o) \
	    $$(awk '!/^#/ { printf "--defsym=%s=0x%x ", $$1, 2149613568 + 4660 * n++ }' $(TOOLS_DIR)/code_exports.txt)
	$(V)$(OBJCOPY) -O binary -j .text $(@:.bin=.elf) $@
pack-mod-tests: $(PACK_MOD_O_FILES:.o=.ref.bin)
.PHONY: pack-mod-tests
$(ULTRA_O_FILES): GAME_CFLAGS = $(ULTRA_CFLAGS)
$(BUILD_DIR)/$(N64)/lib/src/%.o: $(N64)/lib/src/%.c
	$(call print,Compiling:,$<,$@)
	$(V)$(CC) -c $(ULTRA_CFLAGS) -MMD -MP -MT $@ -MF $(BUILD_DIR)/$(N64)/lib/src/$*.d -o $@ $<
$(BUILD_DIR)/$(N64)/lib/%.o: $(N64)/lib/%.s
	$(call print,Assembling:,$<,$@)
	$(V)$(CPP) -P -Wno-trigraphs -D_LANGUAGE_ASSEMBLY $(ULTRA_INC) $< | $(AS) $(ULTRA_ASFLAGS) -MD $(BUILD_DIR)/$(N64)/lib/$*.d -o $@

$(BUILD_DIR)/%.o: %.s
	$(call print,Assembling:,$<,$@)
	$(V)$(CPP) $(CPPFLAGS) $< | $(AS) $(ASFLAGS) -MD $(BUILD_DIR)/$*.d -o $@
$(BUILD_DIR)/n64gen/%.o: $(BUILD_DIR)/n64gen/%.s
	$(call print,Assembling:,$<,$@)
	$(V)$(AS) $(ASFLAGS) -o $@ $<

$(BUILD_DIR)/rsp/%.bin $(BUILD_DIR)/rsp/%_data.bin: $(N64)/rsp/%.s
	$(call print,Assembling:,$<,$@)
	$(V)cd $(N64) && $(CURDIR)/$(RSPASM) -sym $(CURDIR)/$@.sym $(RSPASMFLAGS) -strequ CODE_FILE $(CURDIR)/$(BUILD_DIR)/rsp/$*.bin \
	    -strequ DATA_FILE $(CURDIR)/$(BUILD_DIR)/rsp/$*_data.bin rsp/$*.s

# F3DEX3 without its occlusion plane (its F3DEX3_BrZ_NOC), which needs a current armips for its macros.
$(BUILD_DIR)/rsp/f3dex3.bin $(BUILD_DIR)/rsp/f3dex3_data.bin: $(N64)/rsp/f3dex3/f3dex3.s $(wildcard $(N64)/rsp/f3dex3/rsp/*)
	$(call print,Assembling:,$<,$@)
	$(V)cd $(N64)/rsp/f3dex3 && $(CURDIR)/$(F3DEX3_RSPASM) -strequ ID_STR "F3DEX3_BrZ_NOC_B by Sauraen & Yoshitaka Yasumoto/Nintendo" \
	    -strequ CODE_FILE $(CURDIR)/$(BUILD_DIR)/rsp/f3dex3.bin -strequ DATA_FILE $(CURDIR)/$(BUILD_DIR)/rsp/f3dex3_data.bin \
	    -equ CFG_NO_OCCLUSION_PLANE 1 -equ CFG_G_BRANCH_W 0 -equ CFG_PROFILING_A 0 -equ CFG_PROFILING_B 0 -equ CFG_PROFILING_C 0 \
	    f3dex3.s -sym2 $(CURDIR)/$(BUILD_DIR)/rsp/f3dex3.bin.sym

# -Umips: the MIPS preprocessor defines it, which would turn OUTPUT_ARCH (mips) into OUTPUT_ARCH (1).
$(BUILD_DIR)/sm64.ld: $(LD_SCRIPT) $(N64)/regions.h
	$(V)$(CPP) $(CPPFLAGS) -Umips -DBUILD_DIR=$(BUILD_DIR) -MMD -MP -MT $@ -MF $@.d -o $@ $<

$(BUILD_DIR)/libultra.a: $(ULTRA_O_FILES)
	$(V)$(AR) rcs -o $@ $^
	$(V)$(TOOLS_DIR)/patch_elf_32bit $@
$(BUILD_DIR)/libgoddard.a: $(GODDARD_O_FILES)
	$(V)$(AR) rcs -o $@ $^

# Linked twice: first for which functions and variables the game has and how big they are, their order the linker's own, then
# with those frames use each at its place in the caches (n64/code_places.txt, n64/data_places.txt: n64/tools/icache).
# The files before the script, which names some of them: it would have those first, and the strings they share merged to
# another size. $(1): the directory their orders are in (n64/sm64.ld includes them), $(2): the map, $(3): the ELF
ORDERS := code data small sbss bss
link_game = $(V)$(LD) -L $(1) -L $(BUILD_DIR) --no-check-sections --gc-sections $(addprefix -R ,$(SEG_FILES)) \
	    $(MAIN_O_FILES) $(MIO0_OBJ_FILES) $(BUILD_DIR)/n64gen/characters.bin.o --start-group -lultra -lgoddard $(LIBGCC) --end-group \
	    -T $(N64)/undefined_syms.txt -T $(BUILD_DIR)/sm64.ld -Map $(2) -o $(3)
$(ELF): $(MAIN_O_FILES) $(MIO0_OBJ_FILES) $(SEG_FILES) $(BUILD_DIR)/sm64.ld $(N64)/undefined_syms.txt \
        $(BUILD_DIR)/libultra.a $(BUILD_DIR)/libgoddard.a $(BUILD_DIR)/n64gen/characters.bin.o \
        $(N64)/code_places.txt $(N64)/data_places.txt $(TOOLS_DIR)/icache/order.py
	@printf "Linking ELF file: %s\n" "$@"
	$(V)mkdir -p $(BUILD_DIR)/first $(BUILD_DIR)/second && touch $(ORDERS:%=$(BUILD_DIR)/first/%_order.ld)
	$(call link_game,$(BUILD_DIR)/first,$(BUILD_DIR)/first/$(TARGET).map,$(BUILD_DIR)/first/$(TARGET).elf)
	$(V)$(PYTHON) $(TOOLS_DIR)/icache/order.py $(BUILD_DIR)/first/$(TARGET).map $(N64)/code_places.txt $(N64)/data_places.txt $(BUILD_DIR)/second
	$(call link_game,$(BUILD_DIR)/second,$(BUILD_DIR)/$(TARGET).map,$@)

$(ROM): $(ELF) $(CHAR_PACK_FILE) $(CHAR_STAMP) $(BUILD_DIR)/pack_mods/imports.ok
	$(call print,Building ROM:,$<,$@)
	$(V)$(OBJCOPY) --pad-to=0x800000 --gap-fill=0xFF $< $(@:.z64=.bin) -O binary
	$(V)$(N64CKSUM) $(@:.z64=.bin) $@
ifneq ($(N64_CHARACTERS),)
	$(V)$(CHARACTERS_PY) append $@ $(CHAR_PACK_FILE) $@
endif

# The release's patch (n64/tools/release.sh): from Super Mario 64 (USA) to this build, which players apply to
# their own ROM. Not named like the ROM: emulators such as Ares apply a .bps named like the ROM to it when
# loading it.
patch: $(BUILD_DIR)/sm64coopdx-console.bps
$(BUILD_DIR)/sm64coopdx-console.bps: $(ROM) $(BASEROM) $(TOOLS_DIR)/bps.py
	$(V)$(PYTHON) $(TOOLS_DIR)/bps.py create $(BASEROM) $(ROM) $@

# Compile everything, keep going, and list what fails: the port's to-do list.
compile-check: $(O_FILES) $(ULTRA_O_FILES) $(GODDARD_O_FILES)

# The test build's options aren't in its file names: its script is compiled each time (and the paging test's code).
AUTOPLAY_OBJS := $(foreach file,autoplay paging_test costs,$(BUILD_DIR)/$(N64)/src/$(file).o)
$(AUTOPLAY_OBJS): GAME_CFLAGS += $(AUTOPLAY_CFLAGS)
$(AUTOPLAY_OBJS): FORCE
FORCE:

.PHONY: all clean default compile-check patch FORCE
.SECONDARY:
MAKEFLAGS += --no-builtin-rules
-include $(DEP_FILES)
print-% : ; $(info $* is a $(flavor $*) variable set to [$($*)]) @true
