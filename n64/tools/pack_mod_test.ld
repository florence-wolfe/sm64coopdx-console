/* The test of the app's linking of a mod's code (netplay/app/src/convert/code.rs): a built-in mod's pack object
 * linked at 0x80400000 as the app lays it out, its instructions, read-only data and data, padded to 16, then its
 * zeroed bytes (n64/Makefile's pack_mods/NAME.ref.bin). */
SECTIONS {
    . = 0x80400000;
    .text : { *(.text*) *(.rodata*) *(.data*) . = ALIGN(16); }
    .bss : { *(.bss*) }
    /DISCARD/ : { *(.MIPS.abiflags) *(.reginfo) *(.pdr) *(.comment) *(.gnu.attributes) *(.mdebug*) }
}
