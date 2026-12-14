/* "Open location": a box to type or paste a web address into. It also
 * asks for the name of an equaliser preset to save. */
#include "ui.h"

#define FIELD_Y   30
#define FIELD_W   (dialog_inner_w(skin, URL_W) - 16)
#define BUTTON_Y  (URL_H - 26)
#define OPEN_X    FIELD_X
#define OPEN_W    38
#define CANCEL_W  50
#define CANCEL_X  (FIELD_X + FIELD_W - CANCEL_W)

int url_hit(const Skin *skin, int x, int y)
{
    int element = dialog_hit(skin, URL_W, &x, &y, UI_URL_TITLEBAR, UI_URL_CLOSE);

    if (element)
        return element;
    if (y >= BUTTON_Y && y < BUTTON_Y + DIALOG_BUTTON_H) {
        if (x >= OPEN_X && x < OPEN_X + OPEN_W)
            return UI_URL_OPEN;
        if (x >= CANCEL_X && x < CANCEL_X + CANCEL_W)
            return UI_URL_CANCEL;
    }
    if (x >= FIELD_X && x < FIELD_X + FIELD_W && y >= FIELD_Y && y < FIELD_Y + FIELD_H)
        return UI_URL_TEXT;
    return UI_NONE;
}

void url_draw(uint32_t *framebuffer, int scale, const Skin *skin, int preset, TextField *field, int focused, int pressed,
              int cursor_on)
{
    Canvas canvas, *c = &canvas;
    int h = URL_H + dialog_extra_h(skin);

    gfx_init(c, framebuffer, URL_W, h, scale);
    dialog_frame(c, skin, URL_W, h, preset ? "SAVE PRESET" : "OPEN LOCATION", focused, pressed == UI_URL_CLOSE);
    gfx_utext(c, &font_list, FIELD_X, 17, preset ? "Name of the equaliser preset:" : "Address of a station or an audio file:",
              skin->dialog.text);
    field_draw(c, skin, dialog_inner_w(skin, URL_W), FIELD_Y, field, cursor_on);

    dialog_button(c, skin, OPEN_X, BUTTON_Y, OPEN_W, preset ? "SAVE" : "OPEN", pressed == UI_URL_OPEN);
    dialog_button(c, skin, CANCEL_X, BUTTON_Y, CANCEL_W, "CANCEL", pressed == UI_URL_CANCEL);
}
