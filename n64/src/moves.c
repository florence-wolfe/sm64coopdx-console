/* The moves of their own that characters have, their animations and their health meters: what the scripts of a Character Select
 * mod give them. The player's computer makes those a pack beside its characters' (netplay/app/src/convert/mod.rs's moves_pack),
 * its mod's list saying whose they are (n64/lua/laotmod.h's laot_Character). Such a mod isn't one of those that Mods lists:
 * it's loaded, beside those that are on, once a player in the game is one of its characters with its moves on (the Player
 * menu's switch, each player's own, off at first), and stays until no one's had any for a while, or Lua starts again. A
 * console whose computer hasn't the mod plays that player's character as it does any other, and gets where it is as ever.
 * A Lua game mode takes the memory they would, and is fairer without: while one's on nobody has any.
 * The scripts call Character Select's functions, which are Lua's own (netplay/app/src/convert/character_select.lua, in each
 * such pack, run once before the first's scripts) but for what's here: the hooks of a character, which are called for its
 * players only; its animations, put in the place of Mario's each frame; and its health meter, drawn in that of the game's. */
#include <ultra64.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sm64.h"
#include "types.h"
#include "macros.h"
#include "laotmod.h"
#include "lauxlib.h"
#include "characters.h"
#include "host_settings.h"
#include "engine/geo_layout.h"
#include "engine/graph_node.h"
#include "game/memory.h"
#include "lobby.h"
#include "lua_calls.h"
#include "lua_hooks.h"
#include "lua_host.h"
#include "mod_assets.h"
#include "mods.h"
#include "moves.h"
#include "apart.h"
#include "lua_host.h"
#include "lua_hooks.h"
#include "game/characters.h"
#include "game/level_update.h"
#include "game/mario_misc.h"
#include "pc/djui/djui_hud_utils.h"
#include "pc/lua/smlua.h"
#include "pc/lua/smlua_hooks.h"
#include "pc/lua/utils/smlua_anim_utils.h"
#include "pc/lua/utils/smlua_model_utils.h"
#include "pc/mods/mods.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "pc/network/packets/packet.h"

#define ALIGN16(val) (((val) + 0xF) & ~0xF)

extern u32 gN64LuaStarts; /* n64/src/lua_calls.c */
extern u32 gGlobalTimer;

u8 gN64Moves[MAX_PLAYERS];
u32 gN64MovesPacks;
bool gN64MovesOff;
bool gN64MovesMeter;
s16 gN64MeterY;
u32 gN64MeterFrame;

/* Lua's functions for this, in its registry: that a player is another character, or has its moves on or off; its health
 * meter's; and that its mods' options are about to be seen. All there: Character Select's functions are. */
static int sChanged = LUA_NOREF, sDrawMeter = LUA_NOREF, sOptions = LUA_NOREF;
static bool sHooked;
/* what each player's character has: its animations, eyes and hands, each a table by the animation it's instead of; and its body's
 * geo layout's name */
static struct { int tables[3]; u32 model; struct Mod *mod; const char *geo; } sHas[MAX_PLAYERS];
/* The functions for the models' nodes, each found once, and which one's a name's, by where that is (n64/src/characters.c's
 * sLuaNames): a switch's has its number after it, "geo_ball_switch#0" (the app's model/shapes.rs) */
#define GEO_FUNCTIONS 32
static struct { const char *name; const struct Mod *mod; int function; } sGeo[GEO_FUNCTIONS];
static u32 sGeoCount;
static struct { const char *name; u32 geo; } sGeoOf[64];
/* The cases that the models' switches have picked lately, but their first ones (n64_moves_shape): `root` NULL, that one after all */
#define SHAPES 32
#define SHAPE_KEPT 300 /* frames since it was drawn */
#define SHAPE_DRAWN 5  /* frames the RSP may still be reading it (a Mario's body is drawn again from the last frame's lists too) */
static struct Shape { const char *geo, *of; s32 which; const struct laot_Model *is; struct GraphNode *root; u8 *data; u32 drawn; } sShapes[SHAPES];
static u32 sNoShapes; /* the frame till which none is read, as there was no room for one */
/* The numbers from which on each such mod's are, by its pack's checksum: the host's, which its players' consoles are told; and
 * those with which each of them loaded has been here */
struct Numbers { u32 sum; u16 behaviors, models; u8 actions[ACT_NUM_GROUPS]; };
static struct Numbers sNumbers[MAX_MOVES], sUsed[MAX_MOVES];
static u8 sNumbered, sUsedCount;
static bool sTell; /* they've changed since the host told them */
#define MODELS_APART 16 /* for those that the mods before it still make as the game goes on */
static const struct laot_Mod *sMore; /* the one whose scripts Lua was given last, till that's seen to be done */
static bool sMissing; /* one that's wanted isn't loaded: once nothing else is being done apart */
static u8 sNext[MAX_PLAYERS]; /* gN64Moves as it will be, once what they run is ready (next) */
static u8 sWarmFor[MAX_PLAYERS];
static bool sWarms;
static u32 sNow;    /* who's who, as it was when the players' characters were last told */
static u32 sNoRoom; /* the mods that had no room, a bit each */
static u32 sLeft;   /* the frame since which no one's had any (0: someone has): their scripts are kept a while, as loading them takes a second */
#define MOVES_KEPT 300
#define MAX_SWITCHES 64

/* ---- whose they are ---- */

/* a character of the console's (gCharacters' index) as `mod` has it, if it gives it any */
static const struct laot_Character *listed(const struct laot_Mod *mod, u8 character) {
    u32 pack = character < CT_N64_PACK ? 0 : n64_character_pack(character);
    for (u32 i = 0; i < mod->character_count; i++) {
        const struct laot_Character *c = &mod->characters[i];
        if (c->pack == pack && (pack != 0 || c->own == character)) { return c->moves ? c : NULL; }
    }
    return NULL;
}

u8 n64_moves_has(u8 character) {
    const struct laot_Mod *mod;
    for (u32 k = 0; (mod = n64_lua_moves(k)) != NULL; k++) {
        const struct laot_Character *is = listed(mod, character);
        if (is != NULL) { return is->moves; }
    }
    return MOVES_NONE;
}

/* The characters whose switch is on, by their names' hashes, the last switched on first (coopdx's five by their numbers, from 1); in the save
 * among what the mods keep there, under a name of its own */
#define SAVED_AS "characters' moves"
static struct { u8 header[sizeof(struct StorageHeader)]; u16 on[MAX_SWITCHES]; } sSwitches ALIGNED8;
static u32 sSwitchCount;
static bool sSwitchesRead, sSwitchesChanged;

static u16 switch_of(u8 character) {
    if (character < CT_N64_PACK) { return character + 1; }
    u32 h = 0x811C9DC5;
    for (const char *s = gCharacters[character].name; *s != '\0'; s++) { h = (h ^ (u8) *s) * 0x01000193; }
    return MAX((h ^ h >> 16) & 0xFFFF, CT_N64_PACK + 1);
}

static void switches_read(void) {
    if (sSwitchesRead) { return; }
    sSwitchesRead = true;
    u32 size = 0;
    u8 *saved = n64_files_saved(SAVED_AS, &size);
    if (saved == NULL) { return; }
    sSwitchCount = MIN(size / sizeof(u16), MAX_SWITCHES);
    memcpy(sSwitches.on, saved, sSwitchCount * sizeof(u16));
    free(saved);
}

bool n64_moves_on(u8 character) {
    switches_read();
    if (sSwitchCount == 0 || character >= CT_MAX) { return false; }
    u16 it = switch_of(character);
    for (u32 i = 0; i < sSwitchCount; i++) {
        if (sSwitches.on[i] == it) { return true; }
    }
    return false;
}

void n64_moves_switch(u8 character, bool on) {
    u16 *list = sSwitches.on, it = switch_of(character);
    u32 count = 0;
    switches_read();
    n64_moves_again();
    for (u32 i = 0; i < sSwitchCount; i++) {
        if (list[i] != it) { list[count++] = list[i]; }
    }
    if (on) {
        count = MIN(count, MAX_SWITCHES - 1);
        memmove(&list[1], &list[0], count * sizeof(u16));
        list[0] = it;
        count++;
    }
    sSwitchCount = count;
    sSwitchesChanged = true;
}

void n64_moves_save(void) {
    if (!sSwitchesChanged) { return; }
    sSwitchesChanged = false;
    n64_files_save(SAVED_AS, sSwitches.header, sSwitchCount * sizeof(u16));
}

static u8 character_of(u32 i) {
    u8 character = gNetworkPlayers[i].overrideModelIndex;
    return character < CT_MAX ? character : CT_MARIO;
}

/* The one's who plays here are as the Player menu was last closed: none of a character that's only passed by in it, for which every console
 * would load its mod, a second in which it stands still. (And none that this console hasn't: the others, who may have them, would move it by them.) */
bool n64_moves_of(u8 localIndex) {
    static struct { u8 character; bool on; } sMine;
    if (localIndex != 0) { return gNetworkPlayers[localIndex].moves; }
    u8 character = character_of(0);
    if (!gDjuiInPlayerMenu) {
        sMine.character = character;
        sMine.on = n64_moves_on(character) && n64_moves_has(character) != MOVES_NONE;
    }
    return sMine.on && sMine.character == character;
}

static bool sTold; /* the others, last */
bool n64_moves_tell(void) {
    sTold = n64_moves_of(0);
    return sTold;
}

static bool wants(u32 i) {
    return (i == 0 || gNetworkPlayers[i].connected) && n64_moves_of(i) && !gN64MovesOff && !gN64HostMovesOff && !n64_lua_game_mode();
}

/* ---- their numbers ----
 * coopdx numbers a mod's actions, objects and models as they're made, and consoles tell each other of them by those, the game's packets
 * and the mods' own. A game's mods are all consoles' in one order; characters' are loaded as their players come, a joining console's
 * otherwise than another's. So the host's console numbers each as it loads it, and tells the others, who load it after it, and with
 * those numbers; none that the host hasn't. */
static const struct Numbers *numbers_of(u32 sum) {
    for (u32 i = 0; i < sNumbered; i++) {
        if (sNumbers[i].sum == sum) { return &sNumbers[i]; }
    }
    return NULL;
}

void n64_moves_numbers(u32 sum) {
    extern u32 gN64NextBehavior; /* src/pc/lua/smlua_hooks.c */
    extern u16 gN64NextModel;    /* src/pc/lua/utils/smlua_model_utils.c */
    struct Numbers *used = &sUsed[sUsedCount];
    if (gNetworkType == NT_CLIENT) {
        *used = *numbers_of(sum); /* (n64_moves_wanted) */
        gN64NextBehavior = used->behaviors;
        gN64NextModel = used->models;
        for (u32 g = 0; g < ACT_NUM_GROUPS; g++) { gLuaMarioActionIndex[g] = used->actions[g]; }
    } else {
        if (sUsedCount == 0) { sNumbered = 0; } /* (another game's host's) */
        gN64NextModel += MODELS_APART;
        *used = (struct Numbers) { .sum = sum, .behaviors = gN64NextBehavior, .models = gN64NextModel };
        for (u32 g = 0; g < ACT_NUM_GROUPS; g++) { used->actions[g] = gLuaMarioActionIndex[g]; }
        sNumbers[sNumbered++] = *used;
        sTell = true;
    }
    sUsedCount++;
}

void n64_moves_write(struct Packet *p) {
    packet_write(p, &gN64HostMovesOff, sizeof(u8));
    packet_write(p, &sNumbered, sizeof(u8));
    packet_write(p, sNumbers, sNumbered * sizeof(*sNumbers));
}

void n64_moves_read(struct Packet *p) {
    packet_read(p, &gN64HostMovesOff, sizeof(u8));
    packet_read(p, &sNumbered, sizeof(u8));
    sNumbered = MIN(sNumbered, MAX_MOVES);
    packet_read(p, sNumbers, sNumbered * sizeof(*sNumbers));
    sNow = 0;
}

/* Whether a player's console has those loaded here with other numbers than the host has now */
static bool numbered_anew(void) {
    for (u32 i = 0; i < sUsedCount && gNetworkType == NT_CLIENT; i++) {
        const struct Numbers *n = numbers_of(sUsed[i].sum);
        if (n == NULL || memcmp(n, &sUsed[i], sizeof(*n)) != 0) { return true; }
    }
    return false;
}

u32 n64_moves_wanted(const struct laot_Mod **mods) {
    const struct laot_Mod *mod;
    u32 count = 0;
    for (u32 k = 0; !n64_lobby_in_menus() && (mod = n64_lua_moves(k)) != NULL; k++) {
        bool wanted = false;
        if (gNetworkType == NT_CLIENT && numbers_of(n64_lua_moves_sum(mod)) == NULL) { continue; } /* (the host first) */
        for (u32 i = 0; i < MAX_PLAYERS && !wanted; i++) { wanted = wants(i) && listed(mod, character_of(i)) != NULL; }
        if (wanted && !(sNoRoom >> k & 1)) { mods[count++] = mod; }
    }
    return count;
}

void n64_moves_again(void) {
    sNoRoom = 0;
    sNow = 0;
}

/* ---- what the scripts are told, and give ---- */

/* player i's character, with its moves on or not */
static void tell(u32 i) {
    lua_State *L = gLuaState;
    u8 character = character_of(i);
    const struct laot_Character *is = NULL;
    const struct laot_Mod *mod;
    for (u32 k = 0; wants(i) && is == NULL && (mod = n64_lua_moves(k)) != NULL; k++) {
        s32 index = n64_lua_loaded(mod);
        if (index < 0 || (is = listed(mod, character)) == NULL) { continue; }
        sHas[i].mod = gActiveMods.entries[index];
        sHas[i].geo = is->geos[0];
    }
    const struct N64CharacterAsset *asset = n64_character_asset(character);
    lua_rawgeti(L, LUA_REGISTRYINDEX, sChanged);
    lua_pushinteger(L, i);
    lua_pushboolean(L, is != NULL);
    lua_pushinteger(L, character < CT_N64_PACK ? character : asset != NULL ? asset->base : CT_MARIO);
    u32 args = 3;
    if (is != NULL && is->pack != 0) {
        lua_pushinteger(L, is->geos[0] != NULL ? smlua_model_util_get_id(is->geos[0]) : E_MODEL_ERROR_MODEL);
        lua_pushstring(L, is->name);
        args = 5;
    }
    u8 was = gN64Moves[i];
    gN64Moves[i] = sNext[i] = 0;
    struct Mod *any = gActiveMods.entries[gActiveMods.entryCount - 1];
    if (smlua_call_hook(L, args, 1, 0, any, any->files) != 0) { return; }
    if (is != NULL) { sNext[i] = lua_tointeger(L, -1) + 1; }
    if (was == sNext[i]) { gN64Moves[i] = was; }
    lua_pop(L, 1);
}

/* What a character's moves run each frame made ready before they're on, in the time that the frames have left (n64/src/apart.c, n64_lua_code_warm):
 * their first frame would read it all from the cartridge, a tenth of a second and more. */
static void warm_turn(UNUSED bool works) {}
/* those with other moves than they have have them once that's done */
static void next(void) {
    if (memcmp(gN64Moves, sNext, sizeof(sNext)) == 0 || (gN64Apart && !sWarms)) { return; }
    if (sWarms && gN64Apart) { return; }
    if (!sWarms || memcmp(sWarmFor, sNext, sizeof(sNext)) != 0) {
        memcpy(sWarmFor, sNext, sizeof(sNext));
        n64_lua_hooks_warm(sNext);
        sWarms = n64_apart_begin(n64_lua_code_warm, warm_turn);
        if (sWarms) { return; }
    }
    sWarms = false;
    memcpy(gN64Moves, sNext, sizeof(sNext));
}

/* one of the shapes given back, which nothing draws; and its block, unless another's is the same */
static void shape_gone(struct Shape *gone) {
    u8 *data = gone->data;
    bzero(gone, sizeof(*gone));
    for (u32 i = 0; i < SHAPES; i++) {
        if (sShapes[i].data == data) { return; }
    }
    free(data);
}

/* those not drawn for `frames` */
static void shapes_gone(u32 frames) {
    for (u32 i = 0; i < SHAPES; i++) {
        if (sShapes[i].of != NULL && gGlobalTimer - sShapes[i].drawn > frames) { shape_gone(&sShapes[i]); }
    }
}

void n64_moves_update(void) {
    if (gGlobalTimer % 32 == 0) { shapes_gone(SHAPE_KEPT); }
    if (n64_lobby_in_menus()) { return; }
    if (gNetworkType != NT_NONE && gNetworkPlayerLocal != NULL && sTold != n64_moves_of(0)) { network_send_player_settings(); }
    if (sLeft != 0 && gGlobalTimer - sLeft > MOVES_KEPT && !gDjuiInPlayerMenu && sChanged != LUA_NOREF && !n64_lua_mods_on()) {
        n64_lua_without(); /* the memory theirs no more */
    }
    if (gN64LuaOut && sChanged != LUA_NOREF && !n64_lua_mods_on()) { /* (its characters' moves have filled the memory) */
        sNoRoom = ~0;
        n64_lua_without();
    }
    if (numbered_anew()) { n64_lua_without(); }
    if (sTell && gNetworkType == NT_SERVER && !n64_lua_mods_stale()) { /* (else told as Lua starts again) */
        sTell = false;
        n64_host_settings_send();
    }
    if (sMore != NULL && !n64_lua_more_goes()) { /* its scripts are there, or had no room */
        const struct laot_Mod *mod;
        for (u32 k = 0; !n64_lua_more_room() && (mod = n64_lua_moves(k)) != NULL; k++) { sNoRoom |= (mod == sMore) << k; }
        sMore = NULL;
        sNow = 0;
        if (!n64_lua_more_room()) { n64_lua_without(); }
    }
    next();
    u32 now = gN64LuaStarts * 31 + gN64MovesPacks;
    for (u32 i = 0; i < MAX_PLAYERS; i++) { now = now * 251 + (character_of(i) << 1 | wants(i)); }
    if (now == sNow && !(sMissing && !gN64Apart)) { return; }

    const struct laot_Mod *mods[MAX_MOVES];
    u32 count = n64_moves_wanted(mods);
    if (count != 0 || sLeft == 0) { sLeft = count != 0 ? 0 : gGlobalTimer; }
    for (u32 i = 0; now != sNow && gLuaState != NULL && sChanged != LUA_NOREF && i < MAX_PLAYERS; i++) { tell(i); }
    sNow = now;
    u32 first = 0;
    while (first < count && n64_lua_loaded(mods[first]) >= 0) { first++; }
    sMissing = first < count;
    if (sMissing && !gN64Apart) { /* one at a time */
        sMissing = false;
        sMore = mods[first];
        n64_lua_more(mods[first]);
    }
}

bool n64_moves_geo(struct GraphNode *node, const char *name) {
    extern s16 gMatStackIndex; /* src/game/rendering_graph_node.c */
    struct MarioState *m = geo_get_mario_state();
    lua_State *L = gLuaState;
    if (L == NULL || name == NULL || m == NULL || gN64Moves[m->playerIndex] == 0) { return false; }
    struct Mod *mod = sHas[m->playerIndex].mod;
    u32 kept = (u32) name / 16 % ARRAY_COUNT(sGeoOf), i = sGeoOf[kept].geo;
    if (sGeoOf[kept].name != name || i >= sGeoCount || sGeo[i].mod != mod) {
        char function[64];
        u32 length = 0;
        while (name[length] != '\0' && name[length] != '#' && length < sizeof(function) - 1) { length++; }
        for (i = 0; i < sGeoCount; i++) {
            char after = strncmp(sGeo[i].name, name, length) == 0 ? sGeo[i].name[length] : 'a';
            if (sGeo[i].mod == mod && (after == '\0' || after == '#')) { break; }
        }
        if (i == GEO_FUNCTIONS) { return false; }
        if (i == sGeoCount) {
            memcpy(function, name, length);
            function[length] = '\0';
            sGeo[i].name = name;
            sGeo[i].mod = mod;
            sGeo[i].function = smlua_get_function_mod_variable(mod->index, function);
            sGeoCount++;
        }
        sGeoOf[kept].name = name;
        sGeoOf[kept].geo = i;
    }
    if (sGeo[i].function == 0) { return false; }
    lua_rawgeti(L, LUA_REGISTRYINDEX, sGeo[i].function);
    smlua_push_object(L, LOT_GRAPHNODE, node, NULL);
    lua_pushinteger(L, gMatStackIndex);
    return smlua_call_hook(L, 2, 0, 0, mod, mod->files) == 0;
}

/* a shape's row: `geo`'s switch's (its function's name's end, "#0") `which`-th case; NULL: there's none */
static const struct laot_Model *shape_named(u32 mod, const char *geo, const char *number, s32 which, const struct N64ModAssets **from) {
    char name[96];
    snprintf(name, sizeof(name), "%s%s:%d", geo, number, (int) which);
    return n64_mod_model(mod, name, from);
}

/* read into the heap and its graph nodes made after it, as a character's (n64/src/characters.c); FALSE: there's no room */
static bool shape_read(struct Shape *s, const struct N64ModAssets *from) {
    int n64_lua_may_have(size_t size, int release); /* n64/src/lua_host.c */
    const struct laot_Model *is = s->is;
    u32 size = ALIGN16(is->size), bytes = size + MAX(ALIGN16(is->relocs * 4 + is->imports * 8), is->nodes);
    if (!n64_lua_may_have(bytes, false)) { shapes_gone(SHAPE_DRAWN); }
    if (!n64_lua_may_have(bytes, false) || (s->data = malloc(bytes)) == NULL) { return false; }
    n64_block_load(s->data, from->rom + is->at, is->size, is->relocs, is->imports, from->firstImport);
    osWritebackDCache(s->data, is->size); /* for the RSP */
    struct DynamicPool nodes = { 0 };
    nodes.arena = s->data + size;
    nodes.arenaEnd = s->data + bytes;
    s->root = process_geo_layout(&nodes, s->data + is->geo);
    if (nodes.overflowed) { s->root = NULL; }
    return true;
}

/* What a character's switches pick isn't in its model but for their first cases: a ball that it's now and then would take the memory
 * all players' characters have. The others are models of its moves' pack, each read as it's first drawn. */
struct GraphNode *n64_moves_shape(struct GraphNode *node) {
    s32 which = ((struct GraphNodeSwitchCase *) node)->selectedCase;
    const char *of = (const char *) ((struct FnGraphNode *) node)->luaTokenIndex, *number = of != NULL ? strchr(of, '#') : NULL;
    u8 i = geo_get_mario_state()->playerIndex;
    struct Shape *take = NULL;
    if (number == NULL || which < 0 || gN64Moves[i] == 0 || sHas[i].geo == NULL) { return NULL; }
    for (struct Shape *s = sShapes; s < &sShapes[SHAPES]; s++) {
        if (s->of == of && s->which == which && s->geo == sHas[i].geo) {
            s->drawn = gGlobalTimer;
            return s->root;
        }
        if (s->of == NULL ? take == NULL || take->of != NULL
                          : gGlobalTimer - s->drawn > SHAPE_DRAWN && (take == NULL || (take->of != NULL && s->drawn < take->drawn))) { take = s; }
    }
    if (take == NULL || gGlobalTimer < sNoShapes) { return NULL; }
    if (take->of != NULL) { shape_gone(take); }

    const struct N64ModAssets *from;
    struct Shape s = { .geo = sHas[i].geo, .of = of, .which = which, .drawn = gGlobalTimer };
    if ((s.is = shape_named(sHas[i].mod->index, s.geo, number, which, &from)) == NULL) {
        s32 cases = 1; /* past the last: the first is the next, and so on, as its nodes are in a ring */
        while (shape_named(sHas[i].mod->index, s.geo, number, cases, &from) != NULL) { cases++; }
        if (which % cases != 0) { s.is = shape_named(sHas[i].mod->index, s.geo, number, which % cases, &from); }
    }
    for (u32 k = 0; k < SHAPES && s.is != NULL && s.data == NULL; k++) { /* (one that's the same) */
        if (sShapes[k].data != NULL && sShapes[k].is->at == s.is->at && sShapes[k].geo == s.geo) {
            s.data = sShapes[k].data;
            s.root = sShapes[k].root;
        }
    }
    if (s.is != NULL && s.data == NULL && !shape_read(&s, from)) {
        printf("moves: no room for %s (%u bytes)\n", s.is->name, s.is->size);
        sNoShapes = gGlobalTimer + 30;
        return NULL;
    }
    *take = s;
    return s.root;
}

#ifdef N64_AUTOPLAY
u32 n64_moves_shapes(void) {
    u32 count = 0;
    for (u32 i = 0; i < SHAPES; i++) {
        u32 k = 0;
        while (k < i && sShapes[k].data != sShapes[i].data) { k++; }
        count += sShapes[i].data != NULL && k == i;
    }
    return count;
}
#endif

u32 n64_moves_model(u8 localIndex) {
    return sHas[localIndex].model;
}

/* HOOK_MARIO_UPDATE's, after its mod's own and before its characters': Mario's animation, eyes and hands as the character has them
 * instead, each what its table has for his animation, or what a function there gives */
static int animate(lua_State *L) {
    CObject *object = lua_touserdata(L, 1);
    struct MarioState *m = object->pointer;
    if (m == NULL || m->marioObj == NULL) { return 0; }
    struct AnimInfo *info = &m->marioObj->header.gfx.animInfo;
    for (u32 k = 0; k < 3; k++) {
        if (sHas[m->playerIndex].tables[k] == LUA_NOREF) { continue; }
        lua_settop(L, 1);
        lua_rawgeti(L, LUA_REGISTRYINDEX, sHas[m->playerIndex].tables[k]);
        lua_rawgeti(L, 2, info->animID);
        if (lua_isfunction(L, 3)) {
            lua_pushvalue(L, 1);
            lua_pushinteger(L, info->animFrame);
            lua_call(L, 2, 1);
        }
        if (k == 0 && lua_type(L, 3) == LUA_TSTRING) {
            smlua_anim_util_set_animation(m->marioObj, lua_tostring(L, 3));
        } else if (k != 0 && m->marioBodyState != NULL && lua_isnumber(L, 3)) {
            if (k == 1) { m->marioBodyState->eyeState = lua_tointeger(L, 3); } else { m->marioBodyState->handState = lua_tointeger(L, 3); }
        }
    }
    return 0;
}

/* HOOK_ON_HUD_RENDER_BEHIND's: the health meter, while the game has one, where it has it */
static int draw_meter(lua_State *L) {
    if (!gN64MovesMeter || gGlobalTimer - gN64MeterFrame > 1) { return 0; }
    djui_hud_set_resolution(RESOLUTION_N64);
    djui_hud_set_color(255, 255, 255, 255);
    lua_rawgeti(L, LUA_REGISTRYINDEX, sDrawMeter);
    lua_pushinteger(L, gMarioStates[0].health);
    lua_pushnumber(L, djui_hud_get_screen_width() / 2 - 51);
    lua_pushnumber(L, 208 - gN64MeterY);
    lua_pushinteger(L, 64);
    lua_pushinteger(L, 64);
    lua_call(L, 5, 0);
    return 0;
}

static int set_animations(lua_State *L) { /* (player, animations, eyes, hands) */
    u32 i = lua_tointeger(L, 1);
    if (i >= MAX_PLAYERS) { return 0; }
    lua_settop(L, 4);
    for (u32 k = 0; k < 3; k++) {
        luaL_unref(L, LUA_REGISTRYINDEX, sHas[i].tables[k]);
        sHas[i].tables[k] = LUA_NOREF;
        if (!lua_istable(L, 2 + k)) { continue; }
        lua_pushvalue(L, 2 + k);
        sHas[i].tables[k] = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    return 0;
}
static int set_model(lua_State *L) { /* (player, its model's id, or nil) */
    u32 i = lua_tointeger(L, 1);
    if (i < MAX_PLAYERS) { sHas[i].model = lua_tointeger(L, 2); }
    return 0;
}
static int set_meter(lua_State *L) {
    gN64MovesMeter = lua_toboolean(L, 1);
    return 0;
}
static int restricted(lua_State *L) {
    lua_pushboolean(L, gN64HostMovesOff);
    return 1;
}
static int restrict_moves(UNUSED lua_State *L) { return 0; } /* (a game mode has them off already) */
/* (a mod's option, what it does, a function for its presses): its row in the mod's menu, which has what it does by its place in the registry */
static int option(lua_State *L) {
    lua_settop(L, 3);
    lua_rotate(L, 2, 1);
    int does = luaL_ref(L, LUA_REGISTRYINDEX);
    struct LuaHookedModMenuElement *row = &gHookedModMenuElements[gHookedModMenuElementsCount];
    if (smlua_hook_mod_menu_button(L) == 0) { return 0; }
    row->uintValue = does;
    return 1;
}
void n64_moves_options(void) {
    if (sOptions == LUA_NOREF) { return; }
    struct Mod *any = gActiveMods.entries[gActiveMods.entryCount - 1];
    lua_rawgeti(gLuaState, LUA_REGISTRYINDEX, sOptions);
    smlua_call_hook(gLuaState, 0, 0, 0, any, any->files);
}

/* Character Select's functions, before the first scripts that call them (n64/src/lua_host.c): the same in every such mod's pack */
void n64_moves_select(lua_State *L, const struct laot_Mod *mod) {
    static const luaL_Reg sFunctions[] = {
        { "hook", smlua_hook_character_event }, { "animations", set_animations }, { "model", set_model }, { "meter", set_meter },
        { "restricted", restricted }, { "restrict", restrict_moves }, { "option", option }, { NULL, NULL },
    };
    if (sChanged != LUA_NOREF) { return; }
    for (u32 i = 0; i < MAX_PLAYERS; i++) {
        for (u32 k = 0; k < 3; k++) { sHas[i].tables[k] = LUA_NOREF; }
    }
    int top = lua_gettop(L);
    luaL_newlib(L, sFunctions);
    if (mod->select(L) == LUA_OK) {
        lua_pushvalue(L, top + 1);
        if (smlua_pcall(L, 1, 0, 0) == LUA_OK) {
            lua_getfield(L, top + 1, "changed");
            sChanged = luaL_ref(L, LUA_REGISTRYINDEX);
            lua_getfield(L, top + 1, "draw_meter");
            sDrawMeter = luaL_ref(L, LUA_REGISTRYINDEX);
            lua_getfield(L, top + 1, "options");
            sOptions = luaL_ref(L, LUA_REGISTRYINDEX);
        }
    }
    lua_settop(L, top);
}

/* a mod's scripts have loaded (src/pc/lua/smlua.c), the first of characters': their animations come after its own hooks */
void n64_moves_scripts_loaded(lua_State *L) {
    if (sHooked || sChanged == LUA_NOREF) { return; }
    sHooked = true;
    lua_settop(L, 0);
    lua_pushinteger(L, HOOK_MARIO_UPDATE);
    lua_pushcfunction(L, animate);
    smlua_hook_event(L);
    lua_settop(L, 0);
    lua_pushinteger(L, HOOK_ON_HUD_RENDER_BEHIND);
    lua_pushcfunction(L, draw_meter);
    smlua_hook_event(L);
    lua_settop(L, 0);
}

void n64_moves_stop(void) {
    void n64_bodies_forget(void); /* src/game/rendering_graph_node.c */
    n64_bodies_forget();
    if (sWarms) { n64_apart_drop(); }
    sWarms = sMissing = false;
    sMore = NULL;
    if (n64_drawn_all_sent()) { shapes_gone(0); }
    sChanged = sDrawMeter = sOptions = LUA_NOREF;
    sHooked = false;
    bzero(gN64Moves, sizeof(gN64Moves));
    bzero(sNext, sizeof(sNext));
    bzero(sHas, sizeof(sHas));
    sGeoCount = 0;
    bzero(sGeoOf, sizeof(sGeoOf));
    sUsedCount = 0;
    if (gNetworkType != NT_CLIENT) {
        sTell |= sNumbered != 0;
        sNumbered = 0;
    }
    gN64MovesMeter = false;
    sNow = 0;
}
