/* What the small windows drawn in the built-in look have in common (jump to
 * file, about): the frame, the title bar and its close button, and the box
 * for typing into. */
#include "ui.h"

#include "theme.h"

#include <stdio.h>

#define TITLE_H     DIALOG_TITLE_H
#define CLOSE_SIZE  9
#define CLOSE_Y     3
#define CAPTION_X   6
#define TEXT_X      (FIELD_X + 4)

/* Left edge of the close button in a window `w` wide. */
static int close_x(int w)
{
    return w - CLOSE_SIZE - 2;
}

int dialog_hit(int w, int x, int y, int titlebar, int close)
{
    if (x >= close_x(w) && x < close_x(w) + CLOSE_SIZE && y >= CLOSE_Y && y < CLOSE_Y + CLOSE_SIZE)
        return close;
    return y < TITLE_H ? titlebar : UI_NONE;
}

void dialog_frame(Canvas *c, int w, int h, const char *caption, int close_pressed)
{
    int grip_x = CAPTION_X + gfx_text_width(caption) + CAPTION_X, x = close_x(w), i;

    gfx_rect(c, 0, 0, w, h, COL_BODY);
    gfx_bevel(c, 0, 0, w, h, COL_LIGHT, COL_DARK);

    /* Title bar with grip lines and a close button */
    gfx_rect(c, 1, 1, w - 2, TITLE_H - 1, COL_TITLEBAR);
    gfx_text(c, CAPTION_X, 4, caption, theme_get()->base);
    for (i = 0; i < 3; i++)
        gfx_hline(c, grip_x, 5 + i * 2, x - CAPTION_X - grip_x, COL_LIGHT);
    gfx_rect(c, x, CLOSE_Y, CLOSE_SIZE, CLOSE_SIZE, COL_BODY);
    gfx_bevel(c, x, CLOSE_Y, CLOSE_SIZE, CLOSE_SIZE, close_pressed ? COL_DARK : COL_LIGHT,
              close_pressed ? COL_LIGHT : COL_DARK);
    gfx_cross(c, x + 2, CLOSE_Y + 2, 5, COL_ICON);
}

size_t field_at(int scale, const TextField *field, int x)
{
    /* All characters are equally wide. */
    int w = gfx_utext_real_width(scale, &font_list, "x");
    int count = ((x - TEXT_X + field->shift) * scale / 100 + w / 2) / w;
    size_t at = 0;

    for (; count > 0 && field->text[at]; count--)
        for (at++; ((unsigned char)field->text[at] & 0xC0) == 0x80; at++)
            ;
    return at;
}

/* How wide the first `length` bytes of the text are. */
static int width_to(int scale, const char *text, size_t length)
{
    char part[1024];

    snprintf(part, sizeof part, "%.*s", (int)length, text);
    return gfx_utext_width(scale, &font_list, part);
}

void field_draw(Canvas *c, int scale, int w, int y, TextField *field, int cursor_on)
{
    int field_w = w - 2 * FIELD_X, shown_w = field_w - 7;    /* as much as shows, with the cursor after it */
    int text_w = gfx_utext_width(scale, &font_list, field->text);
    int cursor_x = width_to(scale, field->text, field->cursor), anchor_x = width_to(scale, field->text, field->anchor);

    gfx_rect(c, FIELD_X, y, field_w, FIELD_H, theme_get()->display);
    gfx_bevel(c, FIELD_X, y, field_w, FIELD_H, COL_DARK, COL_LIGHT);
    gfx_set_clip(c, FIELD_X + 2, y, field_w - 4, FIELD_H);
    /* A text too long for the box is scrolled so that the cursor shows. */
    if (field->shift > text_w - shown_w)
        field->shift = text_w > shown_w ? text_w - shown_w : 0;
    if (field->shift > cursor_x)
        field->shift = cursor_x;
    if (field->shift < cursor_x - shown_w)
        field->shift = cursor_x - shown_w;
    if (field->cursor != field->anchor)
        gfx_rect(c, TEXT_X - field->shift + (cursor_x < anchor_x ? cursor_x : anchor_x), y + 2,
                 cursor_x < anchor_x ? anchor_x - cursor_x : cursor_x - anchor_x, FIELD_H - 4, theme_get()->highlight);
    gfx_utext(c, &font_list, TEXT_X - field->shift, y + 2, field->text, theme_get()->base);
    if (cursor_on)
        gfx_vline(c, TEXT_X + cursor_x - field->shift, y + 3, FIELD_H - 6, COL_ICON);
    gfx_reset_clip(c);
}
