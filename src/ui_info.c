/* The file info window: what is known about one track, as label and value
 * pairs. Drawn in the built-in look whatever skin is loaded, like the About
 * window. */
#include "ui.h"

#include "theme.h"

#include <stdio.h>
#include <string.h>

#define COL_TEXT    (theme_get()->base)
#define COL_LABEL   COL_ICON

#define TOP         (DIALOG_TITLE_H + 7)
#define ROW_H       11
#define LABEL_X     10
#define VALUE_X     82
#define VALUE_W     (INFO_W - VALUE_X - 10)

int info_hit(int x, int y)
{
    return dialog_hit(INFO_W, x, y, UI_INFO_TITLEBAR, UI_INFO_CLOSE);
}

/* Bytes of the longest start of `text` that fits in `width`, ending on a
 * character boundary. */
static size_t fitting(const Canvas *c, const char *text, int width)
{
    char part[INFO_VALUE_MAX];
    size_t best = 0, n = 0;

    while (text[n]) {
        size_t next = n + 1;

        while (((unsigned char)text[next] & 0xC0) == 0x80)
            next++;
        if (next >= sizeof part)
            break;
        memcpy(part, text, next);
        part[next] = '\0';
        if (gfx_utext_width(c->scale, &font_list, part) > width)
            break;
        best = n = next;
    }
    return best;
}

/* Where to end a line of `text` at most `width` wide: after a space or a
 * path separator if there is one in its second half, else wherever it is
 * full. Returns 0 only if not even one character fits. */
static size_t line_end(const Canvas *c, const char *text, int width)
{
    size_t n = fitting(c, text, width), k;

    if (!text[n])
        return n;       /* the rest fits */
    for (k = n; k > n / 2; k--)
        if (text[k - 1] == ' ' || text[k - 1] == '/' || text[k - 1] == '\\')
            return k;
    return n;
}

static const char *skip_spaces(const char *p)
{
    while (*p == ' ')
        p++;
    return p;
}

/* Lines `text` takes when wrapped. */
static int count_lines(const Canvas *c, const char *text)
{
    int need = 0;

    text = skip_spaces(text);
    while (*text) {
        size_t n = line_end(c, text, VALUE_W);

        text = skip_spaces(text + (n ? n : strlen(text)));
        need++;
    }
    return need;
}

/* Draws a value over up to `lines` lines, broken where a line is full. Too
 * long even for that, it is shortened, with "..." where text is missing:
 * at the start if `keep_end` (the end of a path names the file), else at
 * the end. Returns the number of lines used. */
static int draw_value(Canvas *c, int y, const char *text, int lines, int keep_end)
{
    char shown[INFO_VALUE_MAX];
    const char *p = text;
    int used = 0;

    if (count_lines(c, text) > lines) {
        size_t len = strlen(text);

        if (keep_end) {
            /* The least dropped from the start that lets the rest fit
             * (fewer lines for a later start, so a binary search finds it). */
            size_t lo = 0, hi = len;

            while (lo < hi) {
                size_t mid = (lo + hi) / 2;

                while (mid < len && ((unsigned char)text[mid] & 0xC0) == 0x80)
                    mid++;
                snprintf(shown, sizeof shown, "...%s", text + mid);
                if (count_lines(c, shown) <= lines)
                    hi = mid;
                else
                    lo = mid + 1;
            }
            while (lo < len && ((unsigned char)text[lo] & 0xC0) == 0x80)
                lo++;
            snprintf(shown, sizeof shown, "...%s", text + lo);
        } else {
            /* The whole lines before the last as they are, then as much of
             * the rest as fits next to "...". */
            const char *q = skip_spaces(text);
            size_t keep;
            int i;

            for (i = 0; i < lines - 1 && *q; i++) {
                size_t n = line_end(c, q, VALUE_W);

                q = skip_spaces(q + (n ? n : strlen(q)));
            }
            keep = (size_t)(q - text) + fitting(c, q, VALUE_W - gfx_utext_width(c->scale, &font_list, "..."));
            snprintf(shown, sizeof shown, "%.*s...", (int)keep, text);
        }
        p = shown;
    }
    p = skip_spaces(p);
    while (*p && used < lines) {
        char part[INFO_VALUE_MAX];
        size_t n = line_end(c, p, VALUE_W);

        if (!n)
            n = strlen(p);
        memcpy(part, p, n);
        part[n] = '\0';
        gfx_utext(c, &font_list, VALUE_X, y + used * ROW_H, part, COL_TEXT);
        p = skip_spaces(p + n);
        used++;
    }
    return used ? used : 1;
}

void info_draw(uint32_t *framebuffer, int scale, const InfoModel *m, int pressed)
{
    Canvas canvas, *c = &canvas;
    int i, y = TOP;

    gfx_init(c, framebuffer, INFO_W, INFO_H, scale);
    dialog_frame(c, INFO_W, INFO_H, "FILE INFO", pressed == UI_INFO_CLOSE);
    for (i = 0; i < m->count; i++) {
        gfx_utext(c, &font_list, LABEL_X, y, m->label[i], COL_LABEL);
        /* The value is clipped to its column, so nothing runs into the frame. */
        gfx_set_clip(c, VALUE_X, y, VALUE_W, INFO_H - y - 4);
        y += draw_value(c, y, m->value[i], m->lines[i] > 0 ? m->lines[i] : 1, m->keep_end[i]) * ROW_H;
        gfx_reset_clip(c);
        if (i == m->separator_after) {
            gfx_hline(c, LABEL_X, y + 2, INFO_W - 2 * LABEL_X, COL_DARK);
            gfx_hline(c, LABEL_X, y + 3, INFO_W - 2 * LABEL_X, COL_LIGHT);
            y += 8;
        }
    }
}
