#include <string.h>

#include "djui.h"
#include "djui_panel_menu.h"
#include "djui_panel_playerlist.h"
#include "djui_panel_modlist.h"
#include "game/level_info.h"
#include "game/mario_misc.h"
#include "pc/configfile.h"
#include "pc/network/network.h"
#include "pc/utils/misc.h"

extern ALIGNED8 const u8 texture_hud_char_mario_head[];

extern ALIGNED8 const Texture texture_ping_empty[];
extern ALIGNED8 const Texture texture_ping_one[];
extern ALIGNED8 const Texture texture_ping_two[];
extern ALIGNED8 const Texture texture_ping_three[];
extern ALIGNED8 const Texture texture_ping_four[];
extern ALIGNED8 const Texture texture_ping_full[];

struct DjuiThreePanel* gDjuiPlayerList = NULL;
bool gAttemptingToOpenPlayerlist = false;

static struct DjuiFlowLayout* djuiRow[MAX_PLAYERS] = { 0 };
static struct DjuiImage* djuiHeadIconImages[MAX_PLAYERS] = { 0 };
static struct DjuiImage* djuiPingImages[MAX_PLAYERS] = { 0 };
static struct DjuiText* djuiTextNames[MAX_PLAYERS] = { 0 };
static struct DjuiText* djuiTextDescriptions[MAX_PLAYERS] = { 0 };
static struct DjuiText* djuiTextLocations[MAX_PLAYERS] = { 0 };
static struct DjuiText* djuiTextAct[MAX_PLAYERS] = { 0 };
#ifdef TARGET_N64
static struct DjuiText* djuiTextRoomCode = NULL;
extern char gN64RoomCode[]; // n64/src/net.c
#endif

#ifdef TARGET_N64 // in the console's 640 units: its players' rows; descriptions, which only mods set, take room from the names, locations and acts
static bool sDescribed;
const u8 sPlayerListSize = MAX_PLAYERS;
#define PLAYER_LIST_WIDTH 600
#else
const u8 sPlayerListSize = 16;
#define PLAYER_LIST_WIDTH 710
#endif
u8 sPageIndex = 0;
static u8 sPlayer = 0; // all player slots always exist this switches their visibility on and off if they're connected or not

static void playerlist_update_row(u8 i, struct NetworkPlayer *np) {
    u8 charIndex = np->overrideModelIndex;
    char sActNum[7];
    if (np->currActNum != 99 && np->currActNum != 0) {
        snprintf(sActNum, 7, "# %d", np->currActNum);
    } else if (np->currActNum == 0) {
        snprintf(sActNum, 7, " ");
    } else {
        snprintf(sActNum, 7, "Done");
    }
    if (charIndex >= CT_MAX) { charIndex = 0; }
    djuiHeadIconImages[i]->textureInfo.texture = gCharacters[charIndex].hudHeadTexture.texture;

    s16 pingValue = np->ping / 150;
    switch (pingValue) {
        case 0:  djuiPingImages[i]->textureInfo.texture = texture_ping_full;  break;
        case 1:  djuiPingImages[i]->textureInfo.texture = texture_ping_four;  break;
        case 2:  djuiPingImages[i]->textureInfo.texture = texture_ping_three; break;
        case 3:  djuiPingImages[i]->textureInfo.texture = texture_ping_two;   break;
        case 4:  djuiPingImages[i]->textureInfo.texture = texture_ping_one;   break;
        default: djuiPingImages[i]->textureInfo.texture = texture_ping_empty; break;
    }

    u8 visible = np->connected;
    if (np == gNetworkPlayerServer && gServerSettings.headlessServer) {
        visible = false;
    } else if (sPlayer < sPlayerListSize * sPageIndex) {
        visible = false;
        sPlayer++;
    }

    djui_base_set_visible(&djuiRow[i]->base, visible);
    djui_base_set_visible(&djuiPingImages[i]->base, configShowPing);

    u8* rgb = network_get_player_text_color(np->localIndex);
    djui_base_set_color(&djuiTextNames[i]->base, rgb[0], rgb[1], rgb[2], 255);
    djui_text_set_text(djuiTextNames[i], np->name);

    djui_base_set_color(&djuiTextDescriptions[i]->base, np->descriptionR, np->descriptionG, np->descriptionB, np->descriptionA);
    djui_text_set_text(djuiTextDescriptions[i], np->description);

    djui_text_set_text(djuiTextLocations[i],
        np->overrideLocation[0] == '\0'
          ? get_level_name(np->currCourseNum, np->currLevelNum, np->currAreaIndex)
          : np->overrideLocation
    );
    djui_text_set_text(djuiTextAct[i], sActNum);
    djui_base_set_size(&djuiTextAct[i]->base, configShowPing ? 65 : 100, 32.0f);
#ifdef TARGET_N64
    djui_base_set_visible(&djuiTextDescriptions[i]->base, sDescribed);
    djui_base_set_size(&djuiTextDescriptions[i]->base, 110, 32.0f);
    djui_base_set_size(&djuiTextNames[i]->base, sDescribed ? 130 : 180, 32.0f);
    djui_base_set_size(&djuiTextLocations[i]->base, sDescribed ? 190 : 200, 32.0f);
    if (sDescribed) { djui_base_set_size(&djuiTextAct[i]->base, 60, 32.0f); }
#endif
}

void djui_panel_playerlist_on_render_pre(UNUSED struct DjuiBase* base, UNUSED bool* skipRender) {
    if (gDjuiInMainMenu || gNetworkType == NT_NONE) {
        if (gDjuiPlayerList != NULL) {
            djui_base_set_visible(&gDjuiPlayerList->base, false);
        }
        if (gDjuiModList != NULL) {
            djui_base_set_visible(&gDjuiModList->base, false);
        }
        return;
    }

    s32 j = 0;
    sPlayer = 0;
#ifdef TARGET_N64
    sDescribed = false;
    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        sDescribed |= gNetworkPlayers[i].connected && gNetworkPlayers[i].description[0] != '\0';
    }
#endif

    for (s32 i = 0; i < MAX_PLAYERS; i++) {
        struct NetworkPlayer *np = &gNetworkPlayers[i];
        if (!np->connected) { continue; }
        playerlist_update_row(j++, np);
    }

    while (j < MAX_PLAYERS) {
        djui_base_set_visible(&djuiRow[j]->base, false);
        j++;
    }
#ifdef TARGET_N64
    djui_text_set_text(djuiTextRoomCode, gN64RoomCode);
#endif
}

void djui_panel_playerlist_create(UNUSED struct DjuiBase* caller) {
    f32 bodyHeight = (sPlayerListSize * 32) + (sPlayerListSize - 1) * 4;

    // delete old player list
    if (gDjuiPlayerList != NULL) {
        djui_base_destroy(&gDjuiPlayerList->base);
        gDjuiPlayerList = NULL;
    }

    struct DjuiThreePanel* panel = djui_panel_menu_create(DLANG(PLAYER_LIST, PLAYERS), false);
    djui_three_panel_set_body_size(panel, bodyHeight);
    gDjuiPlayerList = panel;
    panel->base.on_render_pre = djui_panel_playerlist_on_render_pre;
    djui_base_set_alignment(&panel->base, DJUI_HALIGN_CENTER, DJUI_VALIGN_CENTER);
    djui_base_set_size_type(&panel->base, DJUI_SVT_ABSOLUTE, DJUI_SVT_ABSOLUTE);
    djui_base_set_size(&panel->base, PLAYER_LIST_WIDTH, bodyHeight + (32 + 16) + 32 + 32);
    djui_base_set_visible(&panel->base, false);
#ifdef TARGET_N64 // the console's room code, which others join with, at the header's right
    struct DjuiText* code = djui_text_create(djui_three_panel_get_header(panel), "");
    djui_base_set_size_type(&code->base, DJUI_SVT_ABSOLUTE, DJUI_SVT_RELATIVE);
    djui_base_set_size(&code->base, 200, 1.0f);
    djui_base_set_alignment(&code->base, DJUI_HALIGN_RIGHT, DJUI_VALIGN_TOP);
    djui_base_set_color(&code->base, 220, 220, 220, 255);
    djui_text_set_alignment(code, DJUI_HALIGN_RIGHT, DJUI_VALIGN_BOTTOM);
    djuiTextRoomCode = code;
#endif
    struct DjuiBase* body = djui_three_panel_get_body(panel);
    djui_flow_layout_set_margin((struct DjuiFlowLayout*)body, 4);

    for (u8 i = 0; i < MAX_PLAYERS; i++) {
        struct DjuiFlowLayout* row = djui_flow_layout_create(body);
        djui_base_set_size_type(&row->base, DJUI_SVT_RELATIVE, DJUI_SVT_ABSOLUTE);
        djui_base_set_size(&row->base, 1.0f, 32.0f);
        int v = (i % 2) ? 16 : 32;
        djui_base_set_color(&row->base, v, v, v, 128);
        djui_flow_layout_set_flow_direction(row, DJUI_FLOW_DIR_RIGHT);
        djui_flow_layout_set_margin(row, 8);
        djui_base_set_visible(&row->base, false);
        djuiRow[i] = row;

        struct DjuiImage* i1 = djui_image_create(&row->base, texture_ping_empty, 16, 16, G_IM_FMT_RGBA, G_IM_SIZ_16b);
        djui_base_set_size(&i1->base, 32, 32);
        djuiPingImages[i] = i1;

        struct DjuiImage* i2 = djui_image_create(&row->base, texture_hud_char_mario_head, 16, 16, G_IM_FMT_RGBA, G_IM_SIZ_16b);
        djui_base_set_size(&i2->base, 32, 32);
        djuiHeadIconImages[i] = i2;

        int t = 220;
        struct DjuiText* t2 = djui_text_create(&row->base, DLANG(PLAYER_LIST, NAME));
        djui_base_set_size_type(&t2->base, DJUI_SVT_ABSOLUTE, DJUI_SVT_ABSOLUTE);
        djui_base_set_size(&t2->base, 180, 32.0f);
        djui_base_set_color(&t2->base, t, t, t, 255);
        djuiTextNames[i] = t2;

        struct DjuiText* t3 = djui_text_create(&row->base, "");
        djui_base_set_size_type(&t3->base, DJUI_SVT_ABSOLUTE, DJUI_SVT_ABSOLUTE);
        djui_base_set_size(&t3->base, 100, 32.0f);
        djui_base_set_color(&t3->base, 220, 220, 220, 255);
        djui_text_set_alignment(t3, DJUI_HALIGN_CENTER, DJUI_VALIGN_TOP);
        djuiTextDescriptions[i] = t3;
#ifdef TARGET_N64
        djui_base_set_visible(&t3->base, false);
#endif

        struct DjuiText* t4 = djui_text_create(&row->base, DLANG(PLAYER_LIST, LOCATION));
        djui_base_set_size_type(&t4->base, DJUI_SVT_ABSOLUTE, DJUI_SVT_ABSOLUTE);
        djui_base_set_size(&t4->base, 300 - 100, 32.0f);
        djui_base_set_color(&t4->base, t, t, t, 255);
        djui_text_set_alignment(t4, DJUI_HALIGN_RIGHT, DJUI_VALIGN_TOP);
        djuiTextLocations[i] = t4;

        struct DjuiText* t5 = djui_text_create(&row->base, DLANG(PLAYER_LIST, ACT));
        djui_base_set_size_type(&t5->base, DJUI_SVT_ABSOLUTE, DJUI_SVT_ABSOLUTE);
        djui_base_set_size(&t5->base, 100, 32.0f);
        djui_base_set_color(&t5->base, t, t, t, 255);
        djui_text_set_alignment(t5, DJUI_HALIGN_RIGHT, DJUI_VALIGN_TOP);
        djuiTextAct[i] = t5;
    }
}
