/* The names of courses, acts and the pause menu's texts that mods replaced (n64/src/mod_text.c). */
#pragma once
#include "types.h"

struct ReplacedText {
    struct ReplacedText *next;
    u8 *str;       /* in the game's own characters, if the game has a place for it */
    s16 course;    /* COURSE_END: the castle's secret stars', and as its acts the other texts */
    u8 act;        /* 0: the course's own name */
    u8 modIndex;
    char text[];
};
extern struct ReplacedText *gN64ReplacedTexts;

/* NULL: it's the game's own */
static inline const char *n64_replaced_text(s16 course, s16 act) {
    for (struct ReplacedText *r = gN64ReplacedTexts; r != NULL; r = r->next) {
        if (r->course == course && r->act == act) { return r->text; }
    }
    return NULL;
}
