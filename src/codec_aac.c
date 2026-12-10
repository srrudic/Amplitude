/* AAC via libfaad2, from an MP4/M4A container (demuxed with minimp4), a raw
 * ADTS file, or ADTS frames arriving over the network. */
#include "codec.h"
#include "platform.h"

#include "../third_party/minimp4.h"

#include <neaacdec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ADTS_HEADER_SIZE 7
#define ADTS_MAX_FRAME   8191       /* the length field has 13 bits */
#define MAX_BAD_FRAMES   32
#define MAX_RESYNC_BYTES (64 * 1024)    /* searched for a frame before a stream is given up */

typedef struct {
    FILE *file;
    NeAACDecHandle decoder;
    int channels, rate;

    /* MP4 */
    int is_mp4;
    MP4D_demux_t mp4;
    unsigned track, sample, sample_count, timescale;

    /* ADTS */
    int64_t data_start;         /* first frame, after any ID3v2 tag */
    int64_t next_frame;         /* file offset of the next frame */
    unsigned frame_samples;     /* output frames per AAC frame: 1024, or 2048 with SBR */

    /* Gapless (MP4), in output frames: where in the decoded stream the
     * audio starts, and how long it is (see mp4_gapless); then what is
     * still to be dropped before it, and what is left of it. */
    uint64_t start, length, skip, left;

    /* Network stream */
    CodecFeed feed;
    void *feed_user;
    size_t fed;                 /* bytes of a->frame filled so far */

    unsigned char *frame;       /* compressed frame being decoded */
    size_t frame_capacity;
    const short *pcm;           /* decoded output not yet handed out */
    size_t pcm_frames, pcm_pos;
} Aac;

static int mp4_read(int64_t offset, void *buffer, size_t size, void *token)
{
    FILE *f = token;

    return plat_fseek(f, (int64_t)offset, SEEK_SET) != 0 || fread(buffer, 1, size, f) != size;
}

static int reserve_frame(Aac *a, size_t size)
{
    unsigned char *grown;

    if (size <= a->frame_capacity)
        return 1;
    grown = realloc(a->frame, size);
    if (!grown)
        return 0;
    a->frame = grown;
    a->frame_capacity = size;
    return 1;
}

/* Returns the length of the ADTS frame at `offset` (0 if there is none). */
static size_t adts_frame_size(FILE *f, int64_t offset, unsigned char header[ADTS_HEADER_SIZE])
{
    size_t size;

    if (plat_fseek(f, offset, SEEK_SET) != 0 || fread(header, 1, ADTS_HEADER_SIZE, f) != ADTS_HEADER_SIZE)
        return 0;
    if (header[0] != 0xFF || (header[1] & 0xF6) != 0xF0)
        return 0;
    size = (size_t)(header[3] & 3) << 11 | (size_t)header[4] << 3 | header[5] >> 5;
    return size < ADTS_HEADER_SIZE ? 0 : size;
}

static int adts_sync(const unsigned char *p)
{
    return p[0] == 0xFF && (p[1] & 0xF6) == 0xF0;
}

/* Tops a->frame up to `size` bytes from the network. Returns 0 if that much
 * is not to be had now; what did arrive is kept for the next call. */
static int feed_to(Aac *a, size_t size)
{
    if (a->fed < size)
        a->fed += a->feed(a->feed_user, a->frame + a->fed, size - a->fed);
    return a->fed >= size;
}

/* The next frame of a network stream, left at the start of a->frame. A
 * stream may be joined, or resume after lost data, in the middle of a
 * frame, so what looks like a header counts only if another follows where
 * the frame should end. */
static size_t next_stream_frame(Aac *a)
{
    size_t skipped = 0, size;

    for (;;) {
        if (!feed_to(a, ADTS_HEADER_SIZE))
            return 0;
        size = (size_t)(a->frame[3] & 3) << 11 | (size_t)a->frame[4] << 3 | a->frame[5] >> 5;
        if (adts_sync(a->frame) && size >= ADTS_HEADER_SIZE) {
            if (!feed_to(a, size))
                return 0;
            /* Without enough in hand to see the next header, trust this one. */
            if (!feed_to(a, size + 2) || adts_sync(a->frame + size))
                return size;
        }
        if (++skipped > MAX_RESYNC_BYTES)
            return 0;
        memmove(a->frame, a->frame + 1, --a->fed);
    }
}

/* Drops the frame just decoded, keeping what was read beyond it. */
static void stream_frame_done(Aac *a, size_t size)
{
    a->fed -= size;
    memmove(a->frame, a->frame + size, a->fed);
}

/* Loads the next compressed frame into a->frame. Returns its size, 0 at the end. */
static size_t next_frame(Aac *a)
{
    unsigned char header[ADTS_HEADER_SIZE];
    unsigned bytes = 0, timestamp, duration;
    size_t size;

    if (a->feed)
        return next_stream_frame(a);
    if (a->is_mp4) {
        int64_t offset;

        if (a->sample >= a->sample_count)
            return 0;
        offset = (int64_t)MP4D_frame_offset(&a->mp4, a->track, a->sample++, &bytes, &timestamp, &duration);
        if (!bytes || !reserve_frame(a, bytes) || plat_fseek(a->file, offset, SEEK_SET) != 0 ||
            fread(a->frame, 1, bytes, a->file) != bytes)
            return 0;
        return bytes;
    }

    size = adts_frame_size(a->file, a->next_frame, header);
    if (!size || !reserve_frame(a, size) || plat_fseek(a->file, a->next_frame, SEEK_SET) != 0 ||
        fread(a->frame, 1, size, a->file) != size)
        return 0;
    a->next_frame += (int64_t)size;
    return size;
}

/* Decodes frames until one yields audio. Returns 0 at the end of the stream. */
static int decode_frame(Aac *a)
{
    NeAACDecFrameInfo info;
    int bad = 0;

    for (;;) {
        size_t size = next_frame(a);
        const short *pcm;

        if (!size)
            return 0;
        pcm = NeAACDecDecode(a->decoder, &info, a->frame, (unsigned long)size);
        if (a->feed)
            stream_frame_done(a, size);     /* the output is the decoder's own; the input is done with */
        if (info.error || !pcm || !info.samples || !info.channels) {
            if (info.error && ++bad > MAX_BAD_FRAMES)
                return 0;
            continue;
        }
        if (!a->channels) {
            a->channels = info.channels;
            a->rate = (int)info.samplerate;
        } else if (info.channels != a->channels) {
            return 0;       /* mid-stream format changes are not supported */
        }
        a->pcm = pcm;
        a->pcm_frames = info.samples / info.channels;
        a->pcm_pos = 0;
        return 1;
    }
}

static size_t aac_read(void *state, short *out, size_t frames)
{
    Aac *a = state;
    size_t done = 0;

    while (done < frames && a->left) {
        size_t n = a->pcm_frames - a->pcm_pos;

        if (!n) {
            if (!decode_frame(a))
                break;
            continue;
        }
        if (a->skip) {                  /* the encoder's priming, or short of a seek's target */
            if (n > a->skip)
                n = (size_t)a->skip;
            a->pcm_pos += n;
            a->skip -= n;
            continue;
        }
        if (n > frames - done)
            n = frames - done;
        if (n > a->left)
            n = (size_t)a->left;        /* the encoder's padding is never handed out */
        memcpy(out + done * a->channels, a->pcm + a->pcm_pos * a->channels, n * a->channels * sizeof(short));
        a->pcm_pos += n;
        a->left -= n;
        done += n;
    }
    return done;
}

static int aac_seek(void *state, uint64_t frame)
{
    Aac *a = state;
    unsigned char header[ADTS_HEADER_SIZE];
    unsigned bytes, timestamp, duration;

    if (a->feed)
        return 0;       /* what has been played is gone */
    a->pcm_frames = a->pcm_pos = 0;
    if (a->is_mp4) {
        /* Binary search for the last sample starting at or before the target. */
        uint64_t target = a->start + frame, at;
        uint64_t target_time = target * a->timescale / (unsigned)a->rate;
        unsigned lo = 0, hi = a->sample_count;

        while (hi - lo > 1) {
            unsigned mid = lo + (hi - lo) / 2;

            MP4D_frame_offset(&a->mp4, a->track, mid, &bytes, &timestamp, &duration);
            if (timestamp <= target_time)
                lo = mid;
            else
                hi = mid;
        }
        /* A frame decoded without the one before it comes out wrong, so
         * decoding starts a frame early, and that frame is dropped. From
         * the start, the decoder drops the first frame itself. */
        if (lo > 0)
            lo--;
        MP4D_frame_offset(&a->mp4, a->track, lo, &bytes, &timestamp, &duration);
        at = lo > 0 ? (uint64_t)timestamp * (unsigned)a->rate / a->timescale : a->frame_samples;
        a->sample = lo;
        NeAACDecPostSeekReset(a->decoder, (long)lo);
        a->skip = target > at ? target - at : 0;
        a->left = a->length > frame ? a->length - frame : 0;
    } else {
        uint64_t index = frame / a->frame_samples, i;
        int64_t offset = a->data_start;

        for (i = 0; i < index; i++) {
            size_t size = adts_frame_size(a->file, offset, header);

            if (!size)
                break;
            offset += (int64_t)size;
        }
        a->next_frame = offset;
        NeAACDecPostSeekReset(a->decoder, (long)index);
    }
    return 1;
}

static void aac_close(void *state)
{
    Aac *a = state;

    if (a->decoder)
        NeAACDecClose(a->decoder);
    if (a->is_mp4)
        MP4D_close(&a->mp4);
    if (a->file)
        fclose(a->file);
    free(a->frame);
    free(a);
}

/* --- Gapless MP4 --------------------------------------------------------------
 * An AAC encoder puts silence before the audio ("priming": 1024 frames from
 * ffmpeg, 2112 from Apple's encoders) and pads the last frame. An MP4 file
 * says how much, in the track's edit list (the standard way, written by
 * ffmpeg and newer encoders) or in iTunes' "iTunSMPB" tag. Without either,
 * the audio is taken to start one frame in, which is what the decoder
 * drops by itself, and to last as long as the track says. */

typedef struct {
    int64_t body, end;  /* file offsets: after the box's header, and after the box */
} Box;

static unsigned long be32(const unsigned char *p)
{
    return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3];
}

static int read_at(FILE *f, int64_t offset, void *buffer, size_t size)
{
    return plat_fseek(f, offset, SEEK_SET) == 0 && fread(buffer, 1, size, f) == size;
}

/* Finds a box of the given type among those from `from` to `to`. */
static int find_box(FILE *f, int64_t from, int64_t to, const char *type, Box *box)
{
    unsigned char header[16];

    while (to - from >= 8 && read_at(f, from, header, 8)) {
        uint64_t size = be32(header);
        int head = 8;

        if (size == 1) {        /* a 64-bit size follows: the audio of a file over 4 GB */
            if (to - from < 16 || !read_at(f, from + 8, header + 8, 8))
                return 0;
            size = (uint64_t)be32(header + 8) << 32 | be32(header + 12);
            head = 16;
        } else if (size == 0) {
            size = (uint64_t)(to - from);           /* to the end */
        }
        if (size < (uint64_t)head || size > (uint64_t)(to - from))
            return 0;
        if (memcmp(header + 4, type, 4) == 0) {
            box->body = from + head;
            box->end = from + (int64_t)size;
            return 1;
        }
        from += (int64_t)size;
    }
    return 0;
}

/* Fills in a->start and a->length, which hold the defaults, from the file
 * if it says. */
static void mp4_gapless(Aac *a, int64_t file_size)
{
    unsigned char d[24];
    unsigned long movie_scale = 0, i, entries;
    Box moov, box, trak, elst, item, name, data;

    if (!find_box(a->file, 0, file_size, "moov", &moov))
        return;
    /* The movie's time scale follows two dates, of 4 or 8 bytes each. */
    if (find_box(a->file, moov.body, moov.end, "mvhd", &box) && read_at(a->file, box.body, d, 24))
        movie_scale = be32(d + (d[0] == 1 ? 20 : 12));

    /* The edit list of the track being played: the first edit that is
     * not an empty one (a media time of -1) gives the start, in the
     * track's time scale, and the length, in the movie's. */
    trak.end = moov.body;
    for (i = 0; i <= a->track; i++)
        if (!find_box(a->file, trak.end, moov.end, "trak", &trak))
            break;
    if (i > a->track && movie_scale && find_box(a->file, trak.body, trak.end, "edts", &box) &&
        find_box(a->file, box.body, box.end, "elst", &elst) && read_at(a->file, elst.body, d, 8)) {
        int wide = d[0] == 1;
        int64_t at = elst.body + 8;

        for (entries = be32(d + 4); entries > 0; entries--, at += wide ? 20 : 12) {
            uint64_t duration, media_time;

            if (!read_at(a->file, at, d, wide ? 16 : 8))
                break;
            duration = wide ? (uint64_t)be32(d) << 32 | be32(d + 4) : be32(d);
            media_time = wide ? (uint64_t)be32(d + 8) << 32 | be32(d + 12) : be32(d + 4);
            if (media_time == (wide ? ~(uint64_t)0 : 0xFFFFFFFFu))
                continue;
            a->start = media_time * (unsigned)a->rate / a->timescale;
            if (duration)
                a->length = duration * (unsigned)a->rate / movie_scale;
            return;
        }
    }

    /* iTunSMPB, in moov/udta/meta/ilst, an item "----" with a "name" and
     * "data" (text after 8 bytes of type and locale): " 00000000 00000840
     * 000001C0 0000000000046E00 ...", in hex the priming, the padding and
     * the length, in output frames. */
    if (!find_box(a->file, moov.body, moov.end, "udta", &box) || !find_box(a->file, box.body, box.end, "meta", &box) ||
        !find_box(a->file, box.body + 4, box.end, "ilst", &box))
        return;
    for (item.end = box.body; find_box(a->file, item.end, box.end, "----", &item);) {
        char text[100], *p;
        unsigned long priming, length;

        if (!find_box(a->file, item.body, item.end, "name", &name) || name.end - name.body != 12 ||
            !read_at(a->file, name.body + 4, d, 8) || memcmp(d, "iTunSMPB", 8) != 0 ||
            !find_box(a->file, item.body, item.end, "data", &data) || data.end - data.body <= 8 ||
            data.end - data.body - 8 >= (int64_t)sizeof text || !read_at(a->file, data.body + 8, text, (size_t)(data.end - data.body - 8)))
            continue;
        text[data.end - data.body - 8] = '\0';
        strtoul(text, &p, 16);
        priming = strtoul(p, &p, 16);
        strtoul(p, &p, 16);
        length = strtoul(p, &p, 16);
        if (length) {
            a->start = priming;
            a->length = length;
        }
        return;
    }
}

static int open_mp4(Aac *a, int64_t file_size, uint64_t *length)
{
    unsigned long rate;
    unsigned char channels;
    unsigned i;

    if (!MP4D_open(&a->mp4, mp4_read, a->file, file_size))
        return 0;
    a->is_mp4 = 1;
    for (i = 0; i < a->mp4.track_count; i++) {
        const MP4D_track_t *track = &a->mp4.track[i];

        if (track->handler_type == MP4D_HANDLER_TYPE_SOUN &&
            track->object_type_indication == MP4_OBJECT_TYPE_AUDIO_ISO_IEC_14496_3 &&
            track->dsi && track->dsi_bytes && track->timescale)
            break;
    }
    if (i == a->mp4.track_count)
        return 0;       /* no AAC track (e.g. ALAC, or video only) */
    a->track = i;
    a->sample_count = a->mp4.track[i].sample_count;
    a->timescale = a->mp4.track[i].timescale;
    if (NeAACDecInit2(a->decoder, a->mp4.track[i].dsi, a->mp4.track[i].dsi_bytes, &rate, &channels) < 0)
        return 0;
    *length = ((uint64_t)a->mp4.track[i].duration_hi << 32 | a->mp4.track[i].duration_lo);
    return 1;
}

static int open_adts(Aac *a, uint64_t *frame_count)
{
    unsigned char header[ADTS_HEADER_SIZE + 3];
    unsigned long rate;
    unsigned char channels;
    size_t size;
    int64_t offset;

    /* Skip an ID3v2 tag if present. */
    if (fseek(a->file, 0, SEEK_SET) == 0 && fread(header, 1, 10, a->file) == 10 &&
        memcmp(header, "ID3", 3) == 0)
        a->data_start = 10 + ((long)(header[6] & 0x7F) << 21 | (long)(header[7] & 0x7F) << 14 |
                              (long)(header[8] & 0x7F) << 7 | (long)(header[9] & 0x7F));

    size = adts_frame_size(a->file, a->data_start, header);
    if (!size || !reserve_frame(a, size) || plat_fseek(a->file, a->data_start, SEEK_SET) != 0 ||
        fread(a->frame, 1, size, a->file) != size)
        return 0;
    if (NeAACDecInit(a->decoder, a->frame, (unsigned long)size, &rate, &channels) < 0)
        return 0;
    a->next_frame = a->data_start;

    /* Count the frames to learn the length. */
    for (offset = a->data_start; (size = adts_frame_size(a->file, offset, header)) != 0; offset += (int64_t)size)
        (*frame_count)++;
    return 1;
}

static void configure(Aac *a)
{
    NeAACDecConfigurationPtr config = NeAACDecGetCurrentConfiguration(a->decoder);

    config->outputFormat = FAAD_FMT_16BIT;
    config->downMatrix = 1;     /* fold 5.1 down to stereo */
    NeAACDecSetConfiguration(a->decoder, config);
}

int codec_open_aac_stream(CodecFeed feed, void *user, Codec *codec)
{
    Aac *a = calloc(1, sizeof *a);
    unsigned long rate;
    unsigned char channels;
    size_t size;

    if (!a)
        return 0;
    a->feed = feed;
    a->feed_user = user;
    a->left = (uint64_t)-1;     /* a stream goes on */
    a->decoder = NeAACDecOpen();
    /* Room for the largest frame and the start of the one after it. */
    if (!a->decoder || !reserve_frame(a, ADTS_MAX_FRAME + ADTS_HEADER_SIZE)) {
        aac_close(a);
        return 0;
    }
    configure(a);
    /* The first frame configures the decoder and stays in place to be
     * decoded; that reveals the real output format (see codec_open_aac). */
    size = next_stream_frame(a);
    if (!size || NeAACDecInit(a->decoder, a->frame, (unsigned long)size, &rate, &channels) < 0 ||
        !decode_frame(a) || a->channels > 2) {
        aac_close(a);
        return 0;
    }
    codec->state = a;
    codec->channels = a->channels;
    codec->rate = a->rate;
    codec->length = 0;
    codec->read = aac_read;
    codec->seek = aac_seek;
    codec->close = aac_close;
    return 1;
}

int codec_open_aac(const char *path, Codec *codec)
{
    Aac *a = calloc(1, sizeof *a);
    unsigned char head[8];
    uint64_t length = 0;
    int64_t file_size;
    int ok;

    if (!a)
        return 0;
    a->file = plat_fopen(path, "rb");
    a->decoder = NeAACDecOpen();
    if (!a->file || !a->decoder || fread(head, 1, sizeof head, a->file) != sizeof head ||
        plat_fseek(a->file, 0, SEEK_END) != 0 || (file_size = plat_ftell(a->file)) <= 0) {
        aac_close(a);
        return 0;
    }
    configure(a);

    if (memcmp(head + 4, "ftyp", 4) == 0)
        ok = open_mp4(a, file_size, &length);
    else
        ok = open_adts(a, &length);

    /* Decoding the first frame reveals the real output format; it can
     * differ from the headers when SBR or parametric stereo is in use. */
    if (!ok || !decode_frame(a) || a->channels > 2) {
        aac_close(a);
        return 0;
    }
    a->frame_samples = (unsigned)a->pcm_frames;
    a->left = (uint64_t)-1;
    if (a->is_mp4) {
        a->start = a->frame_samples;
        a->length = length * (unsigned)a->rate / a->timescale;
        mp4_gapless(a, file_size);
        if (a->start < a->frame_samples)
            a->start = a->frame_samples;    /* earlier than the decoder lets us see */
        a->skip = a->start - a->frame_samples;
        a->left = length = a->length;
    } else if (length) {
        length = (length - 1) * a->frame_samples;   /* the decoder swallows the first frame */
    }

    codec->state = a;
    codec->channels = a->channels;
    codec->rate = a->rate;
    codec->length = length;
    codec->read = aac_read;
    codec->seek = aac_seek;
    codec->close = aac_close;
    return 1;
}
