/* coopdx's functions for the texts mods change (src/pc/lua/utils/smlua_text_utils.c), for the console: paged, but for what the
 * game calls (n64/src/stubs.c). A dialog's is as there. Of the names of courses, their acts and the pause menu's texts,
 * coopdx keeps each of 216 twice, 112 KB; here only those replaced, in a list, and what a mod asks of another is read
 * from the game's own. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "course_table.h"
#include "game/level_info.h"
#include "game/memory.h"
#include "pc/dialog_table.h"
#include "pc/lua/smlua.h"
#include "pc/lua/utils/smlua_text_utils.h"
#include "mod_text.h"

struct ReplacedText *gN64ReplacedTexts;

/* ---- names ---- */

/* the game's own text of a name: its place in the table the game reads, and there its original; false: it has none */
static bool place_of(s16 course, u8 act, void ***now, void ***original) {
    s32 at;
    if (act == 0) {
        at = course == COURSE_END ? COURSE_MAX : course - 1; /* (the castle's secret stars') */
        if (at < 0) { return false; }
        *now = get_course_name_table() + at;
        *original = get_course_name_table_original() + at;
        return true;
    }
    if (course == COURSE_END) {
        at = COURSE_STAGES_MAX * MAX_ACTS + act - 1; /* (the pause menu's and the others) */
    } else if (COURSE_IS_MAIN_COURSE(course) && act <= MAX_ACTS) {
        at = (course - 1) * MAX_ACTS + act - 1;
    } else {
        return false;
    }
    *now = get_act_name_table() + at;
    *original = get_act_name_table_original() + at;
    return true;
}

static struct ReplacedText **find(s16 course, u8 act) {
    struct ReplacedText **at = &gN64ReplacedTexts;
    while (*at != NULL && ((*at)->course != course || (*at)->act != act)) { at = &(*at)->next; }
    return at;
}

static void name_reset(s16 course, u8 act) {
    struct ReplacedText **at = find(course, act), *r = *at;
    void **now, **original;
    if (r == NULL) { return; }
    if (place_of(course, act, &now, &original)) { *now = *original; }
    *at = r->next;
    free(r->str);
    free(r);
}

static void name_replace(s16 course, u8 act, const char *text) {
    name_reset(course, act);
    u32 size = MIN(strlen(text), 255) + 1; /* (coopdx's NameTable's) */
    struct ReplacedText *r = calloc(1, sizeof(*r) + size);
    if (r == NULL) { return; }
    memcpy(r->text, text, size - 1);
    r->course = course;
    r->act = act;
    r->modIndex = gLuaActiveMod->index;
    r->next = gN64ReplacedTexts;
    gN64ReplacedTexts = r;
    void **now, **original;
    if (place_of(course, act, &now, &original) && (r->str = convert_string_ascii_to_sm64(NULL, text, false)) != NULL) { *now = r->str; }
}

static const char *name_get(s16 course, u8 act) {
    static char sText[256];
    struct ReplacedText *r = *find(course, act);
    void **now, **original;
    if (r != NULL) { return r->text; }
    sText[0] = '\0';
    if (place_of(course, act, &now, &original)) { convert_string_sm64_to_ascii(sText, segmented_to_virtual(*original)); }
    return sText;
}

static s32 name_mod(s16 course, u8 act) {
    struct ReplacedText *r = *find(course, act);
    return r != NULL ? r->modIndex : -1;
}

#define IS_ACT(actNum) ((actNum) >= 1 && (actNum) <= MAX_ACTS_AND_100_COINS)
#define IS_EXTRA(index) ((index) >= 0 && (index) < MAX_ACTS_AND_100_COINS)

void smlua_text_utils_course_acts_replace(s16 courseNum, const char *courseName, const char *act1, const char *act2, const char *act3,
                                          const char *act4, const char *act5, const char *act6) {
    if (!COURSE_IS_VALID_COURSE(courseNum)) { return; }
    const char *acts[] = { act1, act2, act3, act4, act5, act6 };
    name_replace(courseNum, 0, courseName + (strlen(courseName) > 3 ? 3 : 0)); /* (its number before it) */
    for (u32 i = 0; i < ARRAY_COUNT(acts); i++) { name_replace(courseNum, i + 1, acts[i]); }
}

void smlua_text_utils_course_name_replace(s16 courseNum, const char *name) {
    if (COURSE_IS_VALID_COURSE(courseNum)) { name_replace(courseNum, 0, name); }
}
const char *smlua_text_utils_course_name_get(s16 courseNum) {
    return COURSE_IS_VALID_COURSE(courseNum) ? name_get(courseNum, 0) : NULL;
}
s32 smlua_text_utils_course_name_mod_index(s16 courseNum) {
    return COURSE_IS_VALID_COURSE(courseNum) ? name_mod(courseNum, 0) : -1;
}
void smlua_text_utils_course_name_reset(s16 courseNum) {
    if (COURSE_IS_VALID_COURSE(courseNum)) { name_reset(courseNum, 0); }
}

void smlua_text_utils_act_name_replace(s16 courseNum, u8 actNum, const char *name) {
    if (COURSE_IS_VALID_COURSE(courseNum) && IS_ACT(actNum)) { name_replace(courseNum, actNum, name); }
}
const char *smlua_text_utils_act_name_get(s16 courseNum, u8 actNum) {
    return COURSE_IS_VALID_COURSE(courseNum) && IS_ACT(actNum) ? name_get(courseNum, actNum) : NULL;
}
s32 smlua_text_utils_act_name_mod_index(s16 courseNum, u8 actNum) {
    return COURSE_IS_VALID_COURSE(courseNum) && IS_ACT(actNum) ? name_mod(courseNum, actNum) : -1;
}
void smlua_text_utils_act_name_reset(s16 courseNum, u8 actNum) {
    if (COURSE_IS_VALID_COURSE(courseNum) && IS_ACT(actNum)) { name_reset(courseNum, actNum); }
}

void smlua_text_utils_secret_star_replace(s16 courseNum, const char *courseName) {
    if (courseNum <= COURSE_STAGES_MAX || courseNum > COURSE_MAX) { return; }
    name_replace(courseNum, 0, courseName + (strncmp(courseName, "   ", 3) == 0 ? 3 : 0));
}

void smlua_text_utils_castle_secret_stars_replace(const char *name) { name_replace(COURSE_END, 0, name); }
const char *smlua_text_utils_castle_secret_stars_get(void) { return name_get(COURSE_END, 0); }
s32 smlua_text_utils_castle_secret_stars_mod_index(void) { return name_mod(COURSE_END, 0); }
void smlua_text_utils_castle_secret_stars_reset(void) { name_reset(COURSE_END, 0); }

void smlua_text_utils_extra_text_replace(s16 index, const char *text) {
    if (IS_EXTRA(index)) { name_replace(COURSE_END, index + 1, text); }
}
const char *smlua_text_utils_extra_text_get(s16 index) { return IS_EXTRA(index) ? name_get(COURSE_END, index + 1) : NULL; }
s32 smlua_text_utils_extra_text_mod_index(s16 index) { return IS_EXTRA(index) ? name_mod(COURSE_END, index + 1) : -1; }
void smlua_text_utils_extra_text_reset(s16 index) {
    if (IS_EXTRA(index)) { name_reset(COURSE_END, index + 1); }
}

const char *smlua_text_utils_get_language(void) { return "English"; }

/* ---- dialogs ---- */

void smlua_text_utils_dialog_replace(enum DialogId dialogId, u32 unused, s8 linesPerBox, s16 leftOffset, s16 width, const char *str) {
    struct DialogEntry *dialog = dialog_table_get(dialogId);
    u8 *converted = dialog != NULL ? convert_string_ascii_to_sm64(NULL, str, false) : NULL;
    if (converted == NULL) { return; }
    if (dialog->replaced) { free((u8 *) dialog->str); }
    free(dialog->text);
    *dialog = (struct DialogEntry) { unused, linesPerBox, leftOffset, width, converted, strdup(str), true };
}

bool smlua_text_utils_dialog_is_replaced(enum DialogId dialogId) {
    struct DialogEntry *dialog = dialog_table_get(dialogId);
    return dialog != NULL && dialog->replaced;
}

s32 smlua_text_utils_allocate_dialog(void) {
    s32 dialogId;
    struct DialogEntry *dialog = dialog_table_alloc(&dialogId);
    if (dialog != NULL) {
        bzero(dialog, sizeof(*dialog));
        dialog->replaced = true;
    }
    return dialogId;
}

/* every one as the game has it: also as Lua stops */
void smlua_text_utils_reset_all(void) {
    dialog_table_reset();
    while (gN64ReplacedTexts != NULL) { name_reset(gN64ReplacedTexts->course, gN64ReplacedTexts->act); }
}
