/* "Jump to file": a search box over the playlist. Drawn in the built-in
 * look whatever skin is loaded, like the popup menu. */
#include "ui.h"

#include "playlist.h"
#include "theme.h"

#include <stdio.h>
#include <string.h>

#define COL_FIELD     (theme_get()->display)
#define COL_TEXT      (theme_get()->base)
#define COL_HOVER     (theme_get()->highlight)

#define FIELD_X   8
#define FIELD_Y   20
#define FIELD_W   (JUMP_W - 16)
#define FIELD_H   14
#define LIST_Y    38
#define ROW_H     10
#define LIST_H    (JUMP_ROWS * ROW_H + 2)
#define SCROLL_W  10        /* the scrollbar: the list's right edge, when it is needed */
#define SCROLL_X  (FIELD_X + FIELD_W - SCROLL_W)
#define HANDLE_W  8         /* the size of the playlist's */
#define HANDLE_H  18
#define BUTTON_Y  (JUMP_H - 26)
#define BUTTON_H  18
#define JUMP_X    FIELD_X       /* the JUMP button */
#define JUMP_BW   38
#define ENQUEUE_X (JUMP_X + JUMP_BW + 4)
#define ENQUEUE_W 56
#define CLOSE_W   44
#define CLOSE_X   (FIELD_X + FIELD_W - CLOSE_W)     /* at the right edge of the list */

int jump_hit(int match_count, int x, int y)
{
    int element = dialog_hit(JUMP_W, x, y, UI_JUMP_TITLEBAR, UI_JUMP_CLOSE);

    if (element)
        return element;
    if (match_count > JUMP_ROWS && x >= SCROLL_X && x < SCROLL_X + SCROLL_W && y >= LIST_Y && y < LIST_Y + LIST_H)
        return UI_JUMP_SCROLL;
    if (x >= FIELD_X && x < FIELD_X + FIELD_W && y >= LIST_Y && y < LIST_Y + JUMP_ROWS * ROW_H)
        return UI_JUMP_LIST;
    if (y >= BUTTON_Y && y < BUTTON_Y + BUTTON_H) {
        if (x >= JUMP_X && x < JUMP_X + JUMP_BW)
            return UI_JUMP_PLAY;
        if (x >= ENQUEUE_X && x < ENQUEUE_X + ENQUEUE_W)
            return UI_JUMP_ENQUEUE;
        if (x >= CLOSE_X && x < CLOSE_X + CLOSE_W)
            return UI_JUMP_DISMISS;
    }
    return UI_NONE;
}

int jump_row_at(int y)
{
    return (y - LIST_Y) / ROW_H;
}

int jump_scroll_at(int y, int match_count)
{
    int travel = LIST_H - HANDLE_H, pos = y - LIST_Y - HANDLE_H / 2;

    if (match_count <= JUMP_ROWS)
        return 0;
    pos = pos < 0 ? 0 : pos > travel ? travel : pos;
    return (pos * (match_count - JUMP_ROWS) + travel / 2) / travel;
}

/* A push button in the built-in look, with its label centred. */
static void button(Canvas *c, int x, int w, const char *label, int pressed)
{
    gfx_rect(c, x, BUTTON_Y, w, BUTTON_H, COL_BODY);
    gfx_bevel(c, x, BUTTON_Y, w, BUTTON_H, pressed ? COL_DARK : COL_LIGHT, pressed ? COL_LIGHT : COL_DARK);
    gfx_text(c, x + (w + 1 - gfx_text_width(label)) / 2 + pressed, BUTTON_Y + 6 + pressed, label, COL_TEXT);
}

void jump_draw(uint32_t *framebuffer, int scale, const JumpModel *m)
{
    Canvas canvas, *c = &canvas;
    int row, query_w, list_w = m->match_count > JUMP_ROWS ? FIELD_W - SCROLL_W : FIELD_W;

    gfx_init(c, framebuffer, JUMP_W, JUMP_H, scale);
    dialog_frame(c, JUMP_W, JUMP_H, "JUMP TO FILE", m->pressed == UI_JUMP_CLOSE);

    /* Search field with a blinking cursor after the text */
    gfx_rect(c, FIELD_X, FIELD_Y, FIELD_W, FIELD_H, COL_FIELD);
    gfx_bevel(c, FIELD_X, FIELD_Y, FIELD_W, FIELD_H, COL_DARK, COL_LIGHT);
    gfx_set_clip(c, FIELD_X + 2, FIELD_Y, FIELD_W - 4, FIELD_H);
    query_w = gfx_utext_width(scale, &font_list, m->query);
    gfx_utext(c, &font_list, FIELD_X + 4, FIELD_Y + 2, m->query, COL_TEXT);
    if ((m->ticks / UI_BLINK_MS) % 2 == 0)
        gfx_vline(c, FIELD_X + 5 + query_w, FIELD_Y + 3, FIELD_H - 6, COL_ICON);
    gfx_reset_clip(c);

    /* Matching tracks */
    gfx_rect(c, FIELD_X, LIST_Y, FIELD_W, LIST_H, COL_FIELD);
    gfx_set_clip(c, FIELD_X, LIST_Y, list_w, LIST_H);
    for (row = 0; row < JUMP_ROWS; row++) {
        int index = m->scroll + row, y = LIST_Y + 1 + row * ROW_H;
        const Track *track = index < m->match_count ? playlist_get(m->matches[index]) : NULL;
        char text[640];

        if (!track)
            break;
        if (index == m->selected)
            gfx_rect(c, FIELD_X, y, list_w, ROW_H, COL_HOVER);
        snprintf(text, sizeof text, "%d. %s", m->matches[index] + 1, track->title);
        gfx_utext(c, &font_list, FIELD_X + 3, y, text, COL_TEXT);
        if (track->queue) {     /* its place in the play queue, at the right edge */
            int mark_w;

            snprintf(text, sizeof text, "[%d]", track->queue);
            mark_w = gfx_utext_width(scale, &font_list, text);
            gfx_rect(c, FIELD_X + list_w - mark_w - 6, y, mark_w + 6, ROW_H,
                     index == m->selected ? COL_HOVER : COL_FIELD);
            gfx_utext(c, &font_list, FIELD_X + list_w - mark_w - 3, y, text, COL_TEXT);
        }
    }
    gfx_reset_clip(c);

    /* The scrollbar, its handle as the playlist's */
    if (m->match_count > JUMP_ROWS) {
        int x = SCROLL_X + 1, y = LIST_Y + m->scroll * (LIST_H - HANDLE_H) / (m->match_count - JUMP_ROWS);
        int held = m->pressed == UI_JUMP_SCROLL;

        gfx_vline(c, SCROLL_X, LIST_Y, LIST_H, COL_BODY);
        gfx_rect(c, x, y, HANDLE_W, HANDLE_H, COL_BODY);
        gfx_bevel(c, x, y, HANDLE_W, HANDLE_H, held ? COL_DARK : COL_LIGHT, held ? COL_LIGHT : COL_DARK);
        gfx_rect(c, x + 2, y + 8, 4, 2, COL_TEXT);
    }

    button(c, JUMP_X, JUMP_BW, "JUMP", m->pressed == UI_JUMP_PLAY);
    button(c, ENQUEUE_X, ENQUEUE_W, "ENQUEUE", m->pressed == UI_JUMP_ENQUEUE);
    button(c, CLOSE_X, CLOSE_W, "CLOSE", m->pressed == UI_JUMP_DISMISS);
}
