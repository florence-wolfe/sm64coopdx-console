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
#include "mods/hide_and_seek.h"

STATIC_ASSERT(sizeof(struct HostSettings) % 8 == 0, "the settings fill whole blocks of the save");

static struct HostSettings sOwn;

static void current(struct HostSettings *s) {
    bzero(s, sizeof(*s));
    s->mods = gBuiltinModsEnabled;
    s->playerInteractions = gServerSettings.playerInteractions;
    s->bouncyLevelBounds = gServerSettings.bouncyLevelBounds;
    s->pvpType = gServerSettings.pvpType;
    s->stayInLevelAfterStar = gServerSettings.stayInLevelAfterStar;
    s->playerKnockbackStrength = gServerSettings.playerKnockbackStrength;
    s->skipIntro = gServerSettings.skipIntro;
    s->bubbleDeath = gServerSettings.bubbleDeath;
    s->nametags = gServerSettings.nametags;
    s->pauseAnywhere = gServerSettings.pauseAnywhere;
    n64_hide_and_seek_settings_beneath(s); /* not what Hide & Seek sets over them while it's on */
}

static void apply(const struct HostSettings *s) {
    gBuiltinModsEnabled = s->mods & (u32) ((1ull << gBuiltinModCount) - 1);
    gServerSettings.playerInteractions = s->playerInteractions;
    gServerSettings.bouncyLevelBounds = s->bouncyLevelBounds;
    gServerSettings.pvpType = s->pvpType;
    gServerSettings.stayInLevelAfterStar = s->stayInLevelAfterStar;
    gServerSettings.playerKnockbackStrength = s->playerKnockbackStrength;
    gServerSettings.skipIntro = s->skipIntro;
    gServerSettings.bubbleDeath = s->bubbleDeath;
    gServerSettings.nametags = s->nametags;
    gServerSettings.pauseAnywhere = s->pauseAnywhere;
}

/* only the host's are the game's */
bool n64_host_settings_editable(void) {
    return gNetworkType != NT_CLIENT;
}

/* The game's settings as this console has them now are its own (at boot, and after its panels changed
 * them): sent to its players if it hosts any. */
void n64_host_settings_keep(void) {
    current(&sOwn);
    if (gNetworkType != NT_SERVER || !network_player_any_connected()) { return; }
    struct Packet p = { 0 };
    packet_init(&p, PACKET_N64_HOST_SETTINGS, true, PLMT_NONE);
    packet_write(&p, &sOwn, sizeof(sOwn));
    n64_mods_write_enabled(&p); /* its mods by their ids, for the players' own lists (sOwn's by its) */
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

/* leaving another's game */
void n64_host_settings_restore(void) {
    apply(&sOwn);
}

/* the host's, changed */
void network_receive_n64_host_settings(struct Packet *p) {
    if (gNetworkType != NT_CLIENT) { return; }
    struct HostSettings s;
    packet_read(p, &s, sizeof(s));
    apply(&s);
    n64_mods_read_enabled(p);
}
