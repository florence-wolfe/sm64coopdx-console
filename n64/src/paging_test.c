/* N64_AUTOPLAY_DO=paging's code (n64/src/autoplay.c's paging_steps): four functions paged in from the cartridge (n64/
 * src/paging.c), each after a table of 8 KB of its own (in the paged segment's order, n64/sm64.ld's SORT), so that each
 * is in a page pair of its own and reads its table in another; and what each gives, worked out in the game's RAM. Each
 * calls the game too (strlen), as a mod's code would. */
#ifdef N64_AUTOPLAY_DO_paging
#include <ultra64.h>
#include <string.h>

#define WORDS 2048
#define TABLE(n) __attribute__((section(".paged." #n ".a")))
#define PAGED(n) __attribute__((section(".paged." #n ".b"), noinline))
/* what each gives: x through its table's words, a few, and the length of a string the game measures */
#define BODY(x, word)                               \
    u32 s = (x);                                    \
    for (u32 i = 0; i < WORDS; i += 97) {           \
        s = s * 31 + (word) + i;                    \
    }                                               \
    return s + strlen("paged");

static const u32 sValues[4] = { 0x01234567, 0x89ABCDEF, 0x0F1E2D3C, 0x4B5A6978 };
static const u32 sTable0[WORDS] TABLE(0) = { [0 ... WORDS - 1] = 0x01234567 };
static const u32 sTable1[WORDS] TABLE(1) = { [0 ... WORDS - 1] = 0x89ABCDEF };
static const u32 sTable2[WORDS] TABLE(2) = { [0 ... WORDS - 1] = 0x0F1E2D3C };
static const u32 sTable3[WORDS] TABLE(3) = { [0 ... WORDS - 1] = 0x4B5A6978 };

PAGED(0) static u32 paged0(u32 x) { BODY(x, sTable0[i]) }
PAGED(1) static u32 paged1(u32 x) { BODY(x, sTable1[i]) }
PAGED(2) static u32 paged2(u32 x) { BODY(x, sTable2[i]) }
PAGED(3) static u32 paged3(u32 x) { BODY(x, sTable3[i]) }

u32 (*const gN64PagedTest[4])(u32) = { paged0, paged1, paged2, paged3 };

u32 n64_paged_test_expected(u32 n, u32 x) {
    BODY(x, sValues[n])
}
#endif
