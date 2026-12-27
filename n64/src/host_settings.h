/* The game's settings, the host's choice: coopdx's server settings (gServerSettings) and which built-in mods
 * are on (gBuiltinModsEnabled, n64/src/mods.h). n64/src/host_settings.c. */
#pragma once
#include <stdbool.h>
#include "types.h"

/* as the save keeps them (n64/src/settings.c) and the host sends them */
struct HostSettings {
    u32 mods;
    u8 playerInteractions;
    u8 bouncyLevelBounds;
    u8 pvpType;
    u8 stayInLevelAfterStar;
    u8 playerKnockbackStrength;
    u8 skipIntro;
    u8 bubbleDeath;
    u8 nametags;
    u8 pauseAnywhere;
    u8 movesOff; /* characters' own moves, no one's (n64/src/moves.c) */
    u8 unused[2];
};

bool n64_host_settings_editable(void);
void n64_host_settings_keep(void);
struct ServerSettings; /* src/pc/network/network.h */
void n64_host_settings_changed(const struct ServerSettings *was);
void n64_host_settings_mods(bool on);
void n64_host_settings_send(void);
void n64_host_settings_own(struct HostSettings *s);
void n64_host_settings_load(const struct HostSettings *s);
void n64_host_settings_restore(void);
