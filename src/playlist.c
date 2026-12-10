#include "playlist.h"

#include "cd.h"

#include "platform.h"
#include "save.h"
#include "tags.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Track *tracks;
static int count, capacity;
static unsigned revision, order_revision;
static int queue_length;
static int unread, unread_from;     /* tracks with tags_unread, and where to look for one */

unsigned playlist_revision(void)
{
    return revision;
}

unsigned playlist_order_revision(void)
{
    return order_revision;
}

int playlist_count(void)
{
    return count;
}

const Track *playlist_get(int index)
{
    return index >= 0 && index < count ? &tracks[index] : NULL;
}

static char *dup_range(const char *s, size_t len)
{
    char *copy = malloc(len + 1);

    if (copy) {
        memcpy(copy, s, len);
        copy[len] = '\0';
    }
    return copy;
}

/* "Artist - Title" from a file's tags, if they name a title. */
static int title_from_tags(const char *path, char *text, size_t size)
{
    char artist[256], title[256];

    if (!tags_read(path, artist, sizeof artist, title, sizeof title))
        return 0;
    if (artist[0])
        snprintf(text, size, "%s - %s", artist, title);
    else
        snprintf(text, size, "%s", title);
    return 1;
}

/* Adds a track. A playlist file may already give its title and length
 * (NULL and -1 if not), which saves opening the file to read its tags. */
static int add_track(const char *path, const char *known_title, int length)
{
    const char *name = path_basename(path), *dot;
    char text[600];
    Track track;

    track.tags_unread = 0;
    if (count == capacity) {
        int grown_capacity = capacity ? capacity * 2 : 32;
        Track *grown = realloc(tracks, sizeof *tracks * grown_capacity);

        if (!grown)
            return -1;
        tracks = grown;
        capacity = grown_capacity;
    }

    if (known_title && known_title[0]) {
        snprintf(text, sizeof text, "%s", known_title);
    } else if (path_is_cd(path)) {
        char device[CD_DEVICE_MAX];
        int number = 0;

        cd_split_path(path, device, sizeof device, &number);
        snprintf(text, sizeof text, "CD Track %02d", number);
    } else if (path_is_url(path)) {
        /* A web address: nothing to read tags from. It is shown without its
         * "http://" until the station gives its name. */
        const char *shown = strstr(path, "://");

        text_to_utf8(text, sizeof text, (const unsigned char *)(shown ? shown + 3 : path),
                     strlen(shown ? shown + 3 : path), TEXT_UTF8);
    } else {
        /* "dir/Some Song.mp3" -> "Some Song", until the tags are read */
        track.tags_unread = 1;
        dot = strrchr(name, '.');
        text_to_utf8(text, sizeof text, (const unsigned char *)name,
                     dot && dot != name ? (size_t)(dot - name) : strlen(name), TEXT_UTF8);
    }
    track.path = dup_range(path, strlen(path));
    track.title = dup_range(text, strlen(text));
    track.length = length >= 0 ? length : -1;
    track.selected = 0;
    track.queue = 0;
    track.played = 0;
    if (!track.path || !track.title) {
        free(track.path);
        free(track.title);
        return -1;
    }
    tracks[count] = track;
    unread += track.tags_unread;
    revision++;
    order_revision++;
    return count++;
}

int playlist_add(const char *path)
{
    return add_track(path, NULL, -1);
}

void playlist_reread_title(int index)
{
    char text[600];

    if (index < 0 || index >= count || path_is_url(tracks[index].path) || path_is_cd(tracks[index].path))
        return;
    if (tracks[index].tags_unread) {
        tracks[index].tags_unread = 0;
        unread--;
    }
    if (title_from_tags(tracks[index].path, text, sizeof text))
        playlist_set_title(index, text);
}

int playlist_read_tags(void)
{
    int i;

    for (i = 0; unread > 0 && i < count; i++) {
        int at = (unread_from + i) % count;

        if (tracks[at].tags_unread) {
            unread_from = at + 1;
            playlist_reread_title(at);
            return 1;
        }
    }
    return 0;
}

void playlist_remove(int index)
{
    if (index < 0 || index >= count)
        return;
    playlist_dequeue(index);
    unread -= tracks[index].tags_unread;
    free(tracks[index].path);
    free(tracks[index].title);
    memmove(&tracks[index], &tracks[index + 1], sizeof *tracks * (count - index - 1));
    count--;
    revision++;
    order_revision++;
}

void playlist_set_length(int index, int seconds)
{
    if (index >= 0 && index < count && tracks[index].length != seconds) {
        tracks[index].length = seconds;
        revision++;
    }
}

void playlist_set_title(int index, const char *title)
{
    char *copy;

    if (index < 0 || index >= count || strcmp(tracks[index].title, title) == 0)
        return;
    copy = dup_range(title, strlen(title));
    if (!copy)
        return;
    free(tracks[index].title);
    tracks[index].title = copy;
    revision++;
    order_revision++;
}

void playlist_select(int index, int selected)
{
    if (index >= 0 && index < count) {
        tracks[index].selected = selected;
        revision++;
    }
}

void playlist_select_range(int a, int b)
{
    int i, lo = a < b ? a : b, hi = a < b ? b : a;

    for (i = 0; i < count; i++)
        tracks[i].selected = lo >= 0 && i >= lo && i <= hi;
    revision++;
}

void playlist_select_all(void)
{
    int i;

    for (i = 0; i < count; i++)
        tracks[i].selected = 1;
    revision++;
}

void playlist_dequeue(int index)
{
    int place, i;

    if (index < 0 || index >= count || !tracks[index].queue)
        return;
    place = tracks[index].queue;
    tracks[index].queue = 0;
    for (i = 0; i < count; i++)     /* everything behind it moves up one */
        if (tracks[i].queue > place)
            tracks[i].queue--;
    queue_length--;
    revision++;
}

void playlist_queue_toggle(int index)
{
    if (index < 0 || index >= count)
        return;
    if (tracks[index].queue) {
        playlist_dequeue(index);
    } else {
        tracks[index].queue = ++queue_length;
        revision++;
    }
}

void playlist_queue_clear(void)
{
    int i;

    for (i = 0; i < count; i++)
        tracks[i].queue = 0;
    queue_length = 0;
    revision++;
}

int playlist_queue_head(void)
{
    int i;

    for (i = 0; queue_length && i < count; i++)
        if (tracks[i].queue == 1)
            return i;
    return -1;
}

void playlist_invert_selection(void)
{
    int i;

    for (i = 0; i < count; i++)
        tracks[i].selected = !tracks[i].selected;
    revision++;
}

/* --- Reordering ------------------------------------------------------------- */

/* Rearranges the list so that position i holds what was at order[i]. */
static int apply_order(const int *order, int follow)
{
    Track *moved = malloc(sizeof *tracks * (count ? count : 1));
    int i, result = follow;

    if (!moved)
        return follow;
    for (i = 0; i < count; i++) {
        moved[i] = tracks[order[i]];
        if (order[i] == follow)
            result = i;
    }
    memcpy(tracks, moved, sizeof *tracks * count);
    revision++;
    order_revision++;
    free(moved);
    return result;
}

int playlist_move_selected(int delta, int *follow, int follow_count)
{
    int first = -1, last = -1, i, j, *order;

    for (i = 0; i < count; i++)
        if (tracks[i].selected) {
            if (first < 0)
                first = i;
            last = i;
        }
    if (first < 0)
        return 0;
    if (delta < -first)
        delta = -first;
    if (delta > count - 1 - last)
        delta = count - 1 - last;
    order = delta ? malloc(sizeof *order * (size_t)count * 2) : NULL;
    if (!order)
        return 0;
    /* The selected tracks take their new places; the others fill the
     * places left, in their order. */
    for (i = 0; i < count; i++)
        order[i] = -1;
    for (i = first; i <= last; i++)
        if (tracks[i].selected)
            order[i + delta] = i;
    for (i = 0, j = 0; i < count; i++)
        if (!tracks[i].selected) {
            while (order[j] >= 0)
                j++;
            order[j] = i;
        }
    for (i = 0; i < count; i++)         /* where each track goes */
        order[count + order[i]] = i;
    for (i = 0; i < follow_count; i++)
        if (follow[i] >= 0 && follow[i] < count)
            follow[i] = order[count + follow[i]];
    apply_order(order, -1);
    free(order);
    return delta;
}

static int *identity_order(void)
{
    int *order = malloc(sizeof *order * (count ? count : 1)), i;

    for (i = 0; order && i < count; i++)
        order[i] = i;
    return order;
}

/* Byte order with ASCII letters compared without regard to case. */
static int compare_text(const char *a, const char *b)
{
    for (;; a++, b++) {
        int ca = (unsigned char)*a, cb = (unsigned char)*b;

        if (ca >= 'A' && ca <= 'Z')
            ca += 'a' - 'A';
        if (cb >= 'A' && cb <= 'Z')
            cb += 'a' - 'A';
        if (ca != cb || !ca)
            return ca - cb;
    }
}

static int sort_by;     /* qsort() has no way to pass this along */

static int compare_tracks(const void *pa, const void *pb)
{
    int a = *(const int *)pa, b = *(const int *)pb, result;

    if (sort_by == PLAYLIST_BY_TITLE)
        result = compare_text(tracks[a].title, tracks[b].title);
    else if (sort_by == PLAYLIST_BY_FILENAME)
        result = compare_text(path_basename(tracks[a].path), path_basename(tracks[b].path));
    else
        result = compare_text(tracks[a].path, tracks[b].path);
    return result ? result : a - b;     /* equal tracks keep their order */
}

int playlist_sort(int by, int follow)
{
    int *order;

    if (by == PLAYLIST_BY_TITLE)
        while (playlist_read_tags())    /* titles, not file names, to sort by */
            ;
    order = identity_order();
    if (!order)
        return follow;
    sort_by = by;
    qsort(order, (size_t)count, sizeof *order, compare_tracks);
    follow = apply_order(order, follow);
    free(order);
    return follow;
}

int playlist_reverse(int follow)
{
    int *order = identity_order(), i;

    if (!order)
        return follow;
    for (i = 0; i < count; i++)
        order[i] = count - 1 - i;
    follow = apply_order(order, follow);
    free(order);
    return follow;
}

/* SplitMix64: small, fast and good enough to shuffle music with. */
static unsigned long long random_state = 0x9E3779B97F4A7C15ull;

void playlist_random_seed(unsigned long seed)
{
    random_state = 0x9E3779B97F4A7C15ull ^ seed;
}

int playlist_random(int n)
{
    unsigned long long z = random_state += 0x9E3779B97F4A7C15ull;

    z = (z ^ z >> 30) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ z >> 27) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    /* The top 32 bits scaled to 0..n-1: even to within n / 2^32. */
    return (int)((z >> 32) * (unsigned long long)n >> 32);
}

void playlist_set_played(int index)
{
    if (index >= 0 && index < count)
        tracks[index].played = 1;
}

void playlist_new_round(void)
{
    int i;

    for (i = 0; i < count; i++)
        tracks[i].played = 0;
}

int playlist_unplayed(int except)
{
    int i, left = 0, pick;

    for (i = 0; i < count; i++)
        left += !tracks[i].played && i != except;
    if (!left)
        return -1;
    pick = playlist_random(left);
    for (i = 0; i < count; i++)
        if (!tracks[i].played && i != except && pick-- == 0)
            return i;
    return -1;
}

int playlist_randomize(int follow)
{
    int *order = identity_order(), i;

    if (!order)
        return follow;
    for (i = count - 1; i > 0; i--) {
        int j = playlist_random(i + 1), swap = order[i];

        order[i] = order[j];
        order[j] = swap;
    }
    follow = apply_order(order, follow);
    free(order);
    return follow;
}

void playlist_free(void)
{
    while (count)
        playlist_remove(count - 1);
    free(tracks);
    queue_length = 0;
    tracks = NULL;
    capacity = 0;
}

static int is_absolute(const char *path)
{
    return path[0] == '/' || path[0] == '\\' || (path[0] && path[1] == ':') || path_is_url(path) || path_is_cd(path);
}

/* Does `text` begin with `prefix`, ASCII letters in either case? */
static int starts_with(const char *text, const char *prefix)
{
    for (; *prefix; text++, prefix++)
        if ((*text | 0x20) != (*prefix | 0x20))
            return 0;
    return 1;
}

static int is_utf8(const unsigned char *p)
{
    while (*p) {
        int extra = *p < 0x80 ? 0 : *p >= 0xC2 && *p < 0xE0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : *p >= 0xF0 && *p < 0xF5 ? 3 : -1;

        if (extra < 0)
            return 0;
        for (p++; extra > 0; extra--, p++)
            if ((*p & 0xC0) != 0x80)
                return 0;
    }
    return 1;
}

/* Reads the next line, without its line break, as UTF-8. Lists written
 * by Winamp and other Windows programs are in the system's legacy code
 * page instead, which shows as text that is not valid UTF-8: on Windows
 * that code page is used to read it, elsewhere Latin-1. */
static int read_line(FILE *f, char *out, size_t out_size)
{
    char raw[4096];
    size_t len;

    if (!fgets(raw, sizeof raw, f))
        return 0;
    len = strlen(raw);
    if (len && raw[len - 1] != '\n' && !feof(f)) {
        /* Longer than any path can be here: the rest is skipped, and the
         * line with it, rather than taken for an entry of its own. */
        int ch;

        while ((ch = getc(f)) != EOF && ch != '\n')
            ;
        out[0] = '\0';
        return 1;
    }
    while (len && (raw[len - 1] == '\n' || raw[len - 1] == '\r'))
        raw[--len] = '\0';
    if (is_utf8((const unsigned char *)raw))
        snprintf(out, out_size, "%s", strncmp(raw, "\xEF\xBB\xBF", 3) == 0 ? raw + 3 : raw);    /* less a byte order mark */
    else
#ifdef _WIN32
        plat_ansi_to_utf8(raw, out, out_size);
#else
        text_to_utf8(out, out_size, (const unsigned char *)raw, len, TEXT_LATIN1);
#endif
    return 1;
}

/* An entry of the playlist at `list` as a path: as it stands if it is
 * absolute, otherwise taken from the playlist's own folder. Returns 0 if
 * that is too long for `size` (cut short, it would name another file). */
static int entry_path(const char *list, const char *entry, char *full, size_t size)
{
    size_t dir_len = (size_t)(path_basename(list) - list);

    if (is_absolute(entry))
        return snprintf(full, size, "%s", entry) < (int)size;
    if (snprintf(full, size, "%.*s%s", (int)dir_len, list, entry) >= (int)size)
        return 0;
#ifndef _WIN32
    /* One written on Windows may use its separator; here that is an
     * ordinary character, so it is only taken for one when no file has
     * the name as it stands. */
    if (strchr(entry, '\\')) {
        FILE *there = plat_fopen(full, "rb");
        char *p;

        if (there)
            fclose(there);
        else
            for (p = full + dir_len; *p; p++)
                if (*p == '\\')
                    *p = '/';
    }
#endif
    return 1;
}

#define BREATHE_EVERY 16    /* tracks */

typedef struct {
    const char *list;
    void (*breathe)(void);
    int added;
} Loader;

static int hex_value(int ch)
{
    return ch >= '0' && ch <= '9' ? ch - '0' : (ch | 0x20) >= 'a' && (ch | 0x20) <= 'f' ? (ch | 0x20) - 'a' + 10 : -1;
}

/* A "file://" address (VLC, Rhythmbox and other players write these) as
 * the path it names, %-escapes decoded. Returns 0 if it is not one, or
 * names a file on another computer (which only Windows can reach, by its
 * network path). */
static int file_uri_path(const char *uri, char *out, size_t size)
{
    const char *p;
    size_t n = 0;

    if (!starts_with(uri, "file://"))
        return 0;
    p = uri + 7;
    if (starts_with(p, "localhost/"))
        p += 9;
    if (*p != '/') {
#ifdef _WIN32
        if (size < 3)
            return 0;
        out[n++] = '\\';       /* \\server\share */
        out[n++] = '\\';
#else
        return 0;
#endif
    }
#ifdef _WIN32
    /* "/C:/Music": the drive needs no slash before it. */
    else if (((p[1] | 0x20) >= 'a' && (p[1] | 0x20) <= 'z') && (p[2] == ':' || p[2] == '|'))
        p++;
#endif
    for (; *p && *p != '?' && *p != '#'; p++) {
        int ch = (unsigned char)*p;

        if (ch == '%' && hex_value(p[1]) >= 0 && hex_value(p[2]) >= 0) {
            ch = hex_value(p[1]) * 16 + hex_value(p[2]);
            p += 2;
            if (!ch)
                return 0;
        }
#ifdef _WIN32
        if (ch == '/')
            ch = '\\';
        else if (ch == '|' && n == 1)
            ch = ':';
#endif
        if (n + 1 >= size)
            return 0;
        out[n++] = (char)ch;
    }
    out[n] = '\0';
    return n > 0;
}

static void load_entry(Loader *loader, const char *entry, const char *title, int length)
{
    char full[4096], local[4096];

    if (starts_with(entry, "file:")) {
        if (!file_uri_path(entry, local, sizeof local))
            return;
        entry = local;
    }
    if (!entry_path(loader->list, entry, full, sizeof full))
        return;
    if (add_track(full, title, length) >= 0 && ++loader->added % BREATHE_EVERY == 0 && loader->breathe)
        loader->breathe();
}

/* M3U: a path on each line. In the extended form (#EXTM3U) a line
 * "#EXTINF:<seconds>,<title>" before a path describes it. Any other line
 * starting with # is a comment. */
static void load_m3u(Loader *loader, FILE *f)
{
    char line[4096], title[600] = "";
    int length = -1;

    while (read_line(f, line, sizeof line)) {
        if (starts_with(line, "#EXTINF:")) {
            /* Before the comma some lists put attributes, which may
             * hold commas of their own inside quotes. */
            const char *p = line + 8;
            int quoted = 0;

            length = atoi(p);
            for (; *p && (*p != ',' || quoted); p++)
                if (*p == '"')
                    quoted = !quoted;
            text_to_utf8(title, sizeof title, (const unsigned char *)(*p ? p + 1 : p),
                         strlen(*p ? p + 1 : p), TEXT_UTF8);
        } else if (line[0] && line[0] != '#') {
            load_entry(loader, line, title, length);
            title[0] = '\0';
            length = -1;
        }
    }
}

/* PLS: an INI file, "File1=...", "Title1=..." and "Length1=..." for each
 * track. Winamp writes the three of a track together, and so they are
 * read: a track is complete when a line about another one comes. */
static void load_pls(Loader *loader, FILE *f)
{
    char line[4096], file[4096] = "", title[600] = "";
    long number = 0;
    int length = -1;

    while (read_line(f, line, sizeof line)) {
        static const char *const keys[] = { "file", "title", "length" };
        char *p = line, *value = strchr(line, '=');
        long n;
        int key;

        for (key = 0; key < 3 && !starts_with(line, keys[key]); key++)
            ;
        if (key == 3 || !value)
            continue;
        p += strlen(keys[key]);
        n = strtol(p, &p, 10);
        if (n <= 0 || p != value)
            continue;
        if (n != number) {
            if (file[0])
                load_entry(loader, file, title, length);
            file[0] = title[0] = '\0';
            length = -1;
            number = n;
        }
        value++;
        if (key == 0)
            snprintf(file, sizeof file, "%s", value);
        else if (key == 1)
            text_to_utf8(title, sizeof title, (const unsigned char *)value, strlen(value), TEXT_UTF8);
        else
            length = atoi(value);
    }
    if (file[0])
        load_entry(loader, file, title, length);
}

int playlist_load(const char *path, void (*breathe)(void))
{
    Loader loader = { path, breathe, 0 };
    FILE *f = plat_fopen(path, "r");

    if (!f)
        return 0;
    if (path_has_extension(path, ".pls"))
        load_pls(&loader, f);
    else
        load_m3u(&loader, f);
    fclose(f);
    return loader.added;
}

/* If `path` lies in the folder `dir` (given with its closing separator, as
 * `dir_len` characters) or below it: the rest of it. Otherwise NULL. On
 * Windows, where names are so, the comparison ignores the case of ASCII
 * letters and takes either separator for the other. */
static const char *below(const char *dir, size_t dir_len, const char *path)
{
    size_t i;

    if (!dir_len || path_is_url(path) || path_is_cd(path))
        return NULL;
    for (i = 0; i < dir_len; i++) {
        int a = (unsigned char)dir[i], b = (unsigned char)path[i];

#ifdef _WIN32
        a = a == '\\' ? '/' : a >= 'A' && a <= 'Z' ? a + 32 : a;
        b = b == '\\' ? '/' : b >= 'A' && b <= 'Z' ? b + 32 : b;
#endif
        if (a != b)
            return NULL;    /* (also where the path ends first) */
    }
    return path[dir_len] ? path + dir_len : NULL;
}

/* Tracks in the playlist's own folder or below it are written relative to
 * it, the way .m3u files usually are: such a list goes on working when the
 * folder is moved, renamed or carried to another machine. Anything else
 * keeps its full path. */
int playlist_save(const char *path)
{
    char temp[4200];
    FILE *f = save_begin(path, "w", temp, sizeof temp);
    size_t dir_len = (size_t)(path_basename(path) - path);
    int i;

    if (!f)
        return 0;
    fputs("#EXTM3U\n", f);
    for (i = 0; i < count; i++) {
        const char *rest = below(path, dir_len, tracks[i].path);

        /* What the list shows, so that reading it back need not open
         * every file again; -1 is a length not known yet. A file name
         * standing in for the title is left out, to be read again. */
        if (!tracks[i].tags_unread)
            fprintf(f, "#EXTINF:%d,%s\n", tracks[i].length, tracks[i].title);
        if (!rest) {
            fprintf(f, "%s\n", tracks[i].path);
            continue;
        }
        for (; *rest; rest++) {
#ifdef _WIN32
            fputc(*rest == '\\' ? '/' : *rest, f);    /* the separator every system reads */
#else
            fputc(*rest, f);
#endif
        }
        fputc('\n', f);
    }
    return save_end(f, 1, temp, path);
}
