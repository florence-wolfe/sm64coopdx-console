#pragma once
#include "djui.h"

#ifdef TARGET_N64 // the console's screen is 640 units wide: a centered panel as wide as the PC's left one
#define DJUI_THEME_CENTERED_WIDTH 1.0f
// and the player's panels, on the left, narrower: the palette editor's Mario shows to their right (src/game/camera.c)
#define DJUI_THEME_LEFT_WIDTH 352.0f
#else
#define DJUI_THEME_CENTERED_WIDTH 1.3f
#endif
#define DJUI_THEME_CENTERED_HEIGHT 0.921f

enum DjuiThemeType {
    DJUI_THEME_LIGHT,
    DJUI_THEME_DARK,
    DJUI_THEME_FILE_SELECT,
    DJUI_THEME_MARIO,
    DJUI_THEME_ODYSSEY,
    DJUI_THEME_MAX
};

struct DjuiInteractableTheme {
    struct DjuiColor textColor;
    struct DjuiColor disabledTextColor;

    struct DjuiColor defaultRectColor;
    struct DjuiColor cursorDownRectColor;
    struct DjuiColor hoveredRectColor;

    struct DjuiColor defaultBorderColor;
    struct DjuiColor cursorDownBorderColor;
    struct DjuiColor hoveredBorderColor;
};

struct DjuiThreePanelTheme {
    struct DjuiColor rectColor;
    struct DjuiColor borderColor;
};

struct DjuiPanelTheme {
    bool hudFontHeader;
};

struct DjuiTheme {
    const char* id;
    const char* name;
    struct DjuiInteractableTheme interactables;
    struct DjuiThreePanelTheme threePanels;
    struct DjuiPanelTheme panels;
};

extern struct DjuiTheme* gDjuiThemes[];

struct DjuiColor djui_theme_shade_color(struct DjuiColor color, f32 mult);
void djui_themes_init(void);
