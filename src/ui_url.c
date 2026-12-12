/* "Open location": a box to type or paste a web address into. Drawn in the
 * built-in look whatever skin is loaded, like the jump window. It also asks
 * for the name of an equaliser preset to save. */
#include "ui.h"

#include "theme.h"

#include <stdio.h>

#define COL_FIELD     (theme_get()->display)
#define COL_TEXT      (theme_get()->base)
#define COL_SELECTED  (theme_get()->highlight)

#define FIELD_X   8
#define FIELD_Y   30
#define FIELD_W   (URL_W - 16)
#define FIELD_H   14
#define BUTTON_Y  (URL_H - 26)
#define BUTTON_H  18
#define OPEN_X    FIELD_X
#define OPEN_W    38
#define CANCEL_W  50
#define CANCEL_X  (FIELD_X + FIELD_W - CANCEL_W)
#define TEXT_X    (FIELD_X + 4)
#define TEXT_W    (FIELD_W - 7)     /* as much as shows, with the cursor after it */

static int shift;       /* how far a text too long for the field is scrolled */

int url_hit(int x, int y)
{
    int element = dialog_hit(URL_W, x, y, UI_URL_TITLEBAR, UI_URL_CLOSE);

    if (element)
        return element;
    if (y >= BUTTON_Y && y < BUTTON_Y + BUTTON_H) {
        if (x >= OPEN_X && x < OPEN_X + OPEN_W)
            return UI_URL_OPEN;
        if (x >= CANCEL_X && x < CANCEL_X + CANCEL_W)
            return UI_URL_CANCEL;
    }
    if (x >= FIELD_X && x < FIELD_X + FIELD_W && y >= FIELD_Y && y < FIELD_Y + FIELD_H)
        return UI_URL_TEXT;
    return UI_NONE;
}

int url_text_at(int scale, const char *text, int x)
{
    /* All characters are equally wide. */
    int w = gfx_utext_real_width(scale, &font_list, "x"), at = 0;
    int count = ((x - TEXT_X + shift) * scale / 100 + w / 2) / w;

    for (; count > 0 && text[at]; count--)
        for (at++; ((unsigned char)text[at] & 0xC0) == 0x80; at++)
            ;
    return at;
}

/* How wide the first `length` bytes of the text are. */
static int width_to(int scale, const char *text, int length)
{
    char part[1024];

    snprintf(part, sizeof part, "%.*s", length, text);
    return gfx_utext_width(scale, &font_list, part);
}

static void button(Canvas *c, int x, int w, const char *label, int pressed)
{
    gfx_rect(c, x, BUTTON_Y, w, BUTTON_H, COL_BODY);
    gfx_bevel(c, x, BUTTON_Y, w, BUTTON_H, pressed ? COL_DARK : COL_LIGHT, pressed ? COL_LIGHT : COL_DARK);
    gfx_text(c, x + (w + 1 - gfx_text_width(label)) / 2 + pressed, BUTTON_Y + 6 + pressed, label, COL_TEXT);
}

void url_draw(uint32_t *framebuffer, int scale, int preset, const char *text, int cursor, int anchor, int pressed, uint32_t ticks)
{
    Canvas canvas, *c = &canvas;
    int text_w = gfx_utext_width(scale, &font_list, text);
    int cursor_x = width_to(scale, text, cursor), anchor_x = width_to(scale, text, anchor);

    gfx_init(c, framebuffer, URL_W, URL_H, scale);
    dialog_frame(c, URL_W, URL_H, preset ? "SAVE PRESET" : "OPEN LOCATION", pressed == UI_URL_CLOSE);
    gfx_utext(c, &font_list, FIELD_X, 17, preset ? "Name of the equaliser preset:" : "Address of a station or an audio file:", COL_TEXT);

    /* An address too long for the field is scrolled so that the cursor shows. */
    gfx_rect(c, FIELD_X, FIELD_Y, FIELD_W, FIELD_H, COL_FIELD);
    gfx_bevel(c, FIELD_X, FIELD_Y, FIELD_W, FIELD_H, COL_DARK, COL_LIGHT);
    gfx_set_clip(c, FIELD_X + 2, FIELD_Y, FIELD_W - 4, FIELD_H);
    if (shift > text_w - TEXT_W)
        shift = text_w > TEXT_W ? text_w - TEXT_W : 0;
    if (shift > cursor_x)
        shift = cursor_x;
    if (shift < cursor_x - TEXT_W)
        shift = cursor_x - TEXT_W;
    if (cursor != anchor)
        gfx_rect(c, TEXT_X - shift + (cursor_x < anchor_x ? cursor_x : anchor_x), FIELD_Y + 2,
                 cursor_x < anchor_x ? anchor_x - cursor_x : cursor_x - anchor_x, FIELD_H - 4, COL_SELECTED);
    gfx_utext(c, &font_list, TEXT_X - shift, FIELD_Y + 2, text, COL_TEXT);
    if ((ticks / UI_BLINK_MS) % 2 == 0)
        gfx_vline(c, TEXT_X + cursor_x - shift, FIELD_Y + 3, FIELD_H - 6, COL_ICON);
    gfx_reset_clip(c);

    button(c, OPEN_X, OPEN_W, preset ? "SAVE" : "OPEN", pressed == UI_URL_OPEN);
    button(c, CANCEL_X, CANCEL_W, "CANCEL", pressed == UI_URL_CANCEL);
}
