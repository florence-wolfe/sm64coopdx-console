/* An asset segment (n64/Makefile): its data, read-only too, in one section at its region's address
 * (--section-start, n64/regions.h), for n64/src/segments.c to load whole. */
SECTIONS
{
    .data : { *(.data*) *(.rodata*) *(.sdata*) *(.bss*) *(COMMON) }
    /DISCARD/ : { *(*) }
}
