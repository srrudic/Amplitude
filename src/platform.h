/*
 * Platform layer: windows, input, timing. One implementation per OS
 * (platform_x11.c, platform_win32.c). Everything above this layer is
 * portable C and draws into plain 0x00RRGGBB framebuffers.
 */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct PlatWindow PlatWindow;

enum {
    PEV_NONE,
    PEV_QUIT,
    PEV_EXPOSE,
    PEV_MOUSE_DOWN,
    PEV_MOUSE_UP,
    PEV_MOUSE_MOVE,
    PEV_WHEEL,
    PEV_KEY_DOWN,
    PEV_TEXT,       /* a character was typed (follows the PEV_KEY_DOWN of the key) */
    PEV_FILE,       /* a file was dropped on a window or sent by another instance */
    PEV_FOCUS_OUT,  /* the user turned to another window or program */
    PEV_ACTIVATE,   /* ev.win became the active window (flags 1) or stopped being it (flags 0) */
    PEV_SCALE       /* the desktop's scaling changed: plat_default_scale() may differ */
};

/* Keys are reported as uppercase ASCII where possible, otherwise PK_*. */
enum {
    PK_LEFT = 256,
    PK_RIGHT,
    PK_UP,
    PK_DOWN,
    PK_ESCAPE,
    PK_ENTER,
    PK_DELETE,
    PK_BACKSPACE,
    PK_HOME,
    PK_END,
    PK_PAGE_UP,
    PK_PAGE_DOWN,
    PK_INSERT,
    /* The number pad's digits, while Num Lock is on (off, they are the
     * arrows, Home, End and so on above): PK_NUM0 + the digit. */
    PK_NUM0,
    PK_NUM9 = PK_NUM0 + 9,
    /* The media keys of a keyboard, Bluetooth headphones and the like, and
     * the desktop's media controls. They reach the main window whichever
     * program has the keyboard. */
    PK_MEDIA_PLAY,
    PK_MEDIA_PAUSE,
    PK_MEDIA_PLAY_PAUSE,
    PK_MEDIA_STOP,
    PK_MEDIA_NEXT,
    PK_MEDIA_PREV,
    PK_MEDIA_SHUFFLE_ON,    /* asked for by the desktop's media controls */
    PK_MEDIA_SHUFFLE_OFF,
    PK_MEDIA_REPEAT_OFF,
    PK_MEDIA_REPEAT_LIST,
    PK_MEDIA_REPEAT_TRACK
};

/* PlatEvent.mods */
#define PMOD_SHIFT 1
#define PMOD_CTRL  2
#define PMOD_ALT   4

/* PlatEvent.flags for PEV_FILE */
#define PFILE_FIRST   1     /* first file of a batch */
#define PFILE_ENQUEUE 2     /* the sender asked not to start playback */
#define PFILE_REMOTE  4     /* sent by another instance rather than dropped */

typedef struct {
    int type;
    PlatWindow *win;
    int x, y;       /* window coordinates, in unscaled framebuffer pixels */
    int sx, sy;     /* screen coordinates, in real pixels */
    int button;     /* 1 = left, 2 = middle, 3 = right */
    int wheel;      /* PEV_WHEEL: 1 = away from the user, -1 = towards */
    int key;
    int mods;       /* PMOD_* held during a mouse or key event */
    int flags;      /* PFILE_*, or for PEV_ACTIVATE whether active */
    const char *path;   /* PEV_FILE; valid until the next plat_poll_event() */
    char text[8];       /* PEV_TEXT: the character as UTF-8 */
} PlatEvent;

/* Magnification is given in percent. A w*h framebuffer is shown at
 * PLAT_SCALED(w) x PLAT_SCALED(h) real pixels; both sides of the platform
 * layer use this macro so their sizes agree to the pixel. */
#define PLAT_SCALED(v, percent) (((v) * (percent) + 50) / 100)

typedef void (*PlatPathFn)(const char *path, void *user);

int  plat_init(void);
/* `save` is called when the program is about to be ended without getting
 * back to its main loop (Windows shutting down or logging off, the X
 * display gone); it must save at once, and touch no window. A request to
 * end that leaves time (SIGTERM, SIGHUP) comes as PEV_QUIT instead. */
void plat_on_forced_exit(void (*save)(void));
void plat_shutdown(void);

/* Creates a hidden, borderless, fixed-size window for a w*h layout drawn at
 * `scale` percent. A window with an owner stays above it and gets no
 * taskbar entry of its own. */
PlatWindow *plat_window_create(const char *title, int w, int h, int scale, PlatWindow *owner);
/* Creates and shows a menu-style window at a screen position. It grabs the
 * mouse, so clicks anywhere are reported relative to it until it is destroyed. */
PlatWindow *plat_popup_create(int w, int h, int scale, int sx, int sy, PlatWindow *owner);
void plat_window_destroy(PlatWindow *win);
void plat_window_show(PlatWindow *win, int visible);
/* Changes the layout size (unscaled pixels) of the window. */
void plat_window_resize(PlatWindow *win, int w, int h);
/* Shows a frame of PLAT_SCALED(w) x PLAT_SCALED(h) real pixels. The window
 * keeps a copy, and only the rows that differ from it are sent to the
 * screen, so presenting an unchanged frame costs next to nothing. */
void plat_window_present(PlatWindow *win, const uint32_t *pixels);

/* For the platform layers: the first row in which two frames of w x h
 * pixels differ, and the row after the last such; equal if they are alike. */
static inline void plat_changed_rows(const uint32_t *a, const uint32_t *b, int w, int h, int *top, int *bottom)
{
    size_t row = sizeof(uint32_t) * (size_t)w;

    *top = 0;
    *bottom = h;
    while (*top < *bottom && memcmp(a + (size_t)*top * w, b + (size_t)*top * w, row) == 0)
        ++*top;
    while (*bottom > *top && memcmp(a + (size_t)(*bottom - 1) * w, b + (size_t)(*bottom - 1) * w, row) == 0)
        --*bottom;
}
/* The same when the caller knows that nothing outside the rows from `top`
 * up to but not including `bottom` has changed since the last frame, which
 * saves looking at the rest. */
void plat_window_present_rows(PlatWindow *win, const uint32_t *pixels, int top, int bottom);
void plat_window_get_pos(PlatWindow *win, int *sx, int *sy);
void plat_window_set_pos(PlatWindow *win, int sx, int sy);
void plat_window_minimize(PlatWindow *win);
/* Gives the window a shape: mask holds one byte per real pixel of its
 * present size, row by row, non-zero where it is to be. NULL makes it a
 * rectangle again. Clicks outside the shape go to what is behind it. */
void plat_window_set_shape(PlatWindow *win, const unsigned char *mask);
/* The name the taskbar and the window switcher show for it (UTF-8). */
void plat_window_set_title(PlatWindow *win, const char *title);
/* Keeps the window above those of other programs, or stops doing so. */
void plat_window_set_above(PlatWindow *win, int above);
/* Is the window minimised (by the user, the taskbar, or the call above)?
 * Then nothing drawn into it can be seen. */
int  plat_window_minimized(PlatWindow *win);
/* Has the screen lost what the window showed, with nothing presented
 * since? Normally a PEV_EXPOSE says so; not while a dialog is open (below). */
int  plat_window_stale(PlatWindow *win);
/* Brings a visible window to the front and gives it the keyboard. */
void plat_window_focus(PlatWindow *win);

/* Returns 1 and fills *ev if an event was pending, 0 otherwise. */
int  plat_poll_event(PlatEvent *ev);
/* Blocks until an event arrives or timeout_ms elapses. */
void plat_wait(int timeout_ms);

uint32_t plat_ticks_ms(void);

/* Native dialogs. The file dialog allows several files and reports each
 * through `fn`; it returns how many were chosen. While one is open the
 * main loop is held up, so `tick` (see plat_set_dialog_tick) is called
 * every so often instead: playback goes on meanwhile. Events wait. */
void plat_set_dialog_tick(void (*tick)(void), int every_ms);
/* The folder the dialogs start in: that of the last choice. On Windows it
 * is for the folder dialog only; the file dialog's is kept by Windows. */
void plat_set_dialog_dir(const char *dir);
const char *plat_dialog_dir(void);
/* `kind` is what the dialog offers at first; all files can be shown instead. */
enum { PLAT_OPEN_MUSIC, PLAT_OPEN_SKIN, PLAT_OPEN_PRESET };
int  plat_open_files_dialog(PlatPathFn fn, void *user, int kind);
int  plat_open_folder_dialog(char *out, size_t out_size);
/* Tells the desktop what is playing, for its media controls where it has
 * any: state 0 stopped, 1 playing, 2 paused; title in UTF-8; times in
 * seconds; whether shuffle is on; repeat 0 off, 1 the list, 2 the track.
 * Cheap to call every frame. */
void plat_media_update(int state, const char *title, double position, double length, int shuffle, int repeat);

/* --- Network and threads (net_posix.c, net_win32.c) --------------------------
 * Just enough for stream.c to fetch audio over HTTP. Everything here blocks
 * and is meant to be called from a thread of its own. */
typedef struct PlatConn PlatConn;

/* Connects to a host. `secure` asks for TLS, which is provided by whatever
 * the system has (OpenSSL on Linux, loaded on demand); NULL if it cannot be
 * done, for either reason, with the reason as a few words for the user in
 * `why`. */
PlatConn *plat_net_connect(const char *host, int port, int secure, char *why, size_t why_size);
/* Where the system can only fetch a secure address as a whole (Windows):
 * sends a GET with the given extra request headers and returns a connection
 * positioned at the body, with the response's header lines in `response`.
 * NULL if that fails, with the reason in `why`; or if not available, in
 * which case plat_net_connect() is the way and `why` is left as it is. */
PlatConn *plat_https_get(const char *url, const char *request_headers, char *response, size_t response_size,
                         char *why, size_t why_size);
int  plat_net_send(PlatConn *conn, const void *data, int size);     /* 1 if all was sent */
int  plat_net_recv(PlatConn *conn, void *buffer, int size);         /* bytes; 0 at the end, < 0 on error */
/* The reason a send or recv has just failed in this thread. To be called
 * before anything else is. */
void plat_net_why(const PlatConn *conn, char *why, size_t why_size);
/* Makes a recv() that is waiting in another thread return at once. */
void plat_net_abort(PlatConn *conn);
void plat_net_close(PlatConn *conn);

/* Runs fn(arg) in a new thread that cleans up after itself. Returns 0 if
 * none could be started. */
int  plat_thread_start(void (*fn)(void *), void *arg);
void plat_sleep_ms(int ms);
/* Gives way to all other threads (1), or goes back to normal (0), for the
 * calling thread. Take no lock that others need while giving way. Does
 * nothing on Linux, whose scheduler is fair to the other threads anyway. */
void plat_thread_give_way(int on);

/* Text on the clipboard as UTF-8, for pasting. Returns 0 if there is none. */
int  plat_clipboard_text(char *out, size_t out_size);
/* Puts text (UTF-8, at most 1023 bytes) on the clipboard. */
void plat_clipboard_set(const char *text);

/* Opens a web address in the user's browser. */
void plat_open_url(const char *url);
/* Opens the folder holding a file in the file manager, with the file
 * selected where the system allows it. */
void plat_show_in_folder(const char *path);
/* Asks where to save a playlist or an equaliser preset (.eqf). Returns 0
 * if cancelled. The name comes back as typed, so it may lack an extension. */
enum { PLAT_SAVE_PLAYLIST, PLAT_SAVE_PRESET };
int  plat_save_file_dialog(char *out, size_t out_size, int kind);

int  plat_is_dir(const char *path);
/* Makes a directory, if it is not there yet. */
void plat_make_dir(const char *path);
/* Calls `fn` with the full path of every entry in a directory, in no
 * particular order. Returns 0 if it cannot be read. */
int  plat_list_dir(const char *path, PlatPathFn fn, void *user);

/* Single instance. plat_instance_send() hands the paths to an already
 * running player (bringing it to the front) and returns 1, or returns 0 if
 * there is none; the first instance then calls plat_instance_claim(). */
int  plat_instance_send(const char *const *paths, int count, int enqueue);
void plat_instance_claim(PlatWindow *main_window);

/* The desktop's display scaling in percent (100 = no scaling). Call after
 * plat_init(). */
int  plat_default_scale(void);
/* The usable area, in real pixels, of the monitor that contains (or is
 * nearest to) a screen position. With several monitors their coordinates
 * continue from one to the next and can be negative, so the area does not
 * always start at 0,0. Call after plat_init(). */
void plat_screen_rect(int sx, int sy, int *x, int *y, int *w, int *h);
/* Moves (*x, *y) to where the window manager would put a w*h window (real
 * pixels) that asked to be there, for those that keep windows on the
 * screen; elsewhere it is left alone. Windows moved together can then be
 * kept from being stopped one by one. */
void plat_window_fit(int w, int h, int *x, int *y);
/* Directory for the settings files, with a trailing separator; it is
 * created if necessary. Returns 0 if there is nowhere to store them. */
int  plat_config_dir(char *out, size_t out_size);
/* File names.
 *
 * Every path the program handles is UTF-8, on every system: the paths the
 * platform layer hands out (command line, dialogs, dropped files, directory
 * listings) and the paths it accepts. Portable code must therefore open
 * files with plat_fopen() and never with fopen(), which on Windows would
 * misread any name outside the system's legacy code page. */
FILE *plat_fopen(const char *path, const char *mode);
/* Puts the file `from` in the place of `to`, replacing any file there, as
 * nearly at once as the system allows (on Linux, after making sure the
 * contents are on the disk). Returns 1 on success. */
int  plat_replace_file(const char *from, const char *to);
int  plat_remove_file(const char *path);
/* fseek() and ftell() for files over 2 GB: on Windows a long has 32 bits
 * even in the 64-bit build. Only for files opened for reading. */
int     plat_fseek(FILE *f, int64_t offset, int whence);
int64_t plat_ftell(FILE *f);
/* Replaces argc/argv with the command line as UTF-8. The strings stay valid
 * for the life of the program. */
void plat_args(int *argc, char ***argv);
/* Turns a possibly relative path into an absolute one. Returns 0 on failure. */
int  plat_absolute_path(const char *path, char *out, size_t out_size);
#ifdef _WIN32
/* Text in the system's legacy code page ("ANSI") as UTF-8. */
void plat_ansi_to_utf8(const char *text, char *out, size_t out_size);
#endif

#endif
