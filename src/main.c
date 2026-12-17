#include "audio.h"
#include "cd.h"
#include "cdnames.h"
#include "codec.h"
#include "config.h"
#include "platform.h"
#include "playlist.h"
#include "save.h"
#include "presets.h"
#include "skin.h"
#include "tags.h"
#include "theme.h"
#include "ui.h"
#include "util.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BASE_SCALE      120     /* percent; multiplied by the desktop's scaling */
#define SCALE_MIN       100     /* percent */
#define SCALE_MAX       400
/* 25 frames a second while something moves on screen. When that includes a
 * scrolling title, frames are instead timed to fall on its steps (see the
 * end of main()): a frame rate of its own would show some steps late and
 * the title would stutter. */
#define FRAME_MS        40
#define IDLE_MS         250     /* otherwise */
#define UNSEEN_MS       100     /* while playing with the player minimised: nothing to draw, only tracks to change */
#define FIRST_FRAME_MS  500     /* longest wait for the windows to come on screen at start-up */
#define FIRST_FRAME_POLL_MS 10
#define SEEK_STEP       5.0     /* seconds, arrow keys */
#define VOLUME_STEP     0.05f
#define SNAP_DISTANCE   10      /* screen pixels */
#define DOCK_TOLERANCE  2       /* screen pixels between windows that count as touching */
#define BALANCE_SNAP    0.15f   /* the balance slider sticks to the centre within this */
#define DIALOG_GROWS    25      /* the most a skin adds to a small window's size; see size_dialogs() */
#define JUMP_OFFSET     20      /* where the dialogs first open, from the main window's corner */
#define ABOUT_OFFSET    12
#define URL_OFFSET      16
#define INFO_OFFSET     14
#define STREAM_TITLE_MS 500     /* how often a station is asked what it is playing */
#define QUERY_MAX       128     /* characters compared when searching */
#define TITLE_MAX       256
#define DOUBLE_CLICK_MS 400
#define FADE_MS         1500    /* Shift+V: how long the sound takes to fade out before stopping */
#define READOUT_MS      1000    /* how long the volume stays in the title display after a key or wheel step */
#define MULTI_OPEN_MS   500     /* starts this close together are one "open these files"; longer catches two double clicks */
#define WHEEL_ROWS      3
#define MAX_FOLDER_DEPTH 16
#define HISTORY_MAX     256     /* tracks that "previous" can step back through in shuffle */
/* The following track is opened for a gapless change this long before the
 * current one ends: late enough that shuffling, queueing and the like
 * mostly change the choice before any work is done, early enough for even
 * a slow machine to have the file open in time. */
#define QUEUE_LEAD_S    30
#define OPENING_NOTICE_MS 300    /* a track taking longer to open says "Opening..." meanwhile */
enum { REPEAT_OFF, REPEAT_LIST, REPEAT_TRACK };
#define PL_MAX_W        (PL_MIN_W + 40 * PL_STEP_W)
#define PL_MAX_H        (PL_MIN_H + 30 * PL_STEP_H)

enum { WIN_MAIN, WIN_EQ, WIN_PL, WIN_JUMP, WIN_ABOUT, WIN_URL, WIN_INFO, WIN_COUNT };

typedef struct {
    PlatWindow *plat;
    int w, h;           /* framebuffer size */
    int x, y;           /* screen position */
    int rel_x, rel_y;   /* offset from the main window while hidden */
    int visible;
    int placed;         /* has been shown at least once */
    uint32_t *fb;       /* what is drawn into, at the window's real resolution */
    int redraw;         /* draw it even if its model looks unchanged */
    int exposed;        /* the system has asked for it to be painted, so it is on screen */
    int shaded;         /* windowshade mode: rolled up to a bar (main, equaliser, playlist) */
    int focused;        /* the active window, whose title bar shows it */
} AppWindow;

static AppWindow wins[WIN_COUNT] = {
    [WIN_MAIN] = { .w = UI_W, .h = UI_H, .x = 100, .y = 100 },
    [WIN_EQ]   = { .w = EQ_W, .h = EQ_H },
    [WIN_PL]   = { .w = PL_MIN_W, .h = PL_MIN_H },
    [WIN_JUMP] = { .w = JUMP_W, .h = JUMP_H },
    [WIN_ABOUT] = { .w = ABOUT_W, .h = ABOUT_H },
    [WIN_URL] = { .w = URL_W, .h = URL_H },
    [WIN_INFO] = { .w = INFO_W, .h = INFO_H },
};
static int scale = 100;         /* magnification in percent */
static Skin skin;
static int running = 1;
static Config config;
static char config_dir[1024];

/* Playback */
static int track_index;
static char title[640] = "AMPLITUDE - NO FILE LOADED";
static int track_loaded, track_kbps;
static int track_chosen;            /* the track was picked by the user, not reached by Next or at a track's end */
static int open_failures;           /* tracks in a row that could not be opened (in the background) */
static int next_by_itself;          /* how play_next() came to the track being opened */
static uint32_t open_started;        /* when it was asked for: "Opening..." if it takes a while */
static float volume = 0.8f;
static float balance;
static uint32_t volume_readout_until;   /* ticks until which the title display shows the volume */
static int volume_readout;
static const char *notice;          /* shown in the volume's place, for as long, if set */
static int stop_after_current;      /* Ctrl+V: playback stops when this track ends */
static int fading;                  /* Shift+V: the sound fades out, then playback stops */
static uint32_t fade_started;
static char window_title[600];      /* what the main window's title was last set to */
static int shape_serial;            /* goes up with every new skin and new set of windows, for update_shapes() */
static int shuffle, repeat;     /* repeat: 0 off, 1 the list, 2 the track */
static int cd_names_on;             /* look CD track names up on the internet when the disc has none */
static char cd_names_wanted[CD_DEVICE_MAX];     /* a disc just added, whose names are yet to be asked for */
static int vis_mode;
static int time_remaining;      /* the time display counts down */
static int queued_index = -1;       /* track prepared for a gapless hand-over */
/* The tracks played before the current one, oldest first, so that with
 * shuffle on "previous" can retrace them. */
static int history[HISTORY_MAX], history_count;
static int last_started = -1;       /* the track most recently started, or -1 */
static int going_back;              /* "previous" is at work: do not record its step */
static int queue_dirty;             /* the queued track needs choosing again */
static int batch_play;              /* play the first file of the batch being received */
static uint32_t opened_ticks;       /* when files last arrived from a start of the program */
static int opened_before;

/* Equaliser */
static int eq_on, eq_auto;
static float eq_sliders[EQ_SLIDERS];    /* -1 .. 1 */

/* Playlist view */
static int pl_cursor = -1, pl_anchor = -1, pl_scroll;
static int click_row = -1;
static uint32_t click_ticks;
/* Dragging tracks in the playlist: the row of the track held, or -1; and a
 * track of a bigger selection that was pressed, to be selected alone on
 * release if it was not dragged after all (or -1). */
static int pl_drag_row = -1, pl_select_on_release = -1;
static int pl_drag_y;      /* where the pointer is, for scrolling while it is held past the edge */

/* Jump to file */
static char jump_query[QUERY_MAX];
static TextField jump_field = { jump_query, sizeof jump_query, 0, 0, 0, 0 };
static int *jump_matches;           /* playlist indices of the matching tracks */
static int jump_count, jump_selected, jump_scroll;
static int jump_skip_text;          /* the key that opened the window also types a letter */
static unsigned jump_order;         /* playlist_order_revision() the matches were found at */
static const char *jump_chosen;     /* path of the highlighted track: only compared, never read */

/* Open location */
static char url_text[1024];         /* the address being typed */
static TextField url_field = { url_text, sizeof url_text, 0, 0, 0, 0 };
static char stream_song[256];       /* what the station says it is playing */
static char failed_path[1024];      /* the last track that could not be played, */
static char failed_why[160];        /* and why ("": not known) */

/* Mouse interaction */
static int pressed;                 /* UI_* element held down */
static int pressed_slider;          /* for UI_EQ_SLIDER */
static float seek_drag;             /* 0..1 while dragging UI_SEEK */
static int drag_sx, drag_sy;
static int drag_win;
static int drag_start_x[WIN_COUNT], drag_start_y[WIN_COUNT];
static int drag_group[WIN_COUNT];   /* windows moving together */
static int resize_start_w, resize_start_h;
static int pl_full_h = PL_MIN_H;    /* the playlist's height out of windowshade mode */

/* Popup menu */
/* Menu commands share do_action() with the UI_* element ids, so they start
 * well clear of them. */
enum {
    CMD_ADD_FILES = 1000, CMD_ADD_FOLDER, CMD_OPEN_FOLDER, CMD_EQ, CMD_PL, CMD_SHUFFLE, CMD_REPEAT,
    CMD_SKINS, CMD_SKIN_BUILTIN, CMD_SKIN_MORE, CMD_BACK, CMD_EXIT, CMD_SIZES, CMD_SIZE_AUTO,
    CMD_COLORS,
    CMD_REMOVE_SELECTED, CMD_CROP, CMD_REMOVE_ALL, CMD_REMOVE_MISSING,
    CMD_SELECT_ALL, CMD_SELECT_NONE, CMD_SELECT_INVERT,
    CMD_SORT_TITLE, CMD_SORT_FILENAME, CMD_SORT_PATH, CMD_REVERSE, CMD_RANDOMIZE,
    CMD_LIST_NEW, CMD_LIST_OPEN, CMD_LIST_SAVE, CMD_ABOUT, CMD_SKIN_LOAD,
    CMD_QUEUE_SELECTED, CMD_QUEUE_CLEAR, CMD_JUMP, CMD_OPEN_URL, CMD_PLAY_CD, CMD_ADD_CD, CMD_CD_NAMES,
    CMD_PLAY_TRACK, CMD_QUEUE_TRACKS, CMD_DEQUEUE_TRACKS, CMD_FILE_INFO, CMD_SHOW_FOLDER,     /* a playlist track's menu */
    CMD_PRESETS_BACK, CMD_PRESETS_SAVE, CMD_PRESETS_DELETE, CMD_PRESETS_MORE,  /* the equaliser's */
    CMD_PRESET_NEW, CMD_PRESET_FROM_EQF, CMD_PRESET_TO_EQF, CMD_ALWAYS_ON_TOP, CMD_REPLAYGAIN,
    CMD_DEVICES, CMD_DEVICE_DEFAULT, CMD_DOUBLE_SIZE, CMD_STOP_AFTER, CMD_FADE_STOP,
    CMD_DEVICE_FIRST = 1300,        /* + index into device_names */
    CMD_REPLAYGAIN_FIRST = 1400,    /* + REPLAYGAIN_* */
    CMD_SIZE_FIRST = 1500,      /* + index into size_choices */
    CMD_PRESET_FIRST = 1600,    /* + index into presets */
    CMD_COLOR_FIRST = 1700,     /* + index into theme_presets */
    CMD_VIS_FIRST = 1800,       /* + VIS_* */
    CMD_SKIN_FIRST = 2000,      /* + index into skin_paths */
    CMD_USER_LOAD_FIRST = 4000, /* + index into user_presets, for each of the three menus */
    CMD_USER_SAVE_FIRST = 5000,
    CMD_USER_DELETE_FIRST = 6000
};
enum { MENU_MAIN, MENU_SKINS, MENU_SIZES, MENU_PRESETS, MENU_PRESETS_SAVE,
       MENU_PRESETS_DELETE, MENU_COLORS, MENU_REPLAYGAIN, MENU_DEVICES, MENU_TRACK, MENU_VIS,
       MENU_ADD, MENU_REMOVE, MENU_SELECT, MENU_MISC, MENU_LIST };   /* the playlist's buttons, in order */

static const int size_choices[] = { 100, 125, 150, 175, 200, 250, 300, 400 };
#define SIZE_COUNT ARRAY_LEN(size_choices)
#define MENU_MAX  40      /* the equaliser's PRESETS menu at its longest */
#define SKIN_PAGE 16
#define DEVICES_MAX 32    /* listed in the output device menu */

static char device_names[DEVICES_MAX][AUDIO_DEVICE_NAME];  /* as listed when it opened */
static int device_count;
#define SKIN_MAX  1024

static PlatWindow *menu_win;
static uint32_t *menu_fb;
static MenuItem menu_items[MENU_MAX];
static int menu_track = -1;     /* the playlist track a right click opened MENU_TRACK on */
static InfoModel info_model;
static char menu_labels[MENU_MAX][64];
static int menu_count, menu_w, menu_h, menu_hover = -1, menu_sx, menu_sy;
static int menu_redraw;     /* the menu must be painted again (it opened, or the system lost it) */
static char *skin_paths[SKIN_MAX];
static int skin_count, skin_page;

/* The presets the user saved, kept in amplitude.q1 (Winamp's winamp.q1 in
 * another name), shown a page at a time in the equaliser's menus. */
#define USER_PRESET_MAX  1000
#define USER_PRESET_PAGE 16
static EqfPreset user_presets[USER_PRESET_MAX];
static int user_preset_count, user_preset_page, preset_menu;
static char presets_path[1100];     /* empty: nowhere to save */
static int prompt_preset;           /* the Open location window asks for a preset's name instead */

static void add_path(const char *path, int depth);
static void menu_command(int id);
static void play_track(int index);
static void keep_on_screen(int *x, int *y, int w, int h);
static void apply_auto_preset(void);

/* --- Windows ---------------------------------------------------------------- */

/* Framebuffer pixels to screen pixels and back. */
static int to_real(int v)
{
    return v >= 0 ? PLAT_SCALED(v, scale) : -PLAT_SCALED(-v, scale);
}

static int to_logical(int v)
{
    return (v >= 0 ? v * 100 + scale / 2 : v * 100 - scale / 2) / scale;
}

static int window_index(const PlatWindow *plat)
{
    int i;

    for (i = 0; i < WIN_COUNT; i++)
        if (wins[i].plat == plat)
            return i;
    return -1;
}

static void sync_position(AppWindow *win)
{
    if (win->visible)
        plat_window_get_pos(win->plat, &win->x, &win->y);
}

/* The player's three windows are normally stacked, and at large sizes the
 * stack can be taller than the screen. Two things keep it reachable. */

/* How far the main, equaliser and playlist windows reach below the usable
 * area of the main window's monitor (negative if they do not), and how much
 * room there is above the topmost of them. `extra` is a window about to be
 * shown, or NULL. Real pixels. */
static int stack_overflow(const AppWindow *extra, int *room_above)
{
    int sx, sy, sw, sh, i, top, bottom;

    plat_screen_rect(wins[WIN_MAIN].x, wins[WIN_MAIN].y, &sx, &sy, &sw, &sh);
    top = wins[WIN_MAIN].y;
    bottom = top + to_real(wins[WIN_MAIN].h);
    for (i = WIN_MAIN; i <= WIN_PL; i++) {
        const AppWindow *win = &wins[i];

        if (!win->visible && win != extra)
            continue;
        if (win->y < top)
            top = win->y;
        if (win->y + to_real(win->h) > bottom)
            bottom = win->y + to_real(win->h);
    }
    *room_above = top - sy;
    return bottom - (sy + sh);
}

/* Moves the stack up, as far as there is room, when part of it is below
 * the screen. */
static void lift_stack(void)
{
    int room, over, i;

    for (i = WIN_MAIN; i <= WIN_PL; i++)
        sync_position(&wins[i]);
    over = stack_overflow(NULL, &room);
    if (over <= 0 || room <= 0)
        return;
    if (over > room)
        over = room;
    for (i = WIN_MAIN; i <= WIN_PL; i++) {
        wins[i].y -= over;
        if (wins[i].visible)
            plat_window_set_pos(wins[i].plat, wins[i].x, wins[i].y);
    }
}

/* A window about to be docked under the others for the first time: if the
 * stack would not fit on the screen even when moved up, it goes beside the
 * main window instead, on whichever side has room. */
static void dock_beside_if_too_tall(AppWindow *win)
{
    const AppWindow *main_win = &wins[WIN_MAIN];
    int sx, sy, sw, sh, room, w = to_real(win->w);

    if (stack_overflow(win, &room) <= room)
        return;
    plat_screen_rect(main_win->x, main_win->y, &sx, &sy, &sw, &sh);
    if (main_win->x + to_real(main_win->w) + w <= sx + sw)
        win->x = main_win->x + to_real(main_win->w);
    else if (main_win->x - w >= sx)
        win->x = main_win->x - w;
    else
        return;     /* no room on either side: under the others after all */
    win->y = main_win->y;
}

static void set_window_visible(int index, int visible)
{
    AppWindow *win = &wins[index], *main_win = &wins[WIN_MAIN];

    if (win->visible == visible)
        return;
    sync_position(main_win);
    if (!visible) {
        /* A hidden window keeps its place relative to the main window. */
        sync_position(win);
        win->rel_x = win->x - main_win->x;
        win->rel_y = win->y - main_win->y;
    } else if (win->placed) {
        win->x = main_win->x + win->rel_x;
        win->y = main_win->y + win->rel_y;
    } else {
        /* First appearance: dock below the main window (or the equaliser). */
        AppWindow *above = index == WIN_PL && wins[WIN_EQ].visible ? &wins[WIN_EQ] : main_win;

        sync_position(above);
        win->x = above->x;
        win->y = above->y + to_real(above->h);
        dock_beside_if_too_tall(win);
        win->placed = 1;
    }
    if (visible && index > WIN_PL)      /* a dialog: wherever it opens, all of it shows */
        keep_on_screen(&win->x, &win->y, to_real(win->w), to_real(win->h));
    if (visible)
        plat_window_set_pos(win->plat, win->x, win->y);
    win->visible = visible;
    win->redraw = 1;
    plat_window_show(win->plat, visible);
    if (visible && index <= WIN_PL)
        lift_stack();
}

/* Brings the stored positions up to date, and with them each visible
 * window's offset from the main one. */
static void sync_layout(void)
{
    int i;

    for (i = 0; i < WIN_COUNT; i++) {
        sync_position(&wins[i]);
        if (i != WIN_MAIN && wins[i].visible) {
            wins[i].rel_x = wins[i].x - wins[WIN_MAIN].x;
            wins[i].rel_y = wins[i].y - wins[WIN_MAIN].y;
        }
    }
}

/* Shows a dialog-like window over the main one and gives it the keyboard.
 * The first time it opens `offset` logical pixels in from the corner. */
static void open_dialog(int index, int offset)
{
    AppWindow *win = &wins[index];

    if (!win->placed) {
        sync_position(&wins[WIN_MAIN]);
        win->rel_x = win->rel_y = to_real(offset);
        win->placed = 1;
    }
    set_window_visible(index, 1);
    plat_window_focus(win->plat);
}

/* For changes a window's model does not show: a new skin, colour or size. */
static void redraw_all(void)
{
    int i;

    for (i = 0; i < WIN_COUNT; i++)
        wins[i].redraw = 1;
}

/* Do two windows share an edge (give or take a couple of pixels)? */
static int touching(const AppWindow *a, const AppWindow *b)
{
    int ax1 = a->x + to_real(a->w), ay1 = a->y + to_real(a->h);
    int bx1 = b->x + to_real(b->w), by1 = b->y + to_real(b->h);
    int overlap_x = a->x < bx1 && b->x < ax1, overlap_y = a->y < by1 && b->y < ay1;

    return ((abs(ax1 - b->x) <= DOCK_TOLERANCE || abs(bx1 - a->x) <= DOCK_TOLERANCE) && overlap_y) ||
           ((abs(ay1 - b->y) <= DOCK_TOLERANCE || abs(by1 - a->y) <= DOCK_TOLERANCE) && overlap_x);
}

/* Does b's upper edge lie on a's lower edge, `a_h` real pixels down? */
static int docked_below(const AppWindow *a, int a_h, const AppWindow *b)
{
    return b->visible && abs(b->y - (a->y + a_h)) <= DOCK_TOLERANCE &&
           a->x < b->x + to_real(b->w) && b->x < a->x + to_real(a->w);
}

/* A window's height out of windowshade mode. */
static int unshaded_h(int index)
{
    return index == WIN_MAIN ? UI_H : index == WIN_EQ ? EQ_H : pl_full_h;
}

/* Windowshade mode: the window rolls up to a bar or opens out again, and
 * the windows docked below it, directly or through one another, follow
 * its lower edge, as in Winamp. */
static void set_shade(int index, int on)
{
    AppWindow *win = &wins[index];
    int below[WIN_PL + 1] = { 0 }, old_h, delta, i, j, changed;

    if (index > WIN_PL || win->shaded == on)
        return;
    for (i = WIN_MAIN; i <= WIN_PL; i++)
        sync_position(&wins[i]);
    old_h = to_real(win->h);
    for (i = WIN_MAIN; i <= WIN_PL; i++)
        below[i] = i != index && docked_below(win, old_h, &wins[i]);
    do {
        changed = 0;
        for (i = WIN_MAIN; i <= WIN_PL; i++)
            for (j = WIN_MAIN; j <= WIN_PL; j++)
                if (below[i] && !below[j] && j != index && docked_below(&wins[i], to_real(wins[i].h), &wins[j]))
                    below[j] = changed = 1;
    } while (changed);

    win->shaded = on;
    win->h = on ? UI_SHADE_H : unshaded_h(index);
    win->redraw = 1;
    plat_window_resize(win->plat, win->w, win->h);
    delta = to_real(win->h) - old_h;
    for (i = WIN_MAIN; i <= WIN_PL; i++) {
        if (below[i]) {
            wins[i].y += delta;
            plat_window_set_pos(wins[i].plat, wins[i].x, wins[i].y);
        }
    }
}

static void begin_drag(int index, const PlatEvent *ev)
{
    int i, j, changed;

    drag_win = index;
    drag_sx = ev->sx;
    drag_sy = ev->sy;
    for (i = 0; i < WIN_COUNT; i++) {
        sync_position(&wins[i]);
        drag_start_x[i] = wins[i].x;
        drag_start_y[i] = wins[i].y;
        drag_group[i] = i == index;
    }
    if (index != WIN_MAIN)
        return;
    /* The main window carries along everything docked to it, directly or not. */
    do {
        changed = 0;
        for (i = 0; i < WIN_COUNT; i++) {
            for (j = 0; j < WIN_COUNT; j++) {
                if (drag_group[i] && !drag_group[j] && wins[i].visible && wins[j].visible &&
                    touching(&wins[i], &wins[j])) {
                    drag_group[j] = 1;
                    changed = 1;
                }
            }
        }
    } while (changed);
}

/* Returns `edge` moved onto `target` if the two are within snapping range. */
static int snap(int edge, int target, int *snapped)
{
    if (!*snapped && abs(edge - target) < SNAP_DISTANCE) {
        *snapped = 1;
        return target;
    }
    return edge;
}

static void update_drag(const PlatEvent *ev)
{
    const AppWindow *win = &wins[drag_win];
    int w = to_real(win->w), h = to_real(win->h);
    int x = drag_start_x[drag_win] + ev->sx - drag_sx;
    int y = drag_start_y[drag_win] + ev->sy - drag_sy;
    int snapped_x = 0, snapped_y = 0, i, pass;

    for (i = 0; i < WIN_COUNT; i++) {
        const AppWindow *other = &wins[i];
        int ox1 = other->x + to_real(other->w), oy1 = other->y + to_real(other->h);

        if (drag_group[i] || !other->visible)
            continue;
        if (y < oy1 + SNAP_DISTANCE && other->y < y + h + SNAP_DISTANCE) {
            x = snap(x, ox1, &snapped_x);
            x = snap(x + w, other->x, &snapped_x) - w;
            x = snap(x, other->x, &snapped_x);
            x = snap(x + w, ox1, &snapped_x) - w;
        }
        if (x < ox1 + SNAP_DISTANCE && other->x < x + w + SNAP_DISTANCE) {
            y = snap(y, oy1, &snapped_y);
            y = snap(y + h, other->y, &snapped_y) - h;
            y = snap(y, other->y, &snapped_y);
            y = snap(y + h, oy1, &snapped_y) - h;
        }
    }
    /* The edges of the screen (the usable part of the monitor it is on,
     * without the taskbar or panels), for the outline of everything that
     * moves, where no other window has caught it first. */
    {
        int left = x, top = y, right = x + w, bottom = y + h, sx, sy, sw, sh, moved;

        for (i = 0; i < WIN_COUNT; i++) {
            int ix = x + drag_start_x[i] - drag_start_x[drag_win];
            int iy = y + drag_start_y[i] - drag_start_y[drag_win];

            if (!drag_group[i] || !wins[i].visible)
                continue;
            left = ix < left ? ix : left;
            top = iy < top ? iy : top;
            right = ix + to_real(wins[i].w) > right ? ix + to_real(wins[i].w) : right;
            bottom = iy + to_real(wins[i].h) > bottom ? iy + to_real(wins[i].h) : bottom;
        }
        plat_screen_rect((left + right) / 2, (top + bottom) / 2, &sx, &sy, &sw, &sh);
        moved = snap(left, sx, &snapped_x) - left;
        if (!moved)
            moved = snap(right, sx + sw, &snapped_x) - right;
        x += moved;
        moved = snap(top, sy, &snapped_y) - top;
        if (!moved)
            moved = snap(bottom, sy + sh, &snapped_y) - bottom;
        y += moved;
    }
    /* Where the window manager would stop any one of them, all stop: else
     * the others would carry on without it. A move that one needs may push
     * another out, so this goes round until none needs any. */
    for (pass = 0; pass < WIN_COUNT; pass++) {
        int dx = 0, dy = 0;

        for (i = 0; i < WIN_COUNT; i++) {
            int ix = x + drag_start_x[i] - drag_start_x[drag_win], fx = ix;
            int iy = y + drag_start_y[i] - drag_start_y[drag_win], fy = iy;

            if (!drag_group[i] || !wins[i].visible)
                continue;
            plat_window_fit(to_real(wins[i].w), to_real(wins[i].h), &fx, &fy);
            dx = abs(fx - ix) > abs(dx) ? fx - ix : dx;
            dy = abs(fy - iy) > abs(dy) ? fy - iy : dy;
        }
        if (!dx && !dy)
            break;
        x += dx;
        y += dy;
    }
    for (i = 0; i < WIN_COUNT; i++) {
        if (!drag_group[i])
            continue;
        wins[i].x = drag_start_x[i] + x - drag_start_x[drag_win];
        wins[i].y = drag_start_y[i] + y - drag_start_y[drag_win];
        if (wins[i].visible)
            plat_window_set_pos(wins[i].plat, wins[i].x, wins[i].y);
    }
}

/* --- Playback --------------------------------------------------------------- */

static int64_t file_size(const char *path)
{
    FILE *f = plat_fopen(path, "rb");
    int64_t size = 0;

    if (f) {
        if (plat_fseek(f, 0, SEEK_END) == 0)
            size = plat_ftell(f);
        fclose(f);
    }
    return size < 0 ? 0 : size;
}

static void clamp_scroll(void)
{
    int limit = playlist_count() - pl_visible_rows();

    if (pl_scroll > limit)
        pl_scroll = limit;
    if (pl_scroll < 0)
        pl_scroll = 0;
}

static void clamp_jump_scroll(void)
{
    if (jump_scroll > jump_count - jump_visible_rows(&skin))
        jump_scroll = jump_count - jump_visible_rows(&skin);
    if (jump_scroll < 0)
        jump_scroll = 0;
}

static void scroll_into_view(int index)
{
    if (index < pl_scroll)
        pl_scroll = index;
    else if (index >= pl_scroll + pl_visible_rows())
        pl_scroll = index - pl_visible_rows() + 1;
    clamp_scroll();
}

/* Sets the playlist window size (unscaled pixels); shaded, the height is
 * the one it opens out to again. */
static void resize_playlist(int w, int h)
{
    AppWindow *win = &wins[WIN_PL];
    uint32_t *grown;

    w = CLAMP(w, PL_MIN_W, PL_MAX_W);
    h = CLAMP(h, PL_MIN_H, PL_MAX_H);
    if (win->fb && w == win->w && h == pl_full_h)
        return;
    grown = realloc(win->fb, sizeof(uint32_t) * to_real(w) * to_real(h));
    if (!grown)
        return;
    win->fb = grown;
    win->w = w;
    pl_full_h = h;
    win->h = win->shaded ? UI_SHADE_H : h;
    win->redraw = 1;
    pl_set_size(w, h);
    if (win->plat)
        plat_window_resize(win->plat, w, win->h);
    clamp_scroll();
}

/* The loaded track's line in the main window: number, title and length. */
static void show_title(void)
{
    const Track *track = playlist_get(track_index);
    int length = (int)audio_length();

    if (!track)
        return;
    if (audio_is_stream() && stream_song[0])        /* a station: the song, then the station */
        snprintf(title, sizeof title, "%d. %s (%s)", track_index + 1, stream_song, track->title);
    else if (length > 0)
        snprintf(title, sizeof title, "%d. %s (%d:%02d)", track_index + 1, track->title, length / 60, length % 60);
    else
        snprintf(title, sizeof title, "%d. %s", track_index + 1, track->title);
}

/* Says that a track cannot be played and, if known, why. The reason comes
 * first, as a long title would push it out of sight; the file info window
 * shows it too. */
static void show_failure(const Track *track)
{
    const char *why = audio_error();

    snprintf(failed_path, sizeof failed_path, "%s", track->path);
    snprintf(failed_why, sizeof failed_why, "%s", why);
    if (why[0])
        snprintf(title, sizeof title, "CANNOT PLAY (%s): %s", why, track->title);
    else
        snprintf(title, sizeof title, "CANNOT PLAY: %s", track->title);
}

/* Updates what is shown about a track the audio engine has just started on. */
static void track_started(int index)
{
    const Track *track = playlist_get(index);
    double length = audio_length();

    if (!going_back && last_started >= 0 && last_started != index) {
        if (history_count == HISTORY_MAX)       /* full: the oldest goes */
            memmove(history, history + 1, sizeof history[0] * (size_t)--history_count);
        history[history_count++] = last_started;
    }
    last_started = index;

    /* Shuffle's round: the track has had its turn. One that played
     * already starts a new round if every track has. */
    if (track->played && playlist_unplayed(-1) < 0)
        playlist_new_round();
    playlist_set_played(index);

    track_index = index;
    track_loaded = 1;
    track_kbps = 0;
    stream_song[0] = '\0';
    playlist_dequeue(index);        /* its turn has come */
    if (length > 0)
        playlist_set_length(index, (int)length);
    playlist_reread_title(index);   /* the one a playlist file gave may be out of date */
    show_title();
    if (path_is_cd(track->path)) {
        char device[CD_DEVICE_MAX];
        int number;

        track_kbps = CD_RATE * 2 * 16 / 1000;       /* always the same on a CD */
        /* Still nameless (a playlist from an earlier run, say): ask. */
        if (strncmp(track->title, "CD Track ", 9) == 0 && cd_split_path(track->path, device, sizeof device, &number))
            cd_names_request(device, cd_names_on);
    }
    else
        track_kbps = audio_file_kbps();     /* 0 while it is being opened: see track_opened() */
    scroll_into_view(index);
    queue_dirty = 1;
    apply_auto_preset();
}

/* The track opened in the background (see load_track) is open now, so its
 * length and bitrate are known. */
static void track_opened(void)
{
    const Track *track = playlist_get(track_index);
    double length = audio_length();

    if (!track_loaded || !track)
        return;
    open_failures = 0;
    if (length > 0)
        playlist_set_length(track_index, (int)length);
    if (!path_is_cd(track->path))
        track_kbps = audio_file_kbps();
    show_title();
    queue_dirty = 1;
}

/* Something said in the title display for a moment, as a volume step is. */
static void show_notice(const char *text)
{
    notice = text;
    volume_readout = 1;
    volume_readout_until = plat_ticks_ms() + READOUT_MS;
}

/* Shift+V. Only playing sound has anything to fade. */
static void begin_fade(void)
{
    if (audio_state() != AUDIO_PLAYING) {
        audio_stop();
        return;
    }
    fading = 1;
    fade_started = plat_ticks_ms();
}

/* The fade is over or called off: the volume as it was. Called after
 * playback has stopped or paused, so the full volume is not heard. */
static void end_fade(void)
{
    if (!fading)
        return;
    fading = 0;
    audio_set_volume(volume);
}

static void fade_news(void)
{
    uint32_t elapsed = plat_ticks_ms() - fade_started;

    if (!fading)
        return;
    if (audio_state() != AUDIO_PLAYING) {
        end_fade();
    } else if (elapsed >= FADE_MS) {
        audio_stop();
        end_fade();
    } else {
        audio_set_volume(volume * (1.0f - (float)elapsed / FADE_MS));
    }
}

static int load_track(int index)
{
    const Track *track = playlist_get(index);

    if (!track)
        return 0;
    track_index = index;
    queued_index = -1;
    if (strcmp(track->path, failed_path) == 0)
        failed_path[0] = '\0';      /* a new attempt */
    /* Opened in the background: a file that takes long (a long MP3 read
     * through for its length, a CD spinning up, a damaged file) leaves the
     * player responsive. If it cannot be played after all, stream_news()
     * hears of it, as of a station that does not answer. */
    open_started = plat_ticks_ms();
    if (!audio_begin_open(track->path)) {
        end_fade();
        playlist_dequeue(index);    /* or the queue would offer it again and again, */
        playlist_set_played(index); /* and shuffle too */
        track_loaded = 0;
        show_failure(track);
        scroll_into_view(index);
        return 0;
    }
    end_fade();             /* the old track has stopped: another fades no more */
    track_started(index);
    return 1;
}

static void play_track(int index)
{
    if (load_track(index))
        audio_play();
    track_chosen = 1;       /* asked for, as opposed to arrived at (see play_next) */
}

/* Returns the track to play after the current one, or -1 at the end.
 * `by_itself`: the track has run out, as opposed to the listener asking for
 * the next one, who gets it even while one track is being repeated. */
/* `by_itself`: the track ended, rather than Next being asked for. `again`:
 * repeating one track may give the same track again. */
static int next_track(int by_itself, int again)
{
    int count = playlist_count(), queued = playlist_queue_head();

    if (queued >= 0)
        return queued;      /* tracks picked to play next come before any other order */
    if (by_itself && again && repeat == REPEAT_TRACK && playlist_get(track_index))
        return track_index;
    if (shuffle && count > 1) {
        /* Each track once, in a random order (see track_started). When all
         * have played, the list stops there by itself unless it repeats;
         * asked for, a next track starts a new round. */
        int index = playlist_unplayed(track_index);

        if (index < 0 && (repeat || !by_itself)) {
            if (track_index >= 0 && track_index < count) {
                index = playlist_random(count - 1);
                index = index >= track_index ? index + 1 : index;
            } else {
                index = playlist_random(count);
            }
        }
        return index;
    }
    if (track_index + 1 < count)
        return track_index + 1;
    return repeat && count ? 0 : -1;
}

/* Moves on to the following track, passing over files that cannot be
 * played. Returns 0 at the end of the list, or if nothing in it will play
 * (so a list of broken files cannot go round for ever). */
static int play_next_from(int by_itself, int again)
{
    int tries = playlist_count();

    while (tries-- > 0) {
        /* Only the first try may be the same track again: if that will
         * not play, the search has to leave it. */
        int next = next_track(by_itself, again);

        again = 0;
        if (next < 0)
            return 0;
        if (load_track(next)) {     /* a failure leaves track_index there, so the search goes on from it */
            audio_play();
            track_chosen = 0;
            next_by_itself = by_itself;
            return 1;
        }
    }
    return 0;
}

static int play_next(int by_itself)
{
    return play_next_from(by_itself, 1);
}

static void forget_queued(void);

/* Picks the following track and has the audio engine open it in advance
 * (in the background), so the change-over happens without a gap. That is
 * left until the current track is near its end; until then the choice
 * stays open, and a track prepared earlier (before a seek back, say) is
 * let go, since it may no longer be the one that follows. */
static void update_queue(void)
{
    int next, result;
    double length = audio_length();

    if (track_loaded && length > 0 && length - audio_position() > QUEUE_LEAD_S) {
        forget_queued();
        return;
    }
    next = track_loaded && !stop_after_current ? next_track(1, 1) : -1;
    result = audio_queue_next(next >= 0 ? playlist_get(next)->path : NULL);

    if (result < 0)
        return;     /* a hand-over just happened; retry once it is recorded */
    queue_dirty = 0;
    queued_index = result ? next : -1;
}

/* Call before track numbers shift: drops the gapless hand-over that was
 * prepared, which would otherwise point at the wrong track. It is chosen
 * again once the playlist has settled. */
static void forget_queued(void)
{
    if (queued_index < 0)
        return;
    /* If playback has moved on to it already, that is noted now, while
     * its number still holds, rather than in the next frame. */
    if (audio_queue_next(NULL) < 0) {
        if (audio_take_advanced() && playlist_get(queued_index))
            track_started(queued_index);
        audio_queue_next(NULL);
    }
    queued_index = -1;
}

/* Call when the track at `index` leaves the list: takes it out of the play
 * history and renumbers the tracks that came after it. */
static void history_forget(int index)
{
    int i, kept = 0;

    for (i = 0; i < history_count; i++)
        if (history[i] != index)
            history[kept++] = history[i] > index ? history[i] - 1 : history[i];
    history_count = kept;
    if (last_started == index)
        last_started = -1;
    else if (last_started > index)
        last_started--;
}

static void remove_track(int index)
{
    if (!playlist_get(index))
        return;
    forget_queued();
    history_forget(index);
    playlist_remove(index);
    if (index == track_index && track_loaded) {
        audio_stop();
        track_loaded = 0;
        snprintf(title, sizeof title, "AMPLITUDE");
    }
    if (index < track_index || track_index >= playlist_count())
        track_index = track_index > 0 ? track_index - 1 : 0;
    if (pl_cursor >= playlist_count())
        pl_cursor = playlist_count() - 1;
    clamp_scroll();
    queue_dirty = 1;
}

/* Removes the selected tracks, or with keep_selected the others (crop). */
static void remove_selected(int keep_selected)
{
    int i;

    for (i = playlist_count() - 1; i >= 0; i--)
        if ((!playlist_get(i)->selected) == keep_selected)
            remove_track(i);
}

static void remove_all(void)
{
    while (playlist_count())
        remove_track(playlist_count() - 1);
}

/* Removes the tracks whose files are gone. */
static void remove_missing(void)
{
    int i;

    for (i = playlist_count() - 1; i >= 0; i--) {
        const char *path = playlist_get(i)->path;
        FILE *f = path_is_url(path) || path_is_cd(path) ? NULL : plat_fopen(path, "rb");

        if (path_is_url(path) || path_is_cd(path))
            continue;       /* not a file; whether it answers is not checked here */
        if (f)
            fclose(f);
        else
            remove_track(i);
    }
}

/* Puts the selected tracks at the end of the play queue, in list order, or
 * takes out those already in it. */
static void queue_selected(void)
{
    int i;

    for (i = 0; i < playlist_count(); i++)
        if (playlist_get(i)->selected)
            playlist_queue_toggle(i);
    queue_dirty = 1;
}

/* Puts the selected tracks that are not in the play queue at its end (in
 * list order), or with `queue` 0 takes those that are out of it. */
static void queue_selected_as(int queue)
{
    int i;

    for (i = 0; i < playlist_count(); i++) {
        const Track *track = playlist_get(i);

        if (!track->selected)
            continue;
        if (queue && !track->queue)
            playlist_queue_toggle(i);
        else if (!queue && track->queue)
            playlist_dequeue(i);
    }
    queue_dirty = 1;
}

/* Sorts, reverses or shuffles the list. The track being played keeps
 * playing; only its number changes. */
static void reorder(int command)
{
    forget_queued();
    switch (command) {
    case CMD_SORT_TITLE:    track_index = playlist_sort(PLAYLIST_BY_TITLE, track_index); break;
    case CMD_SORT_FILENAME: track_index = playlist_sort(PLAYLIST_BY_FILENAME, track_index); break;
    case CMD_SORT_PATH:     track_index = playlist_sort(PLAYLIST_BY_PATH, track_index); break;
    case CMD_REVERSE:       track_index = playlist_reverse(track_index); break;
    default:                track_index = playlist_randomize(track_index); break;
    }
    /* Every track has a new number; the history does not survive that. */
    history_count = 0;
    last_started = track_loaded ? track_index : -1;
    pl_cursor = pl_anchor = track_index;
    if (track_loaded) {
        show_title();
        scroll_into_view(track_index);
    }
    queue_dirty = 1;
}

/* Moves the selected tracks `delta` rows; the track being played keeps
 * playing, and the play history keeps up. Returns how far they moved. */
static int move_selected(int delta)
{
    int keep[5 + HISTORY_MAX], i, moved;

    forget_queued();
    keep[0] = track_index;
    keep[1] = queued_index;     /* still set if a hand-over waits to be noticed */
    keep[2] = last_started;
    keep[3] = pl_cursor;
    keep[4] = pl_anchor;
    for (i = 0; i < history_count; i++)
        keep[5 + i] = history[i];
    moved = playlist_move_selected(delta, keep, 5 + history_count);
    if (!moved)
        return 0;
    track_index = keep[0];
    queued_index = keep[1];
    last_started = keep[2];
    pl_cursor = keep[3];
    pl_anchor = keep[4];
    for (i = 0; i < history_count; i++)
        history[i] = keep[5 + i];
    click_row = -1;
    if (track_loaded)
        show_title();       /* it shows the track's number */
    queue_dirty = 1;
    return moved;
}

static void set_volume(float v)
{
    volume = CLAMP(v, 0, 1);
    audio_set_volume(volume);
}

/* A step from the keyboard or the mouse wheel. There is no held slider to
 * show the new value, so it is put in the title display for a moment. */
static void step_volume(float by)
{
    set_volume(volume + by);
    notice = NULL;
    volume_readout = 1;
    volume_readout_until = plat_ticks_ms() + READOUT_MS;
}

/* Takes a 0..1 slider position; snaps to the centre when close to it. */
static void set_balance(float slider)
{
    balance = slider * 2 - 1;
    if (balance > -BALANCE_SNAP && balance < BALANCE_SNAP)
        balance = 0;
    audio_set_balance(balance);
}

static void apply_eq(void)
{
    float bands[AUDIO_EQ_BANDS];
    int i;

    for (i = 0; i < AUDIO_EQ_BANDS; i++)
        bands[i] = eq_sliders[1 + i] * AUDIO_EQ_MAX_DB;
    audio_set_eq(eq_on, eq_sliders[0] * AUDIO_EQ_MAX_DB, bands);
}

static void set_preset(int index)
{
    int i;

    if (index < 0 || index >= preset_count)
        return;
    for (i = 0; i < AUDIO_EQ_BANDS; i++)
        eq_sliders[1 + i] = (float)presets[index].gain[i] / (10.0f * AUDIO_EQ_MAX_DB);
    apply_eq();
}

/* A saved or loaded preset sets the preamp too, as in Winamp. */
static void set_eqf_preset(const EqfPreset *preset)
{
    int i;

    eq_sliders[0] = preset->preamp / AUDIO_EQ_MAX_DB;
    for (i = 0; i < AUDIO_EQ_BANDS; i++)
        eq_sliders[1 + i] = preset->gain[i] / AUDIO_EQ_MAX_DB;
    apply_eq();
}

static void current_eqf_preset(EqfPreset *preset, const char *name)
{
    int i;

    snprintf(preset->name, sizeof preset->name, "%s", name);
    preset->preamp = eq_sliders[0] * AUDIO_EQ_MAX_DB;
    for (i = 0; i < AUDIO_EQ_BANDS; i++)
        preset->gain[i] = eq_sliders[1 + i] * AUDIO_EQ_MAX_DB;
}

/* Saves the sliders as preset `index`, or as a new one at the end. */
static void save_user_preset(int index, const char *name)
{
    if (index < 0) {
        for (index = 0; index < user_preset_count && strcmp(user_presets[index].name, name) != 0; index++)
            ;
        if (index == USER_PRESET_MAX)
            return;
        if (index == user_preset_count)
            user_preset_count++;
    }
    current_eqf_preset(&user_presets[index], name);
    if (presets_path[0])
        eqf_save(presets_path, user_presets, user_preset_count);
}

static void delete_user_preset(int index)
{
    memmove(&user_presets[index], &user_presets[index + 1], (size_t)(user_preset_count - index - 1) * sizeof user_presets[0]);
    user_preset_count--;
    if (presets_path[0])
        eqf_save(presets_path, user_presets, user_preset_count);
}

/* Load EQF file: the first preset in the first file chosen. */
static void preset_from_dialog(const char *path, void *user)
{
    int *done = user;
    EqfPreset preset;

    if (!*done && eqf_load(path, &preset, 1) == 1) {
        set_eqf_preset(&preset);
        *done = 1;
    }
}

/* To EQF: one preset, named after the file. */
static void preset_to_file(void)
{
    static const char extension[] = ".eqf";
    char path[1024], name[1024], *dot;
    EqfPreset preset;

    if (!plat_save_file_dialog(path, sizeof path - sizeof extension, PLAT_SAVE_PRESET))
        return;
    if (!strchr(path_basename(path), '.'))
        strcat(path, extension);
    snprintf(name, sizeof name, "%s", path_basename(path));
    dot = strrchr(name, '.');
    if (dot)
        *dot = '\0';
    current_eqf_preset(&preset, name);
    eqf_save(path, &preset, 1);
}

/* AUTO: choose a preset to suit the genre tag of the current track. Tracks
 * without a recognisable genre leave the sliders alone. */
static void apply_auto_preset(void)
{
    const Track *track = playlist_get(track_index);
    char genre[64];

    if (!eq_auto || !track_loaded || !track)
        return;
    tags_read_genre(track->path, genre, sizeof genre);
    set_preset(preset_for_genre(genre));
}

/* --- Skins and adding files ------------------------------------------------- */

static int same_contents(const char *a, const char *b)
{
    FILE *fa = plat_fopen(a, "rb"), *fb = plat_fopen(b, "rb");
    int same = fa && fb, ca;

    while (same && (ca = getc(fa)) != EOF)
        same = ca == getc(fb);
    same = same && getc(fb) == EOF && !ferror(fa) && !ferror(fb);
    if (fa)
        fclose(fa);
    if (fb)
        fclose(fb);
    return same;
}

static int copy_file(const char *from, const char *to)
{
    char temp[4200], buffer[4096];
    FILE *in = plat_fopen(from, "rb"), *out = in ? save_begin(to, "wb", temp, sizeof temp) : NULL;
    size_t n;
    int ok = 1;

    while (out && ok && (n = fread(buffer, 1, sizeof buffer, in)) > 0)
        ok = fwrite(buffer, 1, n, out) == n;
    ok = out && save_end(out, ok && !ferror(in), temp, to);
    if (in)
        fclose(in);
    return ok;
}

/* Keeps a copy of a skin in <settings dir>/skins, as Winamp kept those it
 * was given in its Skins folder, so that it stays in the menu. `path`
 * becomes the copy's; it is left alone if there is none to be had. Another
 * skin of the same name is not overwritten: the new one gets a number. */
static void keep_skin(char *path, size_t size)
{
    char dir[sizeof config_dir + 16], target[sizeof config.skin];
    const char *name = path_basename(path), *dot = strrchr(name, '.');
    int n, stem = dot ? (int)(dot - name) : (int)strlen(name);

    if (!config_dir[0])
        return;
    snprintf(dir, sizeof dir, "%sskins", config_dir);
    plat_make_dir(dir);
    for (n = 1; n < 100; n++) {
        char number[8] = "";
        FILE *f;
        int len;

        if (n > 1)
            snprintf(number, sizeof number, " %d", n);
        len = snprintf(target, sizeof target, "%s%c%.*s%s%s", dir, config_dir[strlen(config_dir) - 1], stem, name,
                       number, dot ? dot : "");
        if (len < 0 || (size_t)len >= sizeof target)
            return;
        if (strcmp(path, target) == 0)
            return;     /* it is the copy */
        f = plat_fopen(target, "rb");
        if (f)
            fclose(f);
        if (f ? same_contents(path, target) : copy_file(path, target)) {
            snprintf(path, size, "%s", target);
            return;
        }
        if (!f)
            return;     /* cannot be written */
    }
}

/* Gives the small windows the size that goes with the skin. Jump to file
 * keeps its own, so that it lines up with the main windows. */
static void size_dialogs(void)
{
    int i, extra_h = dialog_extra_h(&skin);

    wins[WIN_ABOUT].w = about_w(&skin);
    wins[WIN_ABOUT].h = ABOUT_H + extra_h;
    wins[WIN_URL].h = URL_H + extra_h;
    wins[WIN_INFO].h = INFO_H + extra_h;
    for (i = WIN_ABOUT; i <= WIN_INFO; i++)     /* apply_scale() left room for either size */
        if (wins[i].plat)
            plat_window_resize(wins[i].plat, wins[i].w, wins[i].h);
}

/* Switches skin; NULL selects the built-in one. */
static void set_skin(const char *path)
{
    char full[sizeof config.skin] = "";

    if (path && !plat_absolute_path(path, full, sizeof full))
        snprintf(full, sizeof full, "%s", path);
    skin_free(&skin);
    skin_init_default(&skin);
    if (full[0] && !skin_load(&skin, full)) {
        fprintf(stderr, "amplitude: cannot load skin %s\n", full);
        full[0] = '\0';
    }
    if (full[0])
        keep_skin(full, sizeof full);
    snprintf(config.skin, sizeof config.skin, "%s", full);
    shape_serial++;
    pl_set_skin(&skin);     /* the playlist's title bar height goes with the skin */
    clamp_scroll();
    size_dialogs();
    clamp_jump_scroll();    /* and the rows in its list */
    redraw_all();
}

/* Changes the colour of the built-in look. The skin holds colours derived
 * from it, so it is set up again. */
static void set_color(uint32_t color)
{
    char current[sizeof config.skin];

    config.color = (int)(color & 0xFFFFFF);
    theme_set(color);
    snprintf(current, sizeof current, "%s", config.skin);
    set_skin(current[0] ? current : NULL);
}

typedef struct {
    char **items;
    int count, capacity;
} PathList;

static void collect_path(const char *path, void *user)
{
    PathList *list = user;
    char *copy = malloc(strlen(path) + 1);

    if (list->count == list->capacity) {
        int capacity = list->capacity ? list->capacity * 2 : 64;
        char **grown = realloc(list->items, sizeof *grown * capacity);

        if (!grown) {
            free(copy);
            return;
        }
        list->items = grown;
        list->capacity = capacity;
    }
    if (copy) {
        strcpy(copy, path);
        list->items[list->count++] = copy;
    }
}

static int compare_paths(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static int is_audio_file(const char *path)
{
    static const char *const extensions[] = {
        ".mp3", ".flac", ".wav", ".ogg", ".oga", ".opus", ".m4a", ".mp4", ".m4b", ".aac",
        ".mod", ".xm", ".s3m", ".it", ".aif", ".aiff", ".aifc", ".mp2", ".mpa",
    };
    int i;

    for (i = 0; i < ARRAY_LEN(extensions); i++)
        if (path_has_extension(path, extensions[i]))
            return 1;
    return 0;
}

/* Adds the audio tracks of the disc in a drive, or of a disc image (a CUE
 * sheet). Returns the playlist index of the first, or -1 if there is no
 * such disc. */
static int add_cd(const char *device)
{
    Cd *cd = cd_open(device);
    const CdToc *toc;
    int i, first = -1;

    if (!cd)
        return -1;
    toc = cd_toc(cd);
    for (i = 0; i < toc->count; i++) {
        char path[CD_DEVICE_MAX + 32];
        int index;

        if (!toc->track[i].audio)
            continue;
        cd_make_path(path, sizeof path, device, toc->track[i].number);
        index = playlist_add(path);
        if (index < 0)
            break;
        playlist_set_length(index, (int)(toc->track[i].sectors / CD_SECTORS_PER_S));
        if (first < 0)
            first = index;
    }
    cd_close(cd);
    queue_dirty = 1;
    /* The names follow when they are found. Not asked for here but from
     * the main loop (cd_names_news): if the disc is to play at once, its
     * first track is then open already, and asking waits for that. */
    if (first >= 0)
        snprintf(cd_names_wanted, sizeof cd_names_wanted, "%s", device);
    return first;
}

/* Windows shows the tracks of an audio CD as files, "D:\Track03.cda": a
 * few bytes each that say which track is meant. */
static void add_cda(const char *path)
{
    unsigned char head[24];
    char device[3] = { path[0], ':', '\0' }, track[32];
    FILE *f = plat_fopen(path, "rb");
    size_t got = f ? fread(head, 1, sizeof head, f) : 0;

    if (f)
        fclose(f);
    if (got != sizeof head || memcmp(head, "RIFF", 4) != 0 || memcmp(head + 8, "CDDA", 4) != 0 || path[1] != ':')
        return;
    cd_make_path(track, sizeof track, device, head[22] | head[23] << 8);
    playlist_add(track);
}

/* The disc in the first drive that has one: its tracks join the playlist,
 * and with `play` the first of them starts. */
static void open_cd(int play)
{
    char device[PLAT_CD_NAME];
    int first = cd_find_disc(device, sizeof device) ? add_cd(device) : -1;

    if (first < 0)
        snprintf(title, sizeof title, "NO AUDIO CD FOUND");
    else if (play)
        play_track(first);
}

/* A whole disc, the way a desktop names one when it offers to play a disc
 * just put in: fills in the drive and returns 1. Windows gives the drive
 * ("D:\"), KDE is told to give "cdda:///dev/sr0" (see the packaging), GNOME
 * gives "cdda://sr0/" or the folder it shows the disc as, whose name ends
 * in "cdda:host=sr0". With `any`, no drive was named and all are to be
 * looked at. */
static int disc_from_path(const char *path, char *device, size_t size, int *any)
{
    static const char mounted[] = "cdda:host=";
    const char *name = NULL, *found = strstr(path, mounted);
    size_t len;

    *any = 0;
    if (path_is_cd(path)) {
        int number;

        if (cd_split_path(path, device, size, &number))
            return 0;       /* one of our own: a track of a disc */
        name = path + sizeof CD_PREFIX - 1;
    } else if (found) {
        name = found + sizeof mounted - 1;
    } else if (((path[0] | 0x20) >= 'a' && (path[0] | 0x20) <= 'z') && path[1] == ':' &&
               (!path[2] || ((path[2] == '\\' || path[2] == '/' || path[2] == '"') && !path[3]))) {
        snprintf(device, size, "%c:", path[0]);
        return 1;
    } else {
        return 0;
    }
    len = strlen(name);
    while (len && name[len - 1] == '/')
        len--;
    if (!len)
        *any = 1;
    else if (name[0] == '/' || name[1] == ':')
        snprintf(device, size, "%.*s", (int)len, name);
    else
        snprintf(device, size, "/dev/%.*s", (int)len, name);
    return 1;
}

/* Adds whatever `path` is: a track, a web address, a playlist, a folder
 * (recursively, in name order, audio files only) or a skin, which is loaded
 * instead. */
static void add_path(const char *path, int depth)
{
    char full[2048], disc[CD_DEVICE_MAX];
    PathList list = { NULL, 0, 0 };
    int i;

    if (path_has_extension(path, ".wsz")) {
        set_skin(path);
        return;
    }
    if (disc_from_path(path, disc, sizeof disc, &i)) {
        /* A disc put in a drive: all its tracks. (A drive holding no audio
         * disc is a folder like any other, and goes on below.) */
        if ((!i && add_cd(disc) >= 0) || (path_is_cd(path) && cd_find_disc(disc, sizeof disc) && add_cd(disc) >= 0) ||
            path_is_cd(path))
            return;
    }
    if (path_is_url(path) || path_is_cd(path)) {    /* a station, a file on the web, a CD track: taken as it is */
        playlist_add(path);
        queue_dirty = 1;
        return;
    }
    /* Absolute paths keep the saved playlist valid from any directory. */
    if (!plat_absolute_path(path, full, sizeof full))
        snprintf(full, sizeof full, "%s", path);

    if (plat_is_dir(full)) {
        if (depth < MAX_FOLDER_DEPTH)
            plat_list_dir(full, collect_path, &list);
        qsort(list.items, (size_t)list.count, sizeof *list.items, compare_paths);
        for (i = 0; i < list.count; i++) {
            if (plat_is_dir(list.items[i]) || is_audio_file(list.items[i]))
                add_path(list.items[i], depth + 1);
            free(list.items[i]);
        }
        free(list.items);
    } else if (path_has_extension(full, ".m3u") || path_has_extension(full, ".m3u8") ||
               path_has_extension(full, ".pls")) {
        playlist_load(full, NULL);
    } else if (path_has_extension(full, ".cue")) {
        add_cd(full);       /* an image of a disc */
    } else if (path_has_extension(full, ".cda")) {
        add_cda(full);
    } else {
        playlist_add(full);
    }
    queue_dirty = 1;
}

static void add_from_dialog(const char *path, void *user)
{
    (void)user;
    add_path(path, 0);
}

/* The track in the list with this path, or -1. */
static int find_path(const char *path)
{
    int i;

    for (i = 0; i < playlist_count(); i++)
        if (strcmp(playlist_get(i)->path, path) == 0)
            return i;
    return -1;
}

/* "Enqueue" in a file manager, or --enqueue: into the play queue, as Q does,
 * and first into the list if it is not there yet. */
static void enqueue_path(const char *path)
{
    int i = find_path(path), end = i + 1;

    if (i < 0) {
        i = playlist_count();
        add_path(path, 0);
        end = playlist_count();
    }
    for (; i < end; i++)
        if (!playlist_get(i)->queue)
            playlist_queue_toggle(i);
    queue_dirty = 1;
}

/* For "Load skin...": the file dialog is the one for music, so anything
 * that is not a skin is ignored rather than added to the playlist. */
static void skin_from_dialog(const char *path, void *user)
{
    (void)user;
    if (path_has_extension(path, ".wsz") || path_has_extension(path, ".zip"))
        set_skin(path);
}

/* For "Open list": the list is emptied when the first chosen file arrives,
 * so cancelling the dialog leaves it as it was. */
static void replace_from_dialog(const char *path, void *user)
{
    int *cleared = user;

    if (!*cleared)
        remove_all();
    *cleared = 1;
    add_path(path, 0);
}

static void save_list(void)
{
    static const char extension[] = ".m3u8";     /* M3U in UTF-8, which is what is written */
    char path[1024];

    if (!plat_save_file_dialog(path, sizeof path - sizeof extension, PLAT_SAVE_PLAYLIST))
        return;
    if (!strchr(path_basename(path), '.'))      /* typed without one */
        strcat(path, extension);
    playlist_save(path);
}

static void collect_skin(const char *path, void *user)
{
    (void)user;
    if (skin_count < SKIN_MAX && (path_has_extension(path, ".wsz") || path_has_extension(path, ".zip"))) {
        skin_paths[skin_count] = malloc(strlen(path) + 1);
        if (skin_paths[skin_count])
            strcpy(skin_paths[skin_count++], path);
    }
}

/* Finds skins in <settings dir>/skins and next to the skin in use. */
static void scan_skins(void)
{
    char dir[sizeof config.skin + 16], *slash;
    int i, kept = 0;

    while (skin_count)
        free(skin_paths[--skin_count]);
    if (config_dir[0]) {
        snprintf(dir, sizeof dir, "%sskins", config_dir);
        plat_list_dir(dir, collect_skin, NULL);
    }
    snprintf(dir, sizeof dir, "%s", config.skin);
    for (slash = dir + strlen(dir); slash > dir && *slash != '/' && *slash != '\\'; slash--)
        ;
    if (slash > dir) {
        *slash = '\0';
        plat_list_dir(dir, collect_skin, NULL);
    }
    qsort(skin_paths, (size_t)skin_count, sizeof *skin_paths, compare_paths);
    for (i = 0; i < skin_count; i++) {      /* drop duplicates */
        if (kept && strcmp(skin_paths[kept - 1], skin_paths[i]) == 0)
            free(skin_paths[i]);
        else
            skin_paths[kept++] = skin_paths[i];
    }
    skin_count = kept;
}

/* --- Settings --------------------------------------------------------------- */

/* The magnification the settings and the desktop ask for. */
static int wanted_scale(void)
{
    /* Unless a size was chosen, the player is drawn at 1.2x on top of
     * whatever scaling the desktop itself asks for. */
    int percent = config.scale ? config.scale : BASE_SCALE * plat_default_scale() / 100;

    if (config.double_size)
        percent *= 2;
    return CLAMP(percent, SCALE_MIN, SCALE_MAX);
}

/* Works out the magnification from the settings and sizes the framebuffers
 * for it. Returns 0 if memory runs out. */
static int apply_scale(void)
{
    AppWindow *pl = &wins[WIN_PL];
    int i;

    scale = wanted_scale();

    for (i = 0; i < WIN_COUNT; i++) {
        free(wins[i].fb);
        /* Big enough for the window out of windowshade mode as well, and for
         * a small one with any skin's frame. */
        wins[i].fb = i == WIN_PL ? NULL : malloc(sizeof(uint32_t) * to_real(wins[i].w + DIALOG_GROWS) *
                                                 to_real(i <= WIN_EQ ? unshaded_h(i) : wins[i].h + DIALOG_GROWS));
    }
    resize_playlist(pl->w, pl_full_h);  /* allocates its own, after checking the size */
    redraw_all();
    for (i = 0; i < WIN_COUNT; i++)
        if (!wins[i].fb)
            return 0;
    return 1;
}

/* All of the player's windows, as in Winamp; menus open above them anyway. */
/* Plays on another sound device; "" is the system's default. */
static void set_output_device(const char *name)
{
    snprintf(config.output_device, sizeof config.output_device, "%s", name);
    audio_set_device(name);
}

static void set_always_on_top(int on)
{
    int i;

    config.always_on_top = on;
    for (i = 0; i < WIN_COUNT; i++)
        plat_window_set_above(wins[i].plat, on);
}

static void set_scale(int percent);

/* Winamp's double size: twice whatever size is chosen, and back. */
static void toggle_double_size(void)
{
    config.double_size = !config.double_size;
    set_scale(config.scale);
}

static int create_windows(void)
{
    static const char *const titles[WIN_COUNT] = {
        "Amplitude", "Amplitude Equalizer", "Amplitude Playlist", "Jump to file", "About Amplitude", "Open location", "File info" };
    int i;

    for (i = 0; i < WIN_COUNT; i++) {
        wins[i].plat = plat_window_create(titles[i], wins[i].w, wins[i].h, scale,
                                          i == WIN_MAIN ? NULL : wins[WIN_MAIN].plat);
        if (!wins[i].plat)
            return 0;
        plat_window_set_above(wins[i].plat, config.always_on_top);
        wins[i].visible = 0;
        wins[i].exposed = 0;
    }
    plat_instance_claim(wins[WIN_MAIN].plat);
    window_title[0] = '\0';         /* a new window has the plain name */
    shape_serial++;                 /* and no shape yet */
    plat_window_set_pos(wins[WIN_MAIN].plat, wins[WIN_MAIN].x, wins[WIN_MAIN].y);
    wins[WIN_MAIN].visible = wins[WIN_MAIN].placed = 1;
    plat_window_show(wins[WIN_MAIN].plat, 1);
    return 1;
}

/* Changes the size of the whole player while it runs; 0 means automatic. */
static void set_scale(int percent)
{
    int was_visible[WIN_COUNT], rel_x[WIN_COUNT], rel_y[WIN_COUNT], i;

    /* Remember the layout in unscaled units, rebuild every window at the
     * new size, then put the layout back. */
    sync_layout();
    for (i = 0; i < WIN_COUNT; i++) {
        was_visible[i] = wins[i].visible;
        rel_x[i] = to_logical(wins[i].rel_x);
        rel_y[i] = to_logical(wins[i].rel_y);
    }
    for (i = WIN_COUNT - 1; i >= 0; i--) {
        plat_window_destroy(wins[i].plat);
        wins[i].plat = NULL;
        wins[i].visible = 0;
    }
    pressed = UI_NONE;

    config.scale = percent;
    if (!apply_scale() || !create_windows()) {
        running = 0;
        return;
    }
    for (i = WIN_MAIN + 1; i < WIN_COUNT; i++) {
        wins[i].rel_x = to_real(rel_x[i]);
        wins[i].rel_y = to_real(rel_y[i]);
        if (was_visible[i])
            set_window_visible(i, 1);
    }
    plat_window_focus(wins[WIN_MAIN].plat);
    /* At the new size the stack may be taller than the screen: then the
     * playlist goes beside the main window, as it would on first opening. */
    if (wins[WIN_PL].visible) {
        AppWindow *pl = &wins[WIN_PL];
        int x = pl->x, y = pl->y;

        dock_beside_if_too_tall(pl);
        if (pl->x != x || pl->y != y) {
            plat_window_set_pos(pl->plat, pl->x, pl->y);
            lift_stack();
        }
    }
}

/* Returns 0 if memory runs out. */
static int apply_config(void)
{
    int i;

    volume = (float)config.volume / 100.0f;
    balance = (float)config.balance / 100.0f;
    shuffle = config.shuffle;
    cd_names_on = config.cd_names;
    repeat = config.repeat;
    eq_on = config.eq_on;
    eq_auto = config.eq_auto;
    for (i = 0; i < EQ_SLIDERS; i++)
        eq_sliders[i] = (float)config.eq[i] / 1000.0f;
    vis_mode = config.vis_mode;
    time_remaining = config.time_remaining;
    theme_set((uint32_t)config.color);
    wins[WIN_PL].w = config.pl_w;
    pl_full_h = config.pl_h;
    wins[WIN_PL].shaded = config.pl_shade;
    wins[WIN_PL].h = config.pl_shade ? UI_SHADE_H : config.pl_h;
    wins[WIN_MAIN].shaded = config.main_shade;
    wins[WIN_MAIN].h = config.main_shade ? UI_SHADE_H : UI_H;
    wins[WIN_EQ].shaded = config.eq_shade;
    wins[WIN_EQ].h = config.eq_shade ? UI_SHADE_H : EQ_H;
    return apply_scale();
}

/* Moves a w*h rectangle (real pixels) the least distance needed to lie
 * inside the monitor it is on, or nearest to. */
static void keep_on_screen(int *x, int *y, int w, int h)
{
    int sx, sy, sw, sh;

    plat_screen_rect(*x, *y, &sx, &sy, &sw, &sh);
    if (*x > sx + sw - w)
        *x = sx + sw - w;
    if (*y > sy + sh - h)
        *y = sy + sh - h;
    if (*x < sx)
        *x = sx;
    if (*y < sy)
        *y = sy;
}

/* Puts the windows where they were last time, keeping the main window on screen. */
static void restore_layout(void)
{
    AppWindow *main_win = &wins[WIN_MAIN];

    if (!config.has_layout) {
        /* The very first start: near the corner of a monitor. Where monitors
         * of different heights stand side by side, the corner of the whole
         * desktop may be on none of them. */
        int sx, sy, sw, sh;

        plat_screen_rect(main_win->x, main_win->y, &sx, &sy, &sw, &sh);
        main_win->x += sx;
        main_win->y += sy;
        return;
    }
    main_win->x = config.main_x;
    main_win->y = config.main_y;
    keep_on_screen(&main_win->x, &main_win->y, to_real(main_win->w), to_real(main_win->h));

    /* An offset of 0,0 means the window was never shown, so it has no place yet. */
    wins[WIN_EQ].rel_x = to_real(config.eq_x);
    wins[WIN_EQ].rel_y = to_real(config.eq_y);
    wins[WIN_EQ].placed = config.eq_x || config.eq_y;
    wins[WIN_PL].rel_x = to_real(config.pl_x);
    wins[WIN_PL].rel_y = to_real(config.pl_y);
    wins[WIN_PL].placed = config.pl_x || config.pl_y;
}

static void collect_config(void)
{
    int i;

    config.volume = (int)(volume * 100.0f + 0.5f);
    config.balance = (int)(balance * 100.0f + (balance < 0 ? -0.5f : 0.5f));
    config.shuffle = shuffle;
    config.cd_names = cd_names_on;
    config.repeat = repeat;
    config.eq_on = eq_on;
    config.eq_auto = eq_auto;
    for (i = 0; i < EQ_SLIDERS; i++)
        config.eq[i] = (int)(eq_sliders[i] * 1000.0f + (eq_sliders[i] < 0 ? -0.5f : 0.5f));
    config.track = track_index;
    config.vis_mode = vis_mode;
    if (plat_dialog_dir()[0])       /* (a folder that is only away for now is kept) */
        snprintf(config.dialog_dir, sizeof config.dialog_dir, "%s", plat_dialog_dir());
    config.time_remaining = time_remaining;
    config.pl_w = wins[WIN_PL].w;
    config.pl_h = pl_full_h;
    config.main_shade = wins[WIN_MAIN].shaded;
    config.eq_shade = wins[WIN_EQ].shaded;
    config.pl_shade = wins[WIN_PL].shaded;

    sync_layout();
    config.has_layout = 1;
    config.main_x = wins[WIN_MAIN].x;
    config.main_y = wins[WIN_MAIN].y;
    config.eq_visible = wins[WIN_EQ].visible;
    config.eq_x = to_logical(wins[WIN_EQ].rel_x);
    config.eq_y = to_logical(wins[WIN_EQ].rel_y);
    config.pl_visible = wins[WIN_PL].visible;
    config.pl_x = to_logical(wins[WIN_PL].rel_x);
    config.pl_y = to_logical(wins[WIN_PL].rel_y);
}

/* --- Text boxes --------------------------------------------------------------- */

static void field_clear(TextField *f)
{
    f->text[0] = '\0';
    f->cursor = f->anchor = 0;
    f->ticks = plat_ticks_ms();
}

/* Moves the cursor; with `extend` what it passes over is selected. */
static void field_move(TextField *f, size_t to, int extend)
{
    f->cursor = to;
    if (!extend)
        f->anchor = to;
}

/* Puts text in place of the selection, or at the cursor if there is none:
 * as many whole characters of it as fit. */
static void field_insert(TextField *f, const char *text)
{
    size_t from = f->cursor < f->anchor ? f->cursor : f->anchor, to = f->cursor + f->anchor - from;
    size_t n = strlen(text), rest = strlen(f->text + to) + 1;
    size_t room = f->size - from - rest;

    if (n > room)
        for (n = room; n && ((unsigned char)text[n] & 0xC0) == 0x80; n--)
            ;
    memmove(f->text + from + n, f->text + to, rest);
    memcpy(f->text + from, text, n);
    field_move(f, from + n, 0);
}

static void field_copy(const TextField *f)
{
    char copied[sizeof url_text];

    if (f->cursor == f->anchor)
        return;
    snprintf(copied, sizeof copied, "%.*s", abs((int)f->cursor - (int)f->anchor),
             f->text + (f->cursor < f->anchor ? f->cursor : f->anchor));
    plat_clipboard_set(copied);
}

static int is_word(char ch)
{
    return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch & 0x80);
}

/* A press of the mouse in the text: puts the cursor there, or with Shift
 * extends the selection to there. (Dragging on selects; see track_mouse.) A
 * double click selects the word, for which it returns 1. */
static int field_click(TextField *f, const PlatEvent *ev)
{
    static const TextField *last_field;
    static uint32_t last_ticks;
    static size_t last_at;
    size_t at = field_at(&skin, scale, f, ev->x);
    int twice = f == last_field && at == last_at && plat_ticks_ms() - last_ticks < DOUBLE_CLICK_MS;

    f->ticks = last_ticks = plat_ticks_ms();
    last_field = f;
    last_at = at;
    field_move(f, at, ev->mods & PMOD_SHIFT);
    if (!twice)
        return 0;
    while (f->anchor && is_word(f->text[f->anchor - 1]))
        f->anchor--;
    while (is_word(f->text[f->cursor]))
        f->cursor++;
    return 1;
}

/* Where the character before or after the cursor begins or ends, however
 * many bytes it takes. */
static size_t field_step(const TextField *f, int forward)
{
    size_t at = f->cursor;

    if (forward ? !f->text[at] : !at)
        return at;
    do
        at += forward ? 1 : -1;
    while (((unsigned char)f->text[at] & 0xC0) == 0x80);
    return at;
}

/* Where the next word begins, or the one before the cursor. */
static size_t field_word(const TextField *f, int forward)
{
    size_t at = f->cursor;

    if (forward) {
        while (is_word(f->text[at]))
            at++;
        while (f->text[at] && !is_word(f->text[at]))
            at++;
    } else {
        while (at && !is_word(f->text[at - 1]))
            at--;
        while (at && is_word(f->text[at - 1]))
            at--;
    }
    return at;
}

/* Typing and the editing keys. */
static void field_input(TextField *f, const PlatEvent *ev)
{
    int selected = f->cursor != f->anchor, shift = ev->mods & PMOD_SHIFT;

    f->ticks = plat_ticks_ms();
    if (ev->type == PEV_TEXT) {
        field_insert(f, ev->text);
        return;
    }
    switch (ev->key) {
    case PK_LEFT:
    case PK_RIGHT:
        if (ev->mods & PMOD_CTRL)
            field_move(f, field_word(f, ev->key == PK_RIGHT), shift);
        else if (selected && !shift)    /* to that end of the selection */
            field_move(f, (f->cursor < f->anchor) == (ev->key == PK_LEFT) ? f->cursor : f->anchor, 0);
        else
            field_move(f, field_step(f, ev->key == PK_RIGHT), shift);
        break;
    case PK_HOME:
        field_move(f, 0, shift);
        break;
    case PK_END:
        field_move(f, strlen(f->text), shift);
        break;
    case PK_BACKSPACE:
    case PK_DELETE:
        if (!selected)
            field_move(f, field_step(f, ev->key == PK_DELETE), 1);
        field_insert(f, "");
        break;
    }
    /* (Ctrl+Alt is how Windows reports AltGr, which types characters.) */
    if (!(ev->mods & PMOD_CTRL) || (ev->mods & PMOD_ALT))
        return;
    switch (ev->key) {
    case 'A':
        f->anchor = 0;
        f->cursor = strlen(f->text);
        break;
    case 'C':
    case 'X':
        field_copy(f);
        if (ev->key == 'X')
            field_insert(f, "");
        break;
    case 'V': {     /* leaving out line breaks and the like */
        char pasted[sizeof url_text];
        size_t i, kept = 0;

        if (!plat_clipboard_text(pasted, sizeof pasted))
            break;
        for (i = 0; pasted[i]; i++)
            if ((unsigned char)pasted[i] >= ' ')
                pasted[kept++] = pasted[i];
        pasted[kept] = '\0';
        field_insert(f, pasted);
        break;
    }
    }
}

/* --- Jump to file ----------------------------------------------------------- */

/* Form of a character used for searching: accents removed, then lower
 * case, for the scripts our fonts cover. */
static unsigned long fold_case(unsigned long cp)
{
    cp = gfx_unaccent(cp);
    if ((cp >= 'A' && cp <= 'Z') || (cp >= 0x391 && cp <= 0x3A9) || (cp >= 0x410 && cp <= 0x42F))
        return cp + 0x20;
    if (cp >= 0x400 && cp <= 0x40F)
        return cp + 0x50;
    return cp;
}

/* Decodes UTF-8 into search-folded code points. Returns how many. */
static int fold_text(const char *text, unsigned long *out, int max)
{
    const unsigned char *p = (const unsigned char *)text;
    int n = 0;

    while (*p && n < max) {
        int extra = *p >= 0xF0 ? 3 : *p >= 0xE0 ? 2 : *p >= 0xC0 ? 1 : 0;
        unsigned long cp = extra == 3 ? *p & 0x07 : extra == 2 ? *p & 0x0F : extra ? *p & 0x1F : *p;

        for (p++; extra && (*p & 0xC0) == 0x80; extra--, p++)
            cp = cp << 6 | (*p & 0x3F);
        out[n++] = fold_case(cp);
    }
    return n;
}

/* Does the title contain every word of the query, ignoring case and accents? */
static int jump_matches_title(const unsigned long *query, int query_len, const char *text)
{
    unsigned long folded[TITLE_MAX];
    int title_len = fold_text(text, folded, TITLE_MAX), start = 0, i, j;

    while (start < query_len) {
        int end = start, found = 0;

        while (end < query_len && query[end] != ' ')
            end++;
        for (i = 0; end > start && i + (end - start) <= title_len && !found; i++) {
            for (j = 0; j < end - start && folded[i + j] == query[start + j]; j++)
                ;
            found = j == end - start;
        }
        if (end > start && !found)
            return 0;
        start = end + 1;
    }
    return 1;
}

static void jump_scroll_to_selection(void)
{
    if (jump_selected < jump_scroll)
        jump_scroll = jump_selected;
    else if (jump_selected >= jump_scroll + jump_visible_rows(&skin))
        jump_scroll = jump_selected - jump_visible_rows(&skin) + 1;
    clamp_jump_scroll();
}

/* Rebuilds the list of matches for the current query. */
static void jump_update(void)
{
    unsigned long query[QUERY_MAX];
    int query_len = fold_text(jump_query, query, QUERY_MAX), count = playlist_count(), i;
    int *grown = realloc(jump_matches, sizeof *grown * (count ? count : 1));

    jump_selected = jump_scroll = jump_count = 0;
    jump_order = playlist_order_revision();
    if (!grown)
        return;
    jump_matches = grown;
    for (i = 0; i < count; i++)
        if (jump_matches_title(query, query_len, playlist_get(i)->title))
            jump_matches[jump_count++] = i;
}

/* Once a frame while the window is open: when tracks were added, removed,
 * moved or renamed, the matches are found again (the numbers in them would
 * point at other tracks), and the highlight stays on the same track. */
static void jump_follow_playlist(void)
{
    int i, was_selected = jump_selected, was_scroll = jump_scroll;

    if (jump_order == playlist_order_revision()) {
        jump_chosen = jump_selected >= 0 && jump_selected < jump_count ? playlist_get(jump_matches[jump_selected])->path : NULL;
        return;
    }
    jump_update();
    for (i = 0; i < jump_count; i++)
        if (jump_chosen && playlist_get(jump_matches[i])->path == jump_chosen)
            jump_selected = i;
    /* Where the highlight stayed in its place (titles from tags arriving,
     * say, every frame while a list is read), the list stays where it was
     * scrolled to; otherwise it follows the highlight. */
    if (jump_selected == was_selected) {
        jump_scroll = was_scroll;
        clamp_jump_scroll();
    } else {
        jump_scroll_to_selection();
    }
}

static void open_jump(void)
{
    int i;

    field_clear(&jump_field);
    jump_update();
    /* Start on the track that is playing. */
    for (i = 0; i < jump_count; i++)
        if (jump_matches[i] == track_index)
            jump_selected = i;
    jump_scroll_to_selection();
    open_dialog(WIN_JUMP, JUMP_OFFSET);
}

static void jump_play_selected(void)
{
    jump_follow_playlist();
    if (jump_selected >= 0 && jump_selected < jump_count)
        play_track(jump_matches[jump_selected]);
    set_window_visible(WIN_JUMP, 0);
}

/* Puts the highlighted match in the play queue (or takes it back out) and
 * leaves the window open, so that several can be queued in a row. */
static void jump_enqueue_selected(void)
{
    jump_follow_playlist();
    if (jump_selected >= 0 && jump_selected < jump_count) {
        playlist_queue_toggle(jump_matches[jump_selected]);
        queue_dirty = 1;
    }
}

/* --- Open location ------------------------------------------------------------ */

/* The same window asks for the name of a preset to save. */
static void open_url_window(int preset)
{
    field_clear(&url_field);
    url_field.size = preset ? EQF_NAME_MAX : sizeof url_text;
    prompt_preset = preset;
    if (wins[WIN_URL].visible)
        wins[WIN_URL].redraw = 1;
    open_dialog(WIN_URL, URL_OFFSET);
}

/* Adds the typed address and plays it, or saves the preset. */
static void url_accept(void)
{
    char *start = url_text, *end = url_text + strlen(url_text);
    int before = playlist_count();

    while (*start == ' ')
        start++;
    while (end > start && end[-1] == ' ')
        *--end = '\0';
    set_window_visible(WIN_URL, 0);
    if (!*start)
        return;
    if (prompt_preset) {
        save_user_preset(-1, start);
        return;
    }
    if (!path_is_url(start) && !strstr(start, "://")) {     /* "radio.example/live" */
        char full[sizeof url_text + 8];

        snprintf(full, sizeof full, "http://%s", start);
        add_path(full, 0);
    } else {
        add_path(start, 0);
    }
    if (playlist_count() > before)
        play_track(before);
}

/* Keyboard input while the Open location window is open. */
static void url_input(const PlatEvent *ev)
{
    if (ev->type == PEV_KEY_DOWN && ev->key == PK_ESCAPE)
        set_window_visible(WIN_URL, 0);
    else if (ev->type == PEV_KEY_DOWN && ev->key == PK_ENTER)
        url_accept();
    else
        field_input(&url_field, ev);
}

/* Keyboard input while the jump window is open. */
static void jump_input(const PlatEvent *ev)
{
    char before[QUERY_MAX];
    int skip = ev->type == PEV_TEXT && jump_skip_text;

    jump_skip_text = 0;
    if (skip)
        return;
    switch (ev->type == PEV_KEY_DOWN ? ev->key : 0) {
    case PK_ESCAPE:
        set_window_visible(WIN_JUMP, 0);
        break;
    case PK_ENTER:
        /* Enter plays it now; Shift+Enter queues it to play next. */
        if (ev->mods & PMOD_SHIFT)
            jump_enqueue_selected();
        else
            jump_play_selected();
        break;
    case 'Q':
        if (ev->mods & PMOD_CTRL)       /* a plain Q is a letter of the search */
            jump_enqueue_selected();
        break;
    case PK_UP:
    case PK_DOWN:
    case PK_PAGE_UP:
    case PK_PAGE_DOWN:
    case PK_HOME:
    case PK_END:
        switch (ev->key) {
        case PK_UP:        jump_selected--; break;
        case PK_DOWN:      jump_selected++; break;
        case PK_PAGE_UP:   jump_selected -= jump_visible_rows(&skin) - 1; break;
        case PK_PAGE_DOWN: jump_selected += jump_visible_rows(&skin) - 1; break;
        case PK_HOME:      jump_selected = 0; break;
        default:           jump_selected = jump_count - 1; break;
        }
        jump_selected = jump_selected >= jump_count ? jump_count - 1 : jump_selected;
        jump_selected = jump_selected < 0 ? 0 : jump_selected;
        jump_scroll_to_selection();
        break;
    default:
        memcpy(before, jump_query, sizeof before);
        field_input(&jump_field, ev);
        if (strcmp(before, jump_query) != 0)
            jump_update();
        break;
    }
}

/* --- Popup menu ------------------------------------------------------------- */

static void close_menu(void)
{
    if (menu_win)
        plat_window_destroy(menu_win);
    free(menu_fb);
    menu_win = NULL;
    menu_fb = NULL;
    menu_hover = -1;
}

static void menu_add(const char *label, int id, int checked)
{
    if (menu_count == MENU_MAX)
        return;
    if (label) {
        snprintf(menu_labels[menu_count], sizeof menu_labels[0], "%s", label);
        menu_items[menu_count].label = menu_labels[menu_count];
    } else {
        menu_items[menu_count].label = NULL;
    }
    menu_items[menu_count].id = id;
    menu_items[menu_count].checked = checked;
    menu_items[menu_count].swatch = 0;
    menu_count++;
}

/* Opens the main menu, the size list or one page of the skin list at
 * menu_sx/menu_sy. */
static void open_menu(int which)
{
    int i, x = menu_sx, y = menu_sy;

    close_menu();
    menu_count = 0;
    if (which == MENU_COLORS) {
        menu_add("< Back", CMD_BACK, 0);
        menu_add(NULL, 0, 0);
        for (i = 0; i < theme_preset_count; i++) {
            menu_add(theme_presets[i].name, CMD_COLOR_FIRST + i, (uint32_t)config.color == theme_presets[i].color);
            menu_items[menu_count - 1].swatch = theme_presets[i].color + 1;
        }
    } else if (which == MENU_TRACK) {
        /* For the selected tracks (a right click selects the one under it
         * unless it already is). The queue items offer what applies. */
        int can_queue = 0, can_dequeue = 0;

        for (i = 0; i < playlist_count(); i++) {
            const Track *track = playlist_get(i);

            if (track->selected) {
                can_queue |= !track->queue;
                can_dequeue |= track->queue != 0;
            }
        }
        menu_add("Play (Enter)", CMD_PLAY_TRACK, 0);
        if (can_queue)
            menu_add("Add to queue (Q)", CMD_QUEUE_TRACKS, 0);
        if (can_dequeue)
            menu_add("Remove from queue (Q)", CMD_DEQUEUE_TRACKS, 0);
        menu_add("File info... (Alt+3)", CMD_FILE_INFO, 0);
        /* A CD track or a station has no folder to show. */
        if (playlist_get(menu_track) && !path_is_cd(playlist_get(menu_track)->path) &&
            !path_is_url(playlist_get(menu_track)->path))
            menu_add("Open containing folder", CMD_SHOW_FOLDER, 0);
        menu_add(NULL, 0, 0);
        menu_add("Remove from list (Del)", CMD_REMOVE_SELECTED, 0);
    } else if (which == MENU_ADD) {
        menu_add("Add files... (L)", CMD_ADD_FILES, 0);
        menu_add("Add folder... (Shift+L)", CMD_ADD_FOLDER, 0);
        menu_add("Add location... (Ctrl+L)", CMD_OPEN_URL, 0);
        menu_add("Add audio CD", CMD_ADD_CD, 0);
    } else if (which == MENU_REMOVE) {
        menu_add("Remove selected (Del)", CMD_REMOVE_SELECTED, 0);
        menu_add("Crop to selected (Ctrl+Del)", CMD_CROP, 0);
        menu_add("Remove missing files", CMD_REMOVE_MISSING, 0);
        menu_add(NULL, 0, 0);
        menu_add("Remove all", CMD_REMOVE_ALL, 0);
    } else if (which == MENU_SELECT) {
        menu_add("Select all (Ctrl+A)", CMD_SELECT_ALL, 0);
        menu_add("Select none", CMD_SELECT_NONE, 0);
        menu_add("Invert selection (Ctrl+I)", CMD_SELECT_INVERT, 0);
    } else if (which == MENU_MISC) {
        menu_add("Sort by title (Ctrl+Shift+1)", CMD_SORT_TITLE, 0);
        menu_add("Sort by file name (Ctrl+Shift+2)", CMD_SORT_FILENAME, 0);
        menu_add("Sort by folder and file (Ctrl+Shift+3)", CMD_SORT_PATH, 0);
        menu_add(NULL, 0, 0);
        menu_add("Reverse list (Ctrl+R)", CMD_REVERSE, 0);
        menu_add("Randomize list (Ctrl+Shift+R)", CMD_RANDOMIZE, 0);
        menu_add(NULL, 0, 0);
        menu_add("Queue selected to play next (Q)", CMD_QUEUE_SELECTED, 0);
        menu_add("Clear queue", CMD_QUEUE_CLEAR, 0);
        menu_add(NULL, 0, 0);
        menu_add("Look up CD names online", CMD_CD_NAMES, cd_names_on);
    } else if (which == MENU_LIST) {
        menu_add("New list (Ctrl+N)", CMD_LIST_NEW, 0);
        menu_add("Open list... (Ctrl+O)", CMD_LIST_OPEN, 0);
        menu_add("Save list... (Ctrl+S)", CMD_LIST_SAVE, 0);
    } else if (which == MENU_PRESETS || which == MENU_PRESETS_SAVE || which == MENU_PRESETS_DELETE) {
        int first = which == MENU_PRESETS ? CMD_USER_LOAD_FIRST :
                    which == MENU_PRESETS_SAVE ? CMD_USER_SAVE_FIRST : CMD_USER_DELETE_FIRST;

        if (which == MENU_PRESETS) {    /* a click on a preset loads it */
            menu_add("Save...", CMD_PRESETS_SAVE, 0);
            if (user_preset_count)
                menu_add("Delete...", CMD_PRESETS_DELETE, 0);
            menu_add("Load EQF file...", CMD_PRESET_FROM_EQF, 0);
        } else {
            menu_add("< Back", CMD_PRESETS_BACK, 0);
        }
        menu_add(NULL, 0, 0);
        if (which == MENU_PRESETS) {
            for (i = 0; i < preset_count; i++)
                menu_add(presets[i].name, CMD_PRESET_FIRST + i, 0);
            if (user_preset_count)
                menu_add(NULL, 0, 0);
        } else if (which == MENU_PRESETS_SAVE) {
            menu_add("New preset...", CMD_PRESET_NEW, 0);
        }
        /* The user's own, a page at a time; saving over one replaces it. */
        for (i = user_preset_page * USER_PRESET_PAGE;
             i < user_preset_count && i < (user_preset_page + 1) * USER_PRESET_PAGE; i++)
            menu_add(user_presets[i].name, first + i, 0);
        if (user_preset_count > (user_preset_page + 1) * USER_PRESET_PAGE)
            menu_add("More...", CMD_PRESETS_MORE, 0);
        if (which == MENU_PRESETS_SAVE) {
            menu_add(NULL, 0, 0);
            menu_add("To EQF file...", CMD_PRESET_TO_EQF, 0);
        }
    } else if (which == MENU_DEVICES) {
        menu_add("< Back", CMD_BACK, 0);
        menu_add(NULL, 0, 0);
        menu_add("System default", CMD_DEVICE_DEFAULT, !config.output_device[0]);
        device_count = audio_list_devices(device_names, DEVICES_MAX);
        if (device_count)
            menu_add(NULL, 0, 0);
        for (i = 0; i < device_count; i++) {
            char label[sizeof menu_labels[0]];

            text_to_utf8(label, sizeof label, (const unsigned char *)device_names[i], strlen(device_names[i]), TEXT_UTF8);
            menu_add(label, CMD_DEVICE_FIRST + i, strcmp(device_names[i], config.output_device) == 0);
        }
    } else if (which == MENU_REPLAYGAIN) {
        menu_add("< Back", CMD_BACK, 0);
        menu_add(NULL, 0, 0);
        menu_add("Off", CMD_REPLAYGAIN_FIRST + REPLAYGAIN_OFF, config.replaygain == REPLAYGAIN_OFF);
        menu_add("Track gain", CMD_REPLAYGAIN_FIRST + REPLAYGAIN_TRACK, config.replaygain == REPLAYGAIN_TRACK);
        menu_add("Album gain", CMD_REPLAYGAIN_FIRST + REPLAYGAIN_ALBUM, config.replaygain == REPLAYGAIN_ALBUM);
    } else if (which == MENU_SIZES) {
        menu_add("< Back", CMD_BACK, 0);
        menu_add(NULL, 0, 0);
        menu_add("Automatic", CMD_SIZE_AUTO, !config.scale);
        for (i = 0; i < SIZE_COUNT; i++) {
            char label[16];

            snprintf(label, sizeof label, "%d%%", size_choices[i]);
            menu_add(label, CMD_SIZE_FIRST + i, config.scale == size_choices[i]);
        }
    } else if (which == MENU_VIS) {
        menu_add("Spectrum analyzer", CMD_VIS_FIRST + VIS_SPECTRUM, vis_mode == VIS_SPECTRUM);
        menu_add("Oscilloscope", CMD_VIS_FIRST + VIS_SCOPE, vis_mode == VIS_SCOPE);
        menu_add("Off", CMD_VIS_FIRST + VIS_OFF, vis_mode == VIS_OFF);
    } else if (which == MENU_MAIN) {
        menu_add("Open files... (L)", UI_OPEN, 0);
        menu_add("Open folder... (Shift+L)", CMD_OPEN_FOLDER, 0);
        menu_add("Open location... (Ctrl+L)", CMD_OPEN_URL, 0);
        menu_add("Play audio CD", CMD_PLAY_CD, 0);
        menu_add("Jump to file... (Ctrl+J)", CMD_JUMP, 0);
        menu_add(NULL, 0, 0);
        menu_add("Equalizer (G)", CMD_EQ, wins[WIN_EQ].visible);
        menu_add("Playlist (E)", CMD_PL, wins[WIN_PL].visible);
        menu_add("Always on top (Ctrl+A)", CMD_ALWAYS_ON_TOP, config.always_on_top);
        menu_add("Double size (Ctrl+D)", CMD_DOUBLE_SIZE, config.double_size);
        menu_add(NULL, 0, 0);
        menu_add("Shuffle (S)", CMD_SHUFFLE, shuffle);
        menu_add(repeat == REPEAT_TRACK ? "Repeat one track (R)" : "Repeat (R)", CMD_REPEAT, repeat);
        menu_add("Stop after current (Ctrl+V)", CMD_STOP_AFTER, stop_after_current);
        menu_add("Stop with fade-out (Shift+V)", CMD_FADE_STOP, 0);
        menu_add("ReplayGain...", CMD_REPLAYGAIN, 0);
        menu_add("Output device...", CMD_DEVICES, 0);
        menu_add(NULL, 0, 0);
        menu_add("Skins...", CMD_SKINS, 0);
        menu_add("Size...", CMD_SIZES, 0);
        menu_add("Color...", CMD_COLORS, 0);
        menu_add(NULL, 0, 0);
        menu_add("About...", CMD_ABOUT, 0);
        menu_add("Exit", CMD_EXIT, 0);
    } else {
        menu_add("< Back", CMD_BACK, 0);
        menu_add(NULL, 0, 0);
        menu_add("Load skin...", CMD_SKIN_LOAD, 0);
        menu_add(NULL, 0, 0);
        menu_add("Default skin", CMD_SKIN_BUILTIN, !config.skin[0]);
        for (i = skin_page * SKIN_PAGE; i < skin_count && i < (skin_page + 1) * SKIN_PAGE; i++) {
            /* "dir/Some Skin.wsz" -> "Some Skin", as UTF-8 that fits the label */
            char name[1024], label[sizeof menu_labels[0]], *dot;

            snprintf(name, sizeof name, "%s", path_basename(skin_paths[i]));
            dot = strrchr(name, '.');
            if (dot)
                *dot = '\0';
            text_to_utf8(label, sizeof label, (const unsigned char *)name, strlen(name), TEXT_UTF8);
            menu_add(label, CMD_SKIN_FIRST + i, strcmp(skin_paths[i], config.skin) == 0);
        }
        if (skin_count > (skin_page + 1) * SKIN_PAGE) {
            menu_add(NULL, 0, 0);
            menu_add("More...", CMD_SKIN_MORE, 0);
        }
    }

    menu_measure(menu_items, menu_count, scale, &menu_w, &menu_h);
    menu_fb = malloc(sizeof(uint32_t) * to_real(menu_w) * to_real(menu_h));
    if (!menu_fb)
        return;
    if (which >= MENU_ADD)
        y -= to_real(menu_h);       /* pops up above the button */
    keep_on_screen(&x, &y, to_real(menu_w), to_real(menu_h));
    menu_win = plat_popup_create(menu_w, menu_h, scale, x, y, wins[WIN_MAIN].plat);
    menu_redraw = 1;
    if (!menu_win)
        close_menu();
}

/* --- Input ------------------------------------------------------------------ */

static void info_add(const char *label, int lines, const char *format, ...)
{
    InfoModel *m = &info_model;
    va_list args;

    if (m->count == INFO_FIELDS)
        return;
    m->label[m->count] = label;
    m->lines[m->count] = lines;
    va_start(args, format);
    vsnprintf(m->value[m->count], sizeof m->value[0], format, args);
    va_end(args);
    m->count++;
}

/* --- File info's look into a file --------------------------------------------
 * Done by a thread of its own: an MP3 whose length is not known yet is read
 * through for it, a CD may have to spin up, a damaged file can take long. */
typedef struct {
    char path[4096];
    int known, rate, channels;
    double length;
    int64_t audio_bytes;
    int done;           /* set last, by the thread */
} Probe;

static Probe *probe_running;        /* the thread's, until it is done; NULL if none */
static Probe probe_result;          /* the last one finished */
static char probe_next[4096];       /* asked for while another was running */
static char info_path[4096];        /* what the file info window shows */

static void probe_thread(void *arg)
{
    Probe *p = arg;

    p->known = audio_probe(p->path, &p->rate, &p->channels, &p->length);
    p->audio_bytes = path_is_cd(p->path) ? 0 : tags_audio_bytes(p->path);
    __atomic_store_n(&p->done, 1, __ATOMIC_RELEASE);
}

static void probe_start(const char *path)
{
    Probe *p = calloc(1, sizeof *p);

    if (!p)
        return;
    snprintf(p->path, sizeof p->path, "%s", path);
    if (plat_thread_start(probe_thread, p)) {
        probe_running = p;
        return;
    }
    probe_thread(p);        /* no thread to be had: here and now */
    probe_result = *p;
    free(p);
}

static void build_info(int index);

/* Once a frame: a look that has finished is shown, if the window still
 * shows that file, and one asked for meanwhile is begun. */
static void probe_news(void)
{
    char path[sizeof probe_next];
    int i;

    if (!probe_running || !__atomic_load_n(&probe_running->done, __ATOMIC_ACQUIRE))
        return;
    probe_result = *probe_running;
    free(probe_running);
    probe_running = NULL;
    if (probe_next[0]) {
        memcpy(path, probe_next, sizeof path);
        probe_next[0] = '\0';
        if (strcmp(path, probe_result.path) != 0)
            probe_start(path);
    }
    if (!wins[WIN_INFO].visible || strcmp(info_path, probe_result.path) != 0)
        return;
    for (i = 0; i < playlist_count(); i++)
        if (strcmp(playlist_get(i)->path, info_path) == 0) {
            build_info(i);
            wins[WIN_INFO].redraw = 1;
            return;
        }
}

/* Fills the file info window's model for a track. What the audio engine
 * knows of the track being played is taken from it; any other file is
 * looked into in the background (see probe_thread), with "..." for what is
 * not known until that is done. */
static void build_info(int index)
{
    const Track *track = playlist_get(index);
    int rate = 0, channels = 0, known = 0, looking = 0, kbps = 0, is_cd, is_url;
    double length;
    int64_t size;
    static TagInfo tag;
    ReplayGain gain;
    int tagged = 0;

    if (!track)
        return;
    snprintf(info_path, sizeof info_path, "%s", track->path);
    is_cd = path_is_cd(track->path);
    is_url = path_is_url(track->path);
    length = track->length > 0 ? track->length : 0;
    if (index == track_index && track_loaded && !audio_opening()) {
        known = 1;
        rate = audio_sample_rate();
        channels = audio_channels();
        if (!is_url)
            length = audio_length();
        kbps = is_url ? audio_stream_bitrate() : track_kbps;
    } else if (!is_url && probe_result.done && strcmp(probe_result.path, track->path) == 0) {
        known = probe_result.known;
        rate = probe_result.rate;
        channels = probe_result.channels;
        if (known && probe_result.length > 0) {
            length = probe_result.length;
            if (track->length < 0)
                playlist_set_length(index, (int)length);
        }
        if (known && length > 0 && probe_result.audio_bytes > 0)
            kbps = (int)((double)probe_result.audio_bytes * 8.0 / length / 1000.0 + 0.5);
    } else if (!is_url) {
        looking = 1;
        if (!probe_running)
            probe_start(track->path);
        else if (strcmp(probe_running->path, track->path) != 0)
            snprintf(probe_next, sizeof probe_next, "%s", track->path);
        if (!probe_running && probe_result.done && strcmp(probe_result.path, track->path) == 0) {
            build_info(index);      /* done there and then, without a thread */
            return;
        }
    }
    size = is_cd || is_url ? -1 : file_size(track->path);
    if (!kbps && is_cd)
        kbps = CD_RATE * 2 * 16 / 1000;

    memset(&info_model, 0, sizeof info_model);
    /* What the tags say, then what the file is. (Read here and now, as the
     * genre always was: it is the start and end of the file, no more.) */
    if (!is_cd && !is_url)
        tagged = tags_read_info(track->path, &tag);
    info_add("Title", 2, "%s", tagged && tag.title[0] ? tag.title : track->title);
    if (tagged) {
        char *slash = strchr(tag.track, '/');

        if (tag.artist[0])
            info_add("Artist", 1, "%s", tag.artist);
        if (tag.album[0])
            info_add("Album", 1, "%s", tag.album);
        if (tag.year[0])
            info_add("Year", 1, "%s", tag.year);
        if (slash && slash[1])
            info_add("Track", 1, "%.*s of %s", (int)(slash - tag.track), tag.track, slash + 1);
        else if (tag.track[0])
            info_add("Track", 1, "%.*s", (int)(slash ? slash - tag.track : (long)strlen(tag.track)), tag.track);
        if (tag.genre[0])
            info_add("Genre", 1, "%s", tag.genre);
        if (tag.comment[0])
            info_add("Comment", 2, "%s", tag.comment);
    }
    info_model.separator_after = info_model.count - 1;
    info_add(is_url ? "Address" : "Path", 3, "%s", track->path);
    info_model.keep_end[info_model.count - 1] = 1;     /* the end of a path names the file */
    if (is_url && index == track_index && track_loaded && audio_stream_name()[0])
        info_add("Station", 1, "%s", audio_stream_name());
    info_add("Format", 1, "%s", codec_format_name(track->path));
    if (looking && length <= 0) {
        info_add("Length", 1, "...");
    } else if (length > 0) {
        long s = (long)length;     /* whole seconds, as the playlist and the clock show */

        if (s >= 3600)
            info_add("Length", 1, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
        else
            info_add("Length", 1, "%ld:%02ld", s / 60, s % 60);
    } else {
        info_add("Length", 1, is_url ? "Endless (a stream)" : "Unknown");
    }
    if (kbps)
        info_add("Bitrate", 1, is_cd || is_url ? "%d kbit/s" : "%d kbit/s (average)", kbps);
    else
        info_add("Bitrate", 1, looking ? "..." : "Unknown");
    if (known && rate)
        info_add("Sample rate", 1, "%d Hz", rate);
    else
        info_add("Sample rate", 1, looking ? "..." : "Unknown");
    if (known && channels)
        info_add("Channels", 1, channels == 1 ? "Mono" : channels == 2 ? "Stereo" : "%d", channels);
    else
        info_add("Channels", 1, looking ? "..." : "Unknown");
    if (size >= 1024 * 1024)
        info_add("File size", 1, "%.1f MB (%.0f bytes)", (double)size / (1024.0 * 1024.0), (double)size);
    else if (size >= 0)
        info_add("File size", 1, "%.1f KB (%.0f bytes)", (double)size / 1024.0, (double)size);
    if (!is_cd && !is_url && tags_read_replaygain(track->path, &gain)) {
        if (gain.has_track && gain.has_album)
            info_add("ReplayGain", 1, "track %+.2f dB, album %+.2f dB", gain.track_gain, gain.album_gain);
        else if (gain.has_track)
            info_add("ReplayGain", 1, "track %+.2f dB", gain.track_gain);
        else
            info_add("ReplayGain", 1, "album %+.2f dB", gain.album_gain);
    }
    if (failed_why[0] && strcmp(track->path, failed_path) == 0)
        info_add("Problem", 2, "%s", failed_why);
    if (!looking && !known && !is_url)
        info_add("Note", 2, "The file could not be opened for reading.");
}

/* Opens the file info window on a track. */
static void show_info(int index)
{
    if (!playlist_get(index))
        return;
    build_info(index);
    open_dialog(WIN_INFO, INFO_OFFSET);
    wins[WIN_INFO].redraw = 1;
}

static void do_action(int element)
{
    char path[1024];
    int next, before = playlist_count(), cleared = 0;

    switch (element) {
    case UI_PREV:
        /* In list order, the track above. With shuffle on there is no such
         * order, so it goes back to what was actually played before. */
        if (shuffle && history_count) {
            /* A track played earlier may have vanished from the disk since;
             * such a one is passed over, as when moving forward. */
            going_back = 1;
            while (history_count && !load_track(history[--history_count]))
                ;
            if (track_loaded)
                audio_play();
            going_back = 0;
            track_chosen = 1;       /* if it will not play after all, it says so and stays */
        } else {
            /* From the first track, round to the last if the list repeats
             * (in either repeat mode: Previous moves through the list). */
            int count = playlist_count();

            play_track(track_index > 0 ? track_index - 1 : repeat && count ? count - 1 : 0);
        }
        break;
    case UI_NEXT:
        if (queued_index >= 0 && queued_index != track_index)   /* not the track being repeated */
            play_track(queued_index);
        else
            play_next(0);
        break;
    case UI_MENU:
        /* The same menu as a right click, opening under the cog. */
        sync_position(&wins[WIN_MAIN]);
        menu_sx = wins[WIN_MAIN].x + to_real(UI_MENU_X);
        menu_sy = wins[WIN_MAIN].y + to_real(UI_MENU_Y);
        open_menu(MENU_MAIN);
        break;
    case UI_TIME:
        time_remaining = !time_remaining;
        break;
    case UI_CLUTTER_O:
    case UI_CLUTTER_V:
        /* A menu, opening beside the letter as Winamp's did. */
        sync_position(&wins[WIN_MAIN]);
        menu_sx = wins[WIN_MAIN].x + to_real(UI_CLUTTER_X + 8);
        menu_sy = wins[WIN_MAIN].y + to_real(element == UI_CLUTTER_O ? UI_CLUTTER_O_Y : UI_CLUTTER_V_Y);
        open_menu(element == UI_CLUTTER_O ? MENU_MAIN : MENU_VIS);
        break;
    case UI_CLUTTER_A:
        set_always_on_top(!config.always_on_top);
        break;
    case UI_CLUTTER_I:
        if (playlist_get(track_index))
            show_info(track_index);
        break;
    case UI_CLUTTER_D:
        toggle_double_size();
        break;
    case UI_SHUFFLE:
        shuffle = !shuffle;
        if (shuffle) {          /* a new round, from the track playing */
            playlist_new_round();
            if (track_loaded)
                playlist_set_played(track_index);
        }
        queue_dirty = 1;
        break;
    case UI_REPEAT:
        repeat = (repeat + 1) % 3;      /* off, the list, the track */
        queue_dirty = 1;
        break;
    case UI_PLAY:
        end_fade();
        if (audio_state() == AUDIO_PAUSED) {
            audio_pause();
        } else if (track_loaded && !audio_is_stream()) {
            audio_play();       /* a stopped station is connected afresh, below */
            /* Shuffle's round is over: a new one, from this track, as when
             * it is picked in the list (see track_started). */
            if (playlist_unplayed(-1) < 0) {
                playlist_new_round();
                playlist_set_played(track_index);
                queue_dirty = 1;
            }
        } else {
            play_track(track_index);
        }
        break;
    case UI_PAUSE:
        audio_pause();
        end_fade();
        break;
    case UI_STOP:
        audio_stop();
        end_fade();
        stop_after_current = 0;     /* stopped already */
        break;
    case UI_PL_ADD:
    case UI_PL_REMOVE:
    case UI_PL_SELECT:
    case UI_PL_MISC:
    case UI_PL_LISTOPTS:
        /* Each of the playlist's buttons opens a menu just above itself. */
        sync_position(&wins[WIN_PL]);
        menu_sx = wins[WIN_PL].x +
                  to_real(element == UI_PL_LISTOPTS ? pl_list_button_x() : PL_BUTTON_X(element - UI_PL_ADD));
        menu_sy = wins[WIN_PL].y + to_real(wins[WIN_PL].h - PL_BUTTONS_FROM_BOTTOM);
        open_menu(element == UI_PL_LISTOPTS ? MENU_LIST : MENU_ADD + (element - UI_PL_ADD));
        break;
    case UI_PL_PREV:
    case UI_PL_PLAY:
    case UI_PL_PAUSE:
    case UI_PL_STOP:
    case UI_PL_NEXT:
        do_action(UI_PREV + (element - UI_PL_PREV));    /* same order as the main window's */
        break;
    case UI_PL_OPEN:
        do_action(UI_OPEN);
        break;
    case UI_OPEN:
    case CMD_ADD_FILES:
        plat_open_files_dialog(add_from_dialog, NULL, PLAT_OPEN_MUSIC);
        if (element == UI_OPEN && playlist_count() > before)
            play_track(before);
        break;
    case CMD_OPEN_FOLDER:
    case CMD_ADD_FOLDER:
        if (plat_open_folder_dialog(path, sizeof path))
            add_path(path, 0);
        if (element == CMD_OPEN_FOLDER && playlist_count() > before)
            play_track(before);
        break;
    case CMD_REMOVE_SELECTED:
        remove_selected(0);
        break;
    case CMD_CROP:
        remove_selected(1);
        break;
    case CMD_REMOVE_ALL:
    case CMD_LIST_NEW:
        remove_all();
        break;
    case CMD_REMOVE_MISSING:
        remove_missing();
        break;
    case CMD_SELECT_ALL:
        playlist_select_all();
        break;
    case CMD_SELECT_NONE:
        playlist_select_range(-1, -1);
        break;
    case CMD_SELECT_INVERT:
        playlist_invert_selection();
        break;
    case CMD_SORT_TITLE:
    case CMD_SORT_FILENAME:
    case CMD_SORT_PATH:
    case CMD_REVERSE:
    case CMD_RANDOMIZE:
        reorder(element);
        break;
    case CMD_QUEUE_SELECTED:
        queue_selected();
        break;
    case CMD_PLAY_TRACK:
        if (playlist_get(menu_track))
            play_track(menu_track);
        break;
    case CMD_QUEUE_TRACKS:
    case CMD_DEQUEUE_TRACKS:
        queue_selected_as(element == CMD_QUEUE_TRACKS);
        break;
    case CMD_FILE_INFO:
        if (playlist_get(menu_track))
            show_info(menu_track);
        break;
    case CMD_SHOW_FOLDER:
        if (playlist_get(menu_track))
            plat_show_in_folder(playlist_get(menu_track)->path);
        break;
    case UI_INFO_CLOSE:
        set_window_visible(WIN_INFO, 0);
        break;
    case CMD_QUEUE_CLEAR:
        playlist_queue_clear();
        queue_dirty = 1;
        break;
    case CMD_LIST_OPEN:
        plat_open_files_dialog(replace_from_dialog, &cleared, PLAT_OPEN_MUSIC);
        break;
    case CMD_LIST_SAVE:
        save_list();
        break;
    case UI_EQ_TOGGLE:
    case CMD_EQ:
        set_window_visible(WIN_EQ, !wins[WIN_EQ].visible);
        break;
    case UI_PL_TOGGLE:
    case CMD_PL:
        set_window_visible(WIN_PL, !wins[WIN_PL].visible);
        break;
    case UI_EQ_CLOSE:
        set_window_visible(WIN_EQ, 0);
        break;
    case UI_PL_CLOSE:
        set_window_visible(WIN_PL, 0);
        break;
    case UI_JUMP_CLOSE:
    case UI_JUMP_DISMISS:
        set_window_visible(WIN_JUMP, 0);
        break;
    case UI_PL_JUMP:
    case CMD_JUMP:
        open_jump();
        jump_skip_text = 0;     /* opened by the mouse: no key press to swallow */
        break;
    case UI_JUMP_PLAY:
        jump_play_selected();
        break;
    case CMD_OPEN_URL:
        open_url_window(0);
        break;
    case CMD_CD_NAMES:
        cd_names_on = !cd_names_on;
        break;
    case CMD_PLAY_CD:
    case CMD_ADD_CD:
        open_cd(element == CMD_PLAY_CD);
        break;
    case UI_URL_OPEN:
        url_accept();
        break;
    case UI_URL_CLOSE:
    case UI_URL_CANCEL:
        set_window_visible(WIN_URL, 0);
        break;
    case UI_JUMP_ENQUEUE:
        jump_enqueue_selected();
        break;
    case UI_LOGO:
    case CMD_ABOUT:
        open_dialog(WIN_ABOUT, ABOUT_OFFSET);
        break;
    case UI_ABOUT_CLOSE:
        set_window_visible(WIN_ABOUT, 0);
        break;
    case UI_ABOUT_LINK:
        plat_open_url(ABOUT_URL);
        break;
    case UI_EQ_ON:
        eq_on = !eq_on;
        apply_eq();
        break;
    case UI_EQ_AUTO:
        eq_auto = !eq_auto;
        apply_auto_preset();
        break;
    case UI_EQ_PRESETS:
        /* The list drops down from the button. */
        sync_position(&wins[WIN_EQ]);
        menu_sx = wins[WIN_EQ].x + to_real(EQ_PRESETS_X);
        menu_sy = wins[WIN_EQ].y + to_real(EQ_PRESETS_Y);
        menu_command(CMD_PRESETS_BACK);
        break;
    case UI_EQ_ZERO:        /* resets the preamp as well */
        memset(eq_sliders, 0, sizeof eq_sliders);
        apply_eq();
        break;
    case UI_EQ_MAX:
    case UI_EQ_MIN:
        for (next = 1; next < EQ_SLIDERS; next++)
            eq_sliders[next] = element == UI_EQ_MAX ? 1.0f : -1.0f;
        apply_eq();
        break;
    case UI_VIS:
        vis_mode = (vis_mode + 1) % VIS_MODES;
        break;
    case UI_MINIMIZE:
        plat_window_minimize(wins[WIN_MAIN].plat);
        break;
    case UI_SHADE:
        set_shade(WIN_MAIN, !wins[WIN_MAIN].shaded);
        break;
    case UI_EQ_SHADE:
        set_shade(WIN_EQ, !wins[WIN_EQ].shaded);
        break;
    case UI_PL_SHADE:
        set_shade(WIN_PL, !wins[WIN_PL].shaded);
        break;
    case UI_CLOSE:
    case CMD_EXIT:
        running = 0;
        break;
    }
}

static void toggle_stop_after(void)
{
    stop_after_current = !stop_after_current;
    show_notice(stop_after_current ? "Stop after current: on" : "Stop after current: off");
    queue_dirty = 1;        /* the next track is no longer to be made ready, or is again */
}

/* Number pad 1 and 3: ten tracks back or on, in list order, as in Winamp. */
static void jump_tracks(int by)
{
    int count = playlist_count();

    if (count)
        play_track(CLAMP((track_index < 0 ? 0 : track_index) + by, 0, count - 1));
}

static void menu_command(int id)
{
    switch (id) {
    case CMD_SHUFFLE:
        do_action(UI_SHUFFLE);
        break;
    case CMD_REPEAT:
        do_action(UI_REPEAT);
        break;
    case CMD_SKINS:
        scan_skins();
        skin_page = 0;
        open_menu(MENU_SKINS);
        break;
    case CMD_SKIN_MORE:
        skin_page++;
        open_menu(MENU_SKINS);
        break;
    case CMD_SIZES:
        open_menu(MENU_SIZES);
        break;
    case CMD_COLORS:
        open_menu(MENU_COLORS);
        break;
    case CMD_SIZE_AUTO:
        set_scale(0);
        break;
    case CMD_BACK:
        open_menu(MENU_MAIN);
        break;
    case CMD_ALWAYS_ON_TOP:
        set_always_on_top(!config.always_on_top);
        break;
    case CMD_DOUBLE_SIZE:
        toggle_double_size();
        break;
    case CMD_STOP_AFTER:
        toggle_stop_after();
        break;
    case CMD_FADE_STOP:
        begin_fade();
        break;
    case CMD_REPLAYGAIN:
        open_menu(MENU_REPLAYGAIN);
        break;
    case CMD_DEVICES:
        open_menu(MENU_DEVICES);
        break;
    case CMD_DEVICE_DEFAULT:
        set_output_device("");
        break;
    case CMD_PRESETS_BACK:
    case CMD_PRESETS_SAVE:
    case CMD_PRESETS_DELETE:
        preset_menu = id == CMD_PRESETS_BACK ? MENU_PRESETS : id == CMD_PRESETS_SAVE ? MENU_PRESETS_SAVE : MENU_PRESETS_DELETE;
        user_preset_page = 0;
        open_menu(preset_menu);
        break;
    case CMD_PRESETS_MORE:
        user_preset_page++;
        open_menu(preset_menu);
        break;
    case CMD_PRESET_NEW:
        open_url_window(1);
        break;
    case CMD_PRESET_FROM_EQF: {
        int done = 0;

        plat_open_files_dialog(preset_from_dialog, &done, PLAT_OPEN_PRESET);
        break;
    }
    case CMD_PRESET_TO_EQF:
        preset_to_file();
        break;
    case CMD_SKIN_BUILTIN:
        set_skin(NULL);
        break;
    case CMD_SKIN_LOAD:
        plat_open_files_dialog(skin_from_dialog, NULL, PLAT_OPEN_SKIN);
        break;
    default:
        if (id >= CMD_SKIN_FIRST && id - CMD_SKIN_FIRST < skin_count)
            set_skin(skin_paths[id - CMD_SKIN_FIRST]);
        else if (id >= CMD_COLOR_FIRST && id - CMD_COLOR_FIRST < theme_preset_count)
            set_color(theme_presets[id - CMD_COLOR_FIRST].color);
        else if (id >= CMD_PRESET_FIRST && id - CMD_PRESET_FIRST < preset_count)
            set_preset(id - CMD_PRESET_FIRST);
        else if (id >= CMD_USER_LOAD_FIRST && id - CMD_USER_LOAD_FIRST < user_preset_count)
            set_eqf_preset(&user_presets[id - CMD_USER_LOAD_FIRST]);
        else if (id >= CMD_USER_SAVE_FIRST && id - CMD_USER_SAVE_FIRST < user_preset_count)
            save_user_preset(id - CMD_USER_SAVE_FIRST, user_presets[id - CMD_USER_SAVE_FIRST].name);
        else if (id >= CMD_USER_DELETE_FIRST && id - CMD_USER_DELETE_FIRST < user_preset_count)
            delete_user_preset(id - CMD_USER_DELETE_FIRST);
        else if (id >= CMD_VIS_FIRST && id - CMD_VIS_FIRST < VIS_MODES)
            vis_mode = id - CMD_VIS_FIRST;
        else if (id >= CMD_SIZE_FIRST && id - CMD_SIZE_FIRST < SIZE_COUNT)
            set_scale(size_choices[id - CMD_SIZE_FIRST]);
        else if (id >= CMD_DEVICE_FIRST && id - CMD_DEVICE_FIRST < device_count)
            set_output_device(device_names[id - CMD_DEVICE_FIRST]);
        else if (id >= CMD_REPLAYGAIN_FIRST && id <= CMD_REPLAYGAIN_FIRST + REPLAYGAIN_ALBUM) {
            config.replaygain = id - CMD_REPLAYGAIN_FIRST;
            audio_set_replaygain(config.replaygain);
        } else
            do_action(id);
        break;
    }
}

/* A media key, or the same request from the desktop's media controls. */
static void media_key(int key)
{
    int playing = audio_state() == AUDIO_PLAYING;

    switch (key) {
    case PK_MEDIA_PLAY:
        if (!playing)
            do_action(UI_PLAY);
        break;
    case PK_MEDIA_PAUSE:
        if (playing)
            do_action(UI_PAUSE);
        break;
    case PK_MEDIA_PLAY_PAUSE:
        do_action(playing ? UI_PAUSE : UI_PLAY);    /* UI_PLAY also resumes from pause */
        break;
    case PK_MEDIA_STOP: do_action(UI_STOP); break;
    case PK_MEDIA_NEXT: do_action(UI_NEXT); break;
    case PK_MEDIA_PREV: do_action(UI_PREV); break;
    case PK_MEDIA_SHUFFLE_ON:
    case PK_MEDIA_SHUFFLE_OFF:
        if (shuffle != (key == PK_MEDIA_SHUFFLE_ON))
            do_action(UI_SHUFFLE);
        break;
    case PK_MEDIA_REPEAT_OFF:
    case PK_MEDIA_REPEAT_LIST:
    case PK_MEDIA_REPEAT_TRACK:
        repeat = key - PK_MEDIA_REPEAT_OFF;
        queue_dirty = 1;
        break;
    }
}

/* Keyboard: moves the playlist cursor and selects just that track. */
static void select_track(int index)
{
    int count = playlist_count();

    if (!count)
        return;
    pl_cursor = pl_anchor = CLAMP(index, 0, count - 1);
    playlist_select_range(pl_cursor, pl_cursor);
    scroll_into_view(pl_cursor);
}

static void handle_key(int win, int key, int mods)
{
    if (win == WIN_PL) {
        switch (key) {
        case PK_UP:
        case PK_DOWN:
            if (mods & PMOD_ALT) {      /* moves the selected tracks */
                if (move_selected(key == PK_UP ? -1 : 1))
                    scroll_into_view(pl_cursor);
            } else {
                select_track(pl_cursor + (key == PK_UP ? -1 : 1));
            }
            return;
        case PK_HOME:      select_track(0); return;
        case PK_END:       select_track(playlist_count() - 1); return;
        case PK_PAGE_UP:
        case PK_PAGE_DOWN: {
            /* A window's worth, less one row that stays in sight. */
            int page = pl_visible_rows() > 1 ? pl_visible_rows() - 1 : 1;

            select_track(pl_cursor + (key == PK_PAGE_UP ? -page : page));
            return;
        }
        case PK_ENTER:  play_track(pl_cursor); return;
        case PK_DELETE:
            if (mods & PMOD_CTRL)
                menu_command(CMD_CROP);
            else
                remove_selected(0);
            return;
        case PK_INSERT: menu_command(CMD_ADD_FOLDER); return;
        case 'Q':       queue_selected(); return;
        /* Winamp's playlist keys: L and Shift+L add files and a folder
         * (Ctrl+L, a location, is the same everywhere); Ctrl with N, O, S,
         * I, R; Ctrl+Shift with R and the sorts' numbers. */
        case 'L':
            if (!(mods & PMOD_CTRL)) {
                menu_command(mods & PMOD_SHIFT ? CMD_ADD_FOLDER : CMD_ADD_FILES);
                return;
            }
            break;
        case 'N': case 'O': case 'S': case 'I': case 'R':
            if (mods & PMOD_CTRL) {
                menu_command(key == 'N' ? CMD_LIST_NEW : key == 'O' ? CMD_LIST_OPEN : key == 'S' ? CMD_LIST_SAVE :
                             key == 'I' ? CMD_SELECT_INVERT : mods & PMOD_SHIFT ? CMD_RANDOMIZE : CMD_REVERSE);
                return;
            }
            break;
        case '1': case '2': case '3':
            if ((mods & PMOD_CTRL) && (mods & PMOD_SHIFT)) {
                menu_command(key == '1' ? CMD_SORT_TITLE : key == '2' ? CMD_SORT_FILENAME : CMD_SORT_PATH);
                return;
            }
            break;
        case 'A':
            if (mods & PMOD_CTRL) {
                playlist_select_all();
                return;
            }
            break;
        }
    }
    switch (key) {
    case 'Z': do_action(UI_PREV); break;
    case 'X': do_action(UI_PLAY); break;
    case 'C': do_action(UI_PAUSE); break;
    case ' ': media_key(PK_MEDIA_PLAY_PAUSE); break;
    case 'V':                           /* Winamp's: Ctrl, stop after this track; Shift, fade out */
        if (mods & PMOD_CTRL)
            toggle_stop_after();
        else if (mods & PMOD_SHIFT)
            begin_fade();
        else
            do_action(UI_STOP);
        break;
    case 'B': do_action(UI_NEXT); break;
    case 'L': do_action(mods & PMOD_CTRL ? CMD_OPEN_URL : mods & PMOD_SHIFT ? CMD_OPEN_FOLDER : UI_OPEN); break;
    case 'S': do_action(UI_SHUFFLE); break;
    case 'R': do_action(UI_REPEAT); break;
    case 'G': do_action(UI_EQ_TOGGLE); break;
    case 'W':                           /* the window the key went to */
        if ((mods & PMOD_CTRL) && win <= WIN_PL)
            set_shade(win, !wins[win].shaded);
        break;
    case 'A':                           /* in the playlist, Ctrl+A selects all */
        if (mods & PMOD_CTRL)
            set_always_on_top(!config.always_on_top);
        break;
    case 'E': do_action(UI_PL_TOGGLE); break;
    case 'T':                           /* Winamp's: elapsed or remaining time */
        if (mods & PMOD_CTRL)
            do_action(UI_TIME);
        break;
    case 'D':
        if (mods & PMOD_CTRL)
            toggle_double_size();
        break;
    case '3':                           /* Alt+3: file info, of the highlighted track in the playlist */
        if (mods & PMOD_ALT) {
            int index = win == WIN_PL && playlist_get(pl_cursor) ? pl_cursor : track_index;

            if (playlist_get(index))
                show_info(index);
        }
        break;
    case 'J':                           /* with or without Ctrl */
        open_jump();
        jump_skip_text = !(mods & PMOD_CTRL);
        break;
    case PK_LEFT:  audio_seek(audio_position() - SEEK_STEP); break;
    case PK_RIGHT: audio_seek(audio_position() + SEEK_STEP); break;
    case PK_UP:    step_volume(VOLUME_STEP); break;
    case PK_DOWN:  step_volume(-VOLUME_STEP); break;
    /* The number pad, as in Winamp. */
    case PK_NUM0:     do_action(UI_OPEN); break;
    case PK_NUM0 + 1: jump_tracks(-10); break;
    case PK_NUM0 + 2: step_volume(-VOLUME_STEP); break;
    case PK_NUM0 + 3: jump_tracks(10); break;
    case PK_NUM0 + 4: do_action(UI_PREV); break;
    case PK_NUM0 + 5: do_action(UI_PLAY); break;
    case PK_NUM0 + 6: do_action(UI_NEXT); break;
    case PK_NUM0 + 7: audio_seek(audio_position() - SEEK_STEP); break;
    case PK_NUM0 + 8: step_volume(VOLUME_STEP); break;
    case PK_NUM0 + 9: audio_seek(audio_position() + SEEK_STEP); break;
    }
}

static int hit_test(int win, int x, int y, int *slider)
{
    switch (win) {
    case WIN_EQ: return eq_hit(wins[WIN_EQ].shaded, x, y, slider);
    case WIN_PL: return pl_hit(&skin, wins[WIN_PL].shaded, x, y);
    case WIN_JUMP: return jump_hit(&skin, jump_count, x, y);
    case WIN_ABOUT: return about_hit(&skin, x, y);
    case WIN_URL: return url_hit(&skin, x, y);
    case WIN_INFO: return info_hit(&skin, x, y);
    default:     return ui_hit(&skin, wins[WIN_MAIN].shaded, x, y);
    }
}

/* Rounds a pixel distance to a whole number of steps. */
static int round_to_step(int distance, int step)
{
    return (distance >= 0 ? distance + step / 2 : distance - step / 2) / step * step;
}

/* Moves the dragged tracks so that the one held is at `row`, and keeps it
 * in view. */
static void drag_tracks_to(int row)
{
    int target = CLAMP(row, 0, playlist_count() - 1);
    int moved = target != pl_drag_row ? move_selected(target - pl_drag_row) : 0;

    if (moved) {
        pl_drag_row += moved;
        pl_select_on_release = -1;
        scroll_into_view(target);
    }
}

/* Called every frame: while dragged tracks are held past the top or bottom
 * of the list, it scrolls on, a row a frame and a row more for each row's
 * height further out, as file managers do. */
static void drag_scroll(void)
{
    int row = pl_row_at(pl_drag_y);     /* -1 just above the list, and so on */

    if (pressed == UI_PL_LIST && pl_drag_row >= 0 && (row < 0 || row >= pl_visible_rows()))
        drag_tracks_to(pl_scroll + row);
}

/* Applies the held slider or drag to the current mouse position. */
static void track_mouse(const PlatEvent *ev)
{
    switch (pressed) {
    case UI_TITLEBAR:
    case UI_EQ_TITLEBAR:
    case UI_PL_TITLEBAR:
    case UI_JUMP_TITLEBAR:
    case UI_ABOUT_TITLEBAR:
    case UI_URL_TITLEBAR:
    case UI_INFO_TITLEBAR:
        update_drag(ev);
        break;
    case UI_URL_TEXT:
        url_field.cursor = field_at(&skin, scale, &url_field, ev->x);
        break;
    case UI_JUMP_TEXT:
        jump_field.cursor = field_at(&skin, scale, &jump_field, ev->x);
        break;
    case UI_VOLUME:
        set_volume(ui_slider_value(UI_VOLUME, ev->x));
        break;
    case UI_BALANCE:
        set_balance(ui_slider_value(UI_BALANCE, ev->x));
        break;
    case UI_EQ_VOLUME:
        set_volume(eq_shade_value(UI_EQ_VOLUME, ev->x));
        break;
    case UI_EQ_BALANCE:
        set_balance(eq_shade_value(UI_EQ_BALANCE, ev->x));
        break;
    case UI_SEEK:
    case UI_SHADE_SEEK:
        seek_drag = ui_slider_value(pressed, ev->x);
        break;
    case UI_EQ_SLIDER:
        eq_sliders[pressed_slider] = eq_slider_value(ev->y);
        apply_eq();
        break;
    case UI_PL_SCROLL:
        pl_scroll = pl_scroll_at(ev->y, playlist_count());
        break;
    case UI_JUMP_SCROLL:
        jump_scroll = jump_scroll_at(&skin, ev->y, jump_count);
        break;
    case UI_PL_LIST:
        /* Dragging tracks: they follow the pointer a row at a time. */
        pl_drag_y = ev->y;
        if (pl_drag_row >= 0)
            drag_tracks_to(pl_scroll + pl_row_at(ev->y));
        break;
    case UI_PL_RESIZE:
        resize_playlist(resize_start_w + round_to_step(to_logical(ev->sx - drag_sx), PL_STEP_W),
                        resize_start_h + (wins[WIN_PL].shaded ? 0 :     /* shaded: the width only */
                                          round_to_step(to_logical(ev->sy - drag_sy), PL_STEP_H)));
        break;
    }
}

/* Click: select one track. Ctrl+click: toggle it. Shift+click: select the
 * range from the last plain click. Double click: play. */
static void click_playlist_row(int row, int mods)
{
    const Track *track = playlist_get(row);
    uint32_t now = plat_ticks_ms();

    if (!track) {
        playlist_select_range(-1, -1);
        return;
    }
    pl_cursor = row;
    if (mods & PMOD_CTRL) {
        playlist_select(row, !track->selected);
        pl_anchor = row;
    } else if ((mods & PMOD_SHIFT) && pl_anchor >= 0) {
        playlist_select_range(pl_anchor, row);
    } else {
        playlist_select_range(row, row);
        pl_anchor = row;
        if (row == click_row && now - click_ticks < DOUBLE_CLICK_MS) {
            play_track(row);
            click_row = -1;
            return;
        }
    }
    click_row = row;
    click_ticks = now;
}

static void handle_event(const PlatEvent *ev)
{
    int win = window_index(ev->win), slider = 0, before;

    if (ev->type == PEV_FOCUS_OUT) {
        close_menu();       /* a click elsewhere may never be reported; see the platform layers */
        return;
    }
    if (ev->type == PEV_SCALE) {
        /* Only an automatic size follows the desktop, and only a real
         * change is worth rebuilding the windows for. */
        if (!config.scale && wanted_scale() != scale)
            set_scale(0);
        return;
    }
    if (ev->type == PEV_ACTIVATE) {
        if (win >= 0)
            wins[win].focused = ev->flags;
        if (win > WIN_PL)
            wins[win].redraw = 1;   /* the others' models say so */
        return;
    }
    if (menu_win) {
        if (ev->win == menu_win) {
            int item = menu_item_at(menu_items, menu_count, menu_w, ev->x, ev->y);

            if (ev->type == PEV_EXPOSE) {
                menu_redraw = 1;    /* the screen lost what the menu showed */
            } else if (ev->type == PEV_MOUSE_MOVE) {
                menu_hover = item;
            } else if (ev->type == PEV_MOUSE_DOWN) {
                int id = item >= 0 ? menu_items[item].id : 0;

                close_menu();
                if (id)
                    menu_command(id);
            }
            return;
        }
        if (ev->type == PEV_MOUSE_DOWN || ev->type == PEV_KEY_DOWN) {
            close_menu();
            if (ev->type == PEV_KEY_DOWN)
                return;
        }
    }
    if (win < 0)
        return;
    /* Media keys act whatever window or program has the keyboard. */
    if (ev->type == PEV_KEY_DOWN && ev->key >= PK_MEDIA_PLAY && ev->key <= PK_MEDIA_REPEAT_TRACK) {
        media_key(ev->key);
        return;
    }
    /* While the jump window is open it gets everything typed, whichever of
     * our windows has the keyboard. */
    if (wins[WIN_URL].visible && (ev->type == PEV_KEY_DOWN || ev->type == PEV_TEXT)) {
        url_input(ev);
        return;
    }
    if (wins[WIN_JUMP].visible && (ev->type == PEV_KEY_DOWN || ev->type == PEV_TEXT)) {
        jump_input(ev);
        return;
    }
    if (wins[WIN_ABOUT].visible && ev->type == PEV_KEY_DOWN && ev->key == PK_ESCAPE) {
        set_window_visible(WIN_ABOUT, 0);
        return;
    }
    if (wins[WIN_INFO].visible && ev->type == PEV_KEY_DOWN && ev->key == PK_ESCAPE) {
        set_window_visible(WIN_INFO, 0);
        return;
    }

    switch (ev->type) {
    case PEV_EXPOSE:
        wins[win].redraw = 1;       /* the screen lost what the window showed */
        wins[win].exposed = 1;
        break;
    case PEV_QUIT:
        if (win == WIN_MAIN)
            running = 0;
        else
            set_window_visible(win, 0);
        break;
    case PEV_KEY_DOWN:
        handle_key(win, ev->key, ev->mods);
        break;
    case PEV_FILE:
        /* Files dropped on the playlist are only added; elsewhere, and from
         * another instance, the first one plays (unless they are enqueued). */
        if (ev->flags & PFILE_FIRST) {
            batch_play = (ev->flags & PFILE_REMOTE) || win != WIN_PL;
            /* A file manager asked to open several files may start the
             * program once per file. Those starts arrive moments apart and
             * are one request: the first file plays, the rest are added. */
            if (ev->flags & PFILE_REMOTE) {
                uint32_t now = plat_ticks_ms();

                if (opened_before && now - opened_ticks < MULTI_OPEN_MS)
                    batch_play = 0;
                opened_ticks = now;
                opened_before = 1;
            }
        }
        if (ev->flags & PFILE_ENQUEUE) {
            enqueue_path(ev->path);
            break;
        }
        /* A file opened again is not added twice: the entry already there
         * is the one that plays. */
        if (ev->flags & PFILE_REMOTE) {
            int existing = find_path(ev->path);

            if (existing >= 0) {
                if (batch_play) {
                    play_track(existing);
                    batch_play = 0;
                }
                break;
            }
        }
        before = playlist_count();
        add_path(ev->path, 0);
        if (batch_play && playlist_count() > before) {
            play_track(before);
            batch_play = 0;
        }
        break;
    case PEV_WHEEL:
        if (win == WIN_PL) {
            pl_scroll -= ev->wheel * WHEEL_ROWS;
            clamp_scroll();
        } else if (win == WIN_JUMP) {
            jump_scroll -= ev->wheel * WHEEL_ROWS;
            clamp_jump_scroll();
        } else {
            step_volume((float)ev->wheel * VOLUME_STEP);
        }
        break;
    case PEV_MOUSE_DOWN:
        if (ev->button != 1)
            break;
        pressed = hit_test(win, ev->x, ev->y, &slider);
        pressed_slider = slider;
        if (pressed == UI_JUMP_LIST) {
            int row = jump_scroll + jump_row_at(&skin, ev->y);
            uint32_t now = plat_ticks_ms();

            if (row < jump_count) {
                if (row == jump_selected && row == click_row && now - click_ticks < DOUBLE_CLICK_MS)
                    jump_play_selected();
                jump_selected = click_row = row;
                click_ticks = now;
            }
        }
        if ((pressed == UI_URL_TEXT && field_click(&url_field, ev)) ||
            (pressed == UI_JUMP_TEXT && field_click(&jump_field, ev))) {
            pressed = UI_NONE;      /* the word stays selected */
            break;
        }
        if (pressed == UI_TITLEBAR || pressed == UI_EQ_TITLEBAR || pressed == UI_PL_TITLEBAR) {
            /* A double click on the title bar: windowshade mode. */
            static int title_win = -1;
            static uint32_t title_ticks;
            uint32_t now = plat_ticks_ms();

            if (win == title_win && now - title_ticks < DOUBLE_CLICK_MS) {
                set_shade(win, !wins[win].shaded);
                title_win = -1;
                pressed = UI_NONE;
                break;
            }
            title_win = win;
            title_ticks = now;
        }
        /* Easy move, as in Winamp: the main window and the equaliser are
         * dragged by any spot that is not a control, as by the title bar
         * (but a double click there is no more than two clicks). */
        if (pressed == UI_NONE && win == WIN_MAIN)
            pressed = UI_TITLEBAR;
        else if (pressed == UI_NONE && win == WIN_EQ)
            pressed = UI_EQ_TITLEBAR;
        if (pressed == UI_TITLEBAR || pressed == UI_EQ_TITLEBAR || pressed == UI_PL_TITLEBAR ||
            pressed == UI_JUMP_TITLEBAR || pressed == UI_ABOUT_TITLEBAR || pressed == UI_URL_TITLEBAR ||
            pressed == UI_INFO_TITLEBAR) {
            begin_drag(win, ev);
        } else if (pressed == UI_PL_LIST) {
            int row = pl_scroll + pl_row_at(ev->y), selected = 0, i;
            const Track *track = playlist_get(row);

            for (i = 0; track && track->selected && i < playlist_count() && selected < 2; i++)
                selected += playlist_get(i)->selected;
            if (selected > 1 && !(ev->mods & (PMOD_CTRL | PMOD_SHIFT))) {
                /* Pressed in a selection of several: it may be dragged
                 * as a whole, so it stays until the button is let go. */
                pl_cursor = pl_select_on_release = row;
                click_ticks = plat_ticks_ms();
            } else {
                click_playlist_row(row, ev->mods);
            }
            track = playlist_get(row);
            pl_drag_row = track && track->selected ? row : -1;
        } else if (pressed == UI_PL_RESIZE) {
            drag_sx = ev->sx;
            drag_sy = ev->sy;
            resize_start_w = wins[WIN_PL].w;
            resize_start_h = pl_full_h;
        }
        track_mouse(ev);
        break;
    case PEV_MOUSE_MOVE:
        track_mouse(ev);
        break;
    case PEV_MOUSE_UP:
        if (ev->button == 3) {
            int row = win == WIN_PL && pl_hit(&skin, wins[WIN_PL].shaded, ev->x, ev->y) == UI_PL_LIST ? pl_scroll + pl_row_at(ev->y) : -1;

            menu_sx = ev->sx;
            menu_sy = ev->sy;
            if (playlist_get(row)) {
                /* On a track: its own menu, for it and whatever else is
                 * selected with it; a track outside the selection becomes
                 * the selection, as in a file manager. */
                if (!playlist_get(row)->selected) {
                    playlist_select_range(row, row);
                    pl_anchor = row;
                }
                pl_cursor = menu_track = row;
                open_menu(MENU_TRACK);
            } else {
                open_menu(MENU_MAIN);
            }
            break;
        }
        if (ev->button != 1)
            break;
        if (pressed == UI_PL_LIST && pl_select_on_release >= 0) {
            playlist_select_range(pl_select_on_release, pl_select_on_release);
            pl_anchor = click_row = pl_select_on_release;   /* a double click can follow */
        }
        pl_drag_row = pl_select_on_release = -1;
        if (pressed == UI_SEEK || pressed == UI_SHADE_SEEK)
            audio_seek(seek_drag * audio_length());
        else if (pressed && pressed == hit_test(win, ev->x, ev->y, &slider))
            do_action(pressed);
        pressed = UI_NONE;
        break;
    }
}

/* --- Rendering -------------------------------------------------------------- */

/* What the title display shows in place of the track name while a slider
 * is held: its value, as the classic players did. NULL when none is. */
static const char *slider_readout(void)
{
    static const char *const bands[EQ_SLIDERS] = {
        "Preamp", "60 Hz", "170 Hz", "310 Hz", "600 Hz", "1 kHz", "3 kHz", "6 kHz", "12 kHz", "14 kHz", "16 kHz" };
    static char text[64];
    int percent, to, length;

    /* After a step by key or wheel; the difference is taken as signed so
     * that the tick counter wrapping round does no harm. */
    if (volume_readout && (int32_t)(volume_readout_until - plat_ticks_ms()) <= 0)
        volume_readout = 0;

    switch (pressed) {
    case UI_NONE:
        if (!volume_readout)
            return NULL;
        if (notice)
            return notice;
        /* fall through */
    case UI_VOLUME:
    case UI_EQ_VOLUME:
        snprintf(text, sizeof text, "Volume: %d%%", (int)(volume * 100.0f + 0.5f));
        return text;
    case UI_BALANCE:
    case UI_EQ_BALANCE:
        percent = (int)((balance < 0 ? -balance : balance) * 100.0f + 0.5f);
        if (percent)
            snprintf(text, sizeof text, "Balance: %d%% %s", percent, balance < 0 ? "left" : "right");
        else
            snprintf(text, sizeof text, "Balance: center");
        return text;
    case UI_SEEK:
        length = (int)audio_length();
        if (!track_loaded || length <= 0)
            return NULL;
        to = (int)(seek_drag * (float)length);
        snprintf(text, sizeof text, "Seek: %d:%02d / %d:%02d (%d%%)", to / 60, to % 60, length / 60, length % 60,
                 (int)(seek_drag * 100.0f + 0.5f));
        return text;
    case UI_EQ_SLIDER:
        snprintf(text, sizeof text, "EQ: %s: %+.1f dB", bands[pressed_slider],
                 (double)(eq_sliders[pressed_slider] * AUDIO_EQ_MAX_DB));
        return text;
    }
    return NULL;
}

/* The main window's name in the taskbar and the window switcher, as
 * Winamp's: "3. Artist - Title - Amplitude", and whether it is paused or
 * stopped. Set only when it changes. */
static void update_window_title(int state)
{
    const Track *track = playlist_get(track_index);
    char text[sizeof window_title];

    if (!track_loaded || !track)
        snprintf(text, sizeof text, "Amplitude");
    else
        snprintf(text, sizeof text, "%d. %.500s - Amplitude%s", track_index + 1,
                 audio_is_stream() && stream_song[0] ? stream_song : track->title,
                 state == AUDIO_PAUSED ? " [Paused]" : state == AUDIO_STOPPED ? " [Stopped]" : "");
    if (strcmp(text, window_title) != 0) {
        memcpy(window_title, text, sizeof text);
        plat_window_set_title(wins[WIN_MAIN].plat, text);
    }
}

/* The main window and the equaliser take the shapes a classic skin gives
 * them (region.txt), each in its normal and its shaded state, as in
 * Winamp. Worked out again only when the skin, the size or the state has
 * changed, or the window is a new one. */
static void update_shapes(void)
{
    static const struct { int win, normal, shaded; } shaped[2] = {
        { WIN_MAIN, SKIN_REGION_MAIN, SKIN_REGION_MAIN_SHADE },
        { WIN_EQ, SKIN_REGION_EQ, SKIN_REGION_EQ_SHADE } };
    static struct { int serial, w, h, real_w, real_h; } done[2];
    int i;

    for (i = 0; i < 2; i++) {
        AppWindow *win = &wins[shaped[i].win];
        int real_w = to_real(win->w), real_h = to_real(win->h);
        unsigned char *mask;

        if (!win->plat || (done[i].serial == shape_serial && done[i].w == win->w &&
                           done[i].h == win->h && done[i].real_w == real_w && done[i].real_h == real_h))
            continue;
        done[i].serial = shape_serial;
        done[i].w = win->w;
        done[i].h = win->h;
        done[i].real_w = real_w;
        done[i].real_h = real_h;
        mask = malloc((size_t)real_w * (size_t)real_h);
        if (mask && skin_region_mask(&skin, win->shaded ? shaped[i].shaded : shaped[i].normal, win->w, win->h,
                                     real_w, real_h, mask))
            plat_window_set_shape(win->plat, mask);
        else
            plat_window_set_shape(win->plat, NULL);
        free(mask);
    }
}

static void render(void)
{
    static float vis[AUDIO_VIS_SAMPLES];
    UiModel model;
    EqModel eq_model;
    PlModel pl_model;

    update_shapes();
    audio_get_vis(vis);
    memset(&model, 0, sizeof model);
    model.title = slider_readout();
    if (!model.title)
        model.title = !audio_have_device() ? "NO AUDIO DEVICE" : audio_buffering() ? "Buffering..." :
                      audio_opening() && plat_ticks_ms() - open_started >= OPENING_NOTICE_MS ? "Opening..." : title;
    model.state = audio_state();
    model.length = audio_length();
    model.position = model.state == AUDIO_STOPPED ? 0 : audio_position();
    if (pressed == UI_SEEK || pressed == UI_SHADE_SEEK)
        model.position = seek_drag * model.length;
    if (model.position > model.length && model.length > 0)
        model.position = model.length;
    model.loaded = track_loaded;
    model.balance = balance;
    model.shuffle = shuffle;
    model.remaining = time_remaining;
    model.always_on_top = config.always_on_top;
    model.double_size = config.double_size;
    model.repeat = repeat;
    model.eq_visible = wins[WIN_EQ].visible;
    model.pl_visible = wins[WIN_PL].visible;
    if (track_loaded) {
        model.kbps = track_kbps;
        model.khz = audio_sample_rate() / 1000;
        model.channels = audio_channels();
    }
    model.volume = volume;
    model.pressed = pressed;
    model.ticks = plat_ticks_ms();
    model.vis = vis;
    model.vis_mode = vis_mode;
    model.shade = wins[WIN_MAIN].shaded;
    model.focused = wins[WIN_MAIN].focused;
    /* The desktop's media controls show the track's own title, not the
     * numbered line or a slider's readout. */
    plat_media_update(model.state, track_loaded && playlist_get(track_index) ? playlist_get(track_index)->title : "",
                      model.position, model.length, shuffle, repeat);
    update_window_title(model.state);
    /* The main window changes a little in most frames (the title moves,
     * the spectrum, the clock) and all over only rarely: only what changed
     * is painted again and looked at for sending to the screen. Minimised,
     * nothing of it can be seen and nothing is painted; when it comes back
     * the system asks for it to be shown again, which repaints all of it. */
    if (!plat_window_minimized(wins[WIN_MAIN].plat)) {
        int top, bottom;

        if (wins[WIN_MAIN].redraw)
            ui_invalidate();
        wins[WIN_MAIN].redraw = 0;
        ui_update(wins[WIN_MAIN].fb, scale, &skin, &model, &top, &bottom);
        plat_window_present_rows(wins[WIN_MAIN].plat, wins[WIN_MAIN].fb, top, bottom);
    }

    /* The equaliser and playlist change rarely, so they are drawn only
     * when their model differs from the one on screen. */
    if (wins[WIN_EQ].visible) {
        static EqModel shown;

        memset(&eq_model, 0, sizeof eq_model);
        eq_model.on = eq_on;
        eq_model.auto_on = eq_auto;
        memcpy(eq_model.sliders, eq_sliders, sizeof eq_sliders);
        eq_model.pressed = pressed;
        eq_model.pressed_slider = pressed_slider;
        eq_model.focused = wins[WIN_EQ].focused;
        if (wins[WIN_EQ].shaded) {
            eq_model.shade = 1;
            eq_model.volume = volume;
            eq_model.balance = balance;
        }
        if (wins[WIN_EQ].redraw || plat_window_stale(wins[WIN_EQ].plat) || memcmp(&eq_model, &shown, sizeof shown) != 0) {
            eq_draw(wins[WIN_EQ].fb, scale, &skin, &eq_model);
            plat_window_present(wins[WIN_EQ].plat, wins[WIN_EQ].fb);
            shown = eq_model;
            wins[WIN_EQ].redraw = 0;
        }
    }
    if (wins[WIN_PL].visible) {
        static PlModel shown;

        memset(&pl_model, 0, sizeof pl_model);
        pl_model.current = track_loaded ? track_index : -1;
        pl_model.scroll = pl_scroll;
        pl_model.pressed = pressed;
        pl_model.position = track_loaded ? (int)audio_position() : -1;
        pl_model.revision = playlist_revision();
        pl_model.focused = wins[WIN_PL].focused;
        if (wins[WIN_PL].shaded) {
            pl_model.shade = 1;
            pl_model.position = -1;     /* not shown in the bar */
        }
        if (wins[WIN_PL].redraw || plat_window_stale(wins[WIN_PL].plat) || memcmp(&pl_model, &shown, sizeof shown) != 0) {
            pl_draw(wins[WIN_PL].fb, scale, &skin, &pl_model);
            plat_window_present(wins[WIN_PL].plat, wins[WIN_PL].fb);
            shown = pl_model;
            wins[WIN_PL].redraw = 0;
        }
    }
    /* The two windows that take typing change with it, with the tracks'
     * titles (jump to file) and with the blink of their cursor: drawn when
     * one of those differs from what is on screen. */
    if (wins[WIN_JUMP].visible) {
        typedef struct {
            int count, selected, scroll, pressed, cursor_on;
            unsigned revision;
            size_t cursor, anchor;
            char query[QUERY_MAX];
        } JumpShown;
        static JumpShown shown;
        JumpShown now;

        memset(&now, 0, sizeof now);
        now.count = jump_count;
        now.selected = jump_selected;
        now.scroll = jump_scroll;
        now.pressed = pressed;
        now.cursor_on = (plat_ticks_ms() - jump_field.ticks) / UI_BLINK_MS % 2 == 0;
        now.cursor = jump_field.cursor;
        now.anchor = jump_field.anchor;
        now.revision = playlist_revision();
        snprintf(now.query, sizeof now.query, "%s", jump_query);
        if (wins[WIN_JUMP].redraw || memcmp(&now, &shown, sizeof now) != 0) {
            JumpModel jump_model;

            jump_model.query = &jump_field;
            jump_model.matches = jump_matches;
            jump_model.match_count = jump_count;
            jump_model.selected = jump_selected;
            jump_model.scroll = jump_scroll;
            jump_model.pressed = pressed;
            jump_model.cursor_on = now.cursor_on;
            jump_model.focused = wins[WIN_JUMP].focused;
            jump_draw(wins[WIN_JUMP].fb, scale, &skin, &jump_model);
            plat_window_present(wins[WIN_JUMP].plat, wins[WIN_JUMP].fb);
            shown = now;
            wins[WIN_JUMP].redraw = 0;
        }
    }
    if (wins[WIN_URL].visible) {
        static char shown_text[sizeof url_text];
        static int shown_pressed, shown_cursor;
        static size_t shown_at, shown_anchor;
        int cursor_on = (plat_ticks_ms() - url_field.ticks) / UI_BLINK_MS % 2 == 0;

        if (wins[WIN_URL].redraw || pressed != shown_pressed || cursor_on != shown_cursor ||
            url_field.cursor != shown_at || url_field.anchor != shown_anchor || strcmp(url_text, shown_text) != 0) {
            url_draw(wins[WIN_URL].fb, scale, &skin, prompt_preset, &url_field, wins[WIN_URL].focused, pressed, cursor_on);
            plat_window_present(wins[WIN_URL].plat, wins[WIN_URL].fb);
            snprintf(shown_text, sizeof shown_text, "%s", url_text);
            shown_at = url_field.cursor;
            shown_anchor = url_field.anchor;
            shown_pressed = pressed;
            shown_cursor = cursor_on;
            wins[WIN_URL].redraw = 0;
        }
    }
    /* About changes only with its close button, and its logo is slow to
     * draw (too slow for every frame on a Pentium II). */
    if (wins[WIN_ABOUT].visible) {
        static int shown_pressed;

        if (wins[WIN_ABOUT].redraw || pressed != shown_pressed) {
            about_draw(wins[WIN_ABOUT].fb, scale, &skin, wins[WIN_ABOUT].focused, pressed);
            plat_window_present(wins[WIN_ABOUT].plat, wins[WIN_ABOUT].fb);
            shown_pressed = pressed;
            wins[WIN_ABOUT].redraw = 0;
        }
    }
    /* File info is fixed once the window opens, so it too waits for its
     * close button; the menu changes only with the item under the mouse. */
    if (wins[WIN_INFO].visible) {
        static int shown_pressed;

        if (wins[WIN_INFO].redraw || pressed != shown_pressed) {
            info_draw(wins[WIN_INFO].fb, scale, &skin, &info_model, wins[WIN_INFO].focused, pressed);
            plat_window_present(wins[WIN_INFO].plat, wins[WIN_INFO].fb);
            shown_pressed = pressed;
            wins[WIN_INFO].redraw = 0;
        }
    }
    if (menu_win) {
        static int shown_hover;

        if (menu_redraw || menu_hover != shown_hover) {
            menu_draw(menu_fb, menu_w, menu_h, scale, &skin, menu_items, menu_count, menu_hover);
            plat_window_present(menu_win, menu_fb);
            shown_hover = menu_hover;
            menu_redraw = 0;
        }
    }
}

static void free_paths(char **paths, int count)
{
    while (count)
        free(paths[--count]);
    free(paths);
}

/* Releases everything, in the reverse order of main()'s setting up. Safe
 * whichever stage was reached. */
static void shutdown_all(void)
{
    int i;

    close_menu();
    audio_shutdown();
    for (i = WIN_COUNT - 1; i >= 0; i--) {
        if (wins[i].plat)
            plat_window_destroy(wins[i].plat);
        wins[i].plat = NULL;
        free(wins[i].fb);
        wins[i].fb = NULL;
    }
    plat_shutdown();
    skin_free(&skin);
    playlist_free();
    while (skin_count)
        free(skin_paths[--skin_count]);
    free(jump_matches);
    jump_matches = NULL;
}

/* Called now and then during the slow part of starting up (reading the
 * saved playlist): handles what the system and the user have sent and
 * repaints, so the windows are never left blank or unresponsive. Limited to
 * the pace of ordinary frames, since it may be called very often. */
static void keep_alive(void)
{
    static uint32_t last;
    uint32_t now = plat_ticks_ms();
    PlatEvent ev;

    if (now - last < FRAME_MS)
        return;
    last = now;
    while (plat_poll_event(&ev))
        handle_event(&ev);
    render();
}

static void stream_news(void);

/* Ctrl+V's track has ended: playback stops, at the track that would have
 * come next, so that Play goes on from there. */
static void stop_after_this(void)
{
    int next = next_track(1, 1);

    stop_after_current = 0;
    audio_stop();
    if (next >= 0 && next != track_index && load_track(next))
        track_chosen = 1;       /* if it will not play after all, it says so and stays: no skipping on */
}

/* What the audio engine has to report: the next track begun, the list
 * come to its end, a station's news. */
static void playback_news(void)
{
    if (audio_take_advanced() && playlist_get(queued_index))
        track_started(queued_index);
    if (audio_take_finished()) {
        if (codec_cd_cut_short())
            audio_stop();       /* the disc was taken out: the tracks after this one are gone too */
        else if (stop_after_current)
            stop_after_this();
        else if (!play_next(1))
            audio_stop();
    }
    fade_news();
    stream_news();
}

/* While a system dialog (Add files, Save playlist...) is open, in place of
 * the main loop it holds up: the player goes on from track to track, and
 * its windows show it. What the user does in them waits for the dialog to
 * close, like everything else the loop does. */
static void dialog_tick(void)
{
    playback_news();
    render();
}

/* Has every window that is shown been put on screen by the system? */
static int all_exposed(void)
{
    int i;

    for (i = 0; i < WIN_COUNT; i++)
        if (wins[i].visible && !wins[i].exposed)
            return 0;
    return 1;
}

/* Names for the tracks of a CD have arrived: they replace "CD Track 01"
 * and so on, wherever in the playlist tracks of that disc stand. */
static void cd_names_news(void)
{
    const CdNames *names = cd_names_take();
    char device[CD_DEVICE_MAX], text[400];
    int i, t, number;

    for (i = 0; names && i < playlist_count(); i++) {
        const char *path = playlist_get(i)->path;

        if (!path_is_cd(path) || !cd_split_path(path, device, sizeof device, &number) ||
            strcmp(device, names->device) != 0)
            continue;
        for (t = 0; t < names->count && names->track[t].number != number; t++)
            ;
        if (t == names->count)
            continue;
        if (names->track[t].artist[0] || names->artist[0])
            snprintf(text, sizeof text, "%s - %s", names->track[t].artist[0] ? names->track[t].artist : names->artist,
                     names->track[t].title);
        else
            snprintf(text, sizeof text, "%s", names->track[t].title);
        playlist_set_title(i, text);
    }
    if (names && track_loaded)
        show_title();
    /* Only now, with `names` used: the next lookup writes where it points. */
    if (cd_names_wanted[0]) {
        cd_names_request(cd_names_wanted, cd_names_on);
        cd_names_wanted[0] = '\0';
    }
}

/* What a stream has to report since the last frame: that it could not be
 * opened after all, the station's name and bitrate, the song it plays. */
static void stream_news(void)
{
    static uint32_t title_asked;
    const Track *track = playlist_get(track_index);
    const char *name;

    audio_update();
    if (audio_take_failed() && track) {
        track_loaded = 0;
        playlist_dequeue(track_index);      /* or the queue would offer it again and again, */
        playlist_set_played(track_index);   /* and shuffle too */
        show_failure(track);
        /* Passed over when the list came to it by itself, left standing
         * when it was asked for. A list of nothing but broken files or dead
         * stations must not go round for ever. */
        if (!track_chosen && ++open_failures < playlist_count() && !play_next_from(next_by_itself, 0))
            audio_stop();
        return;
    }
    /* Something plays: a file opened, or a station sends audio. (Not merely
     * "nothing is being opened": a file failing meanwhile, on its thread,
     * would count as one that plays.) */
    if (audio_take_opened())
        track_opened();
    if (track_loaded && audio_is_stream() && !audio_buffering())
        open_failures = 0;
    if (!track_loaded || !audio_is_stream() || audio_buffering())
        return;
    name = audio_stream_name();
    if (name[0] && track && strcmp(track->title, name) != 0) {
        playlist_set_title(track_index, name);      /* in place of the bare address */
        show_title();
    }
    /* The song changes every few minutes, and asking (like measuring the
     * bitrate of a station that states none) can mean waiting for the
     * audio thread: twice a second is plenty. */
    if (plat_ticks_ms() - title_asked >= STREAM_TITLE_MS) {
        int kbps = audio_stream_bitrate();

        if (kbps)
            track_kbps = kbps;
        title_asked = plat_ticks_ms();
        if (audio_stream_title(stream_song, sizeof stream_song))
            show_title();
    }
}

/* Paints the windows as soon as they exist and waits, briefly, until the
 * system has said they are on screen and they have been painted there.
 * Drawing into a window before that can be thrown away, which showed as a
 * black window whenever the rest of starting up was slow. */
static void first_frame(void)
{
    uint32_t start = plat_ticks_ms();
    PlatEvent ev;

    render();
    while (running && !all_exposed() && plat_ticks_ms() - start < FIRST_FRAME_MS) {
        plat_wait(FIRST_FRAME_POLL_MS);
        while (plat_poll_event(&ev))
            handle_event(&ev);
        render();
    }
}

static char config_path[1100], playlist_path[1100];     /* empty: nowhere to save */

/* The settings and the playlist, as they are now. Also called when the
 * session ends with the player still open (plat_on_forced_exit). */
static void save_all(void)
{
    collect_config();
    if (config_path[0]) {
        config_save(&config, config_path);
        playlist_save(playlist_path);
    }
}

#define USAGE "usage: amplitude [--scale N|auto] [--skin file.wsz|default] [--enqueue] [--version] [file|folder...]\n"

static int file_exists(const char *path)
{
    FILE *f = plat_fopen(path, "rb");

    if (f)
        fclose(f);
    return f != NULL;
}

int main(int argc, char **argv)
{
    const char *skin_arg = NULL;
    char **paths;
    int path_count = 0, enqueue = 0, arg_scale = -1, i;

    plat_args(&argc, &argv);        /* may replace both, so nothing is sized from them before this */
    paths = calloc((size_t)argc + 1, sizeof *paths);
    if (!paths)
        return 1;
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            /* A factor such as 2 or 1.5; "auto" parses as 0. */
            arg_scale = (int)(atof(argv[++i]) * 100.0 + 0.5);
        } else if (strcmp(argv[i], "--skin") == 0 && i + 1 < argc) {
            skin_arg = argv[++i];
        } else if (strcmp(argv[i], "--enqueue") == 0) {
            enqueue = 1;
        } else if (strcmp(argv[i], "--help") == 0) {
            printf("%s", USAGE);
            free_paths(paths, path_count);
            return 0;
        } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
            printf("Amplitude %s\n", AMPLITUDE_VERSION);
            free_paths(paths, path_count);
            return 0;
        } else if (argv[i][0] == '-' && !plat_is_dir(argv[i]) && !file_exists(argv[i])) {
            /* An option misspelt, or one this version lacks: taken for a
             * file, it would start a playlist of its own and replace the
             * saved one on exit. */
            fprintf(stderr, "amplitude: unknown option %s\n%s", argv[i], USAGE);
            free_paths(paths, path_count);
            return 2;
        } else {
            char full[2048];

            if (path_is_url(argv[i]) || path_is_cd(argv[i]) || !plat_absolute_path(argv[i], full, sizeof full))
                snprintf(full, sizeof full, "%s", argv[i]);
            paths[path_count] = malloc(strlen(full) + 1);
            if (paths[path_count])
                strcpy(paths[path_count++], full);
        }
    }

    if (!plat_init()) {
        free_paths(paths, path_count);
        return 1;
    }
    /* A player that is already running takes the files and we are done. */
    if (plat_instance_send((const char *const *)paths, path_count, enqueue)) {
        free_paths(paths, path_count);
        plat_shutdown();
        return 0;
    }

    /* Saved settings first; the command line then overrides them. */
    config_defaults(&config);
    if (plat_config_dir(config_dir, sizeof config_dir)) {
        snprintf(config_path, sizeof config_path, "%samplitude.ini", config_dir);
        snprintf(playlist_path, sizeof playlist_path, "%samplitude.m3u8", config_dir);
        snprintf(presets_path, sizeof presets_path, "%samplitude.q1", config_dir);
        save_recover(config_path);
        save_recover(playlist_path);
        save_recover(presets_path);
        user_preset_count = eqf_load(presets_path, user_presets, USER_PRESET_MAX);
        if (user_preset_count < 0)
            user_preset_count = 0;
        config_load(&config, config_path);
        plat_set_dialog_dir(config.dialog_dir);
    }
    /* A scale given on the command line is remembered; "auto" forgets it. */
    if (arg_scale == 0 || (arg_scale >= SCALE_MIN && arg_scale <= SCALE_MAX))
        config.scale = arg_scale;
    if (!apply_config()) {
        free_paths(paths, path_count);
        shutdown_all();
        return 1;
    }

    /* A skin named on the command line becomes the remembered one. */
    skin_init_default(&skin);
    if (skin_arg && strcmp(skin_arg, "default") == 0)
        set_skin(NULL);
    else
        set_skin(skin_arg ? skin_arg : config.skin);
    playlist_random_seed((unsigned long)plat_ticks_ms());

    /* Sound comes up before the windows do. Reaching the sound server can
     * take a while just after the computer has started, and nothing should
     * be on screen, unpainted, during that. It also means the windows are
     * never open while the audio functions are not ready to be called. */
    audio_init_device(config.output_device);
    set_volume(volume);
    audio_set_balance(balance);
    apply_eq();
    audio_set_replaygain(config.replaygain);

    restore_layout();
    if (!create_windows()) {
        free_paths(paths, path_count);
        shutdown_all();
        return 1;
    }
    /* The equaliser and playlist come back as they were left. On the very
     * first run there is nothing saved, and both are shown, so that a new
     * user sees the whole player and not just its smallest part. */
    if (!config.has_layout || config.eq_visible)
        set_window_visible(WIN_EQ, 1);
    if (!config.has_layout || config.pl_visible)
        set_window_visible(WIN_PL, 1);
    /* The main window has the keyboard, as in Winamp. On X11 the window
     * manager gives it to whichever window appeared last. */
    plat_window_focus(wins[WIN_MAIN].plat);
    /* The playlist is read next, and with a long list on a disk that has
     * not been read yet that takes time too. The windows get their picture
     * first, and keep_alive() looks after them while the list is read. */
    first_frame();
    /* Asked once more now that every window is on the screen: a window
     * manager gives the keyboard to each window it shows, and it may have
     * shown the playlist after the request above. */
    plat_window_focus(wins[WIN_MAIN].plat);

    /* Without files (or when only enqueueing) the last playlist comes back,
     * paused at the track that was current. */
    if ((!path_count || enqueue) && playlist_path[0] && playlist_load(playlist_path, keep_alive)) {
        track_index = config.track < playlist_count() ? config.track : 0;
        scroll_into_view(track_index);
    }
    for (i = 0; i < path_count; i++) {
        int before = playlist_count();

        if (enqueue) {
            enqueue_path(paths[i]);
            continue;
        }
        add_path(paths[i], 0);
        if (!track_loaded && playlist_count() > before)
            play_track(before);
    }
    if (path_count) {       /* later starts in the same moment belong with these */
        opened_ticks = plat_ticks_ms();
        opened_before = 1;
    }
    free_paths(paths, path_count);

    /* Only now: saving any earlier would write an unfinished playlist. */
    plat_on_forced_exit(save_all);
    plat_set_dialog_tick(dialog_tick, FRAME_MS);
    while (running) {
        PlatEvent ev;
        int wait;

        while (plat_poll_event(&ev))
            handle_event(&ev);
        if (!running)
            break;      /* the windows may be gone already (see set_scale()) */

        playback_news();
        probe_news();
        cd_names_news();
        if (queue_dirty)
            update_queue();
        if (wins[WIN_JUMP].visible)
            jump_follow_playlist();
        drag_scroll();

        render();
        /* Until the next beat of the frame clock, which runs by the wall
         * clock and not from the end of this frame, so that every frame
         * shows a scrolling title exactly one step further. */
        if (plat_window_minimized(wins[WIN_MAIN].plat)) {
            /* Nobody is watching: no frames to keep up, just the audio
             * engine to look in on (a track ending, a stream's news). */
            wait = audio_state() == AUDIO_PLAYING ? UNSEEN_MS : IDLE_MS;
        } else if (audio_state() == AUDIO_PLAYING || pressed || menu_win || ui_title_scrolls()) {
            uint64_t beat = ui_title_scrolls() ? (uint64_t)ui_marquee_frame_us(scale) : FRAME_MS * 1000;
            uint64_t into = (uint64_t)plat_ticks_ms() * 1000 % beat;

            wait = (int)((beat - into + 999) / 1000);
        } else {
            wait = IDLE_MS;
        }
        /* Tracks just added still have tags to read: that is done instead
         * of waiting, though for no longer than a frame, so that what the
         * user does is not kept waiting. */
        if (playlist_read_tags()) {
            uint32_t start = plat_ticks_ms();

            if (wait > FRAME_MS)
                wait = FRAME_MS;
            while (plat_ticks_ms() - start < (uint32_t)wait && playlist_read_tags())
                ;
        } else {
            plat_wait(wait);
        }
    }

    save_all();
    shutdown_all();
    return 0;
}
