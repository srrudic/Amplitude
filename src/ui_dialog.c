/* What the small windows (jump to file, open location, About, file info)
 * have in common: the frame, the title bar and its close button, the push
 * buttons, and the box for typing into. */
#include "ui.h"

#include "theme.h"

#include <stdio.h>

#define CLOSE_SIZE  9
#define CLOSE_Y     3       /* both looks have the close button in one place */
#define CAPTION_X   6
#define TEXT_X      (FIELD_X + 4)

/* The frame in gen.bmp: a title bar in pieces 25 wide, the active one at 0
 * and the inactive one 21 below; side edges, with their own lowest parts;
 * a bottom edge in two halves and a piece to go between them; and the
 * letters of the caption. */
#define GEN_TITLE_H    20
#define GEN_PIECE_W    25
#define GEN_LEFT_W     11
#define GEN_RIGHT_W    8
#define GEN_SIDE_H     29
#define GEN_SIDE_END_H 24
#define GEN_BOTTOM_W   125
#define GEN_BOTTOM_H   14
#define GEN_LETTERS_Y  88      /* the inactive ones 8 below */
#define GEN_LETTER_H   7
#define GEN_CAPTION_Y  4
#define GEN_SPACE_W    5

/* The built-in edges are 1 wide and its title bar is DIALOG_TITLE_H high.
 * The inside's margins, made for them, are a little wider than a window
 * with thick edges needs: half of the rest goes on either side. */
#define GEN_SHIFT_X (GEN_LEFT_W - 4)
#define GEN_SHIFT_Y (GEN_TITLE_H - DIALOG_TITLE_H)

int dialog_inner_w(const Skin *skin, int w)
{
    return skin->builtin[SKIN_GEN] ? w : w - GEN_SHIFT_X - (GEN_RIGHT_W - 4);
}

int dialog_extra_h(const Skin *skin)
{
    return skin->builtin[SKIN_GEN] ? 0 : GEN_SHIFT_Y + GEN_BOTTOM_H - 1;
}

/* Left edge of the close button in a window `w` wide. */
static int close_x(int w)
{
    return w - CLOSE_SIZE - 2;
}

int dialog_hit(const Skin *skin, int w, int *x, int *y, int titlebar, int close)
{
    int title_h = skin->builtin[SKIN_GEN] ? DIALOG_TITLE_H : GEN_TITLE_H;

    if (*x >= close_x(w) && *x < close_x(w) + CLOSE_SIZE && *y >= CLOSE_Y && *y < CLOSE_Y + CLOSE_SIZE)
        return close;
    if (*y < title_h)
        return titlebar;
    if (!skin->builtin[SKIN_GEN]) {
        *x -= GEN_SHIFT_X;
        *y -= GEN_SHIFT_Y;
    }
    return UI_NONE;
}

/* Where a capital letter is in gen.bmp: they differ in width, and a column
 * in the colour of the sheet's background follows each. Returns the width. */
static int find_letter(const Bitmap *sheet, int y, char letter, int *x)
{
    const uint32_t *row = sheet->px + y * sheet->w;
    int at = 1, end;

    for (;; letter--, at = end + 1) {
        for (end = at; end < sheet->w && row[end] != row[0]; end++)
            ;
        if (letter == 'A' || end >= sheet->w)
            break;
    }
    *x = at;
    return letter == 'A' ? end - at : 0;
}

/* Draws the caption from `x` on, or only measures it if `c` is NULL. */
static int caption_letters(Canvas *c, const Skin *skin, int x, const char *caption, int focused)
{
    int y = GEN_LETTERS_Y + (focused ? 0 : 8), start = x;

    for (; *caption; caption++) {
        int letter_x, w;

        if (*caption == ' ') {
            x += GEN_SPACE_W;
            continue;
        }
        w = find_letter(&skin->sheet[SKIN_GEN], y, *caption, &letter_x);
        if (c)
            skin_blit(c, skin, SKIN_GEN, letter_x, y, w, GEN_LETTER_H, x, GEN_CAPTION_Y);
        x += w;
    }
    return x - start;
}

/* Covers x0 .. x1, y0 .. y1 with a piece of gen.bmp, cut off at the end. */
static void tile(Canvas *c, const Skin *skin, int sx, int sy, int w, int h, int x0, int y0, int x1, int y1)
{
    int x, y;

    for (y = y0; y < y1; y += h)
        for (x = x0; x < x1; x += w)
            skin_blit(c, skin, SKIN_GEN, sx, sy, x1 - x < w ? x1 - x : w, y1 - y < h ? y1 - y : h, x, y);
}

static void classic_frame(Canvas *c, const Skin *skin, int w, int h, const char *caption, int focused, int close_pressed)
{
    int text_w = caption_letters(NULL, skin, 0, caption, focused), middle_w = text_w + 6;
    int left = (w - middle_w) / 2, right = left + middle_w, sy = focused ? 0 : 21;
    int bottom = h - GEN_BOTTOM_H, side_end = bottom - GEN_SIDE_END_H;

    /* Corner, stripe, its end, the caption, and the same backwards */
    tile(c, skin, 0, sy, GEN_PIECE_W, GEN_TITLE_H, 0, 0, GEN_PIECE_W, GEN_TITLE_H);
    tile(c, skin, 104, sy, GEN_PIECE_W, GEN_TITLE_H, GEN_PIECE_W, 0, left - GEN_PIECE_W, GEN_TITLE_H);
    tile(c, skin, 26, sy, GEN_PIECE_W, GEN_TITLE_H, left - GEN_PIECE_W, 0, left, GEN_TITLE_H);
    tile(c, skin, 52, sy, GEN_PIECE_W, GEN_TITLE_H, left, 0, right, GEN_TITLE_H);
    tile(c, skin, 78, sy, GEN_PIECE_W, GEN_TITLE_H, right, 0, right + GEN_PIECE_W, GEN_TITLE_H);
    tile(c, skin, 104, sy, GEN_PIECE_W, GEN_TITLE_H, right + GEN_PIECE_W, 0, w - GEN_PIECE_W, GEN_TITLE_H);
    tile(c, skin, 130, sy, GEN_PIECE_W, GEN_TITLE_H, w - GEN_PIECE_W, 0, w, GEN_TITLE_H);
    caption_letters(c, skin, left + 3, caption, focused);
    if (close_pressed)
        skin_blit(c, skin, SKIN_GEN, 148, 42, CLOSE_SIZE, CLOSE_SIZE, close_x(w), CLOSE_Y);

    tile(c, skin, 127, 42, GEN_LEFT_W, GEN_SIDE_H, 0, GEN_TITLE_H, GEN_LEFT_W, side_end);
    tile(c, skin, 158, 42, GEN_LEFT_W, GEN_SIDE_END_H, 0, side_end, GEN_LEFT_W, bottom);
    tile(c, skin, 139, 42, GEN_RIGHT_W, GEN_SIDE_H, w - GEN_RIGHT_W, GEN_TITLE_H, w, side_end);
    tile(c, skin, 170, 42, GEN_RIGHT_W, GEN_SIDE_END_H, w - GEN_RIGHT_W, side_end, w, bottom);
    tile(c, skin, 0, 42, GEN_BOTTOM_W, GEN_BOTTOM_H, 0, bottom, GEN_BOTTOM_W, h);
    tile(c, skin, 127, 72, GEN_PIECE_W, GEN_BOTTOM_H, GEN_BOTTOM_W, bottom, w - GEN_BOTTOM_W, h);
    tile(c, skin, 0, 57, GEN_BOTTOM_W, GEN_BOTTOM_H, w - GEN_BOTTOM_W, bottom, w, h);

    c->ox += GEN_SHIFT_X;
    c->oy += GEN_SHIFT_Y;
}

void dialog_frame(Canvas *c, const Skin *skin, int w, int h, const char *caption, int focused, int close_pressed)
{
    int grip_x = CAPTION_X + gfx_text_width(caption) + CAPTION_X, x = close_x(w), i;

    gfx_rect(c, 0, 0, w, h, skin->dialog.body);
    if (!skin->builtin[SKIN_GEN]) {
        classic_frame(c, skin, w, h, caption, focused, close_pressed);
        return;
    }
    gfx_bevel(c, 0, 0, w, h, COL_LIGHT, COL_DARK);

    /* Title bar with grip lines and a close button */
    gfx_rect(c, 1, 1, w - 2, DIALOG_TITLE_H - 1, COL_TITLEBAR);
    gfx_text(c, CAPTION_X, 4, caption, theme_get()->base);
    for (i = 0; i < 3; i++)
        gfx_hline(c, grip_x, 5 + i * 2, x - CAPTION_X - grip_x, COL_LIGHT);
    gfx_rect(c, x, CLOSE_Y, CLOSE_SIZE, CLOSE_SIZE, COL_BODY);
    gfx_bevel(c, x, CLOSE_Y, CLOSE_SIZE, CLOSE_SIZE, close_pressed ? COL_DARK : COL_LIGHT,
              close_pressed ? COL_LIGHT : COL_DARK);
    gfx_cross(c, x + 2, CLOSE_Y + 2, 5, COL_ICON);
}

void dialog_button(Canvas *c, const Skin *skin, int x, int y, int w, const char *label, int pressed)
{
    int label_x = x + (w + 1 - gfx_text_width(label)) / 2 + pressed;

    if (skin->builtin[SKIN_GENEX]) {
        gfx_rect(c, x, y, w, DIALOG_BUTTON_H, COL_BODY);
        gfx_bevel(c, x, y, w, DIALOG_BUTTON_H, pressed ? COL_DARK : COL_LIGHT, pressed ? COL_LIGHT : COL_DARK);
        gfx_text(c, label_x, y + 6 + pressed, label, theme_get()->base);
    } else {
        /* The sheet's is 47x15: its ends, and its middle as often as it takes. */
        int sy = pressed ? 15 : 0, at, part;

        y++;
        skin_blit(c, skin, SKIN_GENEX, 0, sy, 4, 15, x, y);
        for (at = 4; at < w - 4; at += part) {
            part = w - 4 - at < 39 ? w - 4 - at : 39;
            skin_blit(c, skin, SKIN_GENEX, 4, sy, part, 15, x + at, y);
        }
        skin_blit(c, skin, SKIN_GENEX, 43, sy, 4, 15, x + w - 4, y);
        gfx_text(c, label_x, y + 4 + pressed, label, skin->dialog.button_text);
    }
}

void dialog_line(Canvas *c, const Skin *skin, int x, int y, int w)
{
    gfx_hline(c, x, y, w, skin->dialog.dark);
    if (skin->dialog.light != skin->dialog.dark)
        gfx_hline(c, x, y + 1, w, skin->dialog.light);
}

size_t field_at(const Skin *skin, int scale, const TextField *field, int x)
{
    /* All characters are equally wide. */
    int w = gfx_utext_real_width(scale, &font_list, "x");
    int count = ((x - (skin->builtin[SKIN_GEN] ? 0 : GEN_SHIFT_X) - TEXT_X + field->shift) * scale / 100 + w / 2) / w;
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

void field_draw(Canvas *c, const Skin *skin, int w, int y, TextField *field, int cursor_on)
{
    const SkinDialog *colors = &skin->dialog;
    int scale = c->scale, field_w = w - 2 * FIELD_X, shown_w = field_w - 7;    /* as much as shows, with the cursor after it */
    int text_w = gfx_utext_width(scale, &font_list, field->text);
    int cursor_x = width_to(scale, field->text, field->cursor), anchor_x = width_to(scale, field->text, field->anchor);

    gfx_rect(c, FIELD_X, y, field_w, FIELD_H, colors->item_body);
    gfx_bevel(c, FIELD_X, y, field_w, FIELD_H, colors->dark, colors->light);
    gfx_set_clip(c, FIELD_X + 2, y, field_w - 4, FIELD_H);
    /* A text too long for the box is scrolled so that the cursor shows. */
    if (field->shift > text_w - shown_w)
        field->shift = text_w > shown_w ? text_w - shown_w : 0;
    if (field->shift > cursor_x)
        field->shift = cursor_x;
    if (field->shift < cursor_x - shown_w)
        field->shift = cursor_x - shown_w;
    gfx_utext(c, &font_list, TEXT_X - field->shift, y + 2, field->text, colors->item_text);
    if (field->cursor != field->anchor) {       /* the selection, over the rest */
        int from = cursor_x < anchor_x ? cursor_x : anchor_x, to = cursor_x < anchor_x ? anchor_x : cursor_x;

        gfx_intersect_clip(c, TEXT_X - field->shift + from, y + 2, to - from, FIELD_H - 4);
        gfx_rect(c, TEXT_X - field->shift + from, y + 2, to - from, FIELD_H - 4, colors->selected_body);
        gfx_utext(c, &font_list, TEXT_X - field->shift, y + 2, field->text, colors->selected_text);
        gfx_set_clip(c, FIELD_X + 2, y, field_w - 4, FIELD_H);
    }
    if (cursor_on)
        gfx_vline(c, TEXT_X + cursor_x - field->shift, y + 3, FIELD_H - 6, colors->cursor);
    gfx_reset_clip(c);
}
