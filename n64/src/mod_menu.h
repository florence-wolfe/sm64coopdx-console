/* A mod's own menu in the pause panel: n64/src/mod_menu.c, whose code is paged in from the cartridge, so called long. */
#pragma once
#include <stdbool.h>

struct DjuiBase;
struct Mod;

/* whether it has anything in it; NULL: any mod's that's on */
bool n64_mod_menu_has(struct Mod *mod) __attribute__((long_call));
/* its panel, from the one its caller's on; NULL: every mod's that's on */
void n64_mod_menu_create(struct DjuiBase *caller, struct Mod *mod) __attribute__((long_call));

/* The command it's running, NULL when none: what the mod says meanwhile (n64/src/djui_n64.c) that's how the command goes on
 * is its next list's, not said (true). */
extern const char *gN64MenuCommand;
bool n64_mod_menu_usage(const char *message) __attribute__((long_call));

/* a line of text on a panel (n64/src/djui_panels.c) */
struct DjuiText *djui_panel_text_create(struct DjuiBase *body, const char *message);
