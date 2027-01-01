#include <ctype.h>
#include <string.h>
#include "djui.h"
#include "djui_unicode.h"
#include "djui_hud_utils.h"
#include "game/segment2.h"
#ifdef TARGET_N64
#include "n64/src/hud_kept.h"
#endif

  ///////////
 // color //
///////////

static const struct DjuiColor sDjuiTextDefaultColor = { 220, 220, 220, 255 };
static struct DjuiColor sDjuiTextCurrentColor;

bool djui_text_parse_color(char *begin, const char *end, bool ignoreAlpha, const struct DjuiColor *baseColor, char **nextChar, struct DjuiColor *parsedColor) {
    char *c = begin;

    // Not an escape
    if (*c != '\\') {
        return false;
    }
    c = djui_unicode_next_char(c);

    // Not a color
    if (*c != '#') {
        return false;
    }
    c = djui_unicode_next_char(c);

    // Parse color
    u32 color = 0;
    u8 length = 0;
    while (c < end) {
        if (*c == '\\') {
            break;
        }

        u8 colorPiece = 0;
        if (*c >= '0' && *c <= '9') { colorPiece = *c - '0'; }
        else if (*c >= 'a' && *c <= 'f') { colorPiece = 10 + *c - 'a'; }
        else if (*c >= 'A' && *c <= 'F') { colorPiece = 10 + *c - 'A'; }
        else { // Not a valid color piece
            return false;
        }
        color = (color << 4) | colorPiece;
        length++;

        c = djui_unicode_next_char(c);
    }

    // Unterminated color code
    if (c == end) {
        return false;
    }

    switch (length) {

        // reset to base color
        case 0: {
            if (baseColor && parsedColor) {
                *parsedColor = *baseColor;
            }
        } break;

        // #rgb
        case 3: {
            if (parsedColor) {
                u32 r = (color >> 8) & 0xF;
                u32 g = (color >> 4) & 0xF;
                u32 b = (color >> 0) & 0xF;
                parsedColor->r = (r << 4) | r;
                parsedColor->g = (g << 4) | g;
                parsedColor->b = (b << 4) | b;
                parsedColor->a = 0xFF;
            }
        } break;

        // #rgba
        case 4: {
            if (parsedColor) {
                u32 r = (color >> 12) & 0xF;
                u32 g = (color >> 8) & 0xF;
                u32 b = (color >> 4) & 0xF;
                u32 a = (color >> 0) & 0xF;
                parsedColor->r = (r << 4) | r;
                parsedColor->g = (g << 4) | g;
                parsedColor->b = (b << 4) | b;
                parsedColor->a = ignoreAlpha ? 0xFF : ((a << 4) | a);
            }
        } break;

        // #rrggbb
        case 6: {
            if (parsedColor) {
                parsedColor->r = ((color >> 16) & 0xFF);
                parsedColor->g = ((color >>  8) & 0xFF);
                parsedColor->b = ((color >>  0) & 0xFF);
                parsedColor->a = 0xFF;
            }
        } break;

        // #rrggbbaa
        case 8: {
            if (parsedColor) {
                parsedColor->r = ((color >> 24) & 0xFF);
                parsedColor->g = ((color >> 16) & 0xFF);
                parsedColor->b = ((color >>  8) & 0xFF);
                parsedColor->a = ignoreAlpha ? 0xFF : ((color >> 0) & 0xFF);
            }
        } break;

        // Invalid color
        default: return false;
    }

    if (nextChar) {
        *nextChar = djui_unicode_next_char(c);
    }
    return true;
}

void djui_text_remove_colors(char *str) {
    if (!str) { return; }
    char *colorStart = str;
    const char *strEnd = str + strlen(str);
    while ((colorStart = strstr(colorStart, "\\#"))) {
        char *colorEnd;
        if (djui_text_parse_color(colorStart, strEnd, false, NULL, &colorEnd, NULL) && colorEnd > colorStart) {
            memmove(colorStart, colorEnd, strlen(colorEnd) + 1);
        } else {
            colorStart++;
        }
    }
}

void djui_text_remove_alpha(char *str) {
    if (!str) { return; }
    char *colorStart = str;
    const char *strEnd = str + strlen(str);
    while ((colorStart = strstr(colorStart, "\\#"))) {
        char *colorEnd;
        struct DjuiColor parsedColor;
        if (djui_text_parse_color(colorStart, strEnd, false, NULL, &colorEnd, &parsedColor) && colorEnd > colorStart) {
            u8 length = (u8) (colorEnd - colorStart) - 3;
            switch (length) {

                // #rgba -> #rgb
                case 4: {
                    snprintf(colorStart, strEnd - colorStart, "\\#%01x%01x%01x\\", parsedColor.r >> 4, parsedColor.g >> 4, parsedColor.b >> 4);
                    colorStart = colorEnd - 1;
                    memmove(colorStart, colorStart + 1, strlen(colorStart + 1) + 1);
                } break;

                // #rrggbbaa -> #rrggbb
                case 8: {
                    snprintf(colorStart, strEnd - colorStart, "\\#%02x%02x%02x\\", parsedColor.r, parsedColor.g, parsedColor.b);
                    colorStart = colorEnd - 2;
                    memmove(colorStart, colorStart + 2, strlen(colorStart + 2) + 1);
                } break;

                // Nothing to change
                default: {
                    colorStart = colorEnd;
                } break;
            }
        } else {
            colorStart++;
        }
    }
}

char *djui_text_get_uncolored_string(char *dest, size_t length, const char *str) {
    if (!dest) {
        dest = malloc(length * sizeof(char));
        if (!dest) {
            return NULL;
        }
    }
    strncpy(dest, str, length - 1);
    dest[length - 1] = 0;
    djui_text_remove_colors(dest);
    return dest;
}

  ////////////////
 // properties //
////////////////

void djui_text_set_text(struct DjuiText* text, const char* message) {
    // validate that the text needs to change
    if (text->message != NULL && strcmp(text->message, message) == 0) {
        return;
    }

    // deallocate old message
    if (text->message != NULL) {
        free(text->message);
    }

    // allocate and set new message
    u16 messageLen = strlen(message);
    text->message = calloc((messageLen + 1), sizeof(char));
#ifdef TARGET_N64 // no room for all of it: none
    if (text->message == NULL) {
        text->message = calloc(1, sizeof(char));
        return;
    }
#endif
    memcpy(text->message, message, sizeof(char) * (messageLen + 1));
}

void djui_text_set_font(struct DjuiText* text, const struct DjuiFont* font) {
    text->font = font;
}

void djui_text_set_font_scale(struct DjuiText* text, f32 fontScale) {
    text->fontScale = fontScale;
}

void djui_text_set_drop_shadow(struct DjuiText* text, f32 r, f32 g, f32 b, f32 a) {
    text->dropShadow.r = r;
    text->dropShadow.g = g;
    text->dropShadow.b = b;
    text->dropShadow.a = a;
}

void djui_text_set_alignment(struct DjuiText* text, enum DjuiHAlign hAlign, enum DjuiVAlign vAlign) {
    text->textHAlign = hAlign;
    text->textVAlign = vAlign;
}

  ///////////////
 // rendering //
///////////////

static f32 sTextRenderX = 0;
static f32 sTextRenderY = 0;
static f32 sTextRenderLastX = 0;
static f32 sTextRenderLastY = 0;

bool djui_text_is_printable(const char *c) {
    return c != NULL && (!iscntrl(*c) || *c == 0x7F); // the star
}

static void djui_text_translate(f32 x, f32 y) {
    sTextRenderX += x;
    sTextRenderY += y;
}

#ifdef TARGET_N64
// An atlas's font's glyphs are drawn at their places, a line of a color at once (n64/src/djui_gfx.c's pen), not each a quad that matrices
// of its own move and scale, which took a popup of one line 5 ms of a console's frame; and the text's clip is set once.
bool n64_djui_pen_color(bool prim, u8 r, u8 g, u8 b, u8 a);
void n64_djui_pen_begin(f32 unit);
void n64_djui_pen_move(f32 x, f32 y);
void n64_djui_pen_end(void);
static bool sPen, sPenClipped;
static f32 sPenX, sPenY, sPenUnit; // the text's top left and its font's size, in pixels
#endif

static void djui_text_set_env_color(u8 r, u8 g, u8 b, u8 a) {
#ifdef TARGET_N64
    if (n64_djui_pen_color(false, r, g, b, a)) { return; }
    gDPPipeSync(gDisplayListHead++);
#endif
    gDPSetEnvColor(gDisplayListHead++, r, g, b, a);
}

static void djui_text_render_single_char(struct DjuiText* text, char* c) {
    struct DjuiBaseRect* comp = &text->base.comp;

    f32 dX = comp->x + sTextRenderX * text->fontScale;
    f32 dY = comp->y + sTextRenderY * text->fontScale;
    f32 dW = text->font->charWidth  * text->fontScale;
    f32 dH = text->font->charHeight * text->fontScale;

#ifdef TARGET_N64
    struct DjuiBaseRect* clip = &text->base.clip;
    if (sPen && sPenClipped) {
        if (dX + dW < clip->x || dX > clip->x + clip->width || dY + dH < clip->y || dY > clip->y + clip->height) { return; }
    } else
#endif
    if (djui_gfx_add_clipping_specific(&text->base, dX, dY, dW, dH)) {
        return;
    }

    f32 x = sTextRenderX, y = sTextRenderY;
#ifdef TARGET_N64
    // a glyph at a whole pixel: the console draws a texel a pixel, so one on a half pixel samples its texels'
    // edges, and the matrices' rounding moves some of a line's a pixel over, onto their neighbours
    f32 k = text->fontScale * djui_gfx_get_scale();
    x = (f32) (s32) (x * k + (x >= 0 ? 0.5f : -0.5f));
    y = (f32) (s32) (y * k + (y >= 0 ? 0.5f : -0.5f));
    if (sPen) {
        sPenClipped = true;
        n64_djui_pen_move(sPenX + x, sPenY + y);
        text->font->render_char(c);
        return;
    }
    x /= k, y /= k;
#endif
    create_dl_translation_matrix(DJUI_MTX_NOPUSH, x - sTextRenderLastX, (y - sTextRenderLastY) * -1.0f, 0);
    text->font->render_char(c);

    sTextRenderLastX = x;
    sTextRenderLastY = y;
}

static void djui_text_render_char(struct DjuiText* text, char* c) {
    if (text->dropShadow.a > 0) {
        // render drop shadow
        sTextRenderX += 1.0f / text->fontScale;
        sTextRenderY += 1.0f / text->fontScale;
        djui_text_set_env_color(text->dropShadow.r, text->dropShadow.g, text->dropShadow.b, text->dropShadow.a);
        djui_text_render_single_char(text, c);
        djui_text_set_env_color(sDjuiTextCurrentColor.r, sDjuiTextCurrentColor.g, sDjuiTextCurrentColor.b, sDjuiTextCurrentColor.a);
        sTextRenderX -= 1.0f / text->fontScale;
        sTextRenderY -= 1.0f / text->fontScale;
    }
    djui_text_render_single_char(text, c);
}

static f32 djui_text_measure_word_width(struct DjuiText* text, char* message) {
    f32 width = 0;
    char* c = message;
    const char *end = message + strlen(message);
    while (*c != '\0') {

        // color code
        if (djui_text_parse_color(c, end, true, NULL, &c, NULL)) {
            continue;
        }

        // end of word due to unprintable chars or space
        if (!djui_text_is_printable(c) || *c == ' ') {
            return width;
        }

        width += text->font->char_width(c);
        c = djui_unicode_next_char(c);
    }
    return width;
}

static void djui_text_read_line(struct DjuiText* text, char** message, f32* lineWidth, f32 maxLineWidth, bool onLastLine, UNUSED bool* ellipses) {
    *lineWidth = 0;
    char* lastC = "\0";

    /*f32 ellipsesWidth = gDialogCharWidths[0x3F] * 3.0f;
    u16 lastSafeEllipsesIndex = *index;
    u16 lastSafeEllipsesLineWidth = *lineWidth + ellipsesWidth;*/

    char* c = *message;
    const char *end = *message + strlen(*message);
    while (*c != '\0') {
        f32 charWidth = text->font->char_width(c);

        // check for color code
        if (*c == '\\') {
            lastC = c;
            if (djui_text_parse_color(c, end, true, NULL, &c, NULL)) {
                lastC = c;
                continue;
            }
        }

        // check for newline
        if (*c == '\n') {
            c = djui_unicode_next_char(c);
            break;
        }

        // check to see if this character would exceed size
        if (*lineWidth + charWidth >= maxLineWidth) {
            break;
        }

        // check to see if this word exceeds size
        if (!onLastLine && *lastC == ' ' && *c != ' ') {
            f32 wordWidth = djui_text_measure_word_width(text, c);
            if (*lineWidth + wordWidth >= maxLineWidth) {
                *message = c;
                return;
            }
        }

        *lineWidth += charWidth;

        // check for safe ellipses index
        /*if (onLastLine && ((*lineWidth + ellipsesWidth) < maxLineWidth)) {
            lastSafeEllipsesIndex = *index;
            lastSafeEllipsesLineWidth = *lineWidth + ellipsesWidth;
        }*/

        lastC = c;
        c = djui_unicode_next_char(c);
    }

    // check to see if we should replace the end of the last line with ellipses
    /*if (onLastLine && message[*index] != '\0') {
        *index = lastSafeEllipsesIndex;
        *lineWidth = lastSafeEllipsesLineWidth;
        *ellipses = true;
    }*/
    *message = c;
}

int djui_text_count_lines(struct DjuiText* text, u16 maxLines) {
    struct DjuiBaseRect* comp = &text->base.comp;
    char* c = text->message;
    f32 maxLineWidth = comp->width / ((f32)text->fontScale);
    u16 lineCount = 0;
    while (*c != '\0') {
        bool onLastLine = lineCount + 1 >= maxLines;
        f32 lineWidth;
        bool ellipses;
        djui_text_read_line(text, &c, &lineWidth, maxLineWidth, onLastLine, &ellipses);
        lineCount++;
        if (onLastLine) { break; }
    }
    return lineCount;
}

f32 djui_text_find_width(struct DjuiText* text, u16 maxLines) {
    struct DjuiBaseRect* comp = &text->base.comp;
    char* c = text->message;
    f32 maxLineWidth = comp->width / ((f32)text->fontScale);
    u16 lineCount = 0;

    f32 largestWidth = 0;

    while (*c != '\0') {
        bool onLastLine = lineCount + 1 >= maxLines;
        f32 lineWidth;
        bool ellipses;
        djui_text_read_line(text, &c, &lineWidth, maxLineWidth, onLastLine, &ellipses);
        largestWidth = fmax(largestWidth, lineWidth);
        lineCount++;
        if (onLastLine) { break; }
    }
    return largestWidth * text->fontScale;
}

static void djui_text_render_line(struct DjuiText* text, char* c1, char* c2, f32 lineWidth, bool ellipses) {
    struct DjuiBase* base     = &text->base;
    struct DjuiBaseRect* comp = &base->comp;
    f32 curWidth = 0;

    // horizontal alignment
    if (text->textHAlign == DJUI_HALIGN_CENTER) {
        // center text
        f32 offset = (comp->width / text->fontScale) / 2.0f - lineWidth / 2.0f;
        djui_text_translate(offset, 0);
        curWidth = offset;
    } else if (text->textHAlign == DJUI_HALIGN_RIGHT) {
        // right align text
        f32 offset = (comp->width / text->fontScale) - lineWidth;
        djui_text_translate(offset, 0);
        curWidth = offset;
    }

    // render the line
    text->font->render_begin();
#ifdef TARGET_N64
    if (sPen) { n64_djui_pen_begin(sPenUnit); }
#endif

    for (char* c = c1; c < c2;) {
        struct DjuiColor parsedColor;
        if (djui_text_parse_color(c, c2, true, &sDjuiTextDefaultColor, &c, &parsedColor)) {
            sDjuiTextCurrentColor.r = parsedColor.r;
            sDjuiTextCurrentColor.g = parsedColor.g;
            sDjuiTextCurrentColor.b = parsedColor.b;
            djui_text_set_env_color(sDjuiTextCurrentColor.r, sDjuiTextCurrentColor.g, sDjuiTextCurrentColor.b, sDjuiTextCurrentColor.a);
            continue;
        }

        f32 charWidth = text->font->char_width(c);
        if (*c != '\n' && *c != ' ') {
            djui_text_render_char(text, c);
        }

        djui_text_translate(charWidth, 0);
        curWidth += charWidth;
        c = djui_unicode_next_char(c);
    }

    // render ellipses
    if (ellipses) {
        char* c = ".";
        for (int i = 0; i < 3; i++) {
            f32 charWidth = text->font->char_width(c);
            djui_text_render_char(text, c);
            djui_text_translate(charWidth, 0);
            curWidth += charWidth;
            c = djui_unicode_next_char(c);
        }
    }

    text->font->render_end();
#ifdef TARGET_N64
    if (sPen) { n64_djui_pen_end(); }
#endif

    // reset translation matrix
    djui_text_translate(-curWidth, text->font->lineHeight);
}

  ////////////
 // events //
////////////

#ifdef TARGET_N64
// Whether a text is drawn already, by the list kept of it, all that its commands come from as it was last frame
// (n64/src/hud_kept.c), as a popup's are for most of its six seconds. If not, it's drawn after this, and then n64_hud_drawn.
static bool djui_text_again(const struct DjuiText* text) {
    const struct DjuiBase* base = &text->base;
    const struct DjuiBaseRect* clip = &base->clip;
    union { struct DjuiBaseRect rects[2]; u32 u[8]; } at = {{ base->comp, *clip }};
    const union { f32 f; u32 u; } scale = { text->fontScale };
    if (text->font->render_begin == djui_gfx_render_texture_tile_font_begin) {
        // its letters are at whole pixels, and so is what it's clipped to (djui_gfx_add_clipping_specific): as a popup comes to rest it
        // still moves for a second, by less than one
        f32 x = base->comp.x, y = base->comp.y, k = djui_gfx_get_scale();
        djui_gfx_position_translate(&x, &y);
        at.u[0] = (s32) (x + 0.5f), at.u[1] = (s32) (y + 0.5f);
        at.u[4] = (s32) (clip->x * k), at.u[6] = (s32) ((clip->x + clip->width) * k + 0.999f);
        at.u[5] = (s32) (clip->y * k), at.u[7] = (s32) ((clip->y + clip->height) * k + 0.999f);
    }
    u32 sum = 0x811C9DC5;
    for (const char* c = text->message; *c != '\0'; c++) { sum = (sum ^ (u8) *c) * 0x01000193; }
    const u32 key[N64_HUD_KEY] = {
        0x100 | text->textHAlign | text->textVAlign << 2, // (none of djui_hud_again's)
        at.u[0], at.u[1], at.u[2], at.u[3], at.u[4], at.u[5], at.u[6], at.u[7],
        base->color.r << 24 | base->color.g << 16 | base->color.b << 8 | base->color.a,
        text->dropShadow.r << 24 | text->dropShadow.g << 16 | text->dropShadow.b << 8 | text->dropShadow.a,
        sum, (u32) text->font ^ scale.u,
    };
    return n64_hud_again(key, sum, NULL);
}
#endif

static bool djui_text_render(struct DjuiBase* base) {
    struct DjuiText* text     = (struct DjuiText*)base;
    struct DjuiBaseRect* comp = &base->comp;
#ifdef TARGET_N64
    if (djui_text_again(text)) { return true; }
#endif

    if (text->font->textBeginDisplayList != NULL) {
        gSPDisplayList(gDisplayListHead++, text->font->textBeginDisplayList);
    }

    // reset render location
    sTextRenderX = 0;
    sTextRenderY = 0;
    sTextRenderLastX = 0;
    sTextRenderLastY = 0;

    // translate position
    f32 translatedX = comp->x;
    f32 translatedY = comp->y;
    djui_gfx_position_translate(&translatedX, &translatedY);
#ifdef TARGET_N64
    translatedX = (f32) (s32) (translatedX + 0.5f); // at a whole pixel, as its glyphs (djui_text_render_single_char)
    translatedY = (f32) (s32) (translatedY + 0.5f);
    sPen = text->font->render_begin == djui_gfx_render_texture_tile_font_begin;
    sPenClipped = false;
    sPenX = translatedX, sPenY = SCREEN_HEIGHT - translatedY + 1; // (the row its quads came to)
    if (!sPen)
#endif
    create_dl_translation_matrix(DJUI_MTX_PUSH, translatedX, translatedY, 0);

    // compute size
    f32 translatedWidth  = comp->width;
    f32 translatedHeight = comp->height;
    djui_gfx_scale_translate(&translatedWidth, &translatedHeight);

    // compute font size
    f32 translatedFontSize = text->fontScale;
    djui_gfx_size_translate(&translatedFontSize);
#ifdef TARGET_N64
    sPenUnit = translatedFontSize;
    if (!sPen)
#endif
    create_dl_scale_matrix(DJUI_MTX_NOPUSH, translatedFontSize, translatedFontSize, 1.0f);

    // set color
    gDPSetPrimColor(gDisplayListHead++, 0, 0, 255, 255, 255, 255);
    djui_text_set_env_color(base->color.r, base->color.g, base->color.b, base->color.a);
    sDjuiTextCurrentColor = base->color;

    // count lines
    u16 maxLines = comp->height / ((f32)text->font->lineHeight * text->fontScale);
    f32 maxLineWidth = comp->width / ((f32)text->fontScale);
    u16 lineCount = djui_text_count_lines(text, maxLines);

    // do vertical alignment
    f32 vOffset = 0;
    if (text->textVAlign == DJUI_VALIGN_CENTER) {
        vOffset += (comp->height / text->fontScale) / 2.0f;
        vOffset -= (lineCount * text->font->charHeight) / 2.0f;
    } else if (text->textVAlign == DJUI_VALIGN_BOTTOM) {
        vOffset += (comp->height / text->fontScale);
        vOffset -= (lineCount * text->font->charHeight);
    }
    djui_text_translate(0, vOffset);

    // render lines
    char* c1 = text->message;
    char* c2 = c1;
    f32 lineWidth;
    u16 lineIndex = 0;
    bool ellipses = false;
    while (*c1 != '\0') {
        bool onLastLine = lineIndex + 1 >= maxLines;
        djui_text_read_line(text, &c2, &lineWidth, maxLineWidth, onLastLine, &ellipses);
        djui_text_render_line(text, c1, c2, lineWidth, ellipses);
        c1 = c2;
        lineIndex++;
        if (onLastLine) { break; }
    }

#ifdef TARGET_N64
    if (!sPen)
#endif
    gSPPopMatrix(gDisplayListHead++, G_MTX_MODELVIEW);
    gSPDisplayList(gDisplayListHead++, dl_ia_text_end);
#ifdef TARGET_N64
    n64_hud_drawn();
#endif
    return true;
}

static void djui_text_destroy(struct DjuiBase* base) {
    struct DjuiText* text = (struct DjuiText*)base;
    free(text->message);
    free(text);
}

struct DjuiText* djui_text_create(struct DjuiBase* parent, const char* message) {
    struct DjuiText* text = calloc(1, sizeof(struct DjuiText));
    struct DjuiBase* base = &text->base;

    djui_base_init(parent, base, djui_text_render, djui_text_destroy);

    text->message = NULL;
    djui_text_set_font(text, gDjuiFonts[configDjuiThemeFont == 0 ? FONT_NORMAL : FONT_ALIASED]);
    djui_text_set_font_scale(text, text->font->defaultFontScale);
    djui_text_set_text(text, message);
    djui_text_set_alignment(text, DJUI_HALIGN_LEFT, DJUI_VALIGN_TOP);
    djui_text_set_drop_shadow(text, 0, 0, 0, 0);

    return text;
}
