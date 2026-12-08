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

DEFINES := VERSION_US=1 F3D_OLD=1 NON_MATCHING=1 AVOID_UB=1 _FINALROM=1 USE_EXT_RAM=1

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
ROM_ASSETS     := $(PYTHON) $(TOOLS_DIR)/rom_assets.py

#==============================================================================#
# Sources                                                                      #
#==============================================================================#

BUILD_DIR := build/n64
ROM       := $(BUILD_DIR)/$(TARGET).z64
ELF       := $(BUILD_DIR)/$(TARGET).elf
LD_SCRIPT := $(N64)/sm64.ld
MIO0_DIR  := $(BUILD_DIR)/bin
ACTOR_DIR := actors
LEVEL_DIRS := $(patsubst levels/%,%,$(dir $(wildcard levels/*/header.h)))

# coopdx's game code and data, without its PC platform (src/pc), and the console platform (n64/).
SRC_DIRS := src/engine src/game src/audio src/menu src/buffers actors levels bin assets \
            $(N64)/src $(N64)/asm $(N64)/lib
BIN_DIRS := bin
ULTRA_SRC_DIRS := $(N64)/lib/src $(N64)/lib/src/math $(N64)/lib/asm $(N64)/lib/data
GODDARD_SRC_DIRS := src/goddard src/goddard/dynlists

include Makefile.split

LEVEL_C_FILES   := $(wildcard levels/*/leveldata.c) $(wildcard levels/*/script.c) $(wildcard levels/*/geo.c)
C_FILES         := $(filter-out src/menu/ingame_text.c,$(foreach dir,$(SRC_DIRS),$(wildcard $(dir)/*.c))) \
                   $(LEVEL_C_FILES) data/behavior_data.c data/behavior_table.c $(BUILD_DIR)/n64gen/ingame_text.c \
                   $(BUILD_DIR)/assets/mario_anim_data.c $(BUILD_DIR)/assets/demo_data.c
S_FILES         := $(foreach dir,$(SRC_DIRS),$(wildcard $(dir)/*.s))
ULTRA_C_FILES   := $(foreach dir,$(ULTRA_SRC_DIRS),$(wildcard $(dir)/*.c))
ULTRA_S_FILES   := $(foreach dir,$(ULTRA_SRC_DIRS),$(wildcard $(dir)/*.s))
GODDARD_C_FILES := $(foreach dir,$(GODDARD_SRC_DIRS),$(wildcard $(dir)/*.c))

O_FILES := $(foreach file,$(C_FILES),$(BUILD_DIR)/$(file:.c=.o)) \
           $(foreach file,$(S_FILES),$(BUILD_DIR)/$(file:.s=.o))
O_FILES := $(patsubst $(BUILD_DIR)/$(BUILD_DIR)/%,$(BUILD_DIR)/%,$(O_FILES))
ULTRA_O_FILES   := $(foreach file,$(ULTRA_S_FILES),$(BUILD_DIR)/$(file:.s=.o)) \
                   $(foreach file,$(ULTRA_C_FILES),$(BUILD_DIR)/$(file:.c=.o))
GODDARD_O_FILES := $(foreach file,$(GODDARD_C_FILES),$(BUILD_DIR)/$(file:.c=.o))

DEP_FILES := $(O_FILES:.o=.d) $(ULTRA_O_FILES:.o=.d) $(GODDARD_O_FILES:.o=.d) $(BUILD_DIR)/sm64.ld.d

#==============================================================================#
# Flags                                                                        #
#==============================================================================#

C_DEFINES := $(foreach d,$(DEFINES),-D$(d))

# coopdx's game code: n64/override first (console versions of its PC headers), its own include/,
# then the decomp's headers it no longer has (n64/include: PR/os.h, R4300.h, rcp.h, ...).
GAME_INCLUDE_DIRS := $(N64)/override include $(BUILD_DIR) $(BUILD_DIR)/include src . sound include/libc \
                     $(N64)/include lib/lua/include
GAME_INC := $(foreach i,$(GAME_INCLUDE_DIRS),-I$(i)) $(C_DEFINES)
# libultra: the decomp's headers only.
ULTRA_INCLUDE_DIRS := $(N64)/include $(N64)/include/libc $(BUILD_DIR) $(N64)/lib/src .
ULTRA_INC := $(foreach i,$(ULTRA_INCLUDE_DIRS),-I$(i)) $(C_DEFINES)

# -nostdinc keeps the host's C library out; GCC's own freestanding headers (stdint.h, stdbool.h) come
# after the project's.
GCC_INCLUDE := $(shell $(CC) -print-file-name=include)
TARGET_CFLAGS := -nostdinc -isystem $(GCC_INCLUDE) -DTARGET_N64 -D_LANGUAGE_C
ARCH_CFLAGS := -G 0 -mno-shared -march=vr4300 -mfix4300 -mabi=32 -mhard-float -mdivide-breaks \
               -fno-stack-protector -fno-common -fno-zero-initialized-in-bss -fno-PIC -mno-abicalls \
               -fno-strict-aliasing -fno-inline-functions -ffreestanding -fwrapv -fno-builtin
OPT_FLAGS := -O2
GAME_CFLAGS  = $(OPT_FLAGS) $(TARGET_CFLAGS) $(ARCH_CFLAGS) -std=gnu11 -w $(GAME_INC) -include $(N64)/port.h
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

ALL_DIRS := $(BUILD_DIR) $(addprefix $(BUILD_DIR)/,$(SRC_DIRS) $(GODDARD_SRC_DIRS) $(ULTRA_SRC_DIRS) \
            $(BIN_DIRS) $(TEXTURE_DIRS) $(addprefix levels/,$(LEVEL_DIRS)) data sound rsp include text/us \
            rom_assets n64gen) $(MIO0_DIR)
DUMMY != mkdir -p $(ALL_DIRS)

$(BUILD_DIR)/$(N64)/lib/rsp.o: $(BUILD_DIR)/rsp/rspboot.bin $(BUILD_DIR)/rsp/fast3d.bin $(BUILD_DIR)/rsp/audio.bin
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
                                 $(BUILD_DIR)/sound/sequences.bin.inc.c $(BUILD_DIR)/sound/bank_sets.inc.c

# coopdx's menu text arrays have a placeholder initializer and are filled from the ROM at runtime; the
# console's copy leaves them uninitialized so that their ROM asset lines define them.
$(BUILD_DIR)/n64gen/ingame_text.c: src/menu/ingame_text.c
	$(V)sed -E 's/ = \{ 0xFF \};/;/; s|#include "ingame_text.h"|#include "menu/ingame_text.h"|' $< > $@

# Mario's animations and the demos' inputs: coopdx's converters, their ROM data filled in. coopdx reads
# both from RAM (gMarioAnims, gDemoInputs), so they're in the code segment rather than ROM-only.
$(BUILD_DIR)/assets/mario_anim_data.c: $(wildcard assets/anims/*.inc.c) tools/mario_anims_converter.py $(BASEROM)
	$(V)$(PYTHON) tools/mario_anims_converter.py > $@.raw
	$(V)$(PYTHON) $(TOOLS_DIR)/fill_struct_assets.py $(BASEROM) $@.raw $@
$(BUILD_DIR)/assets/demo_data.c: assets/demo_data.json tools/demo_data_converter.py $(BASEROM)
	$(V)$(PYTHON) tools/demo_data_converter.py assets/demo_data.json $(GAME_INC) > $@.raw
	$(V)$(PYTHON) $(TOOLS_DIR)/fill_struct_assets.py $(BASEROM) $@.raw $@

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

$(BUILD_DIR)/%.elf: $(BUILD_DIR)/%.o
	$(call print,Linking ELF file:,$<,$@)
	$(V)$(LD) -e 0 -Ttext=$(SEGMENT_ADDRESS) -Map $@.map -o $@ $<
.SECONDEXPANSION:
$(BUILD_DIR)/levels/%/leveldata.elf: $(BUILD_DIR)/levels/%/leveldata.o $(BUILD_DIR)/bin/$$(TEXTURE_BIN).elf
	$(call print,Linking ELF file:,$<,$@)
	$(V)$(LD) -e 0 -Ttext=$(SEGMENT_ADDRESS) -Map $@.map --just-symbols=$(BUILD_DIR)/bin/$(TEXTURE_BIN).elf -o $@ $<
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
# n64/tools/rom_assets.py writes into a header that the compile includes first.
define compile_game
	$(call print,Compiling:,$<,$@)
	$(V)$(CC) -E $(GAME_CFLAGS) -DROM_ASSETS_SCAN -o $(BUILD_DIR)/rom_assets/$(subst /,_,$*).i $<
	$(V)$(ROM_ASSETS) $(BASEROM) $(BUILD_DIR)/rom_assets/$(subst /,_,$*).i $(BUILD_DIR)/rom_assets/$(subst /,_,$*).h
	$(V)$(CC) -c $(GAME_CFLAGS) -MMD -MP -MT $@ -MF $(BUILD_DIR)/$*.d \
	    -include $(BUILD_DIR)/rom_assets/$(subst /,_,$*).h -o $@ $<
endef

$(BUILD_DIR)/%.o: %.c
	$(compile_game)
$(BUILD_DIR)/%.o: $(BUILD_DIR)/%.c
	$(compile_game)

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

$(BUILD_DIR)/rsp/%.bin $(BUILD_DIR)/rsp/%_data.bin: $(N64)/rsp/%.s
	$(call print,Assembling:,$<,$@)
	$(V)cd $(N64) && $(CURDIR)/$(RSPASM) -sym $(CURDIR)/$@.sym $(RSPASMFLAGS) -strequ CODE_FILE $(CURDIR)/$(BUILD_DIR)/rsp/$*.bin \
	    -strequ DATA_FILE $(CURDIR)/$(BUILD_DIR)/rsp/$*_data.bin rsp/$*.s

$(BUILD_DIR)/sm64.ld: $(LD_SCRIPT)
	$(V)$(CPP) $(CPPFLAGS) -DBUILD_DIR=$(BUILD_DIR) -MMD -MP -MT $@ -MF $@.d -o $@ $<

$(BUILD_DIR)/libultra.a: $(ULTRA_O_FILES)
	$(V)$(AR) rcs -o $@ $^
	$(V)$(TOOLS_DIR)/patch_elf_32bit $@
$(BUILD_DIR)/libgoddard.a: $(GODDARD_O_FILES)
	$(V)$(AR) rcs -o $@ $^

$(ELF): $(O_FILES) $(MIO0_OBJ_FILES) $(SEG_FILES) $(BUILD_DIR)/sm64.ld $(N64)/undefined_syms.txt \
        $(BUILD_DIR)/libultra.a $(BUILD_DIR)/libgoddard.a
	@printf "Linking ELF file: %s\n" "$@"
	$(V)$(LD) -L $(BUILD_DIR) -T $(N64)/undefined_syms.txt -T $(BUILD_DIR)/sm64.ld -Map $(BUILD_DIR)/$(TARGET).map \
	    --no-check-sections $(addprefix -R ,$(SEG_FILES)) -o $@ $(O_FILES) -lultra -lgoddard $(LIBGCC)

$(ROM): $(ELF)
	$(call print,Building ROM:,$<,$@)
	$(V)$(OBJCOPY) --pad-to=0x800000 --gap-fill=0xFF $< $(@:.z64=.bin) -O binary
	$(V)$(N64CKSUM) $(@:.z64=.bin) $@

# Compile everything, keep going, and list what fails: the port's to-do list.
compile-check: $(O_FILES) $(ULTRA_O_FILES) $(GODDARD_O_FILES)

.PHONY: all clean default compile-check
.SECONDARY:
MAKEFLAGS += --no-builtin-rules
-include $(DEP_FILES)
print-% : ; $(info $* is a $(flavor $*) variable set to [$($*)]) @true
