OUTPUT_ARCH (mips)

/* The console build's linker script (n64/Makefile), from the decomp's (n64/sm64.decomp.ld).
 *
 * RAM, from the bottom: the code and every asset coopdx keeps in RAM all the time (behaviors, level
 * scripts, geo layouts, Mario's animations; it uses their addresses as plain pointers), loaded at boot
 * (the boot code copies the first megabyte, n64/asm/entry.s the rest); then the buffers; then the heap
 * (malloc, n64/src/libc.c); then the regions the levels load their assets into (n64/regions.h); and the
 * frame buffers at the top. The ROM: the boot code, that RAM image, then the compressed asset segments,
 * the sound data and the characters' pack, which the game reads from the ROM as it goes.
 *
 * The link leaves out the code and data nothing refers to (--gc-sections, n64/Makefile), so what's placed
 * here by its file, which nothing refers to by name (the boot code, the entry, the asset segments, the
 * sound data and the buffers), is kept (KEEP). */
#include "n64/regions.h"
#include "n64/lua/laottable.h"

#define BEGIN_SEG(name, addr) \
    _##name##SegmentStart = ADDR(.name); \
    _##name##SegmentRomStart = __romPos; \
    .name (addr) : AT(__romPos)

#define END_SEG(name) \
    _##name##SegmentEnd = ADDR(.name) + SIZEOF(.name); \
    _##name##SegmentRomEnd = __romPos + SIZEOF(.name); \
    __romPos += SIZEOF(.name);

#define BEGIN_NOLOAD(name) \
    _##name##SegmentNoloadStart = ADDR(.name.noload); \
    .name.noload (NOLOAD) :

#define END_NOLOAD(name) \
    _##name##SegmentNoloadEnd = ADDR(.name.noload) + SIZEOF(.name.noload);

/* A segment vanilla loads raw (LOAD_RAW, EXECUTE): here it's in RAM from boot, and its loads do
 * nothing (src/game/memory.h), but the level scripts still name it. */
#define RAM_SEG(name) \
    _##name##SegmentRomStart = 0; \
    _##name##SegmentRomEnd = 0;

#define MIO0_SEG(name, segAddr) \
    BEGIN_SEG(name##_mio0, segAddr) \
    { \
        KEEP(BUILD_DIR/bin/name.mio0.o(.data)); \
        . = ALIGN(0x10); \
    } \
    END_SEG(name##_mio0)

#define STANDARD_LEVEL(name) \
    BEGIN_SEG(name##_segment_7, 0x07000000) \
    { \
        KEEP(BUILD_DIR/levels/name/leveldata.mio0.o(.data)); \
        . = ALIGN(0x10); \
    } \
    END_SEG(name##_segment_7) \
    RAM_SEG(name)

#define STANDARD_OBJECTS(name, segAddr) \
    BEGIN_SEG(name##_mio0, segAddr) \
    { \
        KEEP(BUILD_DIR/actors/name.mio0.o(.data)); \
        . = ALIGN(0x10); \
    } \
    END_SEG(name##_mio0) \
    RAM_SEG(name##_geo)

/* The Mario head's (the title screen's, libgoddard's) data that's only read, by its code (its animations and the
 * lists it's made of): paged, as its code is (calling the game's long, n64/Makefile, and called long from it,
 * src/goddard/renderer.h). */
#define GODDARD_PAGED *libgoddard.a:anim_*.o *libgoddard.a:dynlist_mario_*.o *libgoddard.a:dynlists_*.o \
                      *libgoddard.a:dynlist_test_cube.o *libgoddard.a:dynlist_unused.o

/* coopdx's Lua (src/pc/lua, but of its utils only the animations'), its names' table's lookup, and what it only reads
 * (its objects' fields are a table C lets it write): paged too, with what Lua's runtime has that isn't called often
 * (LUA_COLD: its libraries, its errors, what loads a script, long lists; called long, n64/lua/luaconf.h's LUAI_COLD). What it writes
 * is the game's. */
#define LUA_COLD *n64/lua/lstrlib.o *n64/lua/laotlib.o *n64/lua/lauxlib.o *n64/lua/lbaselib.o *n64/lua/ltablib.o \
                 *n64/lua/lmathlib.o *n64/lua/lutf8lib.o *n64/lua/lundump.o *n64/lua/ldump.o *n64/lua/ldebug.o *n64/lua/lrows.o
#define LUA_PAGED LUA_COLD *src/pc/lua/smlua*.o *packets/packet_lua_*.o *smlua_cobject_autogen.o *lua_natives.o *lua_globals.o *mods_utils.o *mod_gfx.o *mod_audio.o *mod_files.o *mod_storage.o *mod_text.o *mod_menu.o *n64/src/moves.o *src/chat.o *chat_commands.o *packet_chat.o *packet_global_popup.o *djui_chat_message.o *extended_bank.o *smlua_anim_utils.o *smlua_deprecated.o

/* The game's seldom done, paged after all of that, whose places in the caches stay what they are (what it writes is the game's too) */
#define PAGED_LAST *n64/src/letter.o *n64/src/hack_save.o

/* What isn't the code segment's: the boot code, the buffers, the ROM-only data and what's paged. */
#define NOT_MAIN *rom_header.o *boot.o *zbuffer.o *buffers.o *gfx_output_buffer.o *framebuffers.o \
                 *sound_data.o *.mio0.o *characters.bin.o *mario_anim_data.o *object_anims.o *builtin_names.o *n64gen/anywhere.o GODDARD_PAGED

SECTIONS
{
    __romPos = 0;

    BEGIN_SEG(boot, 0x04000000)
    {
        KEEP(BUILD_DIR/n64/asm/rom_header.o(.text));
        KEEP(BUILD_DIR/n64/asm/boot.o(.text));
    }
    END_SEG(boot)

    /* The boot code copies the ROM's first megabyte after itself to the entry point. */
    BEGIN_SEG(main, 0x80000400) SUBALIGN(16)
    {
        KEEP(BUILD_DIR/n64/asm/entry.o(.text));
        /* Lua's functions for mods' compiled code (n64/lua/laottable.c), at the address packs' has (LAOT_TABLE) */
        . = LAOT_TABLE - 0x80000400;
        *(.laot_table)
        /* the code frames run, each function at its place in the instruction cache (n64/code_places.txt), and between them
           what they don't: in the order n64/tools/icache/order.py makes, none in the link it makes it from (n64/Makefile) */
        INCLUDE code_order.ld
        EXCLUDE_FILE(NOT_MAIN *libgoddard.a:* LUA_PAGED PAGED_LAST) *(.text*); /* the Mario head's code paged */
        __n64_text_end = .; /* for n64/src/n64_main.c's backtraces */
        /* The strings first, which the linker merges: as big in both links. */
        EXCLUDE_FILE(NOT_MAIN LUA_PAGED PAGED_LAST) *(.rodata*.str* .rodata*.cst*);
        /* and the variables frames use, each at its place in the data cache (n64/data_places.txt), as in the parts after */
        INCLUDE data_order.ld
        EXCLUDE_FILE(NOT_MAIN *smlua_cobject_autogen.o PAGED_LAST) *(.data*);
        EXCLUDE_FILE(NOT_MAIN LUA_PAGED PAGED_LAST) *(.rodata*);
        . = ALIGN(0x10);
    }
    END_SEG(main)
    /* Small data (n64/Makefile's -G 8), here and the noload's .sbss right after: $gp (entry.s, each thread's context,
       osCreateThread) points into the middle of 64 KB from its start, which each reaches. In a section of its own, as
       main's puts each variable 16 bytes from the last (SUBALIGN): those used together are in the same 16 bytes, which
       the data cache has as one line. */
    BEGIN_SEG(small, ADDR(.main) + SIZEOF(.main))
    {
        _gp = . + 0x7FF0;
        INCLUDE small_order.ld
        EXCLUDE_FILE(NOT_MAIN) *(.sdata*);
        /* C constructors (coopdx's AT_STARTUP), which n64/src/n64_main.c runs: no C runtime does here */
        . = ALIGN(4);
        __init_array_start = .;
        KEEP(*(.init_array*))
        KEEP(*(.ctors*))
        __init_array_end = .;
        . = ALIGN(0x10);
    }
    END_SEG(small)
    BEGIN_NOLOAD(main)
    {
        INCLUDE sbss_order.ld
        EXCLUDE_FILE(NOT_MAIN) *(.sbss*);
        INCLUDE bss_order.ld
        EXCLUDE_FILE(NOT_MAIN) *(.bss*);
        EXCLUDE_FILE(NOT_MAIN) *(COMMON);
        EXCLUDE_FILE(NOT_MAIN) *(.scommon);
        . = ALIGN(0x40);
    }
    END_NOLOAD(main)

    /* coopdx zero-initializes its buffers, so they're in .data; entry.s zeroes them with the bss. */
    BEGIN_NOLOAD(buffers)
    {
        . += 0x1800; /* (what's after it at the places in the data cache it had with the depths here, 0x25800) */
        KEEP(BUILD_DIR/src/buffers/buffers.o(.data* .bss*));
        . = ALIGN(0x40);
        KEEP(BUILD_DIR/src/buffers/gfx_output_buffer.o(.data* .bss*));
        . = ALIGN(0x40);
    }
    END_NOLOAD(buffers)

    _heapStart = _buffersSegmentNoloadEnd;
    _heapEnd = REGION_02;

    . = REGION_ZBUFFER;
    BEGIN_NOLOAD(zbuffer)
    {
        KEEP(BUILD_DIR/src/buffers/zbuffer.o(.data* .bss*));
    }
    END_NOLOAD(zbuffer)

    . = REGIONS_END;
    BEGIN_NOLOAD(framebuffers)
    {
        KEEP(BUILD_DIR/src/buffers/framebuffers.o(.data* .bss*));
    }
    END_NOLOAD(framebuffers)

    /* Code and data paged in from the cartridge as they're run or read (n64/src/paging.c): at its window
     * (n64/src/paging.h's N64_PAGED_BASE), which the TLB maps, read-only: the sections named for it, in their
     * names' order, Mario's animations, the Mario head's code and data, and coopdx's Lua's. */
    BEGIN_SEG(paged, 0x7F000000)
    {
        KEEP(*(SORT(.paged.*)));
        KEEP(BUILD_DIR/assets/mario_anim_data.o(.data* .rodata*));
        *libgoddard.a:*(.text*);
        *libgoddard.a:anim_*.o(.data* .rodata*);
        *libgoddard.a:dynlist_mario_*.o(.data* .rodata*);
        *libgoddard.a:dynlists_*.o(.data* .rodata*);
        *libgoddard.a:dynlist_test_cube.o(.data* .rodata*);
        *libgoddard.a:dynlist_unused.o(.data* .rodata*);
#include "n64/lua_paged_functions.ld"
        LUA_PAGED(.text* .rodata*);
        *smlua_cobject_autogen.o(.data*);
        *(.lua_globals);
        KEEP(BUILD_DIR/object_anims.o(.data* .rodata*)); /* those of vanilla's objects for mods' (n64/tools/object_anims.py) */
        KEEP(BUILD_DIR/n64gen/builtin_names.o(.data* .rodata*)); /* the names a mod's level may have (n64/tools/builtin_names.py) */
        *n64gen/anywhere.o(.data* .rodata*); /* vanilla's objects' collision and paths (n64/tools/anywhere.py) */
        *(.object_collisions); /* and the former's table (src/pc/lua/utils/smlua_collision_utils.c) */
        *n64/src/letter.o(.text* .rodata* .data*);
        *n64/src/hack_save.o(.text* .rodata* .data*);
    }
    END_SEG(paged)

    /* The ROM-only data: the compressed asset segments (the address is their segment's, which only
     * names it: n64/src/segments.c loads it into its region) and the sound data. */
    MIO0_SEG(segment2, 0x02000000)
    STANDARD_OBJECTS(group0,  0x04000000)
    STANDARD_OBJECTS(common0, 0x08000000)
    STANDARD_OBJECTS(common1, 0x03000000)
    STANDARD_OBJECTS(custom0, 0x1A000000)
    BEGIN_SEG(intro_segment_7, 0x07000000)
    {
        KEEP(BUILD_DIR/levels/intro/leveldata.mio0.o(.data));
        . = ALIGN(0x10);
    }
    END_SEG(intro_segment_7)
    MIO0_SEG(debug_level_select, 0x07000000)
    MIO0_SEG(title_screen_bg, 0x0A000000)
    BEGIN_SEG(menu_segment_7, 0x07000000)
    {
        KEEP(BUILD_DIR/levels/menu/leveldata.mio0.o(.data));
        . = ALIGN(0x10);
    }
    END_SEG(menu_segment_7)

    MIO0_SEG(water_skybox, 0x0A000000)
    MIO0_SEG(ccm_skybox, 0x0A000000)
    MIO0_SEG(clouds_skybox, 0x0A000000)
    MIO0_SEG(bitfs_skybox, 0x0A000000)
    MIO0_SEG(wdw_skybox, 0x0A000000)
    MIO0_SEG(cloud_floor_skybox, 0x0A000000)
    MIO0_SEG(ssl_skybox, 0x0A000000)
    MIO0_SEG(bbh_skybox, 0x0A000000)
    MIO0_SEG(bitdw_skybox, 0x0A000000)
    MIO0_SEG(bits_skybox, 0x0A000000)

    MIO0_SEG(fire, 0x09000000)
    MIO0_SEG(spooky, 0x09000000)
    MIO0_SEG(generic, 0x09000000)
    MIO0_SEG(water, 0x09000000)
    MIO0_SEG(sky, 0x09000000)
    MIO0_SEG(snow, 0x09000000)
    MIO0_SEG(cave, 0x09000000)
    MIO0_SEG(machine, 0x09000000)
    MIO0_SEG(mountain, 0x09000000)
    MIO0_SEG(grass, 0x09000000)
    MIO0_SEG(outside, 0x09000000)
    MIO0_SEG(inside, 0x09000000)
    MIO0_SEG(vanilla_objects, 0x09000000) /* n64/segments/vanilla_objects.c */
    MIO0_SEG(effect, 0x0B000000)

#define STUB_LEVEL(_0, _1, _2, _3, _4, _5, _6, _7, _8)
#define DEFINE_LEVEL(_0, _1, _2, folder, _4, _5, _6, _7, _8, _9, _10) STANDARD_LEVEL(folder)

    #include "levels/level_defines.h"

#undef STUB_LEVEL
#undef DEFINE_LEVEL

    STANDARD_OBJECTS(group1,  0x05000000)
    STANDARD_OBJECTS(group2,  0x05000000)
    STANDARD_OBJECTS(group3,  0x05000000)
    STANDARD_OBJECTS(group4,  0x05000000)
    STANDARD_OBJECTS(group5,  0x05000000)
    STANDARD_OBJECTS(group6,  0x05000000)
    STANDARD_OBJECTS(group7,  0x05000000)
    STANDARD_OBJECTS(group8,  0x05000000)
    STANDARD_OBJECTS(group9,  0x05000000)
    STANDARD_OBJECTS(group10, 0x05000000)
    STANDARD_OBJECTS(group11, 0x05000000)
    STANDARD_OBJECTS(group12, 0x06000000)
    STANDARD_OBJECTS(group13, 0x06000000)
    STANDARD_OBJECTS(group14, 0x06000000)
    STANDARD_OBJECTS(group15, 0x06000000)
    STANDARD_OBJECTS(group16, 0x06000000)
    STANDARD_OBJECTS(group17, 0x06000000)

    /* The sound data's addresses are its ROM addresses, which the audio code DMAs from. */
    BEGIN_SEG(assets, __romPos)
    {
        KEEP(BUILD_DIR/n64/src/sound_data.o(.data*));
        . = ALIGN(0x10);
    }
    END_SEG(assets)

    /* The ROM's own character pack, coopdx's other four, which n64/src/characters.c reads into its pool as players
     * pick them (the address only names it). The last thing in the ROM: it ends with a pack's end mark, where the
     * next pack goes (n64/tools/characters.py append), and the game reads on from there. */
    BEGIN_SEG(n64_characters, 0x1F000000)
    {
        KEEP(BUILD_DIR/n64gen/characters.bin.o(.data));
    }
    END_SEG(n64_characters)

    RAM_SEG(entry)
    RAM_SEG(behavior)
    RAM_SEG(scripts)
    RAM_SEG(intro)
    RAM_SEG(menu)
    RAM_SEG(engine)
    RAM_SEG(goddard)
    RAM_SEG(gd_dynlists)

    /* line numbers for profile builds (-g, n64/Makefile); not loaded, so not in the ROM */
    .debug_info 0 : { *(.debug_info) }
    .debug_abbrev 0 : { *(.debug_abbrev) }
    .debug_line 0 : { *(.debug_line) }
    .debug_line_str 0 : { *(.debug_line_str) }
    .debug_str 0 : { *(.debug_str) }
    .debug_aranges 0 : { *(.debug_aranges) }
    .debug_ranges 0 : { *(.debug_ranges) }
    .debug_rnglists 0 : { *(.debug_rnglists) }
    .debug_loc 0 : { *(.debug_loc) }
    .debug_loclists 0 : { *(.debug_loclists) }
    .debug_frame 0 : { *(.debug_frame) }

    /DISCARD/ :
    {
        *(*);
    }

    ASSERT(_framebuffersSegmentNoloadEnd <= 0x80800000, "Error: the frame buffers run past the end of RAM.")
    ASSERT(_heapStart + 0x80000 <= _heapEnd, "Error: under 512 KB of heap.")
}
