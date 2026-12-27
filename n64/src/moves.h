/* The moves, animations and health meters of their own that characters have of their mods' scripts (n64/src/moves.c, which is
 * paged: called long). */
#pragma once
#include <ultra64.h>
#include <stdbool.h>
#include "types.h"

#define MAX_MOVES 12 /* the packs of them */
#define MOVES_CALL __attribute__((long_call))

struct laot_Mod;
struct lua_State;

/* Each player's character's number for those scripts, and 1, while it has its moves on; else 0. A character's hooks
 * (src/pc/lua/smlua_hooks.c) are called for those who are it only. */
extern u8 gN64Moves[MAX_PLAYERS];
extern u32 gN64MovesPacks; /* how many packs of them there are: with none, none of this is called */
extern bool gN64MovesOff;  /* the packs are about to go: none's loaded */
extern bool gN64HostMovesOff; /* the host's choice, for all (n64/src/host_settings.c) */

MOVES_CALL void n64_moves_update(void); /* each frame, before the mods' hooks */
MOVES_CALL u32 n64_moves_wanted(const struct laot_Mod **mods); /* the mods whose characters' players want them: how many */
MOVES_CALL void n64_moves_again(void); /* those that had no room may have some: the mods on are others */
MOVES_CALL void n64_moves_stop(void);  /* Lua's closed */
MOVES_CALL void n64_moves_select(struct lua_State *L, const struct laot_Mod *mod);
MOVES_CALL void n64_moves_scripts_loaded(struct lua_State *L);
/* a node of a character's model whose function its mod has in Lua (n64/src/characters.c's n64_lua_geo): called for the player
 * it's drawn for, with its moves on; FALSE: it isn't */
struct GraphNode;
MOVES_CALL bool n64_moves_geo(struct GraphNode *node, const char *name);
/* and what's drawn of a switch whose function there has picked a case that isn't its first, the one that the character's model
 * has (src/game/rendering_graph_node.c); NULL: its first */
MOVES_CALL struct GraphNode *n64_moves_shape(struct GraphNode *node);
#ifdef N64_AUTOPLAY
MOVES_CALL u32 n64_moves_shapes(void); /* how many of those are in the heap */
#endif
/* the model a player's Mario has instead of its character's, if a mod has given it another (0: none), an extended id */
MOVES_CALL u32 n64_moves_model(u8 localIndex);

/* The player's switch for a character (gCharacters' index): what a pack gives it, and whether that's on: no one's is at first. In a game
 * each player's is its own. */
enum { MOVES_NONE, MOVES_OWN, MOVES_ANIMATIONS /* those alone */ }; /* n64/lua/laotmod.h's laot_Character has them */
MOVES_CALL u8 n64_moves_has(u8 character);
MOVES_CALL bool n64_moves_on(u8 character);
MOVES_CALL void n64_moves_switch(u8 character, bool on);
MOVES_CALL void n64_moves_save(void); /* the switches, if they changed: as the player's panels close */
MOVES_CALL bool n64_moves_of(u8 localIndex); /* a player's in the game */
MOVES_CALL bool n64_moves_tell(void);        /* the one's who plays here, for the others: about to be sent */

MOVES_CALL void n64_moves_options(void); /* those mods' options, rows of their menus, are about to be seen: as they are now */

/* Its health meter: whether the one who plays here has one of its own, and where the game would have drawn its (src/game/hud.c) */
extern bool gN64MovesMeter;
extern s16 gN64MeterY;
extern u32 gN64MeterFrame;

/* The numbers of what those mods make (actions, objects, models), the same on every console: the host's, told with its settings
 * (n64/src/mods.c), and whether it lets anyone have moves */
struct Packet;
MOVES_CALL void n64_moves_numbers(u32 sum); /* that pack's mod is about to load, and make them */
MOVES_CALL void n64_moves_write(struct Packet *p);
MOVES_CALL void n64_moves_read(struct Packet *p);

/* What n64/src/lua_calls.c has for it: the k-th mod of them (NULL: no more), that Lua loads one (FALSE: no room), that it
 * starts without those that had none; whether other mods are on, and whether one's a game mode */
const struct laot_Mod *n64_lua_moves(u32 k);
u32 n64_lua_moves_sum(const struct laot_Mod *mod); /* its pack's checksum */
s32 n64_lua_loaded(const struct laot_Mod *mod); /* its place among the mods Lua has (gActiveMods); -1: it hasn't it */
void n64_lua_more(const struct laot_Mod *mod);
bool n64_lua_more_goes(void); /* it's still loading, in the time the frames have left */
bool n64_lua_more_room(void); /* it had room */
void n64_lua_loading(u32 i); /* (src/pc/lua/smlua.c's: the i-th mod's scripts are next) */
void n64_lua_without(void);
bool n64_lua_mods_on(void);
bool n64_lua_game_mode(void);
