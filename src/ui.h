/* The three windows (main, equaliser, playlist): classic layouts drawn from
 * the active skin, plus hit testing. Input handling lives in main.c. */
#ifndef AMPLITUDE_UI_H
#define AMPLITUDE_UI_H

#include "audio.h"
#include "skin.h"

#include <stdint.h>

#define UI_W 275
#define UI_H 116
#define UI_SHADE_H 14       /* any window in windowshade mode */
#define EQ_W 275
#define EQ_H 116
/* The playlist grows from its minimum size in steps of one frame tile. */
#define PL_MIN_W  275
#define PL_MIN_H  116
#define PL_STEP_W 25
#define PL_STEP_H 29

/* Element ids are unique across all windows. */
enum {
    UI_NONE,
    /* Main window */
    UI_TITLEBAR,
    UI_MINIMIZE,
    UI_CLOSE,
    UI_PREV,
    UI_PLAY,
    UI_PAUSE,
    UI_STOP,
    UI_NEXT,
    UI_OPEN,
    UI_SHUFFLE,
    UI_REPEAT,
    UI_MENU,                /* the cog; built-in skin only */
    UI_LOGO,                /* opens the About window */
    UI_EQ_TOGGLE,
    UI_PL_TOGGLE,
    UI_VIS,
    UI_SEEK,
    UI_VOLUME,
    UI_BALANCE,
    UI_SHADE,               /* windowshade mode on and off */
    UI_SHADE_SEEK,          /* the small position bar of the shaded window */
    UI_TIME,                /* the time: a click switches to the time left and back */
    /* The "clutter bar" of a classic skin, the letters left of the time: */
    UI_CLUTTER_O,           /* the options menu */
    UI_CLUTTER_A,           /* always on top */
    UI_CLUTTER_I,           /* file info */
    UI_CLUTTER_D,           /* double size */
    UI_CLUTTER_V,           /* the visualiser's menu */
    /* Equaliser window */
    UI_EQ_TITLEBAR,
    UI_EQ_CLOSE,
    UI_EQ_ON,
    UI_EQ_AUTO,
    UI_EQ_PRESETS,
    UI_EQ_MAX,              /* the +12, 0 and -12 dB labels */
    UI_EQ_ZERO,
    UI_EQ_MIN,
    UI_EQ_SLIDER,
    UI_EQ_SHADE,            /* windowshade mode on and off */
    UI_EQ_VOLUME,           /* the shaded bar's volume and balance */
    UI_EQ_BALANCE,
    /* Playlist window */
    UI_PL_TITLEBAR,
    UI_PL_CLOSE,
    UI_PL_LIST,
    UI_PL_SCROLL,
    UI_PL_ADD,
    UI_PL_REMOVE,
    UI_PL_SELECT,
    UI_PL_MISC,
    UI_PL_LISTOPTS,
    UI_PL_JUMP,             /* the magnifier: opens jump to file; built-in skin only */
    UI_PL_PREV,             /* the small transport controls */
    UI_PL_PLAY,
    UI_PL_PAUSE,
    UI_PL_STOP,
    UI_PL_NEXT,
    UI_PL_OPEN,
    UI_PL_RESIZE,
    UI_PL_SHADE,            /* windowshade mode on and off */
    /* Jump to file window */
    UI_JUMP_TITLEBAR,
    UI_JUMP_CLOSE,
    UI_JUMP_LIST,
    UI_JUMP_TEXT,
    UI_JUMP_SCROLL,         /* there only when the matches do not all fit */
    UI_JUMP_PLAY,           /* the JUMP button: play the highlighted track */
    UI_JUMP_ENQUEUE,        /* the ENQUEUE button: put it in the play queue */
    UI_JUMP_DISMISS,        /* the CLOSE button, as opposed to the one in the title bar */
    /* About window */
    UI_ABOUT_TITLEBAR,
    UI_ABOUT_CLOSE,
    UI_ABOUT_LINK,          /* the website address */
    /* Open location window */
    UI_URL_TITLEBAR,
    UI_URL_CLOSE,
    UI_URL_OPEN,
    UI_URL_CANCEL,
    UI_URL_TEXT,
    /* File info window */
    UI_INFO_TITLEBAR,
    UI_INFO_CLOSE
};

enum { VIS_SPECTRUM, VIS_SCOPE, VIS_OFF, VIS_MODES };

#define UI_BLINK_MS 500     /* half period of the paused clock and the text cursor */
#define UI_MARQUEE_MS 40    /* per logical pixel that a title too long for the display scrolls */

/* The title scrolls by real pixels, so that it moves evenly at every
 * magnification: the same number of them in every frame, at the speed of
 * one logical pixel per UI_MARQUEE_MS. That fixes how long a frame must be,
 * which is what this returns, in microseconds: 40 ms at 100%, 26.7 ms at
 * 150%, never less than 20. The main loop draws on that beat. */
int  ui_marquee_frame_us(int scale);
/* Was the title scrolling when the main window was last drawn? Then the
 * window has to be drawn on that beat, playing or not. */
int  ui_title_scrolls(void);

/* Bottom left corner of the cog button, where its menu opens. */
#define UI_MENU_X 214
#define UI_MENU_Y 105
/* Where the clutter bar's O and V menus open: right of the bar, level with the letter. */
#define UI_CLUTTER_X   10
#define UI_CLUTTER_O_Y 25
#define UI_CLUTTER_V_Y 55

/* --- Main window ---------------------------------------------------------- */

typedef struct {
    const char *title;
    int state;              /* AUDIO_* */
    int loaded;             /* a track is loaded */
    double position;        /* seconds */
    double length;          /* seconds, 0 if unknown */
    int kbps, khz, channels;
    float volume;           /* 0..1 */
    float balance;          /* -1 (left) .. 1 (right) */
    int shuffle, repeat;        /* repeat: 0 off, 1 the list, 2 the track */
    int eq_visible, pl_visible;
    int pressed;            /* UI_* element currently held down */
    uint32_t ticks;         /* drives the title marquee */
    const float *vis;       /* AUDIO_VIS_SAMPLES samples */
    int vis_mode;           /* VIS_* */
    int shade;              /* windowshade mode: the window is a UI_SHADE_H bar */
    int focused;            /* active: the title bar says so */
    int remaining;          /* show the time left, with a minus sign, if the length is known */
    int always_on_top, double_size;     /* lit on the clutter bar */
} UiModel;

/* Every *_draw() function renders at `scale` percent into a framebuffer of
 * GFX_SCALED(width) x GFX_SCALED(height) real pixels. */
void  ui_draw(uint32_t *framebuffer, int scale, const Skin *skin, const UiModel *model);
/* The same picture for less work, for a framebuffer that still holds what
 * the last call painted into it: only what differs from then is painted
 * again. Returns the rows of real pixels that may have changed (top equal
 * to bottom if none did). Call ui_invalidate() when the framebuffer's
 * contents are lost or the skin or the colours have changed. */
void  ui_update(uint32_t *framebuffer, int scale, const Skin *skin, const UiModel *model, int *top, int *bottom);
void  ui_invalidate(void);
/* The four digits of a clock showing `seconds` as minutes and seconds.
 * Returns the hundreds of minutes (an audiobook, a long mix), which Winamp
 * showed in the place of the minus sign: 0 below 100 minutes. The clock
 * stops at 999:59. */
int   ui_clock_digits(int seconds, int digits[4]);
int   ui_hit(const Skin *skin, int shade, int x, int y);
/* Maps an x coordinate to 0..1 along the UI_SEEK, UI_SHADE_SEEK, UI_VOLUME or
 * UI_BALANCE slider. */
float ui_slider_value(int element, int x);

/* --- Equaliser window ----------------------------------------------------- */

#define EQ_SLIDERS (AUDIO_EQ_BANDS + 1)     /* slider 0 is the preamp */

typedef struct {
    int on;
    int auto_on;
    float sliders[EQ_SLIDERS];      /* -1 .. 1 */
    int pressed;
    int pressed_slider;
    int shade;                      /* windowshade mode: a UI_SHADE_H bar */
    float volume, balance;          /* shown in that bar: 0..1, -1..1 */
    int focused;                    /* active: the title bar says so */
} EqModel;

/* Bottom left corner of the PRESETS button, where its list drops down. */
#define EQ_PRESETS_X 217
#define EQ_PRESETS_Y 30

void  eq_draw(uint32_t *framebuffer, int scale, const Skin *skin, const EqModel *model);
/* For UI_EQ_SLIDER, *slider receives the slider index. */
int   eq_hit(int shade, int x, int y, int *slider);
/* Maps an x coordinate to 0..1 along UI_EQ_VOLUME or UI_EQ_BALANCE. */
float eq_shade_value(int element, int x);
/* Maps a y coordinate to a slider value of -1 .. 1. */
float eq_slider_value(int y);

/* --- Playlist window ------------------------------------------------------ */

typedef struct {
    int current;            /* track being played */
    int scroll;             /* index of the first visible track */
    int pressed;
    int position;           /* seconds into the current track, -1 if none */
    unsigned revision;      /* playlist_revision(), so a model says when the list changed */
    int shade;              /* windowshade mode: a UI_SHADE_H bar showing the current track */
    int focused;            /* active: the title bar says so */
} PlModel;

/* Sets the window size (unscaled pixels) used by every pl_* function. */
void pl_set_size(int w, int h);
/* Takes note of the skin, which decides the height of the title bar.
 * Call whenever the skin changes. */
void pl_set_skin(const Skin *skin);
void pl_draw(uint32_t *framebuffer, int scale, const Skin *skin, const PlModel *model);
int  pl_hit(const Skin *skin, int shade, int x, int y);
/* Left edge of the ADD, REM, SEL and MISC buttons (n = 0..3) and of LIST,
 * for placing their menus. */
#define PL_BUTTON_PITCH 29
#define PL_BUTTON_X(n) (12 + (n) * PL_BUTTON_PITCH)
/* Their top edge, measured up from the bottom of the window. */
#define PL_BUTTONS_FROM_BOTTOM 30
int  pl_list_button_x(void);
int  pl_visible_rows(void);
/* Row (0 = first visible) under a y coordinate inside UI_PL_LIST. */
int  pl_row_at(int y);
/* Scroll position for a scrollbar drag at y, given the track count. */
int  pl_scroll_at(int y, int count);

/* --- Small windows --------------------------------------------------------- */

/* Jump to file, open location, About and file info share a frame and title
 * bar: the built-in look's thin ones, or those in a classic skin's gen.bmp,
 * which are thicker. What is inside is laid out for the built-in frame; in
 * the other, dialog_frame() moves the canvas and dialog_hit() the point
 * accordingly, and the inside is dialog_inner_w() wide, margins included,
 * and dialog_extra_h() lower than the window. */
int  dialog_inner_w(const Skin *skin, int w);
int  dialog_extra_h(const Skin *skin);
/* Body, border and title bar with a caption and a close button. */
void dialog_frame(Canvas *c, const Skin *skin, int w, int h, const char *caption, int focused, int close_pressed);
/* The given element id for the title bar or the close button, else UI_NONE. */
int  dialog_hit(const Skin *skin, int w, int *x, int *y, int titlebar, int close);

#define DIALOG_TITLE_H  14      /* the built-in one */
#define DIALOG_BUTTON_H 18
void dialog_button(Canvas *c, const Skin *skin, int x, int y, int w, const char *label, int pressed);
/* A dividing line. */
void dialog_line(Canvas *c, const Skin *skin, int x, int y, int w);

/* A line of text to type into, with a cursor and a selection. */
typedef struct {
    char *text;             /* UTF-8 */
    size_t size;            /* of the buffer, with the final 0 */
    size_t cursor;          /* the byte in it the cursor is before */
    size_t anchor;          /* the selection's other end; with none, the same */
    uint32_t ticks;         /* the last key: the cursor blinks from there */
    int shift;              /* how far a text too long for the box is scrolled */
} TextField;

#define FIELD_X 8           /* the box, as wide as the window allows */
#define FIELD_H 14

/* The box with its top edge at y, in a window `w` wide inside. */
void field_draw(Canvas *c, const Skin *skin, int w, int y, TextField *field, int cursor_on);
/* The cursor position nearest to `x`, in the text as it was last drawn. */
size_t field_at(const Skin *skin, int scale, const TextField *field, int x);

/* --- Jump to file window -------------------------------------------------- */

#define JUMP_W    275
#define JUMP_H    232       /* twice the main window */

typedef struct {
    TextField *query;       /* the text typed so far */
    const int *matches;     /* playlist indices of the tracks that match */
    int match_count;
    int selected;           /* index into matches */
    int scroll;             /* first visible match */
    int pressed;
    int cursor_on;
    int focused;            /* active: a classic title bar says so */
} JumpModel;

void jump_draw(uint32_t *framebuffer, int scale, const Skin *skin, const JumpModel *model);
int  jump_hit(const Skin *skin, int match_count, int x, int y);
/* Rows in the list: a classic skin's frame leaves room for fewer. */
int  jump_visible_rows(const Skin *skin);
/* Row (0 = first visible) under a y coordinate inside UI_JUMP_LIST. */
int  jump_row_at(const Skin *skin, int y);
/* Scroll position for a scrollbar drag at y, given the number of matches. */
int  jump_scroll_at(const Skin *skin, int y, int match_count);

/* --- About window --------------------------------------------------------- */

#define ABOUT_W   250       /* these and those below are for the built-in frame: */
#define ABOUT_H   138       /* see about_w() and dialog_extra_h() */
#define ABOUT_URL "https://amplitude.cr.rs"

int  about_w(const Skin *skin);
void about_draw(uint32_t *framebuffer, int scale, const Skin *skin, int focused, int pressed);
int  about_hit(const Skin *skin, int x, int y);

/* --- File info window ----------------------------------------------------- */

#define INFO_W         300
#define INFO_H         266
#define INFO_FIELDS    20
#define INFO_VALUE_MAX 1024

typedef struct {
    int count;
    const char *label[INFO_FIELDS];
    char value[INFO_FIELDS][INFO_VALUE_MAX];   /* UTF-8 */
    int lines[INFO_FIELDS];     /* most lines the value may wrap over (0 means 1) */
    int keep_end[INFO_FIELDS];  /* if too long, shorten it at the start rather than the end */
    int separator_after;        /* a dividing line under this field; -1 for none */
} InfoModel;

void info_draw(uint32_t *framebuffer, int scale, const Skin *skin, const InfoModel *model, int focused, int pressed);
int  info_hit(const Skin *skin, int x, int y);

/* --- Open location window ------------------------------------------------- */

#define URL_W     275
#define URL_H     76

/* `preset`: asks for the name of an equaliser preset to save instead. */
void url_draw(uint32_t *framebuffer, int scale, const Skin *skin, int preset, TextField *field, int focused, int pressed,
              int cursor_on);
int  url_hit(const Skin *skin, int x, int y);

/* --- Popup menu ----------------------------------------------------------- */

typedef struct {
    const char *label;      /* UTF-8; NULL draws a separator */
    int id;
    int checked;
    uint32_t swatch;        /* 0, or a colour sample to show: 0xRRGGBB + 1 */
} MenuItem;

/* Size in unscaled pixels; text widths depend on the magnification. */
void menu_measure(const MenuItem *items, int count, int scale, int *w, int *h);
void menu_draw(uint32_t *framebuffer, int w, int h, int scale, const Skin *skin, const MenuItem *items, int count,
               int hover);
/* Index of the item under a point, or -1. */
int  menu_item_at(const MenuItem *items, int count, int w, int x, int y);

#endif
