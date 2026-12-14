/* Draws every window at many magnifications. The checks are structural
 * (every pixel written, nothing outside the buffer); run with a directory
 * argument to also save the images as PPM files for looking at:
 *
 *     build/test/test_render tests/media /tmp/renders [skin.wsz]
 */
#include "playlist.h"
#include "theme.h"
#include "util.h"
#include "ui.h"
#include "test.h"

#define SENTINEL 0xDEADBEEFu
#define GUARD    256

static const char *dump_dir;

static uint32_t *make_buffer(int w, int h, int scale)
{
    size_t n = (size_t)GFX_SCALED(w, scale) * GFX_SCALED(h, scale) + GUARD, i;
    uint32_t *px = malloc(sizeof *px * n);

    for (i = 0; i < n; i++)
        px[i] = SENTINEL;
    return px;
}

/* Every pixel of the window must have been drawn, and none after it. */
static void finish(uint32_t *px, int w, int h, int scale, const char *name)
{
    int rw = GFX_SCALED(w, scale), rh = GFX_SCALED(h, scale), unwritten = 0, overrun = 0, i;

    for (i = 0; i < rw * rh; i++)
        unwritten += px[i] == SENTINEL;
    for (i = rw * rh; i < rw * rh + GUARD; i++)
        overrun += px[i] != SENTINEL;
    CHECK_INT(unwritten, 0);
    CHECK_INT(overrun, 0);

    if (dump_dir) {
        char path[512];
        FILE *f;

        snprintf(path, sizeof path, "%s/%s-%d.ppm", dump_dir, name, scale);
        f = fopen(path, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", rw, rh);
            for (i = 0; i < rw * rh; i++) {
                fputc((int)(px[i] >> 16 & 255), f);
                fputc((int)(px[i] >> 8 & 255), f);
                fputc((int)(px[i] & 255), f);
            }
            fclose(f);
        }
    }
    free(px);
}

/* The built-in skin remembers the sprites it has painted. Whatever it copies
 * from memory must be, pixel for pixel, what painting again would give: in
 * the frame that fills the cache (where repeated pieces are already reused)
 * and in the frames after it. */
static void test_sprite_cache(const Skin *skin, int scale)
{
    static float vis[AUDIO_VIS_SAMPLES];
    int sizes[3][2] = { { UI_W, UI_H }, { EQ_W, EQ_H }, { PL_MIN_W + 3 * PL_STEP_W, PL_MIN_H + 2 * PL_STEP_H } };
    UiModel ui;
    EqModel eq;
    PlModel pl;
    int win, pass;

    memset(&ui, 0, sizeof ui);
    ui.title = "cache";
    ui.state = AUDIO_PLAYING;
    ui.loaded = ui.shuffle = ui.eq_visible = 1;
    ui.length = 100;
    ui.position = 40;
    ui.volume = 0.5f;
    ui.vis = vis;
    memset(&eq, 0, sizeof eq);
    eq.on = 1;
    memset(&pl, 0, sizeof pl);
    pl_set_size(sizes[2][0], sizes[2][1]);

    for (win = 0; win < 3; win++) {
        size_t bytes = sizeof(uint32_t) * (size_t)GFX_SCALED(sizes[win][0], scale) * GFX_SCALED(sizes[win][1], scale);
        uint32_t *frames[3];

        /* 0: everything painted; 1: the cache being filled; 2: all from the cache */
        for (pass = 0; pass < 3; pass++) {
            frames[pass] = malloc(bytes);
            skin_cache_disabled = pass == 0;
            if (pass == 1)
                skin_cache_clear();
            if (win == 0)
                ui_draw(frames[pass], scale, skin, &ui);
            else if (win == 1)
                eq_draw(frames[pass], scale, skin, &eq);
            else
                pl_draw(frames[pass], scale, skin, &pl);
        }
        CHECK(memcmp(frames[0], frames[1], bytes) == 0);
        CHECK(memcmp(frames[0], frames[2], bytes) == 0);
        for (pass = 0; pass < 3; pass++)
            free(frames[pass]);
    }
    skin_cache_disabled = 0;
}

/* Jump to file, open location, About and file info. */
static void render_dialogs(const Skin *skin, int scale, const char *prefix)
{
    static const int matches[] = { 0, 2, 3 };
    static int many[40];
    char query_text[] = "bala šećer";
    TextField query = { query_text, sizeof query_text, 0, 5, 0, 0 };     /* "bala " selected */
    JumpModel jump;
    uint32_t *px;
    char name[64];
    int i, extra_h = dialog_extra_h(skin);

    memset(&jump, 0, sizeof jump);
    jump.query = &query;
    jump.cursor_on = 1;
    jump.matches = matches;
    jump.focused = 1;
    jump.match_count = 3;
    jump.selected = 1;
    px = make_buffer(JUMP_W, JUMP_H, scale);
    jump_draw(px, scale, skin, &jump);
    snprintf(name, sizeof name, "%s-jump", prefix);
    finish(px, JUMP_W, JUMP_H, scale, name);

    /* More matches than fit: the scrollbar, at the end of its travel. */
    for (i = 0; i < ARRAY_LEN(many); i++)
        many[i] = i % 4;
    jump.matches = many;
    jump.match_count = ARRAY_LEN(many);
    jump.scroll = ARRAY_LEN(many) - jump_visible_rows(skin);
    jump.selected = jump.scroll + 1;
    jump.pressed = UI_JUMP_SCROLL;
    px = make_buffer(JUMP_W, JUMP_H, scale);
    jump_draw(px, scale, skin, &jump);
    snprintf(name, sizeof name, "%s-jumpscroll", prefix);
    finish(px, JUMP_W, JUMP_H, scale, name);

    /* File info with every field a tagged file can have: it all fits. */
    {
        static const struct { const char *label, *value; int lines; } fields[] = {
            { "Title", "Hopp\xC3\xADpolla", 2 }, { "Artist", "Sigur R\xC3\xB3s", 1 }, { "Album", "Takk...", 1 },
            { "Year", "2005", 1 }, { "Track", "2 of 11", 1 }, { "Genre", "Post-Rock", 1 },
            { "Comment", "Recorded at Sundlaugin, a former swimming pool near Mosfellsb\xC3\xA6r", 2 },
            { "Path", "/home/someone/Music/Sigur R\xC3\xB3s/2005 - Takk/02 - Hopp\xC3\xADpolla.flac", 3 },
            { "Format", "FLAC", 1 }, { "Length", "6:47", 1 }, { "Bitrate", "912 kbit/s (average)", 1 },
            { "Sample rate", "44100 Hz", 1 }, { "Channels", "Stereo", 1 },
            { "File size", "44.3 MB (46448128 bytes)", 1 }, { "ReplayGain", "track -6.48 dB, album -7.10 dB", 1 },
            { "Note", "The file could not be opened for reading.", 2 },
        };
        static InfoModel info;
        size_t k;

        memset(&info, 0, sizeof info);
        for (k = 0; k < sizeof fields / sizeof fields[0]; k++) {
            info.label[k] = fields[k].label;
            snprintf(info.value[k], sizeof info.value[k], "%s", fields[k].value);
            info.lines[k] = fields[k].lines;
        }
        info.count = (int)k;
        info.keep_end[7] = 1;
        info.separator_after = 6;
        px = make_buffer(INFO_W, INFO_H + extra_h, scale);
        info_draw(px, scale, skin, &info, 1, UI_NONE);
        snprintf(name, sizeof name, "%s-info", prefix);
        finish(px, INFO_W, INFO_H + extra_h, scale, name);
    }

    for (i = 0; i < 2; i++) {       /* as open location, then as save preset, inactive, a button down */
        px = make_buffer(URL_W, URL_H + extra_h, scale);
        url_draw(px, scale, skin, i, &query, !i, i ? UI_URL_OPEN : UI_NONE, 1);
        snprintf(name, sizeof name, "%s-url%d", prefix, i);
        finish(px, URL_W, URL_H + extra_h, scale, name);
        px = make_buffer(about_w(skin), ABOUT_H + extra_h, scale);
        about_draw(px, scale, skin, !i, i ? UI_ABOUT_CLOSE : UI_NONE);
        snprintf(name, sizeof name, "%s-about%d", prefix, i);
        finish(px, about_w(skin), ABOUT_H + extra_h, scale, name);
    }
}

/* Adds to a skin a gen.bmp and a genex.bmp that hold one colour each, apart
 * from the columns between the letters. */
static void add_dialog_sheets(Skin *skin)
{
    static const struct { int sheet, w, h; uint32_t color; } sheets[] = {
        { SKIN_GEN, 194, 109, 0x303050 }, { SKIN_GENEX, 130, 75, 0x808080 } };
    int i, k;

    for (i = 0; i < ARRAY_LEN(sheets); i++) {
        Bitmap *b = &skin->sheet[sheets[i].sheet];

        b->w = sheets[i].w;
        b->h = sheets[i].h;
        b->px = malloc(sizeof *b->px * (size_t)(b->w * b->h));
        for (k = 0; k < b->w * b->h; k++)
            b->px[k] = i == 0 && k >= 88 * b->w && k % b->w % 7 == 0 ? 0x00C6FF : sheets[i].color;
        skin->builtin[sheets[i].sheet] = 0;
    }
}

static void render_all(const Skin *skin, int scale, const char *prefix)
{
    static const MenuItem items[] = {
        { "Add files...", 1, 0, 0 }, { NULL, 0, 0, 0 }, { "Equalizer", 2, 1, 0 },
        { "Skin: Ünïcödé Имя", 3, 0, 0xFFB347 + 1 } };
    static float vis[AUDIO_VIS_SAMPLES];
    UiModel ui;
    EqModel eq;
    PlModel pl;
    uint32_t *px;
    char name[64];
    int i, state, menu_w, menu_h;

    for (i = 0; i < AUDIO_VIS_SAMPLES; i++)
        vis[i] = 0.6f * sinf((float)i * 0.05f) + 0.3f * sinf((float)i * 0.7f);

    /* Main window in each playback state and visualiser mode. */
    for (state = 0; state < 3; state++) {
        memset(&ui, 0, sizeof ui);
        ui.title = state ? "7. Đorđe Balašević - Život je more, a very long title that scrolls (3:58)" : "AMPLITUDE";
        ui.state = state;
        ui.loaded = state != AUDIO_STOPPED;
        ui.position = 83;
        ui.length = 240;
        ui.kbps = 192;
        ui.khz = 44;
        ui.channels = state;
        ui.volume = 0.5f * (float)state;
        ui.balance = (float)state - 1.0f;
        ui.shuffle = state & 1;
        ui.repeat = state >> 1;
        ui.remaining = state == 1;
        ui.eq_visible = state & 1;
        ui.pl_visible = state >> 1;
        ui.pressed = UI_PLAY + state;
        ui.ticks = 12345u * (unsigned)state;
        ui.vis = vis;
        ui.vis_mode = state;
        px = make_buffer(UI_W, UI_H, scale);
        ui_draw(px, scale, skin, &ui);
        snprintf(name, sizeof name, "%s-main%d", prefix, state);
        finish(px, UI_W, UI_H, scale, name);
        /* Shaded: all of the bar, and nothing past it */
        ui.shade = 1;
        ui.pressed = state == 2 ? UI_SHADE : UI_NONE;
        px = make_buffer(UI_W, UI_SHADE_H, scale);
        ui_draw(px, scale, skin, &ui);
        snprintf(name, sizeof name, "%s-shade%d", prefix, state);
        finish(px, UI_W, UI_SHADE_H, scale, name);
    }

    memset(&eq, 0, sizeof eq);
    eq.on = eq.auto_on = 1;
    for (i = 0; i < EQ_SLIDERS; i++)
        eq.sliders[i] = sinf((float)i * 0.7f);
    eq.sliders[3] = 1;
    eq.sliders[4] = -1;
    eq.pressed = UI_EQ_SLIDER;
    eq.pressed_slider = 4;
    px = make_buffer(EQ_W, EQ_H, scale);
    eq_draw(px, scale, skin, &eq);
    snprintf(name, sizeof name, "%s-eq", prefix);
    finish(px, EQ_W, EQ_H, scale, name);
    eq.shade = 1;
    eq.volume = 0.8f;
    eq.balance = -0.3f;
    eq.pressed = UI_EQ_SHADE;
    px = make_buffer(EQ_W, UI_SHADE_H, scale);
    eq_draw(px, scale, skin, &eq);
    snprintf(name, sizeof name, "%s-eqshade", prefix);
    finish(px, EQ_W, UI_SHADE_H, scale, name);

    /* Playlist at its smallest, at an in-between size and at a large one. */
    for (i = 0; i < 3; i++) {
        int w = PL_MIN_W + i * 3 * PL_STEP_W, h = PL_MIN_H + i * 4 * PL_STEP_H;

        memset(&pl, 0, sizeof pl);
        pl.current = 1;
        pl.scroll = i;
        pl.pressed = i ? UI_PL_SCROLL : UI_NONE;
        pl_set_size(w, h);
        px = make_buffer(w, h, scale);
        pl_draw(px, scale, skin, &pl);
        snprintf(name, sizeof name, "%s-playlist%d", prefix, i);
        finish(px, w, h, scale, name);
        pl.shade = 1;
        pl.pressed = i == 1 ? UI_PL_SHADE : UI_NONE;
        px = make_buffer(w, UI_SHADE_H, scale);
        pl_draw(px, scale, skin, &pl);
        snprintf(name, sizeof name, "%s-plshade%d", prefix, i);
        finish(px, w, UI_SHADE_H, scale, name);
    }

    render_dialogs(skin, scale, prefix);

    menu_measure(items, 4, scale, &menu_w, &menu_h);
    CHECK(menu_w >= 100 && menu_h > 30);
    CHECK_INT(menu_item_at(items, 4, menu_w, 10, 5), 0);
    CHECK_INT(menu_item_at(items, 4, menu_w, 10, 17), -1);     /* the separator */
    CHECK_INT(menu_item_at(items, 4, menu_w, 10, 25), 2);
    CHECK_INT(menu_item_at(items, 4, menu_w, -1, 5), -1);
    px = make_buffer(menu_w, menu_h, scale);
    menu_draw(px, menu_w, menu_h, scale, skin, items, 4, 2);
    snprintf(name, sizeof name, "%s-menu", prefix);
    finish(px, menu_w, menu_h, scale, name);
}

/* Hit testing: every control answers at its centre, in both layouts. */
/* Painting only what changed must give the picture that painting everything
 * gives. A long run of frames in which things change the way they do in
 * use (time passing, the title scrolling, the oscilloscope moving, buttons
 * pressed, sliders moved, tracks and titles changing) is drawn both ways
 * and compared frame by frame. (With the oscilloscope, not the spectrum:
 * the spectrum's bars depend on how often they have been drawn.) */
static void test_incremental(const Skin *skin, int scale)
{
    static const char *const titles[] = {
        "1. Short (0:10)", "2. A Title That Is Far Too Long For The Display And So Has To Scroll Along (3:45)",
        "3. \xD0\x9A\xD0\xB8\xD0\xBD\xD0\xBE - \xD0\x93\xD1\x80\xD1\x83\xD0\xBF\xD0\xBF\xD0\xB0 \xD0\xBA\xD1\x80\xD0\xBE\xD0\xB2\xD0\xB8 and on and on and on and on (4:44)",
        "VOLUME: 67%", "" };
    static float vis[AUDIO_VIS_SAMPLES];
    size_t size = sizeof(uint32_t) * (size_t)GFX_SCALED(UI_W, scale) * (size_t)GFX_SCALED(UI_H, scale);
    uint32_t *full = malloc(size), *kept = malloc(size);
    unsigned seed = 12345u + (unsigned)scale;
    int frame, wrong = 0, partial = 0, top, bottom, i;
    UiModel m;

    memset(&m, 0, sizeof m);
    memset(kept, 0x55, size);       /* rubbish: the first frame must replace all of it */
    m.title = titles[1];
    m.vis = vis;
    m.vis_mode = VIS_SCOPE;
    m.volume = 0.5f;
    m.length = 200;
    ui_invalidate();
    for (frame = 0; frame < 600; frame++) {
        seed = seed * 1103515245u + 12345u;
        m.ticks += 7 + (seed >> 16) % 60;
        if (m.state == AUDIO_PLAYING)
            m.position += 0.04;
        for (i = 0; i < AUDIO_VIS_SAMPLES; i++)
            vis[i] = m.state == AUDIO_PLAYING ? (float)((seed >> 8) + (unsigned)i * 37u) / 4294967296.0f - 0.5f : 0;
        switch ((seed >> 20) % 40) {    /* now and then, something else changes */
        case 0: m.title = titles[(seed >> 8) % 5]; break;
        case 1: m.state = (int)((seed >> 8) % 3); break;
        case 2: m.pressed = (seed >> 8) % 2 ? UI_PLAY : UI_NONE; break;
        case 3: m.volume = (float)((seed >> 8) % 100) / 100.0f; break;
        case 4: m.loaded = !m.loaded; m.kbps = 128; m.khz = 44; m.channels = 2; break;
        case 5: m.position = (double)((seed >> 8) % 200); break;
        case 6: m.shuffle = !m.shuffle; break;
        case 7: m.vis_mode = (seed >> 8) % 2 ? VIS_SCOPE : VIS_OFF; break;
        case 8: m.pressed = (seed >> 8) % 2 ? UI_SEEK : UI_NONE; break;
        case 9: m.balance = (float)((seed >> 8) % 200) / 100.0f - 1.0f; break;
        case 10: m.shade = !m.shade; break;
        case 11: m.pressed = (seed >> 8) % 2 ? UI_SHADE : UI_SHADE_SEEK; break;
        case 12: m.focused = !m.focused; break;
        default: break;
        }
        ui_update(kept, scale, skin, &m, &top, &bottom);
        ui_draw(full, scale, skin, &m);
        wrong += memcmp(kept, full, size) != 0;
        partial += bottom - top < GFX_SCALED(UI_H, scale);
    }
    CHECK_INT(wrong, 0);
    CHECK(partial > 400);           /* and most frames were indeed painted in part */
    /* Told that the framebuffer is lost, everything is painted again. */
    m.shade = 0;
    memset(kept, 0xAA, size);
    ui_invalidate();
    ui_update(kept, scale, skin, &m, &top, &bottom);
    ui_draw(full, scale, skin, &m);
    CHECK(memcmp(kept, full, size) == 0 && top == 0 && bottom == GFX_SCALED(UI_H, scale));
    free(full);
    free(kept);
}

/* With the sound standing still (paused), the spectrum settles and then
 * stays as it is, bars and peak markers alike. At several loudnesses, as a
 * bar that moves a little shows it only where the rounding changes. */
static void test_spectrum_settles(const Skin *skin, int scale)
{
    static float vis[AUDIO_VIS_SAMPLES];
    size_t size = sizeof(uint32_t) * (size_t)GFX_SCALED(UI_W, scale) * (size_t)GFX_SCALED(UI_H, scale);
    uint32_t *settled = malloc(size), *now = malloc(size);
    int loudness, frame, i, wrong = 0;
    UiModel m;

    memset(&m, 0, sizeof m);
    m.title = "";
    m.state = AUDIO_PAUSED;
    m.vis = vis;
    m.vis_mode = VIS_SPECTRUM;
    for (loudness = 10; loudness > 0; loudness--) {
        for (i = 0; i < AUDIO_VIS_SAMPLES; i++)
            vis[i] = (float)loudness * (0.06f * sinf((float)i * 0.05f) + 0.03f * sinf((float)(i * i) * 0.003f));
        for (frame = 0; frame < 100; frame++)
            ui_draw(settled, scale, skin, &m);
        for (frame = 0; frame < 10; frame++) {
            ui_draw(now, scale, skin, &m);
            wrong += memcmp(now, settled, size) != 0;
        }
    }
    CHECK_INT(wrong, 0);
    free(settled);
    free(now);
}

/* Index of the last row of a w-wide framebuffer at which two differ, or -1. */
static int last_differing_row(const uint32_t *a, const uint32_t *b, int w, int h)
{
    int row;

    for (row = h - 1; row >= 0; row--)
        if (memcmp(a + (size_t)row * w, b + (size_t)row * w, sizeof *a * (size_t)w) != 0)
            return row;
    return -1;
}

/* Focused and unfocused, each window and each shaded bar differ, and only
 * in the title bar. */
static void test_focus(const Skin *skin, int scale)
{
    int rw = GFX_SCALED(PL_MIN_W, scale), rh = GFX_SCALED(232, scale), title = GFX_SCALED(14, scale);
    uint32_t *a = calloc((size_t)rw * rh, sizeof *a), *b = calloc((size_t)rw * rh, sizeof *b);
    int pass, row;

    pl_set_size(PL_MIN_W, 232);
    for (pass = 0; pass < 6; pass++) {
        int shade = pass % 2, h = shade ? UI_SHADE_H : pass < 4 ? UI_H : 232, focused;

        for (focused = 0; focused < 2; focused++) {
            uint32_t *px = focused ? b : a;

            if (pass < 2) {
                UiModel m;

                memset(&m, 0, sizeof m);
                m.title = "";
                m.shade = shade;
                m.focused = focused;
                ui_draw(px, scale, skin, &m);
            } else if (pass < 4) {
                EqModel m;

                memset(&m, 0, sizeof m);
                m.shade = shade;
                m.focused = focused;
                eq_draw(px, scale, skin, &m);
            } else {
                PlModel m;

                memset(&m, 0, sizeof m);
                m.current = 1;
                m.shade = shade;
                m.focused = focused;
                pl_draw(px, scale, skin, &m);
            }
        }
        row = last_differing_row(a, b, rw, GFX_SCALED(h, scale));
        CHECK(row >= 0 && row < title);
    }
    free(a);
    free(b);
}

/* The clock's digits: minutes and seconds, the minutes going on past 99
 * (in the hundreds returned), where they used to start over from 00:00 at
 * 100 minutes; it stops at 999:59. */
static void test_clock_digits(void)
{
    static const struct { int seconds; int hundreds; int digits[4]; } cases[] = {
        { 0,            0, { 0, 0, 0, 0 } },
        { 59,           0, { 0, 0, 5, 9 } },
        { 61 * 60 + 5,  0, { 6, 1, 0, 5 } },
        { 99 * 60 + 59, 0, { 9, 9, 5, 9 } },
        { 100 * 60,     1, { 0, 0, 0, 0 } },        /* 100:00 */
        { 108 * 60 + 14, 1, { 0, 8, 1, 4 } },
        { 9 * 3600 + 12 * 60 + 30, 5, { 5, 2, 3, 0 } },     /* 552:30 */
        { 999 * 60 + 59, 9, { 9, 9, 5, 9 } },
        { 26 * 3600 + 3 * 60, 9, { 9, 9, 5, 9 } },          /* stays at 999:59 */
        { -5,           0, { 0, 0, 0, 0 } },
    };
    size_t i;
    int k;

    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        int digits[4];

        CHECK_INT(ui_clock_digits(cases[i].seconds, digits), cases[i].hundreds);
        for (k = 0; k < 4; k++)
            CHECK_INT(digits[k], cases[i].digits[k]);
    }
}

/* The time left: other digits and a minus sign, in the main window and the
 * shaded bar; with no length known, the time played as before. */
static void test_remaining_time(const Skin *skin)
{
    size_t size = sizeof(uint32_t) * UI_W * UI_H;
    uint32_t *played = malloc(size), *left = malloc(size);
    UiModel m;
    int shade;

    for (shade = 0; shade < 2; shade++) {
        memset(&m, 0, sizeof m);
        m.title = "1. Song (4:00)";
        m.state = AUDIO_PLAYING;
        m.loaded = 1;
        m.position = 83;
        m.length = 240;
        m.shade = shade;
        ui_draw(played, 100, skin, &m);
        m.remaining = 1;
        ui_draw(left, 100, skin, &m);
        CHECK(memcmp(played, left, sizeof(uint32_t) * UI_W * (shade ? UI_SHADE_H : UI_H)) != 0);
        m.length = 0;               /* a stream: nothing to count down from */
        ui_draw(left, 100, skin, &m);
        m.remaining = 0;
        ui_draw(played, 100, skin, &m);
        CHECK(memcmp(played, left, sizeof(uint32_t) * UI_W * (shade ? UI_SHADE_H : UI_H)) == 0);
    }
    free(played);
    free(left);
}

static void test_hit_testing(const Skin *skin)
{
    CHECK_INT(ui_hit(skin, 0, 70, 32), UI_TIME);
    CHECK_INT(ui_hit(skin, 1, 145, 7), UI_TIME);
    int slider = -1;

    CHECK_INT(ui_hit(skin, 0, 100, 5), UI_TITLEBAR);
    CHECK_INT(ui_hit(skin, 0, 268, 7), UI_CLOSE);
    CHECK_INT(ui_hit(skin, 0, 258, 7), UI_SHADE);
    CHECK_INT(ui_hit(skin, 0, 248, 7), UI_MINIMIZE);
    CHECK_INT(ui_hit(skin, 0, 240, 7), UI_TITLEBAR);
    /* Shaded: the bar's own controls, and nothing below it */
    CHECK_INT(ui_hit(skin, 1, 100, 7), UI_TITLEBAR);
    CHECK_INT(ui_hit(skin, 1, 172, 7), UI_PREV);
    CHECK_INT(ui_hit(skin, 1, 190, 7), UI_PAUSE);
    CHECK_INT(ui_hit(skin, 1, 220, 7), UI_OPEN);
    CHECK_INT(ui_hit(skin, 1, 230, 7), UI_SHADE_SEEK);
    CHECK_INT(ui_hit(skin, 1, 248, 7), UI_MINIMIZE);
    CHECK_INT(ui_hit(skin, 1, 258, 7), UI_SHADE);
    CHECK_INT(ui_hit(skin, 1, 268, 7), UI_CLOSE);
    CHECK_INT(ui_hit(skin, 1, 50, 97), UI_NONE);
    CHECK_INT(ui_hit(skin, 0, 50, 97), UI_PLAY);
    CHECK_INT(ui_hit(skin, 0, 146, 97), UI_OPEN);
    CHECK_INT(ui_hit(skin, 0, 175, 97), UI_SHUFFLE);       /* built-in: small icon buttons */
    CHECK_INT(ui_hit(skin, 0, 197, 97), UI_REPEAT);
    CHECK_INT(ui_hit(skin, 0, 211, 97), UI_NONE);
    CHECK_INT(ui_hit(skin, 0, 225, 97), UI_MENU);
    CHECK_INT(ui_hit(skin, 0, 255, 96), UI_LOGO);
    {
        /* With a classic main window the emblem is smaller and elsewhere. */
        Skin classic = *skin;

        classic.builtin[SKIN_MAIN] = classic.builtin[SKIN_TITLEBAR] = 0;
        CHECK_INT(ui_hit(&classic, 0, 259, 98), UI_LOGO);
        CHECK_INT(ui_hit(&classic, 0, 245, 98), UI_NONE);
        /* Its clutter bar: O, A, I, D, V down the left of the display. */
        CHECK_INT(ui_hit(&classic, 0, 13, 28), UI_CLUTTER_O);
        CHECK_INT(ui_hit(&classic, 0, 13, 36), UI_CLUTTER_A);
        CHECK_INT(ui_hit(&classic, 0, 13, 43), UI_CLUTTER_I);
        CHECK_INT(ui_hit(&classic, 0, 13, 50), UI_CLUTTER_D);
        CHECK_INT(ui_hit(&classic, 0, 13, 58), UI_CLUTTER_V);
        CHECK_INT(ui_hit(&classic, 0, 13, 23), UI_NONE);
        /* The built-in skin has it in the same place. */
        CHECK_INT(ui_hit(skin, 0, 13, 28), UI_CLUTTER_O);
        CHECK_INT(ui_hit(skin, 0, 13, 58), UI_CLUTTER_V);
        CHECK_INT(ui_hit(skin, 0, 20, 35), UI_NONE);
    }
    CHECK_INT(about_hit(skin, ABOUT_W - 6, 7), UI_ABOUT_CLOSE);
    CHECK_INT(about_hit(skin, 100, 7), UI_ABOUT_TITLEBAR);
    CHECK_INT(about_hit(skin, 100, 60), UI_NONE);
    CHECK_INT(about_hit(skin, 60, 127), UI_ABOUT_LINK);
    CHECK_INT(info_hit(skin, INFO_W - 6, 7), UI_INFO_CLOSE);
    CHECK_INT(info_hit(skin, 100, 7), UI_INFO_TITLEBAR);
    CHECK_INT(info_hit(skin, 100, 60), UI_NONE);
    CHECK_INT(ui_hit(skin, 0, 230, 64), UI_EQ_TOGGLE);
    CHECK_INT(ui_hit(skin, 0, 60, 50), UI_VIS);
    CHECK_INT(ui_hit(skin, 0, 140, 76), UI_SEEK);
    CHECK_INT(ui_hit(skin, 0, 200, 110), UI_NONE);
    CHECK(ui_slider_value(UI_VOLUME, 0) == 0.0f && ui_slider_value(UI_VOLUME, 500) == 1.0f);

    CHECK_INT(eq_hit(0, 20, 24, &slider), UI_EQ_ON);
    CHECK_INT(eq_hit(0, 258, 7, &slider), UI_EQ_SHADE);
    CHECK_INT(eq_hit(1, 258, 7, &slider), UI_EQ_SHADE);
    CHECK_INT(eq_hit(1, 268, 7, &slider), UI_EQ_CLOSE);
    CHECK_INT(eq_hit(1, 100, 7, &slider), UI_EQ_VOLUME);
    CHECK_INT(eq_hit(1, 180, 7, &slider), UI_EQ_BALANCE);
    CHECK_INT(eq_hit(1, 30, 7, &slider), UI_EQ_TITLEBAR);
    CHECK_INT(eq_hit(1, 20, 24, &slider), UI_NONE);
    CHECK(eq_shade_value(UI_EQ_VOLUME, 61) == 0 && eq_shade_value(UI_EQ_VOLUME, 157) == 1);
    CHECK(eq_shade_value(UI_EQ_BALANCE, 185) > 0.45f && eq_shade_value(UI_EQ_BALANCE, 185) < 0.55f);
    CHECK_INT(eq_hit(0, 50, 24, &slider), UI_EQ_AUTO);
    CHECK_INT(eq_hit(0, 230, 24, &slider), UI_EQ_PRESETS);
    CHECK_INT(eq_hit(0, 50, 68, &slider), UI_EQ_ZERO);
    CHECK_INT(eq_hit(0, 25, 60, &slider), UI_EQ_SLIDER);
    CHECK_INT(slider, 0);
    CHECK_INT(eq_hit(0, 78 + 9 * 18 + 5, 60, &slider), UI_EQ_SLIDER);
    CHECK_INT(slider, 10);
    CHECK(eq_slider_value(0) == 1.0f && eq_slider_value(500) == -1.0f && eq_slider_value(69) == 0.0f);

    pl_set_size(PL_MIN_W, 232);
    CHECK_INT(pl_hit(skin, 0, 100, 10), UI_PL_TITLEBAR);
    CHECK_INT(pl_hit(skin, 0, PL_MIN_W - 17, 7), UI_PL_SHADE);
    CHECK_INT(pl_hit(skin, 1, PL_MIN_W - 17, 7), UI_PL_SHADE);
    CHECK_INT(pl_hit(skin, 1, PL_MIN_W - 7, 7), UI_PL_CLOSE);
    CHECK_INT(pl_hit(skin, 1, PL_MIN_W - 25, 7), UI_PL_RESIZE);
    CHECK_INT(pl_hit(skin, 1, 100, 7), UI_PL_TITLEBAR);
    CHECK_INT(pl_hit(skin, 1, 100, 60), UI_NONE);
    CHECK_INT(pl_hit(skin, 0, 100, 60), UI_PL_LIST);
    CHECK_INT(pl_hit(skin, 0, 24, 210), UI_PL_ADD);
    CHECK_INT(pl_hit(skin, 0, 54, 210), UI_PL_REMOVE);
    CHECK_INT(pl_hit(skin, 0, 83, 210), UI_PL_SELECT);
    CHECK_INT(pl_hit(skin, 0, 112, 210), UI_PL_MISC);
    CHECK_INT(pl_hit(skin, 0, 39, 210), UI_NONE);                /* the gap between ADD and REM */
    CHECK_INT(pl_hit(skin, 0, pl_list_button_x() + 10, 210), UI_PL_LISTOPTS);
    CHECK_INT(pl_hit(skin, 0, 129, 220), UI_PL_PREV);            /* small controls, 9 wide each */
    CHECK_INT(pl_hit(skin, 0, 138, 220), UI_PL_PLAY);
    CHECK_INT(pl_hit(skin, 0, 147, 220), UI_PL_PAUSE);
    CHECK_INT(pl_hit(skin, 0, 156, 220), UI_PL_STOP);
    CHECK_INT(pl_hit(skin, 0, 165, 220), UI_PL_NEXT);
    CHECK_INT(pl_hit(skin, 0, 174, 220), UI_PL_OPEN);
    CHECK_INT(pl_hit(skin, 0, 183, 220), UI_NONE);
    CHECK_INT(pl_hit(skin, 0, 270, 228), UI_PL_RESIZE);
    CHECK_INT(pl_hit(skin, 0, 264, 210), UI_PL_JUMP);      /* the magnifier, right of LIST */
    CHECK_INT(pl_hit(skin, 0, 258, 225), UI_NONE);         /* below it, left of the grip */
    {
        /* A classic playlist has no magnifier, and its larger resize corner. */
        Skin classic = *skin;

        classic.builtin[SKIN_PLEDIT] = 0;
        CHECK_INT(pl_hit(&classic, 0, 264, 207), UI_NONE);
        CHECK_INT(pl_hit(&classic, 0, 258, 225), UI_PL_RESIZE);

        /* Its title bar is the classic 20 high; the built-in one is 14,
         * like the other windows', which leaves room for one more row. */
        pl_set_skin(&classic);
        CHECK_INT(pl_hit(&classic, 0, 100, 17), UI_PL_TITLEBAR);
        CHECK_INT(pl_visible_rows(), 17);
        CHECK_INT(pl_row_at(22), 0);
        CHECK_INT(pl_row_at(45), 2);
        CHECK_INT(pl_scroll_at(1000, 100), 83);
        pl_set_skin(skin);
    }
    CHECK_INT(pl_hit(skin, 0, 100, 13), UI_PL_TITLEBAR);
    CHECK_INT(pl_hit(skin, 0, 100, 17), UI_PL_LIST);
    CHECK_INT(pl_visible_rows(), 18);
    CHECK_INT(pl_row_at(17), 0);
    CHECK_INT(pl_row_at(39), 2);
    CHECK_INT(pl_scroll_at(0, 100), 0);
    CHECK_INT(pl_scroll_at(1000, 100), 82);

    CHECK_INT(jump_hit(skin, 16, 268, 7), UI_JUMP_CLOSE);
    CHECK_INT(jump_hit(skin, 16, 100, 7), UI_JUMP_TITLEBAR);
    CHECK_INT(jump_hit(skin, 16, 100, 27), UI_JUMP_TEXT);
    CHECK_INT(jump_hit(skin, 16, 100, 60), UI_JUMP_LIST);
    CHECK_INT(jump_hit(skin, 16, 100, 190), UI_JUMP_LIST);        /* the sixteenth row */
    CHECK_INT(jump_hit(skin, 16, 20, JUMP_H - 17), UI_JUMP_PLAY);
    CHECK_INT(jump_hit(skin, 16, 70, JUMP_H - 17), UI_JUMP_ENQUEUE);
    CHECK_INT(jump_hit(skin, 16, 200, JUMP_H - 17), UI_NONE);
    CHECK_INT(jump_hit(skin, 16, JUMP_W - 20, JUMP_H - 17), UI_JUMP_DISMISS);
    CHECK_INT(jump_row_at(skin, 60), 2);
    CHECK_INT(jump_hit(skin, 16, 262, 60), UI_JUMP_LIST);         /* sixteen fit: no scrollbar */
    CHECK_INT(jump_hit(skin, 17, 262, 60), UI_JUMP_SCROLL);
    CHECK_INT(jump_hit(skin, 17, 250, 60), UI_JUMP_LIST);
    CHECK_INT(jump_scroll_at(skin, 0, 100), 0);
    CHECK_INT(jump_scroll_at(skin, 1000, 100), 84);
    CHECK_INT(jump_scroll_at(skin, 1000, 17), 1);
    CHECK_INT(jump_scroll_at(skin, 1000, 16), 0);
    {
        /* With a classic skin's frame all of it is lower and further right,
         * and the list has two rows less. */
        Skin classic = *skin;

        classic.builtin[SKIN_GEN] = classic.builtin[SKIN_GENEX] = 0;
        CHECK_INT(jump_visible_rows(&classic), 14);
        CHECK_INT(jump_hit(&classic, 14, 268, 7), UI_JUMP_CLOSE);
        CHECK_INT(jump_hit(&classic, 14, 100, 18), UI_JUMP_TITLEBAR);
        CHECK_INT(jump_hit(&classic, 14, 100, 33), UI_JUMP_TEXT);
        CHECK_INT(jump_hit(&classic, 14, 12, 33), UI_NONE);             /* the edge */
        CHECK_INT(jump_hit(&classic, 14, 100, 60), UI_JUMP_LIST);
        CHECK_INT(jump_row_at(&classic, 45), 0);
        CHECK_INT(jump_row_at(&classic, 66), 2);
        CHECK_INT(jump_hit(&classic, 15, 255, 60), UI_JUMP_SCROLL);
        CHECK_INT(jump_scroll_at(&classic, 0, 100), 0);
        CHECK_INT(jump_scroll_at(&classic, 1000, 100), 86);
        CHECK_INT(jump_hit(&classic, 14, 20, 200), UI_JUMP_PLAY);
        CHECK_INT(jump_hit(&classic, 14, JUMP_W - 20, 200), UI_JUMP_DISMISS);
        CHECK_INT(url_hit(&classic, 100, 43), UI_URL_TEXT);
        CHECK_INT(url_hit(&classic, 20, 65), UI_URL_OPEN);
        CHECK_INT(url_hit(&classic, URL_W - 20, 65), UI_URL_CANCEL);
        CHECK_INT(about_hit(&classic, about_w(&classic) - 6, 7), UI_ABOUT_CLOSE);
        CHECK_INT(about_hit(&classic, 74, 133), UI_ABOUT_LINK);
        CHECK_INT(about_hit(&classic, 74, 122), UI_NONE);
    }
}

int main(int argc, char **argv)
{
    static const int scales[] = { 100, 125, 133, 150, 187, 200, 250, 300, 400 };
    Skin skin;
    size_t i;

    dump_dir = argc > 2 ? argv[2] : NULL;
    test_begin("render");
    playlist_add("/music/Björk - Jóga.mp3");
    playlist_add("/music/Đorđe Balašević - Život je more.mp3");
    playlist_add("/music/Кино - Группа крови.mp3");
    playlist_add("/music/坂本龍一 - no glyphs for this.mp3");
    for (i = 4; i < 60; i++)
        playlist_add("/music/Filler track with a fairly long name to overflow the row.flac");
    playlist_set_length(1, 238);
    playlist_select_range(1, 3);

    skin_init_default(&skin);
    test_hit_testing(&skin);
    test_clock_digits();
    test_remaining_time(&skin);
    for (i = 0; i < sizeof scales / sizeof scales[0]; i++)
        render_all(&skin, scales[i], "builtin");
    for (i = 0; i < sizeof scales / sizeof scales[0]; i++)
        test_sprite_cache(&skin, scales[i]);
    for (i = 0; i < sizeof scales / sizeof scales[0]; i++)
        test_incremental(&skin, scales[i]);
    for (i = 0; i < sizeof scales / sizeof scales[0]; i++)
        test_spectrum_settles(&skin, scales[i]);
    for (i = 0; i < sizeof scales / sizeof scales[0]; i++)
        test_focus(&skin, scales[i]);
    skin_free(&skin);

    /* The same in another colour: the skin must pick the new shades up. */
    theme_set(0xFFB347);
    skin_init_default(&skin);
    CHECK(skin.text_color == 0xFFB347 && skin.pl_normal == 0xFFB347);
    render_all(&skin, 187, "amber");
    skin_free(&skin);

    /* The small windows with a classic skin's frame, and with a real skin
     * if one is named, to look at. */
    skin_init_default(&skin);
    add_dialog_sheets(&skin);
    for (i = 0; i < sizeof scales / sizeof scales[0]; i++)
        render_dialogs(&skin, scales[i], "classic");
    skin_free(&skin);
    if (argc > 3) {
        skin_init_default(&skin);
        CHECK(skin_load(&skin, argv[3]) > 0);
        for (i = 0; i < sizeof scales / sizeof scales[0]; i++)
            render_dialogs(&skin, scales[i], "skin");
        skin_free(&skin);
    }

    playlist_free();
    return test_end();
}
