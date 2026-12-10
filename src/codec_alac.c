/* Apple Lossless (ALAC) from an MP4/M4A container, demuxed with minimp4.
 *
 * Apple's decoder (third_party/alac) supplies the two hard parts: the
 * adaptive Golomb entropy decoder (dyn_decomp) and the adaptive predictor
 * (unpc_block). The frame layout around them, which Apple has in C++, is
 * done here, with checks that the original lacks: every field read from the
 * file is bounded before it is used as a count, a shift or an index. Its
 * own bit reader reads nothing past the end of a frame, and the entropy
 * decoder, which reads a few bytes ahead, gets a frame padded with zeros.
 *
 * Output is 16-bit: 20- and 24-bit audio loses its lowest bits. Mono and
 * stereo only. */
#include "codec.h"
#include "platform.h"

#include "../third_party/minimp4.h"
#include "../third_party/alac/ALACBitUtilities.h"
#include "../third_party/alac/aglib.h"
#include "../third_party/alac/dplib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAME_MAX       65536   /* samples per frame; Apple's encoder uses 4096 */
#define COEFS_MAX       32      /* predictor coefficients, from a 5-bit count */
#define PAD             16      /* zero bytes after a frame, for the entropy decoder's reads ahead */
#define MAX_BAD_FRAMES  32      /* in a row, before the rest of the file is given up */

typedef struct {
    FILE *file;
    MP4D_demux_t mp4;
    unsigned track, sample, sample_count, timescale;

    /* ALACSpecificConfig, from the 'alac' box in the sample description */
    unsigned frame_length, bit_depth, channels, rate, pb, mb, kb, max_run;

    /* A compressed frame, then PAD zero bytes; allocated to fit each frame
     * exactly, so that the tests' address checker sees any read beyond. */
    unsigned char *packet;
    size_t packet_max;
    /* Per frame: the entropy decoder's output, each channel after the
     * predictor, and the low bytes "shifted off" before compression. The
     * first three have COEFS_MAX entries more than a frame, for the
     * predictor's warm-up when a frame is shorter than its order. */
    int32_t *predictor, *mix[2];
    uint16_t *shifted;

    short *pcm;                     /* the decoded frame, interleaved */
    size_t pcm_frames, pcm_pos;
    uint64_t length, left, skip;    /* in samples */
} Alac;

/* --- Bits ----------------------------------------------------------------- */

typedef struct {
    const unsigned char *data;
    size_t bits, pos;               /* size and position in bits; pos may pass the end */
} Bits;

static uint32_t get(Bits *b, unsigned n)   /* n <= 32; zeros past the end */
{
    uint32_t value = 0;

    while (n--) {
        unsigned bit = b->pos < b->bits ? b->data[b->pos >> 3] >> (7 - (b->pos & 7)) & 1 : 0;

        value = value << 1 | bit;
        b->pos++;
    }
    return value;
}

static int32_t sign_extend(uint32_t value, unsigned bits)
{
    uint32_t sign = 1u << (bits - 1);

    return (int32_t)((value ^ sign) - sign);
}

/* --- One frame ---------------------------------------------------------- */

/* Entropy decoding and prediction of one channel into `out`. */
static int predict(Alac *a, Bits *b, int32_t *out, unsigned samples, unsigned chan_bits,
                   unsigned mode, unsigned den_shift, unsigned pb_factor, int16_t *coefs, unsigned num)
{
    AGParamRec params;
    BitBuffer stream;
    uint32_t used = 0;
    size_t byte = b->pos >> 3;

    if (b->pos >= b->bits)
        return 0;
    /* A buffer starting at the current byte: dyn_decomp measures its end
     * from there. */
    stream.cur = (uint8_t *)b->data + byte;
    stream.end = (uint8_t *)b->data + (b->bits >> 3);
    stream.bitIndex = (uint32_t)(b->pos & 7);
    stream.byteSize = (uint32_t)((b->bits >> 3) - byte);
    set_ag_params(&params, a->mb, (a->pb * pb_factor) / 4, a->kb, samples, samples, a->max_run);
    if (dyn_decomp(&params, &stream, a->predictor, (int32_t)samples, (int32_t)chan_bits, &used) != ALAC_noErr)
        return 0;
    b->pos += used;
    if (mode != 0)      /* first-order, in place, before the real predictor */
        unpc_block(a->predictor, a->predictor, (int32_t)samples, NULL, 31, chan_bits, 0);
    unpc_block(a->predictor, out, (int32_t)samples, coefs, (int32_t)num, chan_bits, den_shift);
    return 1;
}

/* One single channel element (nch 1) or channel pair element (nch 2), into
 * a->pcm at channel `first`. `samples` comes in as the frame's length and
 * goes out as this element's. */
static int element(Alac *a, Bits *b, unsigned nch, unsigned first, unsigned *samples)
{
    unsigned header, partial, bytes_shifted, escape, shift, chan_bits, mix_bits = 0, ch, i;
    int mix_res = 0;

    get(b, 4);                          /* element instance tag */
    if (get(b, 12) != 0)                /* unused */
        return 0;
    header = get(b, 4);
    partial = header >> 3;
    bytes_shifted = header >> 1 & 3;
    escape = header & 1;
    shift = bytes_shifted * 8;
    if (shift >= a->bit_depth)
        return 0;
    chan_bits = a->bit_depth - shift + (nch - 1);   /* a pair's side channel needs a bit more */
    if (partial) {
        *samples = get(b, 32);
        if (*samples == 0 || *samples > a->frame_length)
            return 0;
    }

    if (!escape) {
        unsigned mode[2], den_shift[2], pb_factor[2], num[2];
        int16_t coefs[2][COEFS_MAX];
        size_t shifted_at;

        mix_bits = get(b, 8);
        mix_res = (int8_t)get(b, 8);
        if (mix_bits > 31)
            return 0;
        for (ch = 0; ch < nch; ch++) {
            header = get(b, 8);
            mode[ch] = header >> 4;
            den_shift[ch] = header & 15;
            header = get(b, 8);
            pb_factor[ch] = header >> 5;
            num[ch] = header & 31;
            for (i = 0; i < num[ch]; i++)
                coefs[ch][i] = (int16_t)get(b, 16);
        }
        /* The shifted-off bytes come first; they are read after the rest. */
        shifted_at = b->pos;
        b->pos += (size_t)shift * nch * *samples;
        for (ch = 0; ch < nch; ch++)
            if (!predict(a, b, a->mix[ch], *samples, chan_bits, mode[ch], den_shift[ch], pb_factor[ch],
                         coefs[ch], num[ch]))
                return 0;
        if (shift) {
            Bits low = *b;

            low.pos = shifted_at;
            for (i = 0; i < *samples * nch; i++)
                a->shifted[i] = (uint16_t)get(&low, shift);
        }
    } else {
        /* Uncompressed: the samples as they are, channel after channel. */
        for (i = 0; i < *samples; i++)
            for (ch = 0; ch < nch; ch++)
                a->mix[ch][i] = sign_extend(get(b, a->bit_depth), a->bit_depth);
        shift = 0;
    }
    if (b->pos > b->bits)
        return 0;

    /* Undo the stereo matrix and the shift, and keep the top 16 bits. */
    for (i = 0; i < *samples; i++) {
        int32_t s[2];

        s[0] = a->mix[0][i];
        if (nch == 2) {
            int32_t u = a->mix[0][i], v = a->mix[1][i];

            if (mix_res) {
                s[0] = (int32_t)((int64_t)u + v - (((int64_t)mix_res * v) >> mix_bits));
                s[1] = s[0] - v;
            } else {
                s[1] = v;
            }
        }
        for (ch = 0; ch < nch; ch++) {
            uint32_t value = (uint32_t)s[ch];

            if (shift)
                value = value << shift | a->shifted[i * nch + ch];
            a->pcm[(size_t)i * a->channels + first + ch] = (short)(uint16_t)(value >> (a->bit_depth - 16));
        }
    }
    return 1;
}

/* Decodes the packet of `size` bytes into a->pcm. */
static int decode_packet(Alac *a, size_t size)
{
    Bits b;
    unsigned done = 0, samples = 0;

    b.data = a->packet;
    b.bits = size * 8;
    b.pos = 0;
    memset(a->packet + size, 0, PAD);
    while (done < a->channels && b.pos < b.bits) {
        unsigned tag = get(&b, 3), nch, length = a->frame_length;

        if (tag == ID_END)
            break;
        if (tag == ID_DSE) {            /* data stream element: skipped */
            unsigned count, aligned;

            get(&b, 4);
            aligned = get(&b, 1);
            count = get(&b, 8);
            if (count == 255)
                count += get(&b, 8);
            if (aligned)
                b.pos = (b.pos + 7) & ~(size_t)7;
            b.pos += (size_t)count * 8;
            continue;
        }
        if (tag == ID_FIL) {            /* fill element: skipped */
            unsigned count = get(&b, 4);

            if (count == 15)
                count += get(&b, 8) - 1;
            b.pos += (size_t)count * 8;
            continue;
        }
        if (tag != ID_SCE && tag != ID_LFE && tag != ID_CPE)
            return 0;                   /* not used by ALAC */
        nch = tag == ID_CPE ? 2 : 1;
        if (done + nch > a->channels)
            break;
        if (!element(a, &b, nch, done, &length) || (done && length != samples))
            return 0;
        samples = length;
        done += nch;
    }
    if (!done)
        return 0;
    for (; done < a->channels; done++) {    /* a channel the frame lacks is silent */
        unsigned i;

        for (i = 0; i < samples; i++)
            a->pcm[(size_t)i * a->channels + done] = 0;
    }
    a->pcm_frames = samples;
    a->pcm_pos = 0;
    return 1;
}

/* Decodes the next frame of the file; skips damaged ones. */
static int next_frame(Alac *a)
{
    int bad = 0;

    while (a->sample < a->sample_count && bad < MAX_BAD_FRAMES) {
        unsigned bytes, timestamp, duration;
        int64_t offset = (int64_t)MP4D_frame_offset(&a->mp4, a->track, a->sample++, &bytes, &timestamp, &duration);

        unsigned char *packet = bytes && bytes <= a->packet_max ? realloc(a->packet, bytes + PAD) : NULL;

        if (packet) {
            a->packet = packet;
            if (plat_fseek(a->file, offset, SEEK_SET) == 0 && fread(packet, 1, bytes, a->file) == bytes &&
                decode_packet(a, bytes))
                return 1;
        }
        bad++;
    }
    return 0;
}

/* --- Codec ---------------------------------------------------------------- */

static size_t alac_read(void *state, short *out, size_t frames)
{
    Alac *a = state;
    size_t done = 0;

    while (done < frames && a->left) {
        size_t n;

        if (a->pcm_pos == a->pcm_frames && !next_frame(a))
            break;
        if (a->skip) {
            n = a->pcm_frames - a->pcm_pos;
            if (n > a->skip)
                n = (size_t)a->skip;
            a->pcm_pos += n;
            a->skip -= n;
            continue;
        }
        n = a->pcm_frames - a->pcm_pos;
        if (n > frames - done)
            n = frames - done;
        if (n > a->left)
            n = (size_t)a->left;
        memcpy(out + done * a->channels, a->pcm + a->pcm_pos * a->channels, n * a->channels * sizeof *out);
        a->pcm_pos += n;
        a->left -= n;
        done += n;
    }
    return done;
}

static int alac_seek(void *state, uint64_t frame)
{
    Alac *a = state;
    uint64_t target = frame * a->timescale / a->rate, at;
    unsigned lo = 0, hi = a->sample_count, bytes, timestamp, duration;

    /* Every frame stands alone: start at the last one beginning at or
     * before the target. */
    while (hi - lo > 1) {
        unsigned mid = lo + (hi - lo) / 2;

        MP4D_frame_offset(&a->mp4, a->track, mid, &bytes, &timestamp, &duration);
        if (timestamp <= target)
            lo = mid;
        else
            hi = mid;
    }
    MP4D_frame_offset(&a->mp4, a->track, lo, &bytes, &timestamp, &duration);
    a->sample = lo;
    a->pcm_frames = a->pcm_pos = 0;
    at = (uint64_t)timestamp * a->rate / a->timescale;
    a->skip = frame > at ? frame - at : 0;
    a->left = a->length > frame ? a->length - frame : 0;
    return 1;
}

static void alac_close(void *state)
{
    Alac *a = state;

    if (!a)
        return;
    if (a->file) {
        MP4D_close(&a->mp4);
        fclose(a->file);
    }
    free(a->packet);
    free(a->predictor);
    free(a->mix[0]);
    free(a->mix[1]);
    free(a->shifted);
    free(a->pcm);
    free(a);
}

/* --- The container ------------------------------------------------------ */

static unsigned long be32(const unsigned char *p)
{
    return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3];
}

static int read_at(FILE *f, int64_t offset, void *buffer, size_t size)
{
    return plat_fseek(f, offset, SEEK_SET) == 0 && fread(buffer, 1, size, f) == size;
}

/* Finds a box of the given type among those from `from` to `to`: where its
 * body starts, and where the box ends. */
static int find_box(FILE *f, int64_t from, int64_t to, const char *type, int64_t *body, int64_t *end)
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
            size = (uint64_t)(to - from);
        }
        if (size < (uint64_t)head || size > (uint64_t)(to - from))
            return 0;
        if (memcmp(header + 4, type, 4) == 0) {
            *body = from + head;
            *end = from + (int64_t)size;
            return 1;
        }
        from += (int64_t)size;
    }
    return 0;
}

/* The first track whose sample description is ALAC: its index among the
 * tracks and its 24-byte ALACSpecificConfig. */
static int find_alac(FILE *f, int64_t file_size, unsigned *track, unsigned char config[24])
{
    int64_t moov, moov_end, trak_end, pos, body, end;
    unsigned index;

    if (!find_box(f, 0, file_size, "moov", &moov, &moov_end))
        return 0;
    for (index = 0, pos = moov; find_box(f, pos, moov_end, "trak", &body, &trak_end); index++, pos = trak_end) {
        unsigned char entry[8];

        if (find_box(f, body, trak_end, "mdia", &body, &end) && find_box(f, body, end, "minf", &body, &end) &&
            find_box(f, body, end, "stbl", &body, &end) && find_box(f, body, end, "stsd", &body, &end) &&
            end - body >= 16 && read_at(f, body + 8, entry, sizeof entry) && memcmp(entry + 4, "alac", 4) == 0) {
            /* The sample entry: 8 bytes of header, 28 of audio sample
             * entry, then its own 'alac' box: version/flags, config. */
            int64_t entry_end = body + 8 + (int64_t)be32(entry);

            if (entry_end > end)
                return 0;
            if (find_box(f, body + 8 + 8 + 28, entry_end, "alac", &body, &end) && end - body >= 4 + 24 &&
                read_at(f, body + 4, config, 24)) {
                *track = index;
                return 1;
            }
            return 0;
        }
    }
    return 0;
}

static int mp4_read(int64_t offset, void *buffer, size_t size, void *token)
{
    FILE *f = token;

    return plat_fseek(f, offset, SEEK_SET) != 0 || fread(buffer, 1, size, f) != size;
}

int codec_is_alac(const char *path)
{
    FILE *f = plat_fopen(path, "rb");
    unsigned char config[24];
    unsigned track;
    int64_t size;
    int found;

    if (!f)
        return 0;
    found = plat_fseek(f, 0, SEEK_END) == 0 && (size = plat_ftell(f)) > 0 && find_alac(f, size, &track, config);
    fclose(f);
    return found;
}

int codec_open_alac(const char *path, Codec *codec)
{
    Alac *a = calloc(1, sizeof *a);
    unsigned char config[24];
    int64_t file_size;
    const MP4D_track_t *track;
    size_t frame;

    if (!a)
        return 0;
    a->file = plat_fopen(path, "rb");
    if (!a->file || plat_fseek(a->file, 0, SEEK_END) != 0 || (file_size = plat_ftell(a->file)) <= 0 ||
        !find_alac(a->file, file_size, &a->track, config) || !MP4D_open(&a->mp4, mp4_read, a->file, file_size)) {
        if (a->file)
            fclose(a->file);
        a->file = NULL;
        alac_close(a);
        return 0;
    }

    a->frame_length = (unsigned)be32(config);
    a->bit_depth = config[5];
    a->pb = config[6];
    a->mb = config[7];
    a->kb = config[8];
    a->channels = config[9];
    a->max_run = (unsigned)config[10] << 8 | config[11];
    a->rate = (unsigned)be32(config + 20);
    track = a->track < a->mp4.track_count ? &a->mp4.track[a->track] : NULL;
    if (config[4] != 0 || a->frame_length == 0 || a->frame_length > FRAME_MAX ||
        (a->bit_depth != 16 && a->bit_depth != 20 && a->bit_depth != 24) ||
        a->channels < 1 || a->channels > 2 || a->kb > 31 || a->rate == 0 ||
        !track || track->handler_type != MP4D_HANDLER_TYPE_SOUN || !track->sample_count || !track->timescale) {
        alac_close(a);
        return 0;
    }
    a->sample_count = track->sample_count;
    a->timescale = track->timescale;
    a->length = ((uint64_t)track->duration_hi << 32 | track->duration_lo) * a->rate / a->timescale;
    if (!a->length)
        a->length = (uint64_t)a->sample_count * a->frame_length;
    a->left = a->length;

    /* The largest frame: every sample uncompressed, and the headers. */
    frame = a->frame_length;
    a->packet_max = frame * a->channels * 4 + 64;
    a->predictor = calloc(frame + COEFS_MAX, sizeof *a->predictor);
    a->mix[0] = calloc(frame + COEFS_MAX, sizeof *a->mix[0]);
    a->mix[1] = calloc(frame + COEFS_MAX, sizeof *a->mix[1]);
    a->shifted = calloc(frame * 2, sizeof *a->shifted);
    a->pcm = malloc(frame * a->channels * sizeof *a->pcm);
    if (!a->predictor || !a->mix[0] || !a->mix[1] || !a->shifted || !a->pcm || !next_frame(a)) {
        alac_close(a);
        return 0;
    }

    codec->state = a;
    codec->channels = (int)a->channels;
    codec->rate = (int)a->rate;
    codec->length = a->length;
    codec->read = alac_read;
    codec->seek = alac_seek;
    codec->close = alac_close;
    codec->take_title = NULL;
    return 1;
}
