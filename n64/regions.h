/* Where the console keeps the game's assets in RAM.
 *
 * coopdx's code uses an asset's address as a plain pointer: on PC every asset is in memory all the time.
 * Vanilla's assets don't all fit in the console's 8 MB at once, so, as in vanilla, a level loads the
 * ones it uses, a segment's worth at a time (the level scripts' LOAD_MIO0s): here each segment number
 * has a fixed region of RAM, and each segment's assets are linked at its region's address
 * (n64/Makefile), so their pointers are right whenever their segment is loaded
 * (n64/src/segments.c).
 *
 * A region holds the largest of its segments, with some room to spare; the build checks they fit.
 * They're at the top of RAM, below the frame buffers; the heap is between the code and them
 * (n64/sm64.ld). Segment number 0x1A is coopdx's error model (actors/custom0), which only the console loads
 * (levels/scripts.c); from REGION_1B, the character pool, which the characters but Mario are loaded into as
 * players pick them (n64/src/characters.c). Read by the Makefile too: one define a line. */
#ifndef REGIONS_H
#define REGIONS_H

#define REGION_02 0x804EA000 /* segment2: the HUD and font, 0x1CB30 */
#define REGION_ZBUFFER 0x80508000 /* the RDP's depths, 0x25800: in a megabyte of its own from the CPU's data. Each is a bank of the
                                   * RAM, with one row open: beside the game's variables and stack, as the linker had it, each kept closing the other's */
#define REGION_03 0x8052D800 /* common1, 0x36B60 */
#define REGION_04 0x80565800 /* group0: Mario, 0x36FB0 */
#define REGION_05 0x8059D800 /* group1-11, largest group10 0x27F70 */
#define REGION_06 0x805C6800 /* group12-17, largest group12 0x66A40 */
#define REGION_07 0x8062E800 /* a level's data, largest castle_inside 0x93CA0 */
#define REGION_08 0x806C3800 /* common0, 0x2C050 */
#define REGION_09 0x806F1800 /* a texture bin, largest spooky 0xC820 */
#define REGION_0A 0x806FF800 /* a skybox, 0x20170 */
#define REGION_0B 0x80721800 /* effect, 0x6DC0 */
#define REGION_1A 0x80729800 /* custom0: the error model, 0x5FD0 */
#define REGION_1B 0x80730800 /* the character pool, to REGIONS_END */
#define REGIONS_END 0x8078F800 /* the frame buffers */

#endif
