/* "Jump to file": a search box over the playlist. */
#include "ui.h"

#include "playlist.h"
#include "theme.h"

#include <stdio.h>

#define FIELD_Y   20
#define FIELD_W   (dialog_inner_w(skin, JUMP_W) - 16)
#define LIST_Y    38
#define ROW_H     10
#define LIST_H    (jump_visible_rows(skin) * ROW_H + 2)
/* The scrollbar: the list's right edge, when it is needed. The handle is as
 * big as the playlist's, or as the one in genex.bmp. */
#define SCROLL_W  (skin->builtin[SKIN_GENEX] ? 10 : 14)
#define SCROLL_X  (FIELD_X + FIELD_W - SCROLL_W)
#define HANDLE_W  8
#define HANDLE_H  (skin->builtin[SKIN_GENEX] ? 18 : 28)
#define BUTTON_Y  (JUMP_H - dialog_extra_h(skin) - 26)
#define JUMP_X    FIELD_X       /* the JUMP button */
#define JUMP_BW   38
#define ENQUEUE_X (JUMP_X + JUMP_BW + 4)
#define ENQUEUE_W 56
#define CLOSE_W   44
#define CLOSE_X   (FIELD_X + FIELD_W - CLOSE_W)     /* at the right edge of the list */

int jump_visible_rows(const Skin *skin)
{
    return skin->builtin[SKIN_GEN] ? 16 : 14;
}

int jump_hit(const Skin *skin, int match_count, int x, int y)
{
    int element = dialog_hit(skin, JUMP_W, &x, &y, UI_JUMP_TITLEBAR, UI_JUMP_CLOSE);

    if (element)
        return element;
    if (match_count > jump_visible_rows(skin) && x >= SCROLL_X && x < SCROLL_X + SCROLL_W && y >= LIST_Y && y < LIST_Y + LIST_H)
        return UI_JUMP_SCROLL;
    if (x >= FIELD_X && x < FIELD_X + FIELD_W && y >= LIST_Y && y < LIST_Y + jump_visible_rows(skin) * ROW_H)
        return UI_JUMP_LIST;
    if (x >= FIELD_X && x < FIELD_X + FIELD_W && y >= FIELD_Y && y < FIELD_Y + FIELD_H)
        return UI_JUMP_TEXT;
    if (y >= BUTTON_Y && y < BUTTON_Y + DIALOG_BUTTON_H) {
        if (x >= JUMP_X && x < JUMP_X + JUMP_BW)
            return UI_JUMP_PLAY;
        if (x >= ENQUEUE_X && x < ENQUEUE_X + ENQUEUE_W)
            return UI_JUMP_ENQUEUE;
        if (x >= CLOSE_X && x < CLOSE_X + CLOSE_W)
            return UI_JUMP_DISMISS;
    }
    return UI_NONE;
}

/* The shift of the inside, for the two below. */
static int inner_y(const Skin *skin, int y)
{
    int x = 0;

    dialog_hit(skin, JUMP_W, &x, &y, 0, 0);
    return y;
}

int jump_row_at(const Skin *skin, int y)
{
    return (inner_y(skin, y) - LIST_Y) / ROW_H;
}

int jump_scroll_at(const Skin *skin, int y, int match_count)
{
    int rows = jump_visible_rows(skin), travel = LIST_H - HANDLE_H, pos = inner_y(skin, y) - LIST_Y - HANDLE_H / 2;

    if (match_count <= rows)
        return 0;
    pos = pos < 0 ? 0 : pos > travel ? travel : pos;
    return (pos * (match_count - rows) + travel / 2) / travel;
}

void jump_draw(uint32_t *framebuffer, int scale, const Skin *skin, const JumpModel *m)
{
    Canvas canvas, *c = &canvas;
    const SkinDialog *colors = &skin->dialog;
    int rows = jump_visible_rows(skin), row, list_w = m->match_count > rows ? FIELD_W - SCROLL_W : FIELD_W;

    gfx_init(c, framebuffer, JUMP_W, JUMP_H, scale);
    dialog_frame(c, skin, JUMP_W, JUMP_H, "JUMP TO FILE", m->focused, m->pressed == UI_JUMP_CLOSE);

    field_draw(c, skin, dialog_inner_w(skin, JUMP_W), FIELD_Y, m->query, m->cursor_on);

    /* Matching tracks */
    gfx_rect(c, FIELD_X, LIST_Y, FIELD_W, LIST_H, colors->item_body);
    gfx_set_clip(c, FIELD_X, LIST_Y, list_w, LIST_H);
    for (row = 0; row < rows; row++) {
        int index = m->scroll + row, y = LIST_Y + 1 + row * ROW_H;
        const Track *track = index < m->match_count ? playlist_get(m->matches[index]) : NULL;
        uint32_t color = index == m->selected ? colors->selected_text : colors->item_text;
        char text[640];

        if (!track)
            break;
        if (index == m->selected)
            gfx_rect(c, FIELD_X, y, list_w, ROW_H, colors->selected_body);
        snprintf(text, sizeof text, "%d. %s", m->matches[index] + 1, track->title);
        gfx_utext(c, &font_list, FIELD_X + 3, y, text, color);
        if (track->queue) {     /* its place in the play queue, at the right edge */
            int mark_w;

            snprintf(text, sizeof text, "[%d]", track->queue);
            mark_w = gfx_utext_width(scale, &font_list, text);
            gfx_rect(c, FIELD_X + list_w - mark_w - 6, y, mark_w + 6, ROW_H,
                     index == m->selected ? colors->selected_body : colors->item_body);
            gfx_utext(c, &font_list, FIELD_X + list_w - mark_w - 3, y, text, color);
        }
    }
    gfx_reset_clip(c);

    if (m->match_count > rows) {
        int x = SCROLL_X + 1, y = LIST_Y + m->scroll * (LIST_H - HANDLE_H) / (m->match_count - rows);
        int held = m->pressed == UI_JUMP_SCROLL;

        if (skin->builtin[SKIN_GENEX]) {
            gfx_vline(c, SCROLL_X, LIST_Y, LIST_H, colors->body);
            gfx_rect(c, x, y, HANDLE_W, HANDLE_H, COL_BODY);
            gfx_bevel(c, x, y, HANDLE_W, HANDLE_H, held ? COL_DARK : COL_LIGHT, held ? COL_LIGHT : COL_DARK);
            gfx_rect(c, x + 2, y + 8, 4, 2, theme_get()->base);
        } else {
            gfx_rect(c, SCROLL_X, LIST_Y, SCROLL_W, LIST_H, colors->scroll_track);
            skin_blit(c, skin, SKIN_GENEX, held ? 70 : 56, 31, SCROLL_W, HANDLE_H, SCROLL_X, y);
        }
    }

    dialog_button(c, skin, JUMP_X, BUTTON_Y, JUMP_BW, "JUMP", m->pressed == UI_JUMP_PLAY);
    dialog_button(c, skin, ENQUEUE_X, BUTTON_Y, ENQUEUE_W, "ENQUEUE", m->pressed == UI_JUMP_ENQUEUE);
    dialog_button(c, skin, CLOSE_X, BUTTON_Y, CLOSE_W, "CLOSE", m->pressed == UI_JUMP_DISMISS);
}
