#include "tags.h"
#include "platform.h"
#include "util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TEXT      512           /* bytes read from any one text field */
#define MAX_COMMENTS  (64 * 1024)   /* bytes read from a Vorbis comment block */

/* --- Text conversion -------------------------------------------------------- */

/* Decodes one UTF-8 sequence; bytes that are not valid UTF-8 are taken as
 * Latin-1, which is what legacy tags and file names usually are. */
static unsigned long utf8_next(const unsigned char *p, size_t len, size_t *used)
{
    int extra = p[0] >= 0xF0 ? 3 : p[0] >= 0xE0 ? 2 : p[0] >= 0xC0 ? 1 : 0, i;
    unsigned long cp = extra == 3 ? p[0] & 0x07 : extra == 2 ? p[0] & 0x0F : p[0] & 0x1F;

    *used = 1;
    if (p[0] < 0x80 || !extra || (size_t)extra >= len)
        return p[0];
    for (i = 1; i <= extra; i++) {
        if ((p[i] & 0xC0) != 0x80)
            return p[0];
        cp = cp << 6 | (p[i] & 0x3F);
    }
    *used = (size_t)extra + 1;
    return cp;
}

void text_to_utf8(char *out, size_t out_size, const unsigned char *text, size_t len, int encoding)
{
    size_t pos = 0, n = 0, used;
    int big_endian = encoding == TEXT_UTF16BE;

    if (!out_size)
        return;
    if (encoding == TEXT_UTF16 && len >= 2) {
        if (text[0] == 0xFE && text[1] == 0xFF) {
            big_endian = 1;
            pos = 2;
        } else if (text[0] == 0xFF && text[1] == 0xFE) {
            pos = 2;
        }
    }
    while (pos < len && n + 1 < out_size) {
        unsigned long cp;

        if (encoding == TEXT_UTF16 || encoding == TEXT_UTF16BE) {
            if (len - pos < 2)
                break;
            cp = big_endian ? (unsigned long)text[pos] << 8 | text[pos + 1]
                            : (unsigned long)text[pos + 1] << 8 | text[pos];
            pos += 2;
            if (cp >= 0xD800 && cp <= 0xDFFF) {     /* surrogate pair: not displayable */
                if (cp < 0xDC00 && len - pos >= 2)
                    pos += 2;
                cp = 0xFFFD;
            }
        } else if (encoding == TEXT_UTF8) {
            cp = utf8_next(text + pos, len - pos, &used);
            pos += used;
        } else {
            cp = text[pos++];
        }
        if (!cp)
            break;
        if (cp == 0xFEFF)
            continue;
        if (cp < 0x20 || cp == 0x7F)
            cp = ' ';
        if (cp == ' ' && !n)
            continue;       /* skip leading blanks */

        /* Re-encode as UTF-8. */
        if (cp < 0x80) {
            out[n++] = (char)cp;
        } else if (cp < 0x800 && n + 2 < out_size) {
            out[n++] = (char)(0xC0 | cp >> 6);
            out[n++] = (char)(0x80 | (cp & 0x3F));
        } else if (cp >= 0x800 && cp < 0x10000 && n + 3 < out_size) {
            out[n++] = (char)(0xE0 | cp >> 12);
            out[n++] = (char)(0x80 | (cp >> 6 & 0x3F));
            out[n++] = (char)(0x80 | (cp & 0x3F));
        } else if (cp >= 0x10000 && cp < 0x110000 && n + 4 < out_size) {
            out[n++] = (char)(0xF0 | cp >> 18);
            out[n++] = (char)(0x80 | (cp >> 12 & 0x3F));
            out[n++] = (char)(0x80 | (cp >> 6 & 0x3F));
            out[n++] = (char)(0x80 | (cp & 0x3F));
        } else {
            break;          /* no room left */
        }
    }
    while (n && out[n - 1] == ' ')
        n--;
    out[n] = '\0';
}

/* --- Helpers ---------------------------------------------------------------- */

typedef struct {
    char *artist, *title;
    size_t artist_size, title_size;
    char genre[64];
    ReplayGain *rg;         /* also wanted, or NULL */
    TagInfo *more;          /* album, year, track, comment also wanted, or NULL */
} Tags;

static unsigned long be32(const unsigned char *p)
{
    return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3];
}

static unsigned long le32(const unsigned char *p)
{
    return (unsigned long)p[3] << 24 | (unsigned long)p[2] << 16 | (unsigned long)p[1] << 8 | p[0];
}

static unsigned long syncsafe32(const unsigned char *p)
{
    return (unsigned long)(p[0] & 0x7F) << 21 | (unsigned long)(p[1] & 0x7F) << 14 |
           (unsigned long)(p[2] & 0x7F) << 7 | (p[3] & 0x7F);
}

static int read_at(FILE *f, int64_t offset, void *buffer, size_t size)
{
    return plat_fseek(f, offset, SEEK_SET) == 0 && fread(buffer, 1, size, f) == size;
}

/* --- ReplayGain -------------------------------------------------------------- */

/* A decimal number such as "-6.48 dB" or "0.988525", read without the C
 * library, whose idea of the decimal point follows the locale. */
static int parse_number(const char *s, float *out)
{
    float value = 0, scale = 1;
    int negative = 0, digits = 0;

    while (*s == ' ')
        s++;
    if (*s == '-' || *s == '+')
        negative = *s++ == '-';
    for (; *s >= '0' && *s <= '9'; s++, digits++)
        value = value * 10 + (float)(*s - '0');
    if (*s == '.')
        for (s++; *s >= '0' && *s <= '9'; s++, digits++)
            value += (float)(*s - '0') * (scale /= 10);
    if (digits)
        *out = negative ? -value : value;
    return digits > 0;
}

static int same_key(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a & ~0x20) != (*b & ~0x20))
            return 0;
    return !*a && !*b;
}

/* One tag item, by its name in any of the formats. */
static void replaygain_item(ReplayGain *rg, const char *key, const char *value)
{
    float v;

    if (!rg || !parse_number(value, &v))
        return;
    if (same_key(key, "REPLAYGAIN_TRACK_GAIN")) {
        rg->track_gain = v;
        rg->has_track = 1;
    } else if (same_key(key, "REPLAYGAIN_ALBUM_GAIN")) {
        rg->album_gain = v;
        rg->has_album = 1;
    } else if (same_key(key, "REPLAYGAIN_TRACK_PEAK")) {
        rg->track_peak = v;
    } else if (same_key(key, "REPLAYGAIN_ALBUM_PEAK")) {
        rg->album_peak = v;
    } else if (same_key(key, "R128_TRACK_GAIN")) {
        /* Opus (RFC 7845): 1/256 dB steps towards -23 LUFS; ReplayGain
         * aims at -18, 5 dB louder. */
        rg->track_gain = v / 256 + 5;
        rg->has_track = 1;
    } else if (same_key(key, "R128_ALBUM_GAIN")) {
        rg->album_gain = v / 256 + 5;
        rg->has_album = 1;
    }
}

float replaygain_factor(const ReplayGain *rg, int mode)
{
    int album = mode == REPLAYGAIN_ALBUM ? rg->has_album : !rg->has_track;
    float gain = album ? rg->album_gain : rg->track_gain;
    float peak = album ? rg->album_peak : rg->track_peak;
    float factor;

    if (mode == REPLAYGAIN_OFF || !(rg->has_track || rg->has_album))
        return 1;
    factor = powf(10, gain / 20);
    if (peak <= 0)
        peak = 1;
    return factor * peak > 1 ? 1 / peak : factor;
}

/* --- ID3 -------------------------------------------------------------------- */

/* A TXXX frame: a description and a value, each ended by a NUL (two bytes
 * of them in UTF-16). */
static void id3_txxx(const unsigned char *body, size_t len, int encoding, ReplayGain *rg)
{
    int wide = encoding == TEXT_UTF16 || encoding == TEXT_UTF16BE;
    char key[32], value[32];
    size_t i;

    for (i = 0; i + (size_t)wide < len; i += 1 + (size_t)wide) {
        if (!body[i] && (!wide || !body[i + 1])) {
            text_to_utf8(key, sizeof key, body, i, encoding);
            i += 1 + (size_t)wide;
            /* The value of UTF-16 text has its own byte order mark. */
            text_to_utf8(value, sizeof value, body + i, len - i, encoding);
            replaygain_item(rg, key, value);
            return;
        }
    }
}

/* Where an ID3v2 frame other than title, artist and genre goes in `more`,
 * if anywhere. TDRC is ID3v2.4's date, TYER v2.3's year. */
static char *id3_more_field(TagInfo *more, const unsigned char *id, int version, size_t *size)
{
    static const char *const ids[2][4] = {
        { "TAL", "TYE", "TRK", "COM" },     /* ID3v2.2 */
        { "TALB", "TYER", "TRCK", "COMM" },
    };
    const char *const *names = ids[version == 2 ? 0 : 1];
    size_t len = version == 2 ? 3 : 4;

    if (!memcmp(id, names[0], len) && !more->album[0])
        return *size = sizeof more->album, more->album;
    if ((!memcmp(id, names[1], len) || (version == 4 && !memcmp(id, "TDRC", 4))) && !more->year[0])
        return *size = sizeof more->year, more->year;
    if (!memcmp(id, names[2], len) && !more->track[0])
        return *size = sizeof more->track, more->track;
    if (!memcmp(id, names[3], len) && !more->comment[0])
        return *size = sizeof more->comment, more->comment;
    return NULL;
}

/* A comment frame: encoding, language (3 bytes), a description ended by a
 * NUL (two in UTF-16), then the text. Only one without a description is the
 * user's own; others are notes programs leave (iTunNORM and the like). */
static void id3_comment(const unsigned char *body, size_t len, char *out, size_t out_size)
{
    static const int encodings[4] = { TEXT_LATIN1, TEXT_UTF16, TEXT_UTF16BE, TEXT_UTF8 };
    int encoding = body[0], wide = encoding == 1 || encoding == 2;
    size_t pos = 4;

    if (len < 4)
        return;
    /* An empty description is just its terminator; a UTF-16 one may also
     * have a byte order mark before it. */
    if (wide && len >= 6 && ((body[4] == 0xFF && body[5] == 0xFE) || (body[4] == 0xFE && body[5] == 0xFF)))
        pos += 2;
    if (len < pos + (wide ? 2 : 1) || body[pos] || (wide && body[pos + 1]))
        return;
    pos += wide ? 2 : 1;
    text_to_utf8(out, out_size, body + pos, len - pos, encodings[encoding]);
}

/* Unsynchronisation, which some taggers apply so that no byte pair in a
 * tag looks like the start of an MP3 frame: after every 0xFF a 0x00 was put
 * in. Takes those out again; returns the new length. */
static size_t id3_undo(unsigned char *p, size_t len)
{
    size_t in, out = 0;

    for (in = 0; in < len; in++) {
        p[out++] = p[in];
        if (p[in] == 0xFF && in + 1 < len && p[in + 1] == 0)
            in++;
    }
    return out;
}

/* Where an ID3v2 tag is read from: the file, or (an unsynchronised tag of
 * ID3v2.2 or 2.3, whose frame sizes count the bytes once it is undone) a
 * copy of the whole tag in memory, undone. */
typedef struct {
    FILE *f;
    unsigned char *data;
    size_t size;
} Id3Source;

#define ID3_MEMORY_MAX (16u << 20)      /* the largest such tag read into memory */

static int id3_read(const Id3Source *src, long pos, void *buffer, size_t n)
{
    if (!src->data)
        return read_at(src->f, pos, buffer, n);
    if (pos < 0 || (size_t)pos > src->size || n > src->size - (size_t)pos)
        return 0;
    memcpy(buffer, src->data + pos, n);
    return 1;
}

/* Returns the total size of an ID3v2 tag at the start of the file (0 if none). */
static long id3v2_read(FILE *f, Tags *tags)
{
    static const int encodings[4] = { TEXT_LATIN1, TEXT_UTF16, TEXT_UTF16BE, TEXT_UTF8 };
    unsigned char header[10], text[MAX_TEXT];
    Id3Source src = { f, NULL, 0 };
    long pos = 10, end, limit;
    int version, id_len, header_len, unsync;

    if (!read_at(f, 0, header, 10) || memcmp(header, "ID3", 3) != 0)
        return 0;
    version = header[3];
    unsync = header[5] & 0x80;
    end = 10 + (long)syncsafe32(header + 6);
    if (version < 2 || version > 4)
        return end;
    limit = end;
    if (unsync && version < 4) {
        if ((unsigned long)end > ID3_MEMORY_MAX || (src.data = malloc((size_t)end)) == NULL ||
            !read_at(f, 0, src.data, (size_t)end)) {
            free(src.data);
            return end;
        }
        src.size = 10 + id3_undo(src.data + 10, (size_t)end - 10);
        limit = (long)src.size;
    }
    id_len = version == 2 ? 3 : 4;
    header_len = version == 2 ? 6 : 10;
    if (version >= 3 && (header[5] & 0x40)) {       /* extended header */
        if (!id3_read(&src, pos, text, 4)) {
            free(src.data);
            return end;
        }
        pos += version == 3 ? 4 + (long)be32(text) : (long)syncsafe32(text);
    }

    while (pos >= 10 && pos + header_len <= limit && id3_read(&src, pos, header, (size_t)header_len) && header[0]) {
        unsigned long size = version == 2 ? be32(header + 2) & 0xFFFFFF :
                             version == 3 ? be32(header + 4) : syncsafe32(header + 4);
        int is_title = memcmp(header, version == 2 ? "TT2" : "TIT2", (size_t)id_len) == 0;
        int is_artist = memcmp(header, version == 2 ? "TP1" : "TPE1", (size_t)id_len) == 0;
        /* Frames squeezed or scrambled cannot be read here (2.3: compressed
         * or encrypted; 2.4: the same, two bits further down). */
        int unreadable = version == 3 ? header[9] & 0xC0 : version == 4 ? header[9] & 0x0C : 0;

        pos += header_len;
        if (size > (unsigned long)(limit - pos))
            break;
        int is_genre = memcmp(header, version == 2 ? "TCO" : "TCON", (size_t)id_len) == 0;
        int is_txxx = tags->rg && memcmp(header, version == 2 ? "TXX" : "TXXX", (size_t)id_len) == 0;
        char *more = NULL;
        size_t more_size = 0;

        if (tags->more)
            more = id3_more_field(tags->more, header, version, &more_size);
        if ((is_title || is_artist || is_genre || is_txxx || more) && size > 1 && !unreadable) {
            size_t len = size > MAX_TEXT ? MAX_TEXT : size;
            int ok = id3_read(&src, pos, text, len);

            if (ok && version == 4) {
                /* A frame of its own unsynchronised (or all of them, said the
                 * tag's header), and the length it had before, in front. */
                if ((header[9] & 0x02) || unsync)
                    len = id3_undo(text, len);
                if (header[9] & 0x01) {
                    ok = len > 5;
                    if (ok) {
                        memmove(text, text + 4, len - 4);
                        len -= 4;
                    }
                }
            }
            if (ok && text[0] < 4) {
                if (more && more == tags->more->comment)
                    id3_comment(text, len, more, more_size);
                else if (more)
                    text_to_utf8(more, more_size, text + 1, len - 1, encodings[text[0]]);
                else if (is_txxx)
                    id3_txxx(text + 1, len - 1, encodings[text[0]], tags->rg);
                else if (is_genre)
                    text_to_utf8(tags->genre, sizeof tags->genre, text + 1, len - 1, encodings[text[0]]);
                else if (is_title)
                    text_to_utf8(tags->title, tags->title_size, text + 1, len - 1, encodings[text[0]]);
                else
                    text_to_utf8(tags->artist, tags->artist_size, text + 1, len - 1, encodings[text[0]]);
            }
        }
        pos += (long)size;
    }
    free(src.data);
    return end;
}

static void id3v1_read(FILE *f, Tags *tags)
{
    unsigned char tag[128];

    if (plat_fseek(f, -128, SEEK_END) != 0 || fread(tag, 1, 128, f) != 128 || memcmp(tag, "TAG", 3) != 0)
        return;
    /* Only fills what the newer tag formats left empty. */
    if (!tags->title[0] && !tags->artist[0]) {
        text_to_utf8(tags->title, tags->title_size, tag + 3, 30, TEXT_LATIN1);
        text_to_utf8(tags->artist, tags->artist_size, tag + 33, 30, TEXT_LATIN1);
    }
    if (!tags->genre[0] && tag[127] != 255)
        snprintf(tags->genre, sizeof tags->genre, "(%d)", tag[127]);     /* numbered genre */
    if (tags->more) {
        TagInfo *more = tags->more;
        /* ID3v1.1: a zero byte, then the track number, at the end of the comment. */
        int v11 = tag[125] == 0 && tag[126] != 0;

        if (!more->album[0])
            text_to_utf8(more->album, sizeof more->album, tag + 63, 30, TEXT_LATIN1);
        if (!more->year[0])
            text_to_utf8(more->year, sizeof more->year, tag + 93, 4, TEXT_LATIN1);
        if (!more->comment[0])
            text_to_utf8(more->comment, sizeof more->comment, tag + 97, v11 ? 28 : 30, TEXT_LATIN1);
        if (!more->track[0] && v11)
            snprintf(more->track, sizeof more->track, "%d", tag[126]);
    }
}

/* --- APEv2 ------------------------------------------------------------------ */

/* An APEv2 tag at the end of the file, or before an ID3v1 tag there (as
 * mp3gain writes it). Only its ReplayGain items are of interest; the
 * items are stepped through, so large ones (pictures) cost nothing. */
static void ape_read(FILE *f, ReplayGain *rg)
{
    unsigned char footer[32], item[8 + 32];
    int64_t size, footer_pos, pos;
    unsigned long count, i;
    int tail;

    if (plat_fseek(f, 0, SEEK_END) != 0 || (size = plat_ftell(f)) < 32)
        return;
    for (tail = 0; tail <= 128; tail += 128) {
        footer_pos = size - tail - 32;
        if (footer_pos >= 0 && read_at(f, footer_pos, footer, 32) && memcmp(footer, "APETAGEX", 8) == 0)
            break;
    }
    if (tail > 128 || le32(footer + 12) < 32 || le32(footer + 12) > (uint64_t)footer_pos + 32)
        return;
    pos = footer_pos + 32 - (int64_t)le32(footer + 12);
    count = le32(footer + 16);
    for (i = 0; i < count && pos + 8 < footer_pos; i++) {
        size_t got = footer_pos - pos < (int64_t)sizeof item ? (size_t)(footer_pos - pos) : sizeof item;
        unsigned long value_size;
        unsigned char *nul;
        char value[32];

        if (!read_at(f, pos, item, got) || !(nul = memchr(item + 8, 0, got - 8)))
            return;     /* damaged, or a key longer than any of ours */
        value_size = le32(item);
        pos += (int64_t)(nul + 1 - item);
        if (value_size > (uint64_t)(footer_pos - pos))
            return;
        if (value_size < sizeof value && read_at(f, pos, value, value_size)) {
            value[value_size] = '\0';
            replaygain_item(rg, (const char *)item + 8, value);
        }
        pos += (int64_t)value_size;
    }
}

/* --- Vorbis comments (FLAC, Ogg Vorbis, Opus) ------------------------------- */

static int key_matches(const unsigned char *entry, size_t len, const char *key)
{
    size_t i, key_len = strlen(key);

    if (len <= key_len || entry[key_len] != '=')
        return 0;
    for (i = 0; i < key_len; i++)
        if ((entry[i] & ~0x20) != key[i])
            return 0;
    return 1;
}

/* An album, date, track number or comment for `more`, where it is still
 * empty. Returns 1 if the entry was one of those. */
static int vorbis_more(const unsigned char *entry, size_t len, TagInfo *more)
{
    static const struct { const char *key; size_t offset, size; } keys[] = {
        { "ALBUM", offsetof(TagInfo, album), sizeof ((TagInfo *)0)->album },
        { "DATE", offsetof(TagInfo, year), sizeof ((TagInfo *)0)->year },
        { "YEAR", offsetof(TagInfo, year), sizeof ((TagInfo *)0)->year },
        { "TRACKNUMBER", offsetof(TagInfo, track), sizeof ((TagInfo *)0)->track },
        { "COMMENT", offsetof(TagInfo, comment), sizeof ((TagInfo *)0)->comment },
        { "DESCRIPTION", offsetof(TagInfo, comment), sizeof ((TagInfo *)0)->comment },
    };
    size_t i, key_len;

    for (i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        char *out = (char *)more + keys[i].offset;

        if (!key_matches(entry, len, keys[i].key))
            continue;
        key_len = strlen(keys[i].key) + 1;
        if (out == more->track && out[0] == '/') {
            /* The count came first: the number goes in front of it. */
            char number[8], total[sizeof more->track];

            text_to_utf8(number, sizeof number, entry + key_len, len - key_len, TEXT_UTF8);
            snprintf(total, sizeof total, "%s", out);
            snprintf(out, keys[i].size, "%s%s", number, total);
        } else if (!out[0]) {
            text_to_utf8(out, keys[i].size, entry + key_len, len - key_len, TEXT_UTF8);
        }
        return 1;
    }
    /* The number of tracks, in an entry of its own: "3" becomes "3/12". */
    if (key_matches(entry, len, "TRACKTOTAL") || key_matches(entry, len, "TOTALTRACKS")) {
        char total[8];
        size_t at = key_matches(entry, len, "TRACKTOTAL") ? 11 : 12;

        text_to_utf8(total, sizeof total, entry + at, len - at, TEXT_UTF8);
        if (total[0] && !strchr(more->track, '/') && strlen(more->track) + 1 + strlen(total) < sizeof more->track)
            snprintf(more->track + strlen(more->track), sizeof more->track - strlen(more->track), "/%s", total);
        return 1;
    }
    return 0;
}

/* `data` may be a truncated block; everything is bounds-checked. */
static void vorbis_comments_read(const unsigned char *data, size_t size, Tags *tags)
{
    unsigned long vendor, count, i;
    size_t pos;

    if (size < 8)
        return;
    vendor = le32(data);
    if (vendor > size - 8)
        return;
    pos = 4 + vendor;
    count = le32(data + pos);
    pos += 4;
    for (i = 0; i < count && size - pos >= 4; i++) {
        unsigned long len = le32(data + pos);

        pos += 4;
        if (len > size - pos)
            break;
        if (key_matches(data + pos, len, "TITLE") && !tags->title[0])
            text_to_utf8(tags->title, tags->title_size, data + pos + 6, len - 6, TEXT_UTF8);
        else if (key_matches(data + pos, len, "ARTIST") && !tags->artist[0])
            text_to_utf8(tags->artist, tags->artist_size, data + pos + 7, len - 7, TEXT_UTF8);
        else if (key_matches(data + pos, len, "GENRE") && !tags->genre[0])
            text_to_utf8(tags->genre, sizeof tags->genre, data + pos + 6, len - 6, TEXT_UTF8);
        else if (tags->more && vorbis_more(data + pos, len, tags->more))
            ;
        else if (tags->rg && len < 64) {
            char entry[64], *eq;

            memcpy(entry, data + pos, len);
            entry[len] = '\0';
            eq = strchr(entry, '=');
            if (eq) {
                *eq = '\0';
                replaygain_item(tags->rg, entry, eq + 1);
            }
        }
        pos += len;
    }
}

static void flac_read(FILE *f, long pos, Tags *tags)
{
    unsigned char header[4], *block;

    pos += 4;       /* "fLaC" */
    while (read_at(f, pos, header, 4)) {
        size_t size = be32(header) & 0xFFFFFF, len = size > MAX_COMMENTS ? MAX_COMMENTS : size;

        if ((header[0] & 0x7F) == 4) {      /* VORBIS_COMMENT */
            block = malloc(len ? len : 1);
            if (block && fread(block, 1, len, f) == len)
                vorbis_comments_read(block, len, tags);
            free(block);
            return;
        }
        if (header[0] & 0x80)
            return;     /* last block */
        pos += 4 + (long)size;
    }
}

/* The comments are the second packet of an Ogg stream; it starts on the
 * second page and may continue over several more. */
static void ogg_read(FILE *f, Tags *tags)
{
    unsigned char header[27], lacing[255], *packet = malloc(MAX_COMMENTS);
    size_t len = 0, skip;
    long pos = 0;
    int page, i, done = 0;

    if (!packet)
        return;
    for (page = 0; !done && read_at(f, pos, header, 27) && memcmp(header, "OggS", 4) == 0; page++) {
        if (fread(lacing, 1, header[26], f) != header[26])
            break;
        pos += 27 + header[26];
        for (i = 0; i < header[26]; i++) {
            if (page > 0 && !done) {
                size_t want = lacing[i] > MAX_COMMENTS - len ? MAX_COMMENTS - len : lacing[i];

                if (!read_at(f, pos, packet + len, want)) {
                    done = 1;
                    break;
                }
                len += want;
                if (lacing[i] < 255)
                    done = 1;       /* end of the packet */
            }
            pos += lacing[i];
        }
    }
    skip = len >= 7 && memcmp(packet, "\x03vorbis", 7) == 0 ? 7 :
           len >= 8 && memcmp(packet, "OpusTags", 8) == 0 ? 8 : 0;
    if (skip)
        vorbis_comments_read(packet + skip, len - skip, tags);
    free(packet);
}

/* --- MP4 -------------------------------------------------------------------- */

/* Finds a child atom of the given type inside [start, end). On success the
 * range is narrowed to that atom's body. */
static int mp4_find(FILE *f, int64_t *start, int64_t *end, const char *type)
{
    unsigned char header[16];
    int64_t pos = *start;

    while (pos + 8 <= *end && read_at(f, pos, header, 8)) {
        uint64_t size = be32(header);
        int64_t body = pos + 8;

        if (size == 1) {            /* 64-bit size */
            if (!read_at(f, pos + 8, header + 8, 8))
                return 0;
            size = (uint64_t)be32(header + 8) << 32 | be32(header + 12);
            body += 8;
        } else if (size == 0) {     /* extends to the end */
            size = (uint64_t)(*end - pos);
        }
        if (size < (uint64_t)(body - pos) || size > (uint64_t)(*end - pos))
            return 0;
        if (memcmp(header + 4, type, 4) == 0) {
            *start = body;
            *end = pos + (int64_t)size;
            return 1;
        }
        pos += (int64_t)size;
    }
    return 0;
}

/* The text in an item's "data" atom: 4 bytes type, 4 bytes locale, then UTF-8. */
static void mp4_data(FILE *f, int64_t start, int64_t end, char *out, size_t out_size)
{
    unsigned char text[MAX_TEXT];
    size_t len;

    if (!mp4_find(f, &start, &end, "data") || end - start <= 8)
        return;
    len = (size_t)(end - start - 8);
    if (len > MAX_TEXT)
        len = MAX_TEXT;
    if (read_at(f, start + 8, text, len))
        text_to_utf8(out, out_size, text, len, TEXT_UTF8);
}

static void mp4_text(FILE *f, int64_t start, int64_t end, const char *type, char *out, size_t out_size)
{
    if (mp4_find(f, &start, &end, type))
        mp4_data(f, start, end, out, out_size);
}

static void mp4_read(FILE *f, Tags *tags)
{
    int64_t start = 0, end;

    if (plat_fseek(f, 0, SEEK_END) != 0 || (end = plat_ftell(f)) <= 0)
        return;
    if (!mp4_find(f, &start, &end, "moov") || !mp4_find(f, &start, &end, "udta") ||
        !mp4_find(f, &start, &end, "meta"))
        return;
    start += 4;     /* "meta" carries a version/flags word before its children */
    if (!mp4_find(f, &start, &end, "ilst"))
        return;
    mp4_text(f, start, end, "\xA9nam", tags->title, tags->title_size);
    mp4_text(f, start, end, "\xA9" "ART", tags->artist, tags->artist_size);
    mp4_text(f, start, end, "\xA9gen", tags->genre, sizeof tags->genre);
    if (tags->more) {
        TagInfo *more = tags->more;
        int64_t at = start, at_end = end;

        mp4_text(f, start, end, "\xA9" "alb", more->album, sizeof more->album);
        mp4_text(f, start, end, "\xA9" "day", more->year, sizeof more->year);
        mp4_text(f, start, end, "\xA9" "cmt", more->comment, sizeof more->comment);
        /* The track number is binary: in "data" after its 8 bytes of type
         * and locale, 2 bytes of padding, the number, the count (16-bit). */
        if (mp4_find(f, &at, &at_end, "trkn") && mp4_find(f, &at, &at_end, "data") && at_end - at >= 14) {
            unsigned char n[6];

            if (read_at(f, at + 8, n, sizeof n)) {
                int number = n[2] << 8 | n[3], total = n[4] << 8 | n[5];

                if (number && total)
                    snprintf(more->track, sizeof more->track, "%d/%d", number, total);
                else if (number)
                    snprintf(more->track, sizeof more->track, "%d", number);
            }
        }
    }
    /* ReplayGain is in free-form "----" items, each a "mean", a "name"
     * (both with a version/flags word first) and a "data". */
    while (tags->rg) {
        int64_t item = start, item_end = end, name, name_end;
        char key[32], value[32];

        if (!mp4_find(f, &item, &item_end, "----"))
            break;
        start = item_end;       /* the next one after this */
        name = item;
        name_end = item_end;
        if (!mp4_find(f, &name, &name_end, "name") || name_end - name <= 4 ||
            name_end - name - 4 >= (int64_t)sizeof key || !read_at(f, name + 4, key, (size_t)(name_end - name - 4)))
            continue;
        key[name_end - name - 4] = '\0';
        value[0] = '\0';
        mp4_data(f, item, item_end, value, sizeof value);
        replaygain_item(tags->rg, key, value);
    }
}

/* --- Tracker modules -------------------------------------------------------- */

static void module_read(FILE *f, const char *path, Tags *tags)
{
    static const struct { const char *ext; long offset; size_t len; } names[] = {
        { ".mod", 0, 20 }, { ".xm", 17, 20 }, { ".s3m", 0, 28 }, { ".it", 4, 26 },
    };
    unsigned char name[32];
    int i;

    for (i = 0; i < ARRAY_LEN(names); i++) {
        if (path_has_extension(path, names[i].ext) && read_at(f, names[i].offset, name, names[i].len)) {
            text_to_utf8(tags->title, tags->title_size, name, names[i].len, TEXT_LATIN1);
            return;
        }
    }
}

/* --- Entry point ------------------------------------------------------------ */

static void read_all(const char *path, Tags *tags)
{
    unsigned char magic[8];
    FILE *f;
    long start;

    tags->artist[0] = tags->title[0] = tags->genre[0] = '\0';
    f = plat_fopen(path, "rb");
    if (!f)
        return;

    start = id3v2_read(f, tags);
    memset(magic, 0, sizeof magic);
    if (read_at(f, start, magic, sizeof magic)) {
        if (memcmp(magic, "fLaC", 4) == 0)
            flac_read(f, start, tags);
        else if (memcmp(magic, "OggS", 4) == 0)
            ogg_read(f, tags);
        else if (memcmp(magic + 4, "ftyp", 4) == 0)
            mp4_read(f, tags);
        else
            module_read(f, path, tags);
    }
    if ((!tags->title[0] && !tags->artist[0]) || !tags->genre[0] || tags->more)
        id3v1_read(f, tags);
    if (tags->rg)
        ape_read(f, tags->rg);
    fclose(f);
}

/* --- The size of the audio ---------------------------------------------------- */

/* FLAC: the metadata blocks after "fLaC". */
static long flac_metadata_bytes(FILE *f, long pos)
{
    unsigned char header[4];
    long start = pos;

    pos += 4;
    while (read_at(f, pos, header, 4)) {
        pos += 4 + (long)(be32(header) & 0xFFFFFF);
        if (header[0] & 0x80)
            break;      /* last block */
    }
    return pos - start;
}

/* Ogg: the header pages, which come before any page with audio on it and
 * have a granule position of 0. */
static long ogg_header_bytes(FILE *f)
{
    unsigned char header[27], lacing[255];
    long pos = 0;
    int i;

    while (read_at(f, pos, header, 27) && memcmp(header, "OggS", 4) == 0 && be32(header + 6) == 0 &&
           be32(header + 10) == 0 && fread(lacing, 1, header[26], f) == header[26]) {
        pos += 27 + header[26];
        for (i = 0; i < header[26]; i++)
            pos += lacing[i];
    }
    return pos;
}

/* MP4: the "mdat" boxes are the audio; the rest (cover art in "moov"
 * among it) is not. */
static int64_t mp4_audio_bytes(FILE *f, int64_t file_end)
{
    int64_t pos = 0, total = 0;

    for (;;) {
        int64_t start = pos, end = file_end;

        if (!mp4_find(f, &start, &end, "mdat"))
            return total;
        total += end - start;
        pos = end;
    }
}

int64_t tags_audio_bytes(const char *path)
{
    unsigned char magic[8], tail[32];
    Tags none;
    char unused[4];
    FILE *f = plat_fopen(path, "rb");
    int64_t size, start;

    if (!f)
        return -1;
    if (plat_fseek(f, 0, SEEK_END) != 0 || (size = plat_ftell(f)) < 0) {
        fclose(f);
        return -1;
    }
    memset(&none, 0, sizeof none);
    none.artist = none.title = unused;
    none.artist_size = none.title_size = sizeof unused;
    start = id3v2_read(f, &none);
    memset(magic, 0, sizeof magic);
    if (read_at(f, start, magic, sizeof magic) && memcmp(magic + 4, "ftyp", 4) == 0) {
        size = mp4_audio_bytes(f, size);
        fclose(f);
        return size;
    }
    /* At the end: an ID3v1 tag, and an APEv2 tag before it or in its place
     * (its footer gives its size, less the header it may have). */
    if (size - start >= 128 && read_at(f, size - 128, tail, 3) && memcmp(tail, "TAG", 3) == 0)
        size -= 128;
    if (size - start >= 32 && read_at(f, size - 32, tail, 32) && memcmp(tail, "APETAGEX", 8) == 0)
        size -= (int64_t)le32(tail + 12) + (tail[23] & 0x80 ? 32 : 0);
    if (memcmp(magic, "fLaC", 4) == 0)
        start += flac_metadata_bytes(f, start);
    else if (memcmp(magic, "OggS", 4) == 0)
        start = ogg_header_bytes(f);
    fclose(f);
    return size > start ? size - start : 0;
}

int tags_read(const char *path, char *artist, size_t artist_size, char *title, size_t title_size)
{
    Tags tags = { artist, title, artist_size, title_size, "", NULL, NULL };

    read_all(path, &tags);
    return title[0] != '\0';
}

void tags_read_genre(const char *path, char *genre, size_t genre_size)
{
    char artist[4], title[4];
    Tags tags = { artist, title, sizeof artist, sizeof title, "", NULL, NULL };

    read_all(path, &tags);
    snprintf(genre, genre_size, "%s", tags.genre);
}

int tags_read_replaygain(const char *path, ReplayGain *rg)
{
    char artist[4], title[4];
    Tags tags = { artist, title, sizeof artist, sizeof title, "", NULL, NULL };

    memset(rg, 0, sizeof *rg);
    tags.rg = rg;
    read_all(path, &tags);
    return rg->has_track || rg->has_album;
}

int tags_read_info(const char *path, TagInfo *info)
{
    Tags tags;

    memset(info, 0, sizeof *info);
    memset(&tags, 0, sizeof tags);
    tags.artist = info->artist;
    tags.artist_size = sizeof info->artist;
    tags.title = info->title;
    tags.title_size = sizeof info->title;
    tags.more = info;
    read_all(path, &tags);
    snprintf(info->genre, sizeof info->genre, "%s", tags.genre);
    return info->title[0] || info->artist[0] || info->album[0] || info->year[0] || info->track[0] ||
           info->genre[0] || info->comment[0];
}
