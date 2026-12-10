/* Artist/title metadata: ID3v1/v2, Vorbis comments (FLAC, Ogg Vorbis, Opus),
 * MP4 and tracker module names. */
#ifndef TAGS_H
#define TAGS_H

#include <stddef.h>
#include <stdint.h>

enum { TEXT_LATIN1, TEXT_UTF8, TEXT_UTF16, TEXT_UTF16BE };

/* Converts text to clean, NUL-terminated UTF-8. Bytes that are not valid
 * UTF-8 are taken as Latin-1; UTF-16 without a byte order mark is taken as
 * little endian. Control characters become spaces, and leading and trailing
 * blanks are dropped. */
void text_to_utf8(char *out, size_t out_size, const unsigned char *text, size_t len, int encoding);

/* Fills artist and/or title (each may come back empty). Returns 1 if a
 * title was found. */
int tags_read(const char *path, char *artist, size_t artist_size, char *title, size_t title_size);
/* Everything about a track its tags tell, for the file info window. Each
 * field is UTF-8 and empty when not given. `track` is as written: "3",
 * or "3/12" with the number of tracks. */
typedef struct {
    char title[256], artist[256], album[256], year[32], track[16], genre[64], comment[512];
} TagInfo;

/* Fills `info` from ID3v2 and ID3v1, Vorbis comments (FLAC, Ogg Vorbis,
 * Opus), MP4 and module names. Returns 1 if anything was found. */
int tags_read_info(const char *path, TagInfo *info);
/* The genre as written in the file: a name, or an old-style number such as
 * "(17)". Empty if there is none. */
void tags_read_genre(const char *path, char *genre, size_t genre_size);
/* ReplayGain: loudness normalisation written into the file by a scanner.
 * Gains in dB, peaks as a fraction of full scale (0 when not given). */
typedef struct {
    float track_gain, album_gain, track_peak, album_peak;
    int has_track, has_album;
} ReplayGain;

enum { REPLAYGAIN_OFF, REPLAYGAIN_TRACK, REPLAYGAIN_ALBUM };

/* Reads ReplayGain from ID3v2 (TXXX), APEv2, Vorbis comments (with Opus's
 * R128 gains) and MP4. Returns 1 if a gain was found. */
int tags_read_replaygain(const char *path, ReplayGain *rg);
/* The factor to multiply samples by in a mode: the chosen gain, or the
 * other if that one is missing; never more than the peak allows without
 * clipping, a missing peak counting as full scale. 1 if there is no gain. */
float replaygain_factor(const ReplayGain *rg, int mode);

/* The size of the audio in a file: the file less its tags and metadata
 * (ID3, APE, FLAC metadata blocks, Ogg header pages, everything in an MP4
 * but its audio), where pictures can add megabytes. For the bitrate.
 * -1 if the file cannot be read. */
int64_t tags_audio_bytes(const char *path);

#endif
