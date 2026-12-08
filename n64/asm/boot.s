/* The ROM's boot code (IPL3, ROM 0x40-0x1000), copied from baserom.us.z64 by n64/Makefile: the CIC
 * chip checks it, so it stays byte for byte vanilla's. Replaces the decomp's boot.s and ipl3_font.s. */
.section .text, "ax"
.incbin "ipl3.bin"
