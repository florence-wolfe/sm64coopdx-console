/* The game's settings, the host's choice (n64/src/host_settings.h): a console's own while it plays alone or
 * hosts, which its pause menu's Settings and Mods panels change (n64/src/djui_panels.c) and its save keeps
 * (n64/src/settings.c); a guest's are its host's, from the join (coopdx's server settings, and the mods on,
 * src/pc/network/packets/packet_join.c) and each change after it (PACKET_N64_HOST_SETTINGS), until it
 * leaves the game and has its own again. */
#include <ultra64.h>
#include <string.h>
#include "macros.h"
#include "pc/network/network.h"
#include "pc/network/network_player.h"
#include "pc/network/packets/packet.h"
#include "host_settings.h"
#include "mods.h"
#include "lua_calls.h"
#include "moves.h"
#include "mods/hide_and_seek.h"
#include "hack_save.h"

STATIC_ASSERT(sizeof(struct HostSettings) % 8 == 0, "the settings fill whole blocks of the save");

/* coopdx's, of all of them */
#define SERVER_SETTINGS(X) X(playerInteractions) X(bouncyLevelBounds) X(pvpType) X(stayInLevelAfterStar) X(playerKnockbackStrength) \
                           X(skipIntro) X(bubbleDeath) X(nametags) X(pauseAnywhere)

bool gN64HostMovesOff;
static struct HostSettings sOwn;
/* What Lua's mods make of coopdx's (gServerSettings.bubbleDeath = 0) is only the game's while they're on: what they'd be without. (On a PC each
 * game starts with the host's own: src/pc/network/network.c's network_init.) */
static struct HostSettings sBeneath;
static bool sMods; /* they are on */
/* The host's sends are numbered: reliable packets aren't ordered, and one sent again can come after a newer one. The
 * host's last number, or in another's game the last taken, if any's been. */
static u16 sNumber;
static bool sTaken;

static void current(struct HostSettings *s) {
    bzero(s, sizeof(*s));
    s->mods = gBuiltinModsEnabled;
#define CURRENT(field) s->field = gServerSettings.field;
    SERVER_SETTINGS(CURRENT)
#undef CURRENT
    s->movesOff = gN64HostMovesOff;
    n64_hide_and_seek_settings_beneath(s); /* not what Hide & Seek sets over them while it's on */
}

static void apply_server(const struct HostSettings *s) {
#define APPLY(field) gServerSettings.field = s->field;
    SERVER_SETTINGS(APPLY)
#undef APPLY
}
static void apply(const struct HostSettings *s) {
    gBuiltinModsEnabled = s->mods & (u32) ((1ull << gBuiltinModCount) - 1);
    apply_server(s);
    gN64HostMovesOff = s->movesOff;
}

/* Lua's mods are about to start, or have ended */
void n64_host_settings_mods(bool on) {
    if (on == sMods) { return; }
    sMods = on;
    if (on) {
        current(&sBeneath);
        return;
    }
    apply_server(&sBeneath);
    gServerSettings.enablePlayersInLevelDisplay = gServerSettings.enablePlayerList = TRUE; /* (no one's to choose) */
    gNametagsSettings.showHealth = gNametagsSettings.showSelfTag = false;
}

/* only the host's are the game's */
bool n64_host_settings_editable(void) {
    return gNetworkType != NT_CLIENT;
}

/* The game's settings as this console has them now are its own (at boot, and after its panels changed
 * them): sent to its players if it hosts any. */
void n64_host_settings_keep(void) {
    current(&sOwn);
    if (sMods) {
#define OWN(field) sOwn.field = sBeneath.field;
        SERVER_SETTINGS(OWN)
#undef OWN
    }
    n64_host_settings_send();
}

/* a panel has changed some of coopdx's, which were as given: those are the console's own, whatever a mod had made them */
void n64_host_settings_changed(const struct ServerSettings *was) {
#define CHANGED(field) if (gServerSettings.field != was->field) { sBeneath.field = gServerSettings.field; }
    SERVER_SETTINGS(CHANGED)
#undef CHANGED
    n64_host_settings_keep();
}

/* its players' again: Lua's mods have started again, whose game's number goes with them (n64/src/lua_calls.c) */
void n64_host_settings_send(void) {
    if (gNetworkType != NT_SERVER || !network_player_any_connected()) { return; }
    if (n64_lua_mods_stale()) { return; } /* (sent this frame, as they start again) */
    struct Packet p = { 0 };
    packet_init(&p, PACKET_N64_HOST_SETTINGS, true, PLMT_NONE);
    sNumber++;
    packet_write(&p, &sNumber, sizeof(u16));
    struct HostSettings now;
    current(&now);
    packet_write(&p, &sOwn, sizeof(sOwn));
    packet_write(&p, &now, sizeof(now)); /* and as Lua's mods have made them */
    n64_mods_write_enabled(&p); /* its mods by their ids, for the players' own lists (sOwn's by its) */
    n64_hack_save_tell(&p); /* and the save that's in use with them */
    network_send(&p);
}

/* to save */
void n64_host_settings_own(struct HostSettings *s) {
    *s = sOwn;
}

/* saved: the console's own, and the game's while it plays alone */
void n64_host_settings_load(const struct HostSettings *s) {
    apply(s);
    current(&sOwn);
}

/* another's, whose settings coopdx's join packet has set (src/pc/network/packets/packet_join.c): the mods of its own that a console may have on
 * yet end once it's in */
void n64_host_settings_joined(void) {
#define JOINED(field) sBeneath.field = gServerSettings.field;
    SERVER_SETTINGS(JOINED)
#undef JOINED
}

/* leaving another's game */
void n64_host_settings_restore(void) {
    sTaken = false;
    sBeneath = sOwn;
    apply(&sOwn);
}

/* the host's, changed */
void network_receive_n64_host_settings(struct Packet *p) {
    if (gNetworkType != NT_CLIENT) { return; }
    u16 number;
    struct HostSettings s;
    packet_read(p, &number, sizeof(u16));
    if (sTaken && (s16) (number - sNumber) <= 0) { return; } /* older */
    sNumber = number;
    sTaken = true;
    packet_read(p, &sBeneath, sizeof(sBeneath));
    packet_read(p, &s, sizeof(s));
    apply(&s);
    n64_mods_read_enabled(p);
    n64_hack_save_next(p);
}
