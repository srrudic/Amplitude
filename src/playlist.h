/* The list of tracks queued for playback. */
#ifndef PLAYLIST_H
#define PLAYLIST_H

typedef struct {
    char *path;
    char *title;    /* UTF-8: "Artist - Title" from the tags, else the file name */
    int tags_unread;    /* the title is the file name until playlist_read_tags() comes to it */
    int length;     /* seconds, -1 until the track has been opened */
    int selected;   /* highlighted in the playlist window */
    int queue;      /* place in the play queue: 1 is played next, 0 is not queued */
    int played;     /* shuffle: has played in the current round (see main.c) */
} Track;

int          playlist_count(void);
/* A number that changes whenever anything a list view shows does: tracks
 * added, removed or moved, a selection, a length that became known. */
unsigned     playlist_revision(void);
/* One that changes only when tracks are added, removed, moved or renamed:
 * when numbers kept from the list, or what they match, may be out of date. */
unsigned     playlist_order_revision(void);
const Track *playlist_get(int index);
/* Returns the new track's index, or -1 on failure. */
int          playlist_add(const char *path);
void         playlist_remove(int index);
void         playlist_set_length(int index, int seconds);
/* Replaces a track's title (a station's name, once it is known). */
void         playlist_set_title(int index, const char *title);
/* Takes a file's title from its tags again, if they give one: a title read
 * from a playlist file may be out of date. */
void         playlist_reread_title(int index);
/* A file is added under its file name, and its tags are read later, a
 * track at a time, so that adding a big folder takes no longer than
 * listing it. Reads the tags of one track still waiting for it; returns 0
 * if there was none. */
int          playlist_read_tags(void);
void         playlist_free(void);

void         playlist_select(int index, int selected);
/* Selects exactly the tracks from a to b (in either order); -1, -1 selects none. */
void         playlist_select_range(int a, int b);
void         playlist_select_all(void);
void         playlist_invert_selection(void);

/* The play queue: tracks picked to be played next, in the order they were
 * picked, before the list's normal order resumes. A track's place is kept
 * in the track itself, so it survives sorting and removals. */
void         playlist_queue_toggle(int index);  /* adds at the end, or takes out */
void         playlist_dequeue(int index);       /* takes out; nothing if not queued */
void         playlist_queue_clear(void);
int          playlist_queue_head(void);         /* the track to play next, or -1 */

/* Reordering. Each takes the index of one track to keep an eye on (the one
 * being played) and returns where that track ended up; pass -1 for none. */
enum { PLAYLIST_BY_TITLE, PLAYLIST_BY_FILENAME, PLAYLIST_BY_PATH };
int          playlist_sort(int by, int follow);
int          playlist_reverse(int follow);
int          playlist_randomize(int follow);
/* Moves the selected tracks `delta` places (up if negative) together, in
 * their order and with the gaps between them, as far as the list allows.
 * `follow` holds indexes of tracks to keep an eye on (-1 for none), which
 * are changed to where those tracks end up. Returns how far they moved. */
int          playlist_move_selected(int delta, int *follow, int follow_count);

/* Random numbers for shuffling: 0 to n - 1 (n > 0), spread evenly however
 * long the list. (The C library's rand() stops at 32767 on Windows.) */
void         playlist_random_seed(unsigned long seed);
int          playlist_random(int n);
/* Shuffle's rounds: marks a track as played in this one, or starts a new
 * round with none played. playlist_unplayed() picks one of the tracks not
 * yet played, other than `except`, at random; -1 if there is none. */
void         playlist_set_played(int index);
void         playlist_new_round(void);
int          playlist_unplayed(int except);

/* Playlist files: M3U, plain or extended (#EXTINF lines give each track's
 * title and length), and PLS, chosen by the file's extension. These are
 * what Winamp writes; text in the system's legacy code page is accepted as
 * well as UTF-8. Relative entries are resolved against the playlist's own
 * directory. Loading appends; returns the number added. Tracks whose
 * title the list does not give have their tags read later (see
 * playlist_read_tags()). A long list on a disk that is not cached yet can
 * still take seconds, so `breathe` (if not NULL) is called every few
 * tracks to let the caller keep its windows alive meanwhile. */
int          playlist_load(const char *path, void (*breathe)(void));
/* Saves extended M3U in UTF-8, with every track's title and length (only
 * the path, for a track whose tags have not been read yet). */
int          playlist_save(const char *path);

#endif
