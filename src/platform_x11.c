/* X11 backend. Also used on Wayland desktops through XWayland, because
 * native Wayland clients cannot position their own windows. */
#include "platform.h"

#include "icon.h"
#include "mpris.h"
#include "util.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <locale.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* From XKBlib.h: part of libX11 itself, though its header (and the many
 * it brings) is not among the few kept in third_party/x11. */
extern KeySym XkbKeycodeToKeysym(Display *display, KeyCode keycode, int group, int level);

struct PlatWindow {
    Window xwin;
    GC gc;
    XImage *image;
    uint32_t *pixels;       /* copy of the last presented frame, owned by the XImage */
    int stale;              /* the screen no longer shows that frame: send all of it */
    int w, h, scale;        /* framebuffer size and magnification in percent */
    int rw, rh;             /* window size in real pixels */
    int x, y;               /* last requested or reported position */
    int mapped, owned, popup, above;
    int minimized;              /* taken off the screen by the window manager, not by us */
    XIC input;              /* text input context, NULL if unavailable */
    PlatWindow *next;
};

/* Files waiting to be reported as PEV_FILE events. */
typedef struct {
    char *path;
    int flags;
    PlatWindow *win;
} FileEvent;

static Display *dpy;
static XIM input_method;
static PlatEvent pending;   /* an event that follows another: PEV_TEXT its key, PEV_ACTIVATE a PEV_FOCUS_OUT */
static PlatWindow *windows;
static PlatWindow *main_window;     /* receives the media keys */
static char clipboard_text[1024];   /* what plat_clipboard_set() put there */

/* Media keys. Where the desktop has media controls (MPRIS, see mpris.c) it
 * owns the keys and passes them on, and that is the only route used, since
 * listening for the keys as well would act on each press twice. Without
 * one, the keys are grabbed from the X server directly. */
#define MEDIA_QUEUE 8
static int media_keys[MEDIA_QUEUE], media_count;
static int have_mpris;
static const struct { KeySym sym; int key; } media_syms[] = {      /* from XF86keysym.h */
    { 0x1008FF14, PK_MEDIA_PLAY_PAUSE },    /* XF86AudioPlay: the play/pause key */
    { 0x1008FF31, PK_MEDIA_PAUSE },         /* XF86AudioPause */
    { 0x1008FF15, PK_MEDIA_STOP },          /* XF86AudioStop */
    { 0x1008FF16, PK_MEDIA_PREV },          /* XF86AudioPrev */
    { 0x1008FF17, PK_MEDIA_NEXT },          /* XF86AudioNext */
};
#define MEDIA_SYMS ((int)(sizeof media_syms / sizeof media_syms[0]))
static Atom wm_protocols, wm_delete_window, wm_state, net_wm_state, net_wm_skip_taskbar, net_wm_above;
static Atom xdnd_aware, xdnd_enter, xdnd_position, xdnd_status, xdnd_drop, xdnd_finished;
static Atom xdnd_selection, xdnd_action_copy, xdnd_type_list, uri_list;
static Atom instance_selection, instance_command;

static FileEvent *files;
static int file_count, file_pos, file_capacity;
static char *last_path;         /* owned by the event last handed out */
static Window dnd_source;
static int dnd_accept;

static void (*forced_exit_save)(void);
static volatile sig_atomic_t quit_signalled;

static void on_quit_signal(int signo)
{
    (void)signo;
    quit_signalled = 1;     /* turned into PEV_QUIT by plat_poll_event() */
}

/* An error from the X server: a request about a window that has just gone
 * away, as a rule (another program's, in drag and drop). Xlib's own
 * handler would end the program on the spot, unsaved; it is let pass. */
static int ignore_x_error(Display *display, XErrorEvent *error)
{
    (void)display;
    (void)error;
    return 0;
}

/* The X connection is gone (the session ending, as a rule); Xlib ends the
 * program once this returns. */
static int on_x_io_error(Display *display)
{
    (void)display;
    if (forced_exit_save)
        forced_exit_save();
    return 0;
}

void plat_on_forced_exit(void (*save)(void))
{
    forced_exit_save = save;
}

int plat_init(void)
{
    char settings[1024] = "", name[64];
    unsigned long hash = 5381;
    const char *p;

    /* Typed text is decoded according to the user's locale and keyboard. */
    setlocale(LC_CTYPE, "");
    XSetLocaleModifiers("");
    dpy = XOpenDisplay(NULL);
    if (!dpy) {
        fprintf(stderr, "amplitude: cannot open X display\n");
        return 0;
    }
    XSetIOErrorHandler(on_x_io_error);
    XSetErrorHandler(ignore_x_error);
    {
        /* Logging out or shutting down sends these; poll() in plat_wait()
         * is cut short by them, as it is never restarted. */
        struct sigaction action;

        memset(&action, 0, sizeof action);
        action.sa_handler = on_quit_signal;
        sigemptyset(&action.sa_mask);
        sigaction(SIGTERM, &action, NULL);
        sigaction(SIGHUP, &action, NULL);
    }
    input_method = XOpenIM(dpy, NULL, NULL, NULL);
    wm_protocols = XInternAtom(dpy, "WM_PROTOCOLS", False);
    wm_state = XInternAtom(dpy, "WM_STATE", False);
    wm_delete_window = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    net_wm_state = XInternAtom(dpy, "_NET_WM_STATE", False);
    net_wm_skip_taskbar = XInternAtom(dpy, "_NET_WM_STATE_SKIP_TASKBAR", False);
    net_wm_above = XInternAtom(dpy, "_NET_WM_STATE_ABOVE", False);
    xdnd_aware = XInternAtom(dpy, "XdndAware", False);
    xdnd_enter = XInternAtom(dpy, "XdndEnter", False);
    xdnd_position = XInternAtom(dpy, "XdndPosition", False);
    xdnd_status = XInternAtom(dpy, "XdndStatus", False);
    xdnd_drop = XInternAtom(dpy, "XdndDrop", False);
    xdnd_finished = XInternAtom(dpy, "XdndFinished", False);
    xdnd_selection = XInternAtom(dpy, "XdndSelection", False);
    xdnd_action_copy = XInternAtom(dpy, "XdndActionCopy", False);
    xdnd_type_list = XInternAtom(dpy, "XdndTypeList", False);
    uri_list = XInternAtom(dpy, "text/uri-list", False);
    /* One player per settings directory: a second one started with different
     * settings (another user, or XDG_CONFIG_HOME pointed elsewhere) is a
     * separate player rather than a remote control for the first. */
    plat_config_dir(settings, sizeof settings);
    for (p = settings; *p; p++)
        hash = hash * 33 + (unsigned char)*p;
    snprintf(name, sizeof name, "_AMPLITUDE_INSTANCE_%08lX", hash & 0xFFFFFFFFul);
    instance_selection = XInternAtom(dpy, name, False);
    instance_command = XInternAtom(dpy, "_AMPLITUDE_COMMAND", False);
    /* GNOME starts Xwayland only when the first X client connects, and
     * publishes its scaling (Xft.dpi, below) a moment later: watch for it. */
    XSelectInput(dpy, DefaultRootWindow(dpy), PropertyChangeMask);
    return 1;
}

/* Asks the X server for the media keys wherever the keyboard is. Another
 * program may hold them already, which is reported as an error and simply
 * means we do not get them. */
static void grab_media_keys(void)
{
    static const unsigned locks[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };    /* Caps Lock, Num Lock */
    int (*previous)(Display *, XErrorEvent *) = XSetErrorHandler(ignore_x_error);
    int i;
    size_t k;

    for (i = 0; i < MEDIA_SYMS; i++) {
        KeyCode code = XKeysymToKeycode(dpy, media_syms[i].sym);

        for (k = 0; code && k < sizeof locks / sizeof locks[0]; k++)
            XGrabKey(dpy, code, locks[k], DefaultRootWindow(dpy), False, GrabModeAsync, GrabModeAsync);
    }
    XSync(dpy, False);
    XSetErrorHandler(previous);
}

static void push_media_key(int key)
{
    if (media_count < MEDIA_QUEUE)
        media_keys[media_count++] = key;
}

static void on_mpris_command(int command)
{
    switch (command) {
    case MPRIS_PLAY:       push_media_key(PK_MEDIA_PLAY); break;
    case MPRIS_PAUSE:      push_media_key(PK_MEDIA_PAUSE); break;
    case MPRIS_PLAY_PAUSE: push_media_key(PK_MEDIA_PLAY_PAUSE); break;
    case MPRIS_STOP:       push_media_key(PK_MEDIA_STOP); break;
    case MPRIS_NEXT:       push_media_key(PK_MEDIA_NEXT); break;
    case MPRIS_PREVIOUS:   push_media_key(PK_MEDIA_PREV); break;
    case MPRIS_SHUFFLE_ON:  push_media_key(PK_MEDIA_SHUFFLE_ON); break;
    case MPRIS_SHUFFLE_OFF: push_media_key(PK_MEDIA_SHUFFLE_OFF); break;
    case MPRIS_REPEAT_OFF:   push_media_key(PK_MEDIA_REPEAT_OFF); break;
    case MPRIS_REPEAT_LIST:  push_media_key(PK_MEDIA_REPEAT_LIST); break;
    case MPRIS_REPEAT_TRACK: push_media_key(PK_MEDIA_REPEAT_TRACK); break;
    case MPRIS_RAISE:
        if (main_window)
            XRaiseWindow(dpy, main_window->xwin);
        break;
    case MPRIS_QUIT:
        push_media_key(-1);     /* stands for PEV_QUIT, see plat_poll_event() */
        break;
    }
}

void plat_media_update(int state, const char *title, double position, double length, int shuffle, int repeat)
{
    if (have_mpris)
        mpris_update(state, title, position, length, shuffle, repeat);
}

void plat_shutdown(void)
{
    if (have_mpris)
        mpris_shutdown();
    have_mpris = 0;
    main_window = NULL;
    while (windows)
        plat_window_destroy(windows);
    if (input_method)
        XCloseIM(input_method);
    input_method = NULL;
    if (dpy)
        XCloseDisplay(dpy);
    dpy = NULL;
    for (; file_pos < file_count; file_pos++)
        free(files[file_pos].path);
    free(files);
    free(last_path);
    files = NULL;
    last_path = NULL;
    file_count = file_pos = file_capacity = 0;
}

/* --- Windows ---------------------------------------------------------------- */

/* (Re)creates the image buffer for the window's current size. */
static void make_image(PlatWindow *win)
{
    int screen = DefaultScreen(dpy);

    if (win->image) {
        win->image->data = NULL;    /* owned by us, not by XDestroyImage */
        XDestroyImage(win->image);
    }
    free(win->pixels);
    win->rw = PLAT_SCALED(win->w, win->scale);
    win->rh = PLAT_SCALED(win->h, win->scale);
    win->pixels = malloc(sizeof(uint32_t) * win->rw * win->rh);
    win->stale = 1;
    win->image = XCreateImage(dpy, DefaultVisual(dpy, screen), DefaultDepth(dpy, screen), ZPixmap, 0,
                              (char *)win->pixels, win->rw, win->rh, 32, 0);
}

/* Window managers read these when the window is mapped or resized. */
static void set_size_hints(PlatWindow *win)
{
    XSizeHints *size = XAllocSizeHints();

    size->flags = PMinSize | PMaxSize | PPosition | USPosition;
    size->x = win->x;
    size->y = win->y;
    size->min_width = size->max_width = win->rw;
    size->min_height = size->max_height = win->rh;
    XSetWMNormalHints(dpy, win->xwin, size);
    XFree(size);
}

/* _NET_WM_ICON: width, height, then ARGB pixels, one per long. */
static void set_icon(PlatWindow *win)
{
    static unsigned long data[2 + APP_ICON_SIZE * APP_ICON_SIZE];
    int i;

    data[0] = data[1] = APP_ICON_SIZE;
    for (i = 0; i < APP_ICON_SIZE * APP_ICON_SIZE; i++)
        data[2 + i] = app_icon[i];
    XChangeProperty(dpy, win->xwin, XInternAtom(dpy, "_NET_WM_ICON", False), XA_CARDINAL, 32,
                    PropModeReplace, (unsigned char *)data, 2 + APP_ICON_SIZE * APP_ICON_SIZE);
}

static PlatWindow *create_window(const char *title, int w, int h, int scale, int x, int y,
                                 PlatWindow *owner, int popup)
{
    /* _MOTIF_WM_HINTS with decorations = 0 asks the window manager for a
     * borderless window while keeping it managed (taskbar, focus, etc.). */
    struct { unsigned long flags, functions, decorations; long input_mode; unsigned long status; }
        motif = { 2, 0, 0, 0, 0 };
    int screen = DefaultScreen(dpy);
    long version = 5, pid = (long)getpid();
    XClassHint *cls;
    Atom motif_atom;
    PlatWindow *win = calloc(1, sizeof *win);

    if (!win)
        return NULL;
    win->w = w;
    win->h = h;
    win->scale = scale;
    win->x = x;
    win->y = y;
    win->owned = owner != NULL;
    win->popup = popup;
    win->xwin = XCreateSimpleWindow(dpy, RootWindow(dpy, screen), x, y, PLAT_SCALED(w, scale),
                                    PLAT_SCALED(h, scale), 0, 0, 0);
    win->gc = XCreateGC(dpy, win->xwin, 0, NULL);
    make_image(win);

    XSelectInput(dpy, win->xwin, ExposureMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                                 KeyPressMask | StructureNotifyMask | PropertyChangeMask | FocusChangeMask);
    win->next = windows;
    windows = win;
    XChangeProperty(dpy, win->xwin, XInternAtom(dpy, "_NET_WM_PID", False), XA_CARDINAL, 32,
                    PropModeReplace, (unsigned char *)&pid, 1);

    if (popup) {
        /* Override-redirect windows bypass the window manager entirely. */
        XSetWindowAttributes attrs;

        attrs.override_redirect = True;
        XChangeWindowAttributes(dpy, win->xwin, CWOverrideRedirect, &attrs);
        XMapRaised(dpy, win->xwin);
        XGrabPointer(dpy, win->xwin, False, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                     GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
        win->mapped = 1;
        return win;
    }

    if (input_method)
        win->input = XCreateIC(input_method, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
                               XNClientWindow, win->xwin, XNFocusWindow, win->xwin, NULL);
    XStoreName(dpy, win->xwin, title);
    XSetWMProtocols(dpy, win->xwin, &wm_delete_window, 1);
    motif_atom = XInternAtom(dpy, "_MOTIF_WM_HINTS", False);
    XChangeProperty(dpy, win->xwin, motif_atom, motif_atom, 32, PropModeReplace,
                    (unsigned char *)&motif, 5);
    XChangeProperty(dpy, win->xwin, xdnd_aware, XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)&version, 1);
    if (owner)
        XSetTransientForHint(dpy, win->xwin, owner->xwin);
    set_icon(win);

    cls = XAllocClassHint();
    cls->res_name = cls->res_class = (char *)"amplitude";
    XSetClassHint(dpy, win->xwin, cls);
    XFree(cls);
    return win;
}

PlatWindow *plat_window_create(const char *title, int w, int h, int scale, PlatWindow *owner)
{
    return create_window(title, w, h, scale, 100, 100, owner, 0);
}

PlatWindow *plat_popup_create(int w, int h, int scale, int sx, int sy, PlatWindow *owner)
{
    return create_window("", w, h, scale, sx, sy, owner, 1);
}

void plat_window_destroy(PlatWindow *win)
{
    PlatWindow **p;

    for (p = &windows; *p; p = &(*p)->next) {
        if (*p == win) {
            *p = win->next;
            break;
        }
    }
    if (win == main_window)
        main_window = NULL;
    if (win->popup)
        XUngrabPointer(dpy, CurrentTime);
    if (win->input)
        XDestroyIC(win->input);
    win->image->data = NULL;    /* owned by us, not by XDestroyImage */
    XDestroyImage(win->image);
    XFreeGC(dpy, win->gc);
    XDestroyWindow(dpy, win->xwin);
    XFlush(dpy);
    free(win->pixels);
    free(win);
}

void plat_window_show(PlatWindow *win, int visible)
{
    if (visible == win->mapped)
        return;
    win->mapped = visible;
    if (!visible) {
        XWithdrawWindow(dpy, win->xwin, DefaultScreen(dpy));
        return;
    }
    set_size_hints(win);
    {
        /* The state a window starts in is set before it is mapped; the
         * window manager takes it over from there. */
        Atom state[2];
        int count = 0;

        if (win->owned)
            state[count++] = net_wm_skip_taskbar;
        if (win->above)
            state[count++] = net_wm_above;
        XChangeProperty(dpy, win->xwin, net_wm_state, XA_ATOM, 32, PropModeReplace,
                        (unsigned char *)state, count);
    }
    XMapWindow(dpy, win->xwin);
    XMoveWindow(dpy, win->xwin, win->x, win->y);
}

void plat_window_resize(PlatWindow *win, int w, int h)
{
    win->w = w;
    win->h = h;
    make_image(win);
    set_size_hints(win);
    XResizeWindow(dpy, win->xwin, win->rw, win->rh);
}

void plat_window_present(PlatWindow *win, const uint32_t *pixels)
{
    plat_window_present_rows(win, pixels, 0, win->rh);
}

void plat_window_present_rows(PlatWindow *win, const uint32_t *pixels, int top, int bottom)
{
    if (win->stale) {       /* the screen has lost what we sent: all of it again */
        top = 0;
        bottom = win->rh;
    } else {
        int first = top < 0 ? 0 : top, rows = (bottom > win->rh ? win->rh : bottom) - first;

        if (rows <= 0)
            return;
        plat_changed_rows(win->pixels + (size_t)first * win->rw, pixels + (size_t)first * win->rw, win->rw, rows,
                          &top, &bottom);
        top += first;
        bottom += first;
    }
    if (top == bottom)
        return;
    memcpy(win->pixels + (size_t)top * win->rw, pixels + (size_t)top * win->rw,
           sizeof(uint32_t) * win->rw * (size_t)(bottom - top));
    XPutImage(dpy, win->xwin, win->gc, win->image, 0, top, 0, top, win->rw, bottom - top);
    XFlush(dpy);
    win->stale = 0;
}

void plat_window_get_pos(PlatWindow *win, int *sx, int *sy)
{
    /* Asking the server directly would race with the window manager, which
     * applies moves asynchronously; ConfigureNotify keeps these up to date. */
    *sx = win->x;
    *sy = win->y;
}

static unsigned char *read_property(Window xwin, Atom property, int delete, unsigned long *count,
                                    Atom *type, int *format);

/* Does the window manager take requests of this kind (_NET_SUPPORTED)? */
static int wm_supports(Atom request)
{
    unsigned long count = 0, i;
    Atom type;
    int format, found = 0;
    unsigned char *data = read_property(DefaultRootWindow(dpy), XInternAtom(dpy, "_NET_SUPPORTED", False), False,
                                        &count, &type, &format);

    for (i = 0; data && format == 32 && i < count; i++)
        found |= ((const Atom *)data)[i] == request;
    if (data)
        XFree(data);
    return found;
}

/* The window manager is asked to move the window, where it can be. KDE's
 * lets no window that moves by itself leave the screen, and stops each one
 * separately: of docked windows dragged past an edge, the first stayed
 * there and the others slid over it. */
void plat_window_set_pos(PlatWindow *win, int sx, int sy)
{
    static Atom move;
    static int supported;
    XEvent request;

    win->x = sx;
    win->y = sy;
    if (!win->mapped)
        return;
    if (!move) {
        move = XInternAtom(dpy, "_NET_MOVERESIZE_WINDOW", False);
        supported = wm_supports(move);
    }
    if (!supported) {
        XMoveWindow(dpy, win->xwin, sx, sy);
        return;
    }
    memset(&request, 0, sizeof request);
    request.xclient.type = ClientMessage;
    request.xclient.window = win->xwin;
    request.xclient.message_type = move;
    request.xclient.format = 32;
    request.xclient.data.l[0] = StaticGravity | 1 << 8 | 1 << 9 | 1 << 12;     /* x and y given; from an application */
    request.xclient.data.l[1] = sx;
    request.xclient.data.l[2] = sy;
    XSendEvent(dpy, DefaultRootWindow(dpy), False, SubstructureRedirectMask | SubstructureNotifyMask, &request);
}

int plat_window_minimized(PlatWindow *win)
{
    return win->minimized;
}

int plat_window_stale(PlatWindow *win)
{
    return win->stale;
}

/* A mapped window asks the window manager (EWMH _NET_WM_STATE). */
static void request_state(Window xwin, Atom state, int on)
{
    XEvent request;

    memset(&request, 0, sizeof request);
    request.xclient.type = ClientMessage;
    request.xclient.window = xwin;
    request.xclient.message_type = net_wm_state;
    request.xclient.format = 32;
    request.xclient.data.l[0] = on ? 1 : 0;     /* _NET_WM_STATE_ADD / _REMOVE */
    request.xclient.data.l[1] = (long)state;
    request.xclient.data.l[3] = 1;                 /* from an application */
    XSendEvent(dpy, DefaultRootWindow(dpy), False, SubstructureRedirectMask | SubstructureNotifyMask, &request);
    XFlush(dpy);
}

static void request_above(PlatWindow *win, int above)
{
    request_state(win->xwin, net_wm_above, above);
}

void plat_window_set_above(PlatWindow *win, int above)
{
    win->above = above;
    if (win->mapped)
        request_above(win, above);     /* otherwise plat_window_show() sets it */
}

/* The Shape extension, loaded when first needed, as Xinerama is below. */
void plat_window_set_shape(PlatWindow *win, const unsigned char *mask)
{
    enum { SHAPE_BOUNDING = 0, SHAPE_SET = 0, UNSORTED = 0 };
    static int tried;
    static void (*combine_rectangles)(Display *, Window, int, int, int, XRectangle *, int, int, int);
    static void (*combine_mask)(Display *, Window, int, int, int, Pixmap, int);
    XRectangle *rects = NULL;
    int count = 0, capacity = 0, y, next, x, from;

    if (!tried) {
        void *library = dlopen("libXext.so.6", RTLD_NOW);

        tried = 1;
        if (library) {
            *(void **)&combine_rectangles = dlsym(library, "XShapeCombineRectangles");
            *(void **)&combine_mask = dlsym(library, "XShapeCombineMask");
            if (!combine_rectangles || !combine_mask)
                combine_rectangles = NULL;
        }
    }
    if (!combine_rectangles)
        return;
    if (!mask) {
        combine_mask(dpy, win->xwin, SHAPE_BOUNDING, 0, 0, None, SHAPE_SET);
        return;
    }
    /* Rows alike go together, as one band of rectangles. */
    for (y = 0; y < win->rh; y = next) {
        const unsigned char *row = mask + (size_t)y * win->rw;

        for (next = y + 1; next < win->rh && memcmp(mask + (size_t)next * win->rw, row, (size_t)win->rw) == 0; next++)
            ;
        for (x = 0; x < win->rw;) {
            if (!row[x]) {
                x++;
                continue;
            }
            for (from = x; x < win->rw && row[x]; x++)
                ;
            if (count == capacity) {
                XRectangle *grown = realloc(rects, sizeof *rects * (size_t)(capacity = capacity ? capacity * 2 : 64));

                if (!grown) {
                    free(rects);
                    return;
                }
                rects = grown;
            }
            rects[count].x = (short)from;
            rects[count].y = (short)y;
            rects[count].width = (unsigned short)(x - from);
            rects[count].height = (unsigned short)(next - y);
            count++;
        }
    }
    combine_rectangles(dpy, win->xwin, SHAPE_BOUNDING, 0, 0, rects, count, SHAPE_SET, UNSORTED);
    free(rects);
}

void plat_window_set_title(PlatWindow *win, const char *title)
{
    /* The UTF-8 name that desktops read, and the old one (Latin-1) for
     * window managers that read only that: the same, if it is ASCII. */
    const unsigned char *p;

    XChangeProperty(dpy, win->xwin, XInternAtom(dpy, "_NET_WM_NAME", False), XInternAtom(dpy, "UTF8_STRING", False), 8,
                    PropModeReplace, (const unsigned char *)title, (int)strlen(title));
    for (p = (const unsigned char *)title; *p && *p < 0x80; p++)
        ;
    XStoreName(dpy, win->xwin, *p ? "Amplitude" : title);
}

void plat_window_minimize(PlatWindow *win)
{
    XIconifyWindow(dpy, win->xwin, DefaultScreen(dpy));
}

static void request_focus(Window xwin)
{
    /* Ask the window manager rather than grabbing focus ourselves, which
     * is an error while the window is still being mapped. */
    XEvent request;

    memset(&request, 0, sizeof request);
    request.xclient.type = ClientMessage;
    request.xclient.window = xwin;
    request.xclient.message_type = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);
    request.xclient.format = 32;
    request.xclient.data.l[0] = 1;      /* from an application */
    XSendEvent(dpy, DefaultRootWindow(dpy), False, SubstructureNotifyMask | SubstructureRedirectMask,
               &request);
    XRaiseWindow(dpy, xwin);
}

void plat_window_focus(PlatWindow *win)
{
    request_focus(win->xwin);
}

static PlatWindow *find_window(Window xwin)
{
    PlatWindow *win;

    for (win = windows; win; win = win->next)
        if (win->xwin == xwin)
            return win;
    return NULL;
}

/* --- File events: drag and drop, and files sent by another instance --------- */

static void push_file(const char *path, size_t len, int flags, PlatWindow *win)
{
    char *copy = malloc(len + 1);

    if (file_count == file_capacity) {
        int capacity = file_capacity ? file_capacity * 2 : 16;
        FileEvent *grown = realloc(files, sizeof *files * capacity);

        if (!grown) {
            free(copy);
            return;
        }
        files = grown;
        file_capacity = capacity;
    }
    if (!copy)
        return;
    memcpy(copy, path, len);
    copy[len] = '\0';
    files[file_count].path = copy;
    files[file_count].flags = flags;
    files[file_count].win = win;
    file_count++;
}

static int hex_digit(int ch)
{
    return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 :
           ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
}

/* text/uri-list: one "file://host/path" per line, percent-encoded. */
static void push_uri_list(char *text, PlatWindow *win)
{
    char *line = text, *end;
    int first = 1;

    for (; *line; line = end) {
        char *src, *dst;

        end = line + strcspn(line, "\r\n");
        while (*end == '\r' || *end == '\n')
            *end++ = '\0';
        if (strncmp(line, "file://", 7) != 0)
            continue;
        src = strchr(line + 7, '/');    /* skip the optional host name */
        if (!src)
            continue;
        for (dst = line; *src; src++) {
            if (src[0] == '%' && hex_digit(src[1]) >= 0 && hex_digit(src[2]) >= 0) {
                *dst++ = (char)(hex_digit(src[1]) * 16 + hex_digit(src[2]));
                src += 2;
            } else {
                *dst++ = *src;
            }
        }
        push_file(line, (size_t)(dst - line), first ? PFILE_FIRST : 0, win);
        first = 0;
    }
}

static void send_dnd_message(PlatWindow *win, Atom type, long l1, long l4)
{
    XEvent reply;

    memset(&reply, 0, sizeof reply);
    reply.xclient.type = ClientMessage;
    reply.xclient.display = dpy;
    reply.xclient.window = dnd_source;
    reply.xclient.message_type = type;
    reply.xclient.format = 32;
    reply.xclient.data.l[0] = (long)win->xwin;
    reply.xclient.data.l[1] = l1;
    reply.xclient.data.l[type == xdnd_finished ? 2 : 4] = l4;
    XSendEvent(dpy, dnd_source, False, NoEventMask, &reply);
    XFlush(dpy);
}

/* Reads a whole window property as bytes (NUL-terminated). Caller XFree()s. */
static unsigned char *read_property(Window xwin, Atom property, int delete, unsigned long *count,
                                    Atom *type, int *format)
{
    unsigned char *data = NULL;
    unsigned long remaining;

    if (XGetWindowProperty(dpy, xwin, property, 0, 1 << 22, delete, AnyPropertyType, type, format,
                           count, &remaining, &data) != Success)
        return NULL;
    return data;
}

static void handle_dnd(PlatWindow *win, XClientMessageEvent *msg)
{
    if (msg->message_type == xdnd_enter) {
        unsigned long count = 3, i;
        Atom *types = (Atom *)&msg->data.l[2], type;
        unsigned char *list = NULL;
        int format;

        dnd_source = (Window)msg->data.l[0];
        dnd_accept = 0;
        if (msg->data.l[1] & 1) {       /* more than three types: ask the source */
            list = read_property(dnd_source, xdnd_type_list, False, &count, &type, &format);
            types = (Atom *)list;
            if (!list || type != XA_ATOM || format != 32 || !count)
                dnd_accept = 1;
        }
        for (i = 0; types && i < count; i++)
            if (types[i] == uri_list)
                dnd_accept = 1;
        if (list)
            XFree(list);
    } else if (msg->message_type == xdnd_position) {
        send_dnd_message(win, xdnd_status, dnd_accept, dnd_accept ? (long)xdnd_action_copy : 0);
    } else if (msg->message_type == xdnd_drop) {
        if (dnd_accept)
            XConvertSelection(dpy, xdnd_selection, uri_list, xdnd_selection, win->xwin,
                              (Time)msg->data.l[2]);
        else
            send_dnd_message(win, xdnd_finished, 0, 0);
    }
}

/* Another instance appended "<flags byte><path>\0" records to our window. */
static void handle_instance_command(PlatWindow *win)
{
    unsigned long count, pos = 0;
    Atom type;
    int format, first = 1;
    unsigned char *data = read_property(win->xwin, instance_command, True, &count, &type, &format);

    if (!data)
        return;
    while (pos < count) {
        size_t len = strlen((char *)data + pos + 1);

        if (len)
            push_file((char *)data + pos + 1, len,
                      PFILE_REMOTE | (first ? PFILE_FIRST : 0) | (data[pos] == 'E' ? PFILE_ENQUEUE : 0), win);
        first = 0;
        pos += len + 2;
    }
    XFree(data);
    XRaiseWindow(dpy, win->xwin);
}

int plat_instance_send(const char *const *paths, int count, int enqueue)
{
    Window owner = XGetSelectionOwner(dpy, instance_selection);
    int i;

    if (owner == None)
        return 0;
    if (!count)     /* nothing to play: an empty record just raises the window */
        XChangeProperty(dpy, owner, instance_command, XA_STRING, 8, PropModeAppend,
                        (const unsigned char *)"P", 2);
    for (i = 0; i < count; i++) {
        size_t len = strlen(paths[i]);
        char *record = malloc(len + 2);

        if (!record)
            break;
        record[0] = enqueue ? 'E' : 'P';
        memcpy(record + 1, paths[i], len + 1);
        XChangeProperty(dpy, owner, instance_command, XA_STRING, 8, PropModeAppend,
                        (unsigned char *)record, (int)len + 2);
        free(record);
    }
    XFlush(dpy);
    return 1;
}

void plat_instance_claim(PlatWindow *window)
{
    static int media_ready;

    XSetSelectionOwner(dpy, instance_selection, window->xwin, CurrentTime);
    /* Being the player is also when the media keys become ours. This runs
     * again when the windows are rebuilt at another size; once is enough. */
    main_window = window;
    if (!media_ready) {
        media_ready = 1;
        have_mpris = mpris_init();
        if (!have_mpris)
            grab_media_keys();
    }
}

/* --- Events ----------------------------------------------------------------- */

static int translate_key(XKeyEvent *xkey)
{
    KeySym sym = XLookupKeysym(xkey, 0), digit = XLookupKeysym(xkey, 1);

    /* A key of the number pad gives its digit as its second sign, with
     * Num Lock (as a rule the second modifier) on. */
    if (digit >= XK_KP_0 && digit <= XK_KP_9 && (xkey->state & Mod2Mask))
        return PK_NUM0 + (int)(digit - XK_KP_0);

    switch (sym) {
    case XK_Left:   return PK_LEFT;
    case XK_Right:  return PK_RIGHT;
    case XK_Up:     return PK_UP;
    case XK_Down:   return PK_DOWN;
    case XK_Escape: return PK_ESCAPE;
    case XK_Return:
    case XK_KP_Enter: return PK_ENTER;
    case XK_Delete: return PK_DELETE;
    case XK_BackSpace: return PK_BACKSPACE;
    case XK_Home:
    case XK_KP_Home: return PK_HOME;
    case XK_End:
    case XK_KP_End: return PK_END;
    case XK_Prior:
    case XK_KP_Prior: return PK_PAGE_UP;
    case XK_Next:
    case XK_KP_Next: return PK_PAGE_DOWN;
    case XK_Insert:
    case XK_KP_Insert: return PK_INSERT;
    }
    if (sym >= XK_a && sym <= XK_z)
        return (int)(sym - XK_a) + 'A';
    if (sym >= XK_space && sym <= XK_asciitilde)
        return (int)sym;
    /* A letter of another alphabet: the first keyboard layout is Cyrillic,
     * Greek or the like. The key's letter in a Latin layout, if one is set
     * up too, so that the shortcuts work as they do on Windows. */
    if (sym > 0xFF) {
        int group;

        for (group = 1; group < 4; group++) {
            KeySym other = XkbKeycodeToKeysym(xkey->display, (KeyCode)xkey->keycode, group, 0);

            if (other >= XK_a && other <= XK_z)
                return (int)(other - XK_a) + 'A';
        }
    }
    return 0;
}

/* Another program pastes what plat_clipboard_set() put on the clipboard:
 * it names the kind of text it wants, or first asks which there are. */
static void give_clipboard(const XSelectionRequestEvent *request)
{
    Atom utf8 = XInternAtom(dpy, "UTF8_STRING", False), targets = XInternAtom(dpy, "TARGETS", False);
    Atom kinds[2], property = request->property != None ? request->property : request->target;
    XEvent reply;

    kinds[0] = targets;
    kinds[1] = utf8;
    if (request->selection != XInternAtom(dpy, "CLIPBOARD", False))
        property = None;
    else if (request->target == targets)
        XChangeProperty(dpy, request->requestor, property, XA_ATOM, 32, PropModeReplace, (unsigned char *)kinds, 2);
    else if (request->target == utf8)
        XChangeProperty(dpy, request->requestor, property, utf8, 8, PropModeReplace,
                        (unsigned char *)clipboard_text, (int)strlen(clipboard_text));
    else
        property = None;        /* not to be had */
    memset(&reply, 0, sizeof reply);
    reply.xselection.type = SelectionNotify;
    reply.xselection.requestor = request->requestor;
    reply.xselection.selection = request->selection;
    reply.xselection.target = request->target;
    reply.xselection.property = property;
    reply.xselection.time = request->time;
    XSendEvent(dpy, request->requestor, False, NoEventMask, &reply);
}

/* Works out what character, if any, a key press types, and queues it as a
 * PEV_TEXT event to follow the key event. */
static void queue_text(PlatWindow *win, XKeyEvent *xkey)
{
    char buffer[16];
    KeySym sym;
    Status status;
    int len;

    if (xkey->state & (ControlMask | Mod1Mask))
        return;
    if (win->input) {
        len = Xutf8LookupString(win->input, xkey, buffer, sizeof buffer - 1, &sym, &status);
        if (status != XLookupChars && status != XLookupBoth)
            return;
    } else {
        /* No input method: Latin-1 only, converted to UTF-8 by hand. */
        unsigned char latin1;

        len = XLookupString(xkey, buffer, 1, &sym, NULL);
        latin1 = (unsigned char)buffer[0];
        if (len == 1 && latin1 >= 0x80) {
            buffer[0] = (char)(0xC0 | latin1 >> 6);
            buffer[1] = (char)(0x80 | (latin1 & 0x3F));
            len = 2;
        }
    }
    if (len <= 0 || len >= (int)sizeof pending.text || (unsigned char)buffer[0] < 0x20 || buffer[0] == 0x7F)
        return;
    memset(&pending, 0, sizeof pending);
    pending.type = PEV_TEXT;
    pending.win = win;
    memcpy(pending.text, buffer, (size_t)len);
}

static int translate_mods(unsigned state)
{
    return (state & ShiftMask ? PMOD_SHIFT : 0) | (state & ControlMask ? PMOD_CTRL : 0) |
           (state & Mod1Mask ? PMOD_ALT : 0);
}

int plat_poll_event(PlatEvent *ev)
{
    for (;;) {
        XEvent xev;

        if (quit_signalled && main_window) {
            quit_signalled = 0;
            memset(ev, 0, sizeof *ev);
            ev->win = main_window;
            ev->type = PEV_QUIT;
            return 1;
        }
        if (pending.type) {
            *ev = pending;
            pending.type = PEV_NONE;
            return 1;
        }
        /* What the desktop's media controls asked for */
        if (have_mpris && !media_count)
            mpris_poll(on_mpris_command);
        if (media_count && main_window) {
            int key = media_keys[0];

            memmove(media_keys, media_keys + 1, sizeof media_keys[0] * (size_t)--media_count);
            memset(ev, 0, sizeof *ev);
            ev->win = main_window;
            ev->type = key < 0 ? PEV_QUIT : PEV_KEY_DOWN;
            ev->key = key < 0 ? 0 : key;
            return 1;
        }
        /* Queued files first, one per call. */
        if (file_pos < file_count) {
            memset(ev, 0, sizeof *ev);
            free(last_path);
            last_path = files[file_pos].path;
            ev->type = PEV_FILE;
            ev->win = files[file_pos].win;
            ev->flags = files[file_pos].flags;
            ev->path = last_path;
            if (++file_pos == file_count)
                file_pos = file_count = 0;
            return 1;
        }
        if (!XPending(dpy))
            return 0;

        XNextEvent(dpy, &xev);
        if (XFilterEvent(&xev, None))
            continue;       /* consumed by the input method */
        memset(ev, 0, sizeof *ev);
        /* A grabbed media key is reported on the root window. */
        if (xev.type == KeyPress && xev.xany.window == DefaultRootWindow(dpy)) {
            KeySym sym = XLookupKeysym(&xev.xkey, 0);
            int i;

            for (i = 0; i < MEDIA_SYMS; i++)
                if (media_syms[i].sym == sym)
                    push_media_key(media_syms[i].key);
            continue;
        }
        if (xev.type == PropertyNotify && xev.xany.window == DefaultRootWindow(dpy)) {
            if (xev.xproperty.atom == XA_RESOURCE_MANAGER && main_window) {
                ev->type = PEV_SCALE;
                ev->win = main_window;
                return 1;
            }
            continue;
        }
        ev->win = find_window(xev.xany.window);
        if (!ev->win)
            continue;

        switch (xev.type) {
        case ConfigureNotify:
            /* Only synthetic events carry root coordinates; real ones are
             * relative to the window manager's frame. */
            if (xev.xconfigure.send_event) {
                ev->win->x = xev.xconfigure.x;
                ev->win->y = xev.xconfigure.y;
            } else {
                Window child;

                XTranslateCoordinates(dpy, ev->win->xwin, DefaultRootWindow(dpy), 0, 0,
                                      &ev->win->x, &ev->win->y, &child);
            }
            break;
        case FocusOut:
            /* The popup menu holds the pointer so as to see clicks outside
             * it and close; but under Wayland (and on some desktops) a
             * click on another program's window never reaches us. Losing
             * the keyboard focus is what remains to go by. (Focus that only
             * moves because of a grab does not count.) */
            if (xev.xfocus.mode != NotifyGrab && xev.xfocus.mode != NotifyUngrab &&
                xev.xfocus.detail != NotifyInferior && xev.xfocus.detail != NotifyPointer) {
                ev->type = PEV_FOCUS_OUT;
                memset(&pending, 0, sizeof pending);
                pending.type = PEV_ACTIVATE;
                pending.win = ev->win;
                return 1;
            }
            break;
        case FocusIn:
            if (xev.xfocus.mode != NotifyGrab && xev.xfocus.mode != NotifyUngrab &&
                xev.xfocus.detail != NotifyInferior && xev.xfocus.detail != NotifyPointer) {
                ev->type = PEV_ACTIVATE;
                ev->flags = 1;
                return 1;
            }
            break;
        case ClientMessage:
            if (xev.xclient.message_type == wm_protocols &&
                (Atom)xev.xclient.data.l[0] == wm_delete_window) {
                ev->type = PEV_QUIT;
                return 1;
            }
            handle_dnd(ev->win, &xev.xclient);
            break;
        case SelectionRequest:
            give_clipboard(&xev.xselectionrequest);
            break;
        case SelectionNotify:
            /* Only a drop's: a paste answered too late for
             * plat_clipboard_text() is not one. */
            if (xev.xselection.selection != xdnd_selection)
                break;
            if (xev.xselection.property != None) {
                unsigned long count;
                Atom type;
                int format;
                unsigned char *data = read_property(ev->win->xwin, xev.xselection.property, True,
                                                    &count, &type, &format);

                if (data) {
                    push_uri_list((char *)data, ev->win);
                    XFree(data);
                }
            }
            send_dnd_message(ev->win, xdnd_finished, 1, (long)xdnd_action_copy);
            break;
        case PropertyNotify:
            if (xev.xproperty.atom == instance_command && xev.xproperty.state == PropertyNewValue)
                handle_instance_command(ev->win);
            /* Minimised: most window managers unmap the window (below); the
             * others say so in WM_STATE. */
            if (xev.xproperty.atom == wm_state && xev.xproperty.state == PropertyNewValue) {
                unsigned long count = 0;
                Atom type;
                int format;
                unsigned char *state = read_property(ev->win->xwin, wm_state, False, &count, &type, &format);

                if (state && count >= 1 && format == 32)
                    ev->win->minimized = *(long *)state == IconicState;
                if (state)
                    XFree(state);
            }
            break;
        case UnmapNotify:
            if (xev.xunmap.window == ev->win->xwin && ev->win->mapped)
                ev->win->minimized = 1;     /* not our doing: the window manager put it away */
            break;
        case MapNotify:
            if (xev.xmap.window == ev->win->xwin)
                ev->win->minimized = 0;
            break;
        case Expose:
            ev->win->stale = 1;     /* the server discarded what was there */
            if (xev.xexpose.count == 0) {
                ev->type = PEV_EXPOSE;
                return 1;
            }
            break;
        case ButtonPress:
        case ButtonRelease:
            ev->mods = translate_mods(xev.xbutton.state);
            if (xev.xbutton.button > 3) {
                /* Buttons 4 and 5 are the scroll wheel. */
                if (xev.type != ButtonPress || xev.xbutton.button > 5)
                    break;
                ev->type = PEV_WHEEL;
                ev->wheel = xev.xbutton.button == 4 ? 1 : -1;
                return 1;
            }
            ev->type = xev.type == ButtonPress ? PEV_MOUSE_DOWN : PEV_MOUSE_UP;
            ev->button = xev.xbutton.button;
            /* Coordinates can be negative while a popup holds the grab. */
            ev->x = xev.xbutton.x < 0 ? -1 : xev.xbutton.x * 100 / ev->win->scale;
            ev->y = xev.xbutton.y < 0 ? -1 : xev.xbutton.y * 100 / ev->win->scale;
            ev->sx = xev.xbutton.x_root;
            ev->sy = xev.xbutton.y_root;
            return 1;
        case MotionNotify:
            /* Only the most recent position matters. */
            while (XCheckTypedWindowEvent(dpy, xev.xmotion.window, MotionNotify, &xev))
                ;
            ev->type = PEV_MOUSE_MOVE;
            ev->mods = translate_mods(xev.xmotion.state);
            ev->x = xev.xmotion.x < 0 ? -1 : xev.xmotion.x * 100 / ev->win->scale;
            ev->y = xev.xmotion.y < 0 ? -1 : xev.xmotion.y * 100 / ev->win->scale;
            ev->sx = xev.xmotion.x_root;
            ev->sy = xev.xmotion.y_root;
            return 1;
        case KeyPress:
            ev->key = translate_key(&xev.xkey);
            ev->mods = translate_mods(xev.xkey.state);
            queue_text(ev->win, &xev.xkey);
            if (ev->key) {
                ev->type = PEV_KEY_DOWN;
                return 1;
            }
            break;
        }
    }
}

void plat_wait(int timeout_ms)
{
    struct pollfd fds[2];
    int count = 1;

    XFlush(dpy);
    if (XPending(dpy) || file_pos < file_count || pending.type || media_count || quit_signalled)
        return;
    fds[0].fd = ConnectionNumber(dpy);
    fds[0].events = POLLIN;
    if (have_mpris && mpris_fd() >= 0) {    /* a media key must not wait for the next frame */
        fds[1].fd = mpris_fd();
        fds[1].events = POLLIN;
        count = 2;
    }
    poll(fds, (nfds_t)count, timeout_ms);
}

uint32_t plat_ticks_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

/* --- Dialogs and the file system -------------------------------------------- */

static void (*dialog_tick)(void);
static int dialog_tick_ms;

void plat_set_dialog_tick(void (*tick)(void), int every_ms)
{
    dialog_tick = tick;
    dialog_tick_ms = every_ms;
}

/* Clicks and keys meant for the player while the helper is open are dropped,
 * as they are for a window behind a dialog on Windows. */
static void drop_input(void)
{
    XEvent xev;

    while (XCheckMaskEvent(dpy, KeyPressMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask, &xev))
        ;
}

/* The window of the helper with this process id, once the window manager
 * lists it. The first is the dialog; what it opens itself comes later. */
static Window find_dialog(long pid)
{
    Atom net_wm_pid = XInternAtom(dpy, "_NET_WM_PID", False), type;
    unsigned long count = 0, i, n;
    int format;
    Window found = None;
    unsigned char *list = read_property(DefaultRootWindow(dpy), XInternAtom(dpy, "_NET_CLIENT_LIST", False), False,
                                        &count, &type, &format);

    for (i = 0; list && format == 32 && i < count && !found; i++) {
        Window xwin = ((Window *)list)[i];
        unsigned char *owner = read_property(xwin, net_wm_pid, False, &n, &type, &format);

        if (owner && n && format == 32 && *(long *)owner == pid)
            found = xwin;
        if (owner)
            XFree(owner);
        format = 32;
    }
    if (list)
        XFree(list);
    return found;
}

/* While the helper is open: what the server has asked to be shown again
 * is noted (the windows' other events wait), and the player plays on. */
static void dialog_wait(long pid, Window *dialog)
{
    PlatWindow *win;
    Window focus;
    XEvent xev;
    int revert;

    while (XCheckTypedEvent(dpy, Expose, &xev)) {
        win = find_window(xev.xany.window);
        if (win)
            win->stale = 1;
    }
    drop_input();
    /* The dialog is another program's: made the player's own here, it stays
     * in front of the player and gets the focus back when that is clicked. */
    if (!*dialog && main_window && (*dialog = find_dialog(pid)) != None) {
        XSetTransientForHint(dpy, *dialog, main_window->xwin);
        request_state(*dialog, XInternAtom(dpy, "_NET_WM_STATE_MODAL", False), 1);
    }
    XGetInputFocus(dpy, &focus, &revert);
    if (*dialog && find_window(focus))
        request_focus(*dialog);
    dialog_tick();
}

/* The folder of the last choice in a dialog, where the next one starts. The
 * commands below get it through the environment, which needs no quoting. */
#define DIALOG_DIR "AMPLITUDE_DIALOG_DIR"

/* The helpers, as X11 programs under Wayland too, or their windows could not
 * belong to ours; and showing the dialog themselves, which newer versions of
 * GTK leave to the desktop. The shell's process id, printed first, becomes
 * theirs. */
#define ZENITY "echo $$; exec env GDK_BACKEND='x11,*' GDK_DEBUG=no-portals zenity "
#define KDIALOG "echo $$; exec env QT_QPA_PLATFORM='xcb;wayland' kdialog "

void plat_set_dialog_dir(const char *dir)
{
    setenv(DIALOG_DIR, dir, 1);
}

const char *plat_dialog_dir(void)
{
    const char *dir = getenv(DIALOG_DIR);

    return dir ? dir : "";
}

static void remember_dialog_dir(const char *path)
{
    char dir[4096];
    char *slash;

    if (path[0] != '/' || strlen(path) >= sizeof dir)
        return;
    strcpy(dir, path);
    if (!plat_is_dir(dir)) {
        slash = strrchr(dir, '/');
        slash[slash == dir] = '\0';     /* (the root keeps its slash) */
    }
    plat_set_dialog_dir(dir);
}

/* X11 has no native dialogs, so borrow the desktop's helper tool. Each
 * command prints its process id, then one chosen path per line, when it
 * closes. Returns the number of paths. */
static int run_dialog(const char *const *commands, int command_count, PlatPathFn fn, void *user)
{
    PlatWindow *win;
    int i, count = 0;

    if (!plat_is_dir(plat_dialog_dir()))        /* none yet, or gone since */
        unsetenv(DIALOG_DIR);
    /* The helper is another program's window, which the window manager keeps
     * below windows that are always on top: they give that up meanwhile. */
    for (win = windows; win; win = win->next)
        if (win->mapped && win->above)
            request_above(win, 0);
    for (i = 0; i < command_count && !count; i++) {
        FILE *pipe = popen(commands[i], "r");
        char chunk[4096], *text = NULL, *line, *end;
        size_t size = 0;
        int status, lost = 0;
        long pid = 0;
        Window dialog = None;

        if (!pipe)
            continue;
        for (;;) {
            struct pollfd wait = { fileno(pipe), POLLIN, 0 };
            int ready = poll(&wait, 1, dialog_tick ? dialog_tick_ms : -1);
            ssize_t got;

            if (ready < 0 && errno == EINTR)
                continue;
            if (ready == 0) {
                dialog_wait(pid, &dialog);
                continue;
            }
            got = read(wait.fd, chunk, sizeof chunk);
            if (got < 0 && errno == EINTR)
                continue;
            if (got <= 0)
                break;
            if (!lost) {        /* (and without memory, read on to the end all the same) */
                char *grown = realloc(text, size + (size_t)got + 1);

                if (grown) {
                    text = grown;
                    memcpy(text + size, chunk, (size_t)got);
                    size += (size_t)got;
                    text[size] = '\0';
                    if (!pid)
                        pid = atol(text);
                } else {
                    lost = 1;
                }
            }
        }
        status = pclose(pipe);
        line = text && !lost ? strchr(text, '\n') : NULL;     /* past the process id */
        for (line = line ? line + 1 : NULL; line && line < text + size; line = end + 1) {
            end = line + strcspn(line, "\n");
            *end = '\0';
            if (end > line && end[-1] == '\r')
                end[-1] = '\0';
            if (line[0]) {
                if (!count)
                    remember_dialog_dir(line);
                fn(line, user);
                count++;
            }
        }
        free(text);
        /* A helper that ran but was cancelled must not trigger the next one. */
        if (status == 256)
            break;
    }
    drop_input();
    for (win = windows; win; win = win->next)
        if (win->mapped && win->above)
            request_above(win, 1);
    return count;
}

int plat_open_files_dialog(PlatPathFn fn, void *user, int kind)
{
    /* In the order of PLAT_OPEN_MUSIC and so on. */
    static const char *const commands[3][2] = { {
        ZENITY "--file-selection --multiple --separator='\n' --title='Add files' ${" DIALOG_DIR ":+\"--filename=$" DIALOG_DIR "/\"} 2>/dev/null",
        KDIALOG "--getopenfilename \"${" DIALOG_DIR ":-.}\" --multiple --separate-output 2>/dev/null",
    }, {
        ZENITY "--file-selection --multiple --separator='\n' --title='Load skin' ${" DIALOG_DIR ":+\"--filename=$" DIALOG_DIR "/\"}"
        " --file-filter='Skins (*.wsz) | *.wsz *.zip *.WSZ *.ZIP' --file-filter='All files | *' 2>/dev/null",
        KDIALOG "--title 'Load skin' --getopenfilename \"${" DIALOG_DIR ":-.}\" 'Skins (*.wsz *.zip *.WSZ *.ZIP);;All files (*)' --multiple --separate-output 2>/dev/null",
    }, {
        ZENITY "--file-selection --multiple --separator='\n' --title='Load preset' ${" DIALOG_DIR ":+\"--filename=$" DIALOG_DIR "/\"}"
        " --file-filter='Equaliser presets (*.eqf) | *.eqf *.q1 *.EQF *.Q1' --file-filter='All files | *' 2>/dev/null",
        KDIALOG "--title 'Load preset' --getopenfilename \"${" DIALOG_DIR ":-.}\" 'Equaliser presets (*.eqf *.q1 *.EQF *.Q1);;All files (*)' --multiple --separate-output 2>/dev/null",
    } };

    return run_dialog(commands[kind], 2, fn, user);
}

typedef struct {
    char *out;
    size_t size;
} PathBuffer;

static void copy_path(const char *path, void *user)
{
    PathBuffer *buffer = user;

    snprintf(buffer->out, buffer->size, "%s", path);
}

int plat_open_folder_dialog(char *out, size_t out_size)
{
    static const char *const commands[] = {
        ZENITY "--file-selection --directory --title='Add folder' ${" DIALOG_DIR ":+\"--filename=$" DIALOG_DIR "/\"} 2>/dev/null",
        KDIALOG "--getexistingdirectory \"${" DIALOG_DIR ":-.}\" 2>/dev/null",
    };
    PathBuffer buffer = { out, out_size };

    return run_dialog(commands, 2, copy_path, &buffer) > 0;
}

int plat_clipboard_text(char *out, size_t out_size)
{
    Atom clipboard = XInternAtom(dpy, "CLIPBOARD", False), utf8 = XInternAtom(dpy, "UTF8_STRING", False);
    Atom property = XInternAtom(dpy, "_AMPLITUDE_PASTE", False), type;
    unsigned long count = 0;
    unsigned char *data;
    XEvent xev;
    int format, waited, answered = 0;

    /* The clipboard's owner is asked to put its text on one of our windows,
     * and says so when it has. Half a second is plenty for a program that
     * is alive. */
    if (!main_window || out_size < 2)
        return 0;
    if (XGetSelectionOwner(dpy, clipboard) == main_window->xwin) {      /* our own */
        snprintf(out, out_size, "%s", clipboard_text);
        return out[0] != '\0';
    }
    XConvertSelection(dpy, clipboard, utf8, property, main_window->xwin, CurrentTime);
    XFlush(dpy);
    for (waited = 0; waited < 500 && !answered; waited += 10) {
        answered = XCheckTypedWindowEvent(dpy, main_window->xwin, SelectionNotify, &xev);
        if (!answered)
            plat_sleep_ms(10);
    }
    if (!answered || xev.xselection.property == None)
        return 0;
    data = read_property(main_window->xwin, property, True, &count, &type, &format);
    if (!data)
        return 0;
    if (count >= out_size)
        count = out_size - 1;
    memcpy(out, data, count);
    out[count] = '\0';
    XFree(data);
    return count > 0;
}

void plat_clipboard_set(const char *text)
{
    if (!main_window)
        return;
    snprintf(clipboard_text, sizeof clipboard_text, "%s", text);
    XSetSelectionOwner(dpy, XInternAtom(dpy, "CLIPBOARD", False), main_window->xwin, CurrentTime);
}

void plat_open_url(const char *url)
{
    pid_t child = fork();

    /* Forked twice, so the browser launcher is not our child and never
     * needs to be waited for. */
    if (child == 0) {
        if (fork() == 0) {
            execlp("xdg-open", "xdg-open", url, (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    if (child > 0)
        waitpid(child, NULL, 0);
}

void plat_show_in_folder(const char *path)
{
    static const char keep[] = "-._~/";
    char uri[PATH_MAX * 3 + 16], dir[PATH_MAX], arg[sizeof uri + 16];
    const unsigned char *p;
    char *slash, *u = uri + 7;
    pid_t child;

    /* The file as a file:// URI, everything but the plainest characters
     * escaped (a comma too, which would split dbus-send's array). */
    memcpy(uri, "file://", 7);
    for (p = (const unsigned char *)path; *p && u < uri + sizeof uri - 4; p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr(keep, *p))
            *u++ = (char)*p;
        else
            u += sprintf(u, "%%%02X", *p);
    }
    *u = '\0';
    snprintf(arg, sizeof arg, "array:string:%s", uri);
    snprintf(dir, sizeof dir, "%s", path);
    slash = strrchr(dir, '/');
    if (slash)
        slash[slash == dir] = '\0';    /* keep the root's own slash */
    else
        snprintf(dir, sizeof dir, ".");

    /* Most file managers (Nautilus, Dolphin, Nemo, Caja, ...) can be asked
     * over D-Bus to show the file selected; failing that, the folder is
     * opened by whatever opens folders. Forked twice, as in plat_open_url(). */
    child = fork();
    if (child == 0) {
        if (fork() == 0) {
            pid_t ask = fork();
            int status;

            if (ask == 0) {
                int null = open("/dev/null", O_WRONLY);

                if (null >= 0) {
                    dup2(null, STDOUT_FILENO);
                    dup2(null, STDERR_FILENO);
                }
                execlp("dbus-send", "dbus-send", "--session", "--print-reply", "--reply-timeout=3000",
                       "--dest=org.freedesktop.FileManager1", "--type=method_call", "/org/freedesktop/FileManager1",
                       "org.freedesktop.FileManager1.ShowItems", arg, "string:", (char *)NULL);
                _exit(127);
            }
            if (ask > 0 && waitpid(ask, &status, 0) == ask && WIFEXITED(status) && WEXITSTATUS(status) == 0)
                _exit(0);
            execlp("xdg-open", "xdg-open", dir, (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    if (child > 0)
        waitpid(child, NULL, 0);
}

int plat_save_file_dialog(char *out, size_t out_size, int kind)
{
    static const char *const commands[2][2] = { {
        ZENITY "--file-selection --save --confirm-overwrite --title='Save playlist' --filename=\"${" DIALOG_DIR ":+$" DIALOG_DIR "/}playlist.m3u8\""
        " --file-filter='Playlists (*.m3u8, *.m3u) | *.m3u8 *.m3u' --file-filter='All files | *' 2>/dev/null",
        KDIALOG "--title 'Save playlist' --getsavefilename \"${" DIALOG_DIR ":-.}/playlist.m3u8\" 'Playlists (*.m3u8 *.m3u);;All files (*)' 2>/dev/null",
    }, {
        ZENITY "--file-selection --save --confirm-overwrite --title='Save preset' --filename=\"${" DIALOG_DIR ":+$" DIALOG_DIR "/}preset.eqf\""
        " --file-filter='Equaliser presets (*.eqf) | *.eqf' --file-filter='All files | *' 2>/dev/null",
        KDIALOG "--title 'Save preset' --getsavefilename \"${" DIALOG_DIR ":-.}/preset.eqf\" 'Equaliser presets (*.eqf);;All files (*)' 2>/dev/null",
    } };
    PathBuffer buffer = { out, out_size };

    return run_dialog(commands[kind == PLAT_SAVE_PRESET], 2, copy_path, &buffer) > 0;
}

int plat_is_dir(const char *path)
{
    struct stat st;

    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int plat_list_dir(const char *path, PlatPathFn fn, void *user)
{
    char full[PATH_MAX];
    DIR *dir = opendir(path);
    struct dirent *entry;

    if (!dir)
        return 0;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;
        if ((size_t)snprintf(full, sizeof full, "%s/%s", path, entry->d_name) < sizeof full)
            fn(full, user);
    }
    closedir(dir);
    return 1;
}

/* Desktops publish their scaling to X clients as the Xft.dpi resource
 * (96 = 100%). Under XWayland it stays at 96 when the compositor scales
 * legacy windows itself, which is exactly when we should not. It is read
 * from the root window each time rather than from XResourceManagerString(),
 * Xlib's copy from when the display was opened: it may not have been
 * published yet then (see plat_init()). */
int plat_default_scale(void)
{
    unsigned long count = 0;
    Atom type;
    int format;
    unsigned char *resources = read_property(DefaultRootWindow(dpy), XA_RESOURCE_MANAGER, False,
                                             &count, &type, &format);
    const char *entry = resources && format == 8 ? strstr((char *)resources, "Xft.dpi:") : NULL;
    const char *gdk_scale = getenv("GDK_SCALE");
    double dpi = entry ? atof(entry + 8) : gdk_scale ? 96.0 * atof(gdk_scale) : 96.0;
    int percent = (int)(dpi * 100.0 / 96.0 + 0.5);

    if (resources)
        XFree(resources);
    return percent < 100 ? 100 : percent > 400 ? 400 : percent;
}

/* The monitors, from the Xinerama extension (which today's X servers
 * provide through RandR), loaded when first needed so that the program does
 * not depend on its library: without it, the whole desktop is one screen. */
typedef struct {
    int screen_number;
    short x_org, y_org, width, height;
} XineramaScreen;

static XineramaScreen *query_monitors(int *count)
{
    static int tried;
    static Bool (*is_active)(Display *);
    static XineramaScreen *(*query)(Display *, int *);

    if (!tried) {
        void *library = dlopen("libXinerama.so.1", RTLD_NOW);

        tried = 1;
        if (library) {
            *(void **)&is_active = dlsym(library, "XineramaIsActive");
            *(void **)&query = dlsym(library, "XineramaQueryScreens");
            if (!is_active || !query)
                is_active = NULL;
        }
    }
    *count = 0;
    return is_active && is_active(dpy) ? query(dpy, count) : NULL;
}

/* The usable part of the monitor at (sx, sy), or of the one nearest to it:
 * the monitor, less what the window manager keeps for panels and docks.
 * It publishes that only as one area across all the monitors
 * (_NET_WORKAREA), which is wrong for monitors of different heights: a panel
 * on one would cut a strip off the other. So, as in GTK, only the primary
 * monitor, which comes first in the list, is cut down to it. */
void plat_screen_rect(int sx, int sy, int *x, int *y, int *w, int *h)
{
    Window root = DefaultRootWindow(dpy);
    unsigned long count = 0;
    Atom type;
    int format, monitors = 0, nearest = 0, i;
    unsigned char *data = read_property(root, XInternAtom(dpy, "_NET_WORKAREA", False), False, &count, &type, &format);
    XineramaScreen *screens = query_monitors(&monitors);

    *x = *y = 0;
    *w = DisplayWidth(dpy, DefaultScreen(dpy));
    *h = DisplayHeight(dpy, DefaultScreen(dpy));
    if (screens && monitors > 0) {
        long best = -1;

        for (i = 0; i < monitors; i++) {
            const XineramaScreen *m = &screens[i];
            long dx = sx < m->x_org ? m->x_org - sx : sx >= m->x_org + m->width ? sx - (m->x_org + m->width - 1) : 0;
            long dy = sy < m->y_org ? m->y_org - sy : sy >= m->y_org + m->height ? sy - (m->y_org + m->height - 1) : 0;
            long distance = dx * dx + dy * dy;

            if (best < 0 || distance < best) {
                best = distance;
                nearest = i;
                *x = m->x_org;
                *y = m->y_org;
                *w = m->width;
                *h = m->height;
            }
        }
        XFree(screens);
    }
    /* x, y, width, height for each virtual desktop; the first will do.
     * 32-bit properties arrive as an array of long. */
    if (nearest == 0 && data && format == 32 && count >= 4) {
        const long *area = (const long *)data;
        long left = area[0] > *x ? area[0] : *x, top = area[1] > *y ? area[1] : *y;
        long right = area[0] + area[2] < *x + *w ? area[0] + area[2] : *x + *w;
        long bottom = area[1] + area[3] < *y + *h ? area[1] + area[3] : *y + *h;

        if (area[2] > 0 && area[3] > 0 && right > left && bottom > top) {
            *x = (int)left;
            *y = (int)top;
            *w = (int)(right - left);
            *h = (int)(bottom - top);
        }
    }
    if (data)
        XFree(data);
}

/* Does the window manager come from Metacity (GNOME Shell's Mutter, and
 * Muffin, Marco and Budgie's)? Those keep each window on the screen
 * separately, however it is asked to move. */
static int wm_confines_windows(void)
{
    static int known, confines;
    static const char *const names[] = { "GNOME", "Mutter", "Metacity", "Muffin", "Marco", "Budgie" };
    Window root = DefaultRootWindow(dpy);
    unsigned long count = 0;
    Atom type;
    int format;
    unsigned char *check, *name = NULL;
    size_t i;

    if (known)
        return confines;
    check = read_property(root, XInternAtom(dpy, "_NET_SUPPORTING_WM_CHECK", False), False, &count, &type, &format);
    if (check && format == 32 && count >= 1)
        name = read_property((Window)*(long *)check, XInternAtom(dpy, "_NET_WM_NAME", False), False,
                             &count, &type, &format);
    if (name) {
        for (i = 0; i < sizeof names / sizeof names[0]; i++)
            confines |= format == 8 && strstr((char *)name, names[i]) != NULL;
        XFree(name);
        known = 1;      /* else it may not have started yet: ask again */
    }
    if (check)
        XFree(check);
    return confines;
}

/* A window that only its program has ever moved must stay entirely inside
 * the usable area of a monitor (Mutter's constrain_fully_onscreen(); the
 * looser rules in its constraints.c are for windows the user has moved
 * through it). Measured under GNOME 50: a request for x = -300 put the
 * window at the right of the dock, and one for y = -50 below the top bar. */
void plat_window_fit(int w, int h, int *x, int *y)
{
    int monitors = 0, i, area[4];
    long best = -1;
    int best_dx = 0, best_dy = 0;
    XineramaScreen *screens;

    if (!wm_confines_windows())
        return;
    screens = query_monitors(&monitors);
    for (i = 0; i < (screens && monitors > 0 ? monitors : 1); i++) {
        int dx, dy;
        long distance;

        if (screens && monitors > 0)
            plat_screen_rect(screens[i].x_org + screens[i].width / 2, screens[i].y_org + screens[i].height / 2,
                             &area[0], &area[1], &area[2], &area[3]);
        else
            plat_screen_rect(*x, *y, &area[0], &area[1], &area[2], &area[3]);
        /* Too big for it, the window keeps its left or top edge inside. */
        dx = *x + w > area[0] + area[2] ? area[0] + area[2] - (*x + w) : 0;
        dx = *x + dx < area[0] ? area[0] - *x : dx;
        dy = *y + h > area[1] + area[3] ? area[1] + area[3] - (*y + h) : 0;
        dy = *y + dy < area[1] ? area[1] - *y : dy;
        /* Into the monitor that needs the least moving. */
        distance = (long)dx * dx + (long)dy * dy;
        if (best < 0 || distance < best) {
            best = distance;
            best_dx = dx;
            best_dy = dy;
        }
    }
    if (screens)
        XFree(screens);
    *x += best_dx;
    *y += best_dy;
}

/* $XDG_CONFIG_HOME/amplitude/, falling back to ~/.config/amplitude/. But a
 * file called amplitude.ini beside the program makes it "portable", as on
 * Windows: then that folder is the one, and nothing is kept elsewhere. */
int plat_config_dir(char *out, size_t out_size)
{
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    char program[PATH_MAX], probe[PATH_MAX + 16];
    ssize_t size = readlink("/proc/self/exe", program, sizeof program - 1);
    int len;

    if (size > 0) {
        char *slash;

        program[size] = '\0';
        slash = strrchr(program, '/');
        if (slash) {
            slash[1] = '\0';
            snprintf(probe, sizeof probe, "%samplitude.ini", program);
            /* (Not if it cannot be written there: settings would be lost.) */
            if (access(probe, W_OK) == 0 && strlen(program) < out_size) {
                strcpy(out, program);
                return 1;
            }
        }
    }
    if (xdg && *xdg) {
        len = snprintf(out, out_size, "%s", xdg);
    } else if (home && *home) {
        len = snprintf(out, out_size, "%s/.config", home);
    } else {
        return 0;
    }
    if (len < 0 || (size_t)len + sizeof "/amplitude/" > out_size)
        return 0;
    mkdir(out, 0700);
    strcat(out, "/amplitude");
    mkdir(out, 0700);
    strcat(out, "/");
    return 1;
}

int plat_absolute_path(const char *path, char *out, size_t out_size)
{
    char resolved[PATH_MAX];

    if (!realpath(path, resolved) || strlen(resolved) >= out_size)
        return 0;
    strcpy(out, resolved);
    return 1;
}

/* File names are UTF-8 on any current Linux system, so there is nothing to
 * convert. */
FILE *plat_fopen(const char *path, const char *mode)
{
    return fopen(path, mode);
}

int plat_replace_file(const char *from, const char *to)
{
    int fd = open(from, O_RDONLY);

    /* Without this a power cut soon after could leave an empty file in
     * place of both the old contents and the new. */
    if (fd >= 0) {
        fsync(fd);
        close(fd);
    }
    return rename(from, to) == 0;
}

void plat_make_dir(const char *path)
{
    mkdir(path, 0700);
}

int plat_remove_file(const char *path)
{
    return unlink(path) == 0;
}

int plat_fseek(FILE *f, int64_t offset, int whence)
{
    return fseeko(f, (off_t)offset, whence);
}

int64_t plat_ftell(FILE *f)
{
    return (int64_t)ftello(f);
}

void plat_args(int *argc, char ***argv)
{
    (void)argc;
    (void)argv;
}
