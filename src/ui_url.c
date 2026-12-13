/* "Open location": a box to type or paste a web address into. Drawn in the
 * built-in look whatever skin is loaded, like the jump window. It also asks
 * for the name of an equaliser preset to save. */
#include "ui.h"

#include "theme.h"

#define COL_TEXT      (theme_get()->base)

#define FIELD_Y   30
#define FIELD_W   (URL_W - 16)
#define BUTTON_Y  (URL_H - 26)
#define BUTTON_H  18
#define OPEN_X    FIELD_X
#define OPEN_W    38
#define CANCEL_W  50
#define CANCEL_X  (FIELD_X + FIELD_W - CANCEL_W)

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

static void button(Canvas *c, int x, int w, const char *label, int pressed)
{
    gfx_rect(c, x, BUTTON_Y, w, BUTTON_H, COL_BODY);
    gfx_bevel(c, x, BUTTON_Y, w, BUTTON_H, pressed ? COL_DARK : COL_LIGHT, pressed ? COL_LIGHT : COL_DARK);
    gfx_text(c, x + (w + 1 - gfx_text_width(label)) / 2 + pressed, BUTTON_Y + 6 + pressed, label, COL_TEXT);
}

void url_draw(uint32_t *framebuffer, int scale, int preset, TextField *field, int pressed, int cursor_on)
{
    Canvas canvas, *c = &canvas;

    gfx_init(c, framebuffer, URL_W, URL_H, scale);
    dialog_frame(c, URL_W, URL_H, preset ? "SAVE PRESET" : "OPEN LOCATION", pressed == UI_URL_CLOSE);
    gfx_utext(c, &font_list, FIELD_X, 17, preset ? "Name of the equaliser preset:" : "Address of a station or an audio file:", COL_TEXT);
    field_draw(c, scale, URL_W, FIELD_Y, field, cursor_on);

    button(c, OPEN_X, OPEN_W, preset ? "SAVE" : "OPEN", pressed == UI_URL_OPEN);
    button(c, CANCEL_X, CANCEL_W, "CANCEL", pressed == UI_URL_CANCEL);
}
