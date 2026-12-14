#include "gfx.h"

#include <stdlib.h>
#include <string.h>

#include "../third_party/stb_truetype.h"

/* --- Coordinates ------------------------------------------------------------ */

/* Logical coordinate -> real pixel, rounding to the nearest edge. Because
 * both ends of every shape go through this one mapping, shapes that touch
 * in logical space also touch on screen, with no gaps or overlaps. */
static int real(const Canvas *c, int v)
{
    int n = v * c->scale + 50;

    return n >= 0 ? n / 100 : -((99 - n) / 100);
}

/* Thickness of a one-pixel line. */
static int line_width(const Canvas *c)
{
    int t = (c->scale + 50) / 100;

    return t < 1 ? 1 : t;
}

void gfx_init(Canvas *c, uint32_t *px, int w, int h, int scale)
{
    c->px = px;
    c->scale = scale;
    c->ox = c->oy = c->shift_x = 0;
    c->w = GFX_SCALED(w, scale);
    c->h = GFX_SCALED(h, scale);
    c->bound_x0 = c->bound_y0 = 0;
    c->bound_x1 = c->w;
    c->bound_y1 = c->h;
    gfx_reset_clip(c);
}

void gfx_reset_clip(Canvas *c)
{
    c->clip_x0 = c->bound_x0;
    c->clip_y0 = c->bound_y0;
    c->clip_x1 = c->bound_x1;
    c->clip_y1 = c->bound_y1;
}

void gfx_set_bound(Canvas *c, int x, int y, int w, int h)
{
    int x0 = real(c, c->ox + x), y0 = real(c, c->oy + y);
    int x1 = real(c, c->ox + x + w), y1 = real(c, c->oy + y + h);

    c->bound_x0 = x0 < 0 ? 0 : x0;
    c->bound_y0 = y0 < 0 ? 0 : y0;
    c->bound_x1 = x1 > c->w ? c->w : x1;
    c->bound_y1 = y1 > c->h ? c->h : y1;
    gfx_reset_clip(c);
}

void gfx_intersect_clip(Canvas *c, int x, int y, int w, int h)
{
    int x0 = real(c, c->ox + x), y0 = real(c, c->oy + y);
    int x1 = real(c, c->ox + x + w), y1 = real(c, c->oy + y + h);

    if (x0 > c->clip_x0)
        c->clip_x0 = x0;
    if (y0 > c->clip_y0)
        c->clip_y0 = y0;
    if (x1 < c->clip_x1)
        c->clip_x1 = x1;
    if (y1 < c->clip_y1)
        c->clip_y1 = y1;
}

void gfx_set_clip(Canvas *c, int x, int y, int w, int h)
{
    gfx_reset_clip(c);
    gfx_intersect_clip(c, x, y, w, h);
}

void gfx_real_rect(const Canvas *c, int x, int y, int w, int h, int *x0, int *y0, int *x1, int *y1)
{
    *x0 = real(c, c->ox + x);
    *y0 = real(c, c->oy + y);
    *x1 = real(c, c->ox + x + w);
    *y1 = real(c, c->oy + y + h);
}

/* --- Shapes ----------------------------------------------------------------- */

/* Blends two pixels; w is the weight of b out of 256. */
static uint32_t mix(uint32_t a, uint32_t b, unsigned w)
{
    uint32_t rb = ((a & 0xFF00FF) * (256 - w) + (b & 0xFF00FF) * w) >> 8 & 0xFF00FF;
    uint32_t g = ((a & 0x00FF00) * (256 - w) + (b & 0x00FF00) * w) >> 8 & 0x00FF00;

    return rb | g;
}

/* Fills a rectangle given in real pixels (x1/y1 exclusive). */
static void fill(Canvas *c, int x0, int y0, int x1, int y1, uint32_t color)
{
    int x, y;

    if (x0 < c->clip_x0)
        x0 = c->clip_x0;
    if (y0 < c->clip_y0)
        y0 = c->clip_y0;
    if (x1 > c->clip_x1)
        x1 = c->clip_x1;
    if (y1 > c->clip_y1)
        y1 = c->clip_y1;
    if (x0 >= x1)
        return;
    for (y = y0; y < y1; y++) {
        uint32_t *row = &c->px[y * c->w + x0];

        for (x = 0; x < x1 - x0; x++)
            row[x] = color;
    }
}

void gfx_rect(Canvas *c, int x, int y, int w, int h, uint32_t color)
{
    fill(c, real(c, c->ox + x), real(c, c->oy + y), real(c, c->ox + x + w), real(c, c->oy + y + h), color);
}

void gfx_pixel(Canvas *c, int x, int y, uint32_t color)
{
    gfx_rect(c, x, y, 1, 1, color);
}

void gfx_pixel_shifted(Canvas *c, int x, int y, int shift_y, uint32_t color)
{
    fill(c, real(c, c->ox + x), real(c, c->oy + y) + shift_y,
         real(c, c->ox + x + 1), real(c, c->oy + y + 1) + shift_y, color);
}

void gfx_hline(Canvas *c, int x, int y, int w, uint32_t color)
{
    int y0 = real(c, c->oy + y);

    fill(c, real(c, c->ox + x), y0, real(c, c->ox + x + w), y0 + line_width(c), color);
}

void gfx_vline(Canvas *c, int x, int y, int h, uint32_t color)
{
    int x0 = real(c, c->ox + x);

    fill(c, x0, real(c, c->oy + y), x0 + line_width(c), real(c, c->oy + y + h), color);
}

void gfx_vbar(Canvas *c, int x, int w, int bar_w, int y, int h, uint32_t color)
{
    int x0 = real(c, c->ox + x), x1 = real(c, c->ox + x + w);
    int real_w = (bar_w * c->scale + 50) / 100, left;

    if (real_w < 1)
        real_w = 1;
    left = x0 + (x1 - x0 - real_w) / 2;
    fill(c, left, real(c, c->oy + y), left + real_w, real(c, c->oy + y + h), color);
}

void gfx_bevel(Canvas *c, int x, int y, int w, int h, uint32_t top_left, uint32_t bottom_right)
{
    int x0 = real(c, c->ox + x), y0 = real(c, c->oy + y);
    int x1 = real(c, c->ox + x + w), y1 = real(c, c->oy + y + h), t = line_width(c);

    fill(c, x0, y0, x1, y0 + t, top_left);
    fill(c, x0, y0, x0 + t, y1, top_left);
    fill(c, x0, y1 - t, x1, y1, bottom_right);
    fill(c, x1 - t, y0, x1, y1, bottom_right);
}

void gfx_triangle(Canvas *c, float x0, float y0, float x1, float y1, float x2, float y2, uint32_t color)
{
    float s = (float)c->scale / 100.0f;
    float px[3], py[3], top, bottom;
    int i, y;

    px[0] = ((float)c->ox + x0) * s; py[0] = ((float)c->oy + y0) * s;
    px[1] = ((float)c->ox + x1) * s; py[1] = ((float)c->oy + y1) * s;
    px[2] = ((float)c->ox + x2) * s; py[2] = ((float)c->oy + y2) * s;
    top = bottom = py[0];
    for (i = 1; i < 3; i++) {
        if (py[i] < top)
            top = py[i];
        if (py[i] > bottom)
            bottom = py[i];
    }
    /* One scanline per pixel row, sampled at the pixel centres. */
    for (y = (int)top; y <= (int)bottom; y++) {
        float cy = (float)y + 0.5f, left = 1e9f, right = -1e9f;

        for (i = 0; i < 3; i++) {
            int j = (i + 1) % 3;

            if ((py[i] <= cy) != (py[j] <= cy)) {
                float x = px[i] + (cy - py[i]) * (px[j] - px[i]) / (py[j] - py[i]);

                if (x < left)
                    left = x;
                if (x > right)
                    right = x;
            }
        }
        if (left <= right)
            fill(c, (int)(left + 0.5f), y, (int)(right + 0.5f), y + 1, color);
    }
}

/* Squared distance from a point to the nearest of the line's segments. */
static float polyline_distance2(const float *p, int count, float x, float y)
{
    float best = 1e18f;
    int i;

    for (i = 0; i + 1 < count; i++, p += 2) {
        float dx = p[2] - p[0], dy = p[3] - p[1], px = x - p[0], py = y - p[1];
        float len2 = dx * dx + dy * dy, t = len2 > 0 ? (px * dx + py * dy) / len2 : 0, d2;

        t = t < 0 ? 0 : t > 1 ? 1 : t;
        px -= t * dx;
        py -= t * dy;
        d2 = px * px + py * py;
        if (d2 < best)
            best = d2;
    }
    return best;
}

void gfx_polyline(Canvas *c, const float *points, int count, float width, uint32_t color)
{
    enum { MAX_POINTS = 64, SUB = 4 };
    float real_points[MAX_POINTS * 2], s = (float)c->scale / 100.0f, r = width * s / 2;
    float min_x = 1e9f, min_y = 1e9f, max_x = -1e9f, max_y = -1e9f;
    int i, x, y, x0, y0, x1, y1;

    if (count < 2 || count > MAX_POINTS)
        return;
    for (i = 0; i < count; i++) {
        float px = ((float)c->ox + points[i * 2]) * s, py = ((float)c->oy + points[i * 2 + 1]) * s;

        real_points[i * 2] = px;
        real_points[i * 2 + 1] = py;
        min_x = px < min_x ? px : min_x;
        max_x = px > max_x ? px : max_x;
        min_y = py < min_y ? py : min_y;
        max_y = py > max_y ? py : max_y;
    }
    x0 = (int)(min_x - r) - 1 < c->clip_x0 ? c->clip_x0 : (int)(min_x - r) - 1;
    y0 = (int)(min_y - r) - 1 < c->clip_y0 ? c->clip_y0 : (int)(min_y - r) - 1;
    x1 = (int)(max_x + r) + 2 > c->clip_x1 ? c->clip_x1 : (int)(max_x + r) + 2;
    y1 = (int)(max_y + r) + 2 > c->clip_y1 ? c->clip_y1 : (int)(max_y + r) + 2;

    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            float d2 = polyline_distance2(real_points, count, (float)x + 0.5f, (float)y + 0.5f);
            uint32_t *px = &c->px[y * c->w + x];
            int covered = 0, sx, sy;

            if (d2 >= (r + 1) * (r + 1))
                continue;                   /* clearly outside */
            if (r > 1 && d2 <= (r - 1) * (r - 1)) {
                *px = color;                /* clearly inside */
                continue;
            }
            /* On the edge: the share of the pixel inside the line sets the blend. */
            for (sy = 0; sy < SUB; sy++)
                for (sx = 0; sx < SUB; sx++)
                    if (polyline_distance2(real_points, count, (float)x + ((float)sx + 0.5f) / SUB,
                                           (float)y + ((float)sy + 0.5f) / SUB) <= r * r)
                        covered++;
            if (covered)
                *px = mix(*px, color, (unsigned)covered * 256 / (SUB * SUB));
        }
    }
}

void gfx_cross(Canvas *c, int x, int y, int size, uint32_t color)
{
    int x0 = real(c, c->ox + x), y0 = real(c, c->oy + y);
    int n = real(c, c->ox + x + size) - x0, t = line_width(c), i;

    for (i = 0; i + t <= n; i++) {
        fill(c, x0 + i, y0 + i, x0 + i + t, y0 + i + t, color);
        fill(c, x0 + n - t - i, y0 + i, x0 + n - i, y0 + i + t, color);
    }
}

/* --- Text ------------------------------------------------------------------- */

/* Decodes one UTF-8 sequence and advances *text. Malformed bytes are passed
 * through one at a time so bad input can never stall or overrun. */
static unsigned long utf8_next(const char **text)
{
    const unsigned char *p = (const unsigned char *)*text;
    int extra = p[0] >= 0xF0 ? 3 : p[0] >= 0xE0 ? 2 : p[0] >= 0xC0 ? 1 : 0, i;
    unsigned long cp = extra == 3 ? p[0] & 0x07 : extra == 2 ? p[0] & 0x0F : p[0] & 0x1F;

    if (p[0] < 0x80 || !extra) {
        *text += 1;
        return p[0];
    }
    for (i = 1; i <= extra; i++) {
        if ((p[i] & 0xC0) != 0x80) {
            *text += 1;
            return p[0];
        }
        cp = cp << 6 | (p[i] & 0x3F);
    }
    *text += extra + 1;
    return cp;
}

unsigned long gfx_unaccent(unsigned long cp)
{
    /* U+00C0..U+00FF and U+0100..U+017F with their accents removed. */
    static const char latin1[] =
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    static const char extended_a[] =
        "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlL"
        "lLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";

    if (cp >= 0xC0 && cp <= 0xFF)
        return (unsigned char)latin1[cp - 0xC0];
    if (cp >= 0x100 && cp <= 0x17F)
        return (unsigned char)extended_a[cp - 0x100];
    switch (cp) {
    case 0xA0:                  return ' ';
    case 0x2018: case 0x2019:   return '\'';
    case 0x201C: case 0x201D:   return '"';
    case 0x2010: case 0x2013: case 0x2014: return '-';
    case 0x2026:                return '.';
    }
    return cp;
}

static int in_sight(const Canvas *c, int x, int y, int w, int h)
{
    return x < c->clip_x1 && x + w > c->clip_x0 && y < c->clip_y1 && y + h > c->clip_y0;
}

/* Letters that fill the line at 100%, where there is little room for them. */
const TextSize font_small = { 7, 6, 6, 5 };
const TextSize font_list = { 10, 8, 7, 6 };

/* Glyphs already drawn, each in the place its character and size lead to,
 * where the next one to come there replaces it: making one from its outline
 * is far too slow to repeat for every letter of every frame. */
#define GLYPHS 512

typedef struct {
    unsigned long cp;           /* 0: nothing here yet */
    int cap, advance;           /* the size, in real pixels */
    int missing;                /* the font has no such character */
    int x, y, w, h;             /* the picture's place, from the pen's on the baseline */
    unsigned char *coverage;    /* 0..255; NULL if there is nothing to see */
} OutlineGlyph;

static const OutlineGlyph *outline_glyph(unsigned long cp, int cap, int advance)
{
    static OutlineGlyph glyphs[GLYPHS];
    static stbtt_fontinfo font;
    OutlineGlyph *g = &glyphs[(cp + (unsigned long)cap * 97 + (unsigned long)advance * 31) % GLYPHS];
    int index;

    if (g->cp == cp && g->cap == cap && g->advance == advance)
        return g;
    if (!font.data)
        stbtt_InitFont(&font, font_outline.data, 0);
    stbtt_FreeBitmap(g->coverage, NULL);
    memset(g, 0, sizeof *g);
    g->cp = cp;
    g->cap = cap;
    g->advance = advance;
    index = stbtt_FindGlyphIndex(&font, (int)cp);
    g->missing = index == 0;
    if (index)
        g->coverage = stbtt_GetGlyphBitmap(&font, (float)advance / (float)font_outline.advance,
                                           (float)cap / (float)font_outline.cap_height, index, &g->w, &g->h, &g->x, &g->y);
    return g;
}

/* Draws one character with its left edge at x and standing on `baseline`,
 * capitals being `cap` high. */
static void draw_outline(Canvas *c, int cap, int advance, int x, int baseline, unsigned long cp, uint32_t color)
{
    const OutlineGlyph *g;
    int row, col;

    if (!in_sight(c, x - advance, baseline - 2 * cap, 3 * advance, 3 * cap))
        return;     /* with room for what sticks out of its cell */
    g = outline_glyph(cp, cap, advance);
    if (g->missing) {
        g = outline_glyph(gfx_unaccent(cp), cap, advance);
        if (g->missing)
            g = outline_glyph(0xFFFD, cap, advance);
    }
    for (row = 0; g->coverage && row < g->h; row++) {
        int real_y = baseline + g->y + row;

        if (real_y < c->clip_y0 || real_y >= c->clip_y1)
            continue;
        for (col = 0; col < g->w; col++) {
            int real_x = x + g->x + col;
            unsigned covered = g->coverage[row * g->w + col];

            if (covered && real_x >= c->clip_x0 && real_x < c->clip_x1) {
                uint32_t *px = &c->px[real_y * c->w + real_x];

                *px = mix(*px, color, covered + covered / 255);
            }
        }
    }
}

static int at_least(int min, int v)
{
    return v < min ? min : v;
}

static int rounded(int a, int b, int divisor)
{
    return (a * b + divisor / 2) / divisor;
}

/* The size at which a whole line, accents and descenders included, is as
 * high as the layout's line at this scale, but never smaller than at 100%:
 * small letters may as well fill the line. The height of capitals and the
 * width of a character are whole pixels, so that horizontal edges are sharp
 * and letters evenly spaced. */
static void outline_size(const TextSize *size, int scale, int *cap, int *advance, int *baseline)
{
    int height = GFX_SCALED(size->h, scale), line = font_outline.ascent + font_outline.descent;

    *cap = at_least(size->cap_height, rounded(height, font_outline.cap_height, line));
    *advance = at_least(size->advance, rounded(height, font_outline.advance, line));
    *baseline = at_least(size->ascent, rounded(height, font_outline.ascent, line));
}

void gfx_utext(Canvas *c, const TextSize *size, int x, int y, const char *text, uint32_t color)
{
    int rx = real(c, c->ox + x) + c->shift_x, ry = real(c, c->oy + y), cap, advance, baseline;

    outline_size(size, c->scale, &cap, &advance, &baseline);
    for (; *text; rx += advance)
        draw_outline(c, cap, advance, rx, ry + baseline, utf8_next(&text), color);
}

int gfx_utext_real_width(int scale, const TextSize *size, const char *text)
{
    int cap, advance, baseline, count = 0;

    outline_size(size, scale, &cap, &advance, &baseline);
    while (*text) {
        utf8_next(&text);
        count++;
    }
    return count * advance;
}

int gfx_utext_width(int scale, const TextSize *size, const char *text)
{
    return (gfx_utext_real_width(scale, size, text) * 100 + scale - 1) / scale;
}

void gfx_text(Canvas *c, int x, int y, const char *text, uint32_t color)
{
    /* Capitals GFX_FONT_H high, each in the middle of its cell. */
    int cap = GFX_SCALED(GFX_FONT_H, c->scale), i;
    int advance = rounded(cap, font_outline.advance, font_outline.cap_height);
    int baseline = real(c, c->oy + y + GFX_FONT_H);

    for (i = 0; text[i]; i++) {
        int ch = (unsigned char)text[i], lx = c->ox + x + i * GFX_FONT_ADVANCE;
        int x0 = real(c, lx), x1 = real(c, lx + GFX_FONT_ADVANCE);

        if (ch >= 'a' && ch <= 'z')
            ch -= 'a' - 'A';
        draw_outline(c, cap, advance, x0 + (x1 - x0 - advance) / 2, baseline, (unsigned long)ch, color);
    }
}

int gfx_text_width(const char *text)
{
    return (int)strlen(text) * GFX_FONT_ADVANCE;
}

/* --- Bitmaps ---------------------------------------------------------------- */

/* For output pixel i of `dst` covering a `src`-pixel-long strip: the source
 * pixel it starts in, and how much of it (out of 256) lies in the next one. */
static void sample(int i, int src, int dst, int *first, unsigned *weight)
{
    long start = (long)i * src, end = (long)(i + 1) * src;     /* in units of 1/dst */
    long boundary;

    *first = (int)(start / dst);
    boundary = (long)(*first + 1) * dst;
    *weight = end <= boundary || *first + 1 >= src ? 0 : (unsigned)((end - boundary) * 256 / src);
}

/* Draws a w*h region of src (already cut to fit it) into the real
 * rectangle x0, y0, rw, rh, leaving out what the clip excludes. */
static void blit_to(Canvas *c, const Bitmap *src, int sx, int sy, int w, int h, int x0, int y0, int rw, int rh)
{
    int x1, y1, x, y;

    x1 = x0 + rw < c->clip_x1 ? x0 + rw : c->clip_x1;
    y1 = y0 + rh < c->clip_y1 ? y0 + rh : c->clip_y1;

    if (rw == w && rh == h) {       /* no magnification: straight copy */
        int left = x0 < c->clip_x0 ? c->clip_x0 : x0;

        for (y = y0 < c->clip_y0 ? c->clip_y0 : y0; y < y1 && left < x1; y++)
            memcpy(c->px + y * c->w + left, src->px + (sy + y - y0) * src->w + sx + left - x0,
                   sizeof(uint32_t) * (x1 - left));
        return;
    }
    for (y = y0 < c->clip_y0 ? c->clip_y0 : y0; y < y1; y++) {
        const uint32_t *row, *below;
        uint32_t *out = c->px + y * c->w;
        unsigned wx, wy;
        int row_index, col;

        sample(y - y0, h, rh, &row_index, &wy);
        row = src->px + (sy + row_index) * src->w + sx;
        below = wy ? row + src->w : row;
        for (x = x0 < c->clip_x0 ? c->clip_x0 : x0; x < x1; x++) {
            uint32_t p;

            sample(x - x0, w, rw, &col, &wx);
            p = wx ? mix(row[col], row[col + 1], wx) : row[col];
            if (wy)
                p = mix(p, wx ? mix(below[col], below[col + 1], wx) : below[col], wy);
            out[x] = p;
        }
    }
}

/* Cuts a region to what src has; returns 0 if nothing is left. */
static int fit_region(const Bitmap *src, int sx, int sy, int *w, int *h)
{
    if (!src->px || sx < 0 || sy < 0)
        return 0;
    if (sx + *w > src->w)
        *w = src->w - sx;
    if (sy + *h > src->h)
        *h = src->h - sy;
    return *w > 0 && *h > 0;
}

void gfx_blit(Canvas *c, const Bitmap *src, int sx, int sy, int w, int h, int dx, int dy)
{
    int x0, y0;

    if (!fit_region(src, sx, sy, &w, &h))
        return;
    x0 = real(c, c->ox + dx);
    y0 = real(c, c->oy + dy);
    blit_to(c, src, sx, sy, w, h, x0 + c->shift_x, y0,
            real(c, c->ox + dx + w) - x0, real(c, c->oy + dy + h) - y0);
}

void gfx_blit_real(Canvas *c, const Bitmap *src, int sx, int sy, int w, int h, int rx, int ry)
{
    if (!fit_region(src, sx, sy, &w, &h))
        return;
    blit_to(c, src, sx, sy, w, h, real(c, c->ox) + rx + c->shift_x, real(c, c->oy) + ry,
            GFX_SCALED(w, c->scale), GFX_SCALED(h, c->scale));
}
