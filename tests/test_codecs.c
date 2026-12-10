/* The decoders in codec_*.c, run on the sample files in tests/media and on
 * a module generated here. No sound device is involved.
 *
 *     build/test/test_codecs tests/media
 */
#include "audio.h"
#include "codec.h"
#include "test.h"

#include <time.h>

#include "../third_party/miniaudio.h"

/* A damaged file can ask for gigabytes, which a real malloc() refuses with
 * NULL; the address checker would end the test instead. The libraries'
 * handling of that NULL is what check_damaged_headers() tests. */
const char *__asan_default_options(void);
const char *__asan_default_options(void)
{
    return "allocator_may_return_null=1";
}

/* Opens a file, decodes all of it, seeks back and forth, and compares what
 * came out with what is expected. `frames` is the exact length where it is
 * known, or 0 to only require something plausible. */
static void check_file(const char *path, int channels, int rate, uint64_t frames)
{
    static short buffer[4096 * 2];
    uint64_t decoded = 0, again = 0;
    double energy = 0;
    Codec codec;
    size_t n, i;

    printf("  %s\n", strrchr(path, '/') + 1);
    memset(&codec, 0, sizeof codec);
    CHECK(codec_open(path, &codec));
    if (!codec.read)
        return;
    CHECK_INT(codec.channels, channels);
    CHECK_INT(codec.rate, rate);
    if (frames)
        CHECK_INT(codec.length, frames);

    while ((n = codec.read(codec.state, buffer, 4096)) > 0 && decoded < 10000000) {
        for (i = 0; i < n * (size_t)codec.channels; i++)
            energy += (double)buffer[i] * buffer[i];
        decoded += n;
    }
    /* The declared length is right to within a couple of codec frames. */
    CHECK(decoded > 0 && decoded + 2304 >= codec.length && decoded <= codec.length + 4096);
    CHECK(energy > 0);

    /* Seeking to the middle leaves about half; seeking to 0 starts over. */
    CHECK(codec.seek(codec.state, codec.length / 2));
    while ((n = codec.read(codec.state, buffer, 4096)) > 0 && again < 10000000)
        again += n;
    CHECK(again > 0 && again <= decoded);
    CHECK(codec.seek(codec.state, 0));
    CHECK(codec.read(codec.state, buffer, 1024) == 1024 || decoded < 1024);
    codec.close(codec.state);
}

/* All of a file, decoded: up to `max` frames, interleaved. */
static size_t decode_all(const char *path, short *out, size_t max, Codec *codec)
{
    size_t done = 0, n;

    memset(codec, 0, sizeof *codec);
    if (!codec_open(path, codec))
        return 0;
    while (done < max && (n = codec->read(codec->state, out + done * codec->channels,
                                          max - done < 4096 ? max - done : 4096)) > 0)
        done += n;
    codec->close(codec->state);
    return done;
}

static unsigned char *find4(unsigned char *data, size_t size, const char *what)
{
    unsigned char *p = memmem(data, size, what, 4);

    CHECK(p != NULL);
    return p;
}

static void put32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

/* Gapless AAC: sfx-aac.mp4 is from ffmpeg, whose edit list says the audio
 * starts after 1024 frames of priming (which the decoder drops by itself)
 * and lasts 192 ms. Copies are made that say the priming is 2112 frames,
 * as Apple's encoders have it, and the audio 7200 frames long: once in the
 * edit list, once in an iTunSMPB tag instead. Each must come out as exactly
 * the original's frames from 1088 on, and 7200 of them. Seeking must give
 * what decoding from the start gives. */
static void check_gapless_aac(const char *media)
{
    static short plain[12000 * 2], trimmed[12000 * 2], sought[2000 * 2];
    static unsigned char data[8192], copy[8192];
    char path[512];
    size_t size, plain_n, n, i;
    unsigned char *elst, *ilst, *box;
    int same, differ;
    Codec codec;
    FILE *f;

    printf("  gapless aac\n");
    snprintf(path, sizeof path, "%s/sfx-aac.mp4", media);
    f = fopen(path, "rb");
    size = f ? fread(data, 1, sizeof data, f) : 0;
    if (f)
        fclose(f);
    CHECK(size > 0 && size < sizeof data - 200);
    plain_n = decode_all(path, plain, 12000, &codec);
    CHECK_INT(plain_n, 9216);

    /* Seeking, here and in a trimmed copy below, lands on the frame asked
     * for, decoded as if from the start (to within rounding). */
    memset(&codec, 0, sizeof codec);
    CHECK(codec_open(path, &codec));
    CHECK(codec.seek(codec.state, 5000));
    n = codec.read(codec.state, sought, 2000);
    codec.close(codec.state);
    CHECK_INT(n, 2000);
    for (i = 0, differ = 0; i < 2000 * 2; i++)
        differ += abs(sought[i] - plain[5000 * 2 + i]) > 2;
    CHECK_INT(differ, 0);

    /* In the edit list: entry 1, duration 150 ms (the movie counts in
     * thousandths), media time 2112. */
    elst = find4(data, size, "elst");
    if (!elst)
        return;
    memcpy(copy, data, size);
    CHECK(copy[elst - data + 4] == 0 && copy[elst - data + 11] == 1);
    put32(copy + (elst - data) + 12, 150);
    put32(copy + (elst - data) + 16, 2112);
    test_write(test_path("edit.mp4"), copy, size);
    n = decode_all(test_path("edit.mp4"), trimmed, 12000, &codec);
    CHECK_INT(codec.length, 7200);
    CHECK_INT(n, 7200);
    for (i = 0, same = 1; i < n * 2; i++)
        same &= trimmed[i] == plain[1088 * 2 + i];
    CHECK(same);
    memset(&codec, 0, sizeof codec);
    CHECK(codec_open(test_path("edit.mp4"), &codec));
    CHECK(codec.seek(codec.state, 3000));
    n = codec.read(codec.state, sought, 2000);
    CHECK_INT(n, 2000);
    for (i = 0, differ = 0; i < 2000 * 2; i++)
        differ += abs(sought[i] - trimmed[3000 * 2 + i]) > 2;
    CHECK_INT(differ, 0);
    CHECK(codec.seek(codec.state, 7000));
    CHECK_INT(codec.read(codec.state, sought, 2000), 200);  /* and stops where the audio does */
    codec.close(codec.state);

    /* No edit list (renamed out of the way), no tag: as the track says. */
    memcpy(copy, data, size);
    memcpy(copy + (elst - data), "free", 4);
    test_write(test_path("plain.mp4"), copy, size);
    CHECK_INT(decode_all(test_path("plain.mp4"), trimmed, 12000, &codec), 9216);

    /* iTunSMPB, as iTunes writes it, added at the end of the ilst. */
    {
        static const char text[] = " 00000000 00000840 000001C0 0000000000001C20 00000000 00000000";
        unsigned char item[200], *p = item + 8;
        size_t item_size;
        const char *parents[] = { "ilst", "meta", "udta", "moov" };

        put32(p, 28);
        memcpy(p + 4, "mean\0\0\0\0com.apple.iTunes", 24);
        p += 28;
        put32(p, 20);
        memcpy(p + 4, "name\0\0\0\0iTunSMPB", 16);
        p += 20;
        put32(p, 16 + sizeof text - 1);
        memcpy(p + 4, "data\0\0\0\1\0\0\0\0", 12);
        memcpy(p + 16, text, sizeof text - 1);
        p += 16 + sizeof text - 1;
        item_size = (size_t)(p - item);
        put32(item, (unsigned long)item_size);
        memcpy(item + 4, "----", 4);

        ilst = find4(copy, size, "ilst");
        if (!ilst)
            return;
        box = ilst - 4;
        i = (size_t)(box - copy) + ((size_t)box[0] << 24 | box[1] << 16 | box[2] << 8 | box[3]);
        memmove(copy + i + item_size, copy + i, size - i);
        memcpy(copy + i, item, item_size);
        size += item_size;
        for (n = 0; n < 4; n++) {
            box = find4(copy, size, parents[n]) - 4;
            put32(box, ((unsigned long)box[0] << 24 | box[1] << 16 | box[2] << 8 | box[3]) + item_size);
        }
        test_write(test_path("itunes.m4a"), copy, size);
    }
    n = decode_all(test_path("itunes.m4a"), trimmed, 12000, &codec);
    CHECK_INT(codec.length, 7200);
    CHECK_INT(n, 7200);
    for (i = 0, same = 1; i < n * 2; i++)
        same &= trimmed[i] == plain[1088 * 2 + i];
    CHECK(same);
}

/* Vorbis and Opus need nothing of ours to be gapless; this checks they
 * are. The end: exactly as many frames as the stream's last granule
 * position (less Opus's pre-skip) says. The start: no silence put in front,
 * so the audio lines up with the same sound in sfx.flac at offset 0, better
 * than at any other offset close by. */
static void check_gapless_ogg(const char *media, const char *file)
{
    static float flac[10240];
    static short pcm[12000 * 2];
    static unsigned char data[16384];
    char path[512];
    ma_decoder decoder;
    ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 1, 0);
    ma_uint64 flac_n = 0;
    unsigned long long granule = 0;
    size_t size, n, i;
    int offset, best = -99, opus;
    double best_r = -2;
    Codec codec;
    FILE *f;

    printf("  gapless %s\n", file);
    snprintf(path, sizeof path, "%s/sfx.flac", media);
    CHECK(ma_decoder_init_file(path, &config, &decoder) == MA_SUCCESS);
    ma_decoder_read_pcm_frames(&decoder, flac, 10240, &flac_n);
    ma_decoder_uninit(&decoder);

    snprintf(path, sizeof path, "%s/%s", media, file);
    f = fopen(path, "rb");
    size = f ? fread(data, 1, sizeof data, f) : 0;
    if (f)
        fclose(f);
    CHECK(size > 0 && size < sizeof data);
    for (i = 0; i + 27 < size; i++)         /* the last page's granule position */
        if (memcmp(data + i, "OggS", 4) == 0)
            for (granule = 0, n = 0; n < 8; n++)
                granule |= (unsigned long long)data[i + 6 + n] << (8 * n);
    opus = memmem(data, size, "OpusHead", 8) != NULL;
    if (opus) {
        unsigned char *head = memmem(data, size, "OpusHead", 8);

        granule -= (unsigned)(head[10] | head[11] << 8);
    }

    n = decode_all(path, pcm, 12000, &codec);
    CHECK_INT(n, granule);
    CHECK_INT(codec.length, granule);
    for (offset = -50; offset <= 50; offset++) {
        double xy = 0, xx = 0, yy = 0, r;

        for (i = 0; i < 4000; i++) {
            long j = (long)i + offset;
            double x = flac[i], y;

            if (j < 0 || (size_t)j >= n)
                continue;
            y = pcm[j * codec.channels] / 32768.0;
            xy += x * y;
            xx += x * x;
            yy += y * y;
        }
        r = xx > 0 && yy > 0 ? xy / sqrt(xx * yy) : 0;
        if (r > best_r) {
            best_r = r;
            best = offset;
        }
    }
    CHECK_INT(best, 0);
    CHECK(best_r > 0.95);
}

/* --- ALAC --------------------------------------------------------------------
 * Files assembled here: an MP4 container around frames written bit by bit.
 * Most frames are "escape" frames, which hold the samples uncompressed, so
 * what must come out is known exactly. Frames with compressed headers and
 * random contents, and damaged copies of the good files, go through Apple's
 * entropy decoder and predictor, which the tests build with the address
 * checker. */

typedef struct {
    unsigned char data[1 << 18];
    size_t bits;
} BitWriter;

static void put_bits(BitWriter *w, uint32_t value, unsigned n)
{
    while (n--) {
        size_t byte = w->bits >> 3;

        if (byte >= sizeof w->data)
            return;
        if (!(w->bits & 7))
            w->data[byte] = 0;
        w->data[byte] |= (unsigned char)((value >> n & 1) << (7 - (w->bits & 7)));
        w->bits++;
    }
}

static void be16(Bytes *b, unsigned v)
{
    bytes_u8(b, v >> 8 & 255);
    bytes_u8(b, v & 255);
}

static void box(Bytes *out, const char *type, Bytes *body)
{
    bytes_be32(out, body->size + 8);
    bytes_add(out, type, 4);
    bytes_add(out, body->data, body->size);
    free(body->data);
    memset(body, 0, sizeof *body);
}

/* An MP4 file with one ALAC track: `count` frames, whose bytes follow each
 * other in `frames` with the sizes in `sizes`; the last one holds `last`
 * samples, the others `frame_length`. */
static void write_alac_mp4(const char *path, const unsigned char *frames, const size_t *sizes, unsigned count,
                           unsigned frame_length, unsigned last, unsigned channels, unsigned depth, unsigned rate)
{
    Bytes file = { NULL, 0, 0 }, b = { NULL, 0, 0 }, entry = { NULL, 0, 0 }, stsd = { NULL, 0, 0 };
    Bytes stbl = { NULL, 0, 0 }, minf = { NULL, 0, 0 }, mdia = { NULL, 0, 0 }, trak = { NULL, 0, 0 };
    Bytes moov = { NULL, 0, 0 };
    size_t total = 0, i;

    for (i = 0; i < count; i++)
        total += sizes[i];
    bytes_str(&b, "M4A ");
    bytes_be32(&b, 0);
    box(&file, "ftyp", &b);
    bytes_add(&b, frames, total);
    box(&file, "mdat", &b);         /* the frames start 8 bytes into it, at 24 */

    /* sample entry: audio sample entry fields, then the 'alac' box */
    bytes_add(&entry, NULL, 6);
    be16(&entry, 1);
    bytes_add(&entry, NULL, 8);
    be16(&entry, channels);
    be16(&entry, depth);
    be16(&entry, 0);
    be16(&entry, 0);
    bytes_be32(&entry, (unsigned long)rate << 16);
    bytes_be32(&b, 0);
    bytes_be32(&b, frame_length);
    bytes_u8(&b, 0);                /* compatible version */
    bytes_u8(&b, depth);
    bytes_u8(&b, 40);               /* pb, mb, kb: Apple's defaults */
    bytes_u8(&b, 10);
    bytes_u8(&b, 14);
    bytes_u8(&b, channels);
    be16(&b, 255);                  /* max run */
    bytes_be32(&b, 0);
    bytes_be32(&b, 0);
    bytes_be32(&b, rate);
    box(&entry, "alac", &b);
    bytes_be32(&stsd, 0);
    bytes_be32(&stsd, 1);
    box(&stsd, "alac", &entry);
    box(&stbl, "stsd", &stsd);

    bytes_be32(&b, 0);              /* stts: frame durations */
    bytes_be32(&b, count > 1 ? 2 : 1);
    if (count > 1) {
        bytes_be32(&b, count - 1);
        bytes_be32(&b, frame_length);
    }
    bytes_be32(&b, 1);
    bytes_be32(&b, last);
    box(&stbl, "stts", &b);
    bytes_be32(&b, 0);              /* stsc: all in one chunk */
    bytes_be32(&b, 1);
    bytes_be32(&b, 1);
    bytes_be32(&b, count);
    bytes_be32(&b, 1);
    box(&stbl, "stsc", &b);
    bytes_be32(&b, 0);              /* stsz */
    bytes_be32(&b, 0);
    bytes_be32(&b, count);
    for (i = 0; i < count; i++)
        bytes_be32(&b, sizes[i]);
    box(&stbl, "stsz", &b);
    bytes_be32(&b, 0);              /* stco */
    bytes_be32(&b, 1);
    bytes_be32(&b, 24);
    box(&stbl, "stco", &b);
    box(&minf, "stbl", &stbl);

    bytes_be32(&b, 0);              /* mdhd: timescale = rate, and the duration */
    bytes_be32(&b, 0);
    bytes_be32(&b, 0);
    bytes_be32(&b, rate);
    bytes_be32(&b, (unsigned long)(count - 1) * frame_length + last);
    bytes_be32(&b, 0);
    box(&mdia, "mdhd", &b);
    bytes_be32(&b, 0);              /* hdlr */
    bytes_be32(&b, 0);
    bytes_str(&b, "soun");
    bytes_add(&b, NULL, 13);
    box(&mdia, "hdlr", &b);
    box(&mdia, "minf", &minf);
    box(&trak, "mdia", &mdia);
    box(&moov, "trak", &trak);
    box(&file, "moov", &moov);
    bytes_save(&file, path);
}

/* The source signal: a sine and noise, with full-scale extremes, in `depth` bits. */
static int32_t alac_source(unsigned i, unsigned ch, unsigned depth)
{
    int32_t top = (int32_t)(1ul << (depth - 1)) - 1;
    uint32_t r = (i * 2654435761u) ^ (ch * 0x9E3779B9u);

    if (i % 997 == 5)
        return ch ? top : -top - 1;
    return (int32_t)(sin(i * 0.031 + ch) * (top / 2)) + (int32_t)(r >> 20) - 2048;
}

/* An escape frame of `n` samples; `extras` puts a fill and a data stream
 * element in front, which the decoder must skip. */
static size_t escape_frame(unsigned char *out, unsigned first, unsigned n, int partial, int extras,
                           unsigned channels, unsigned depth)
{
    static BitWriter w;
    unsigned i, ch;

    w.bits = 0;
    if (extras) {
        put_bits(&w, 6, 3);             /* FIL: 2 bytes */
        put_bits(&w, 2, 4);
        put_bits(&w, 0xABCD, 16);
        put_bits(&w, 4, 3);             /* DSE: tag, not aligned, 3 bytes */
        put_bits(&w, 0, 4);
        put_bits(&w, 0, 1);
        put_bits(&w, 3, 8);
        put_bits(&w, 0x123456, 24);
    }
    put_bits(&w, channels == 2 ? 1 : 0, 3);     /* CPE or SCE */
    put_bits(&w, 0, 4);
    put_bits(&w, 0, 12);
    put_bits(&w, (partial ? 8 : 0) | 1, 4);     /* escape */
    if (partial)
        put_bits(&w, n, 32);
    for (i = 0; i < n; i++)
        for (ch = 0; ch < channels; ch++)
            put_bits(&w, (uint32_t)alac_source(first + i, ch, depth) & (uint32_t)((1ull << depth) - 1), depth);
    put_bits(&w, 7, 3);                 /* END */
    memcpy(out, w.data, (w.bits + 7) / 8);
    return (w.bits + 7) / 8;
}

static void check_alac(unsigned channels, unsigned depth, unsigned frame_length, unsigned total)
{
    static unsigned char frames[1 << 20];
    static short out[20000 * 2];
    size_t sizes[64], used = 0, n, i;
    unsigned count = (total + frame_length - 1) / frame_length, f, ch, bad = 0;
    const char *path = test_path("generated.m4a");
    Codec codec;

    for (f = 0; f < count; f++) {
        unsigned first = f * frame_length, len = total - first < frame_length ? total - first : frame_length;

        sizes[f] = escape_frame(frames + used, first, len, len < frame_length, f == 1, channels, depth);
        used += sizes[f];
    }
    write_alac_mp4(path, frames, sizes, count, frame_length, total - (count - 1) * frame_length,
                   channels, depth, 44100);
    printf("  ALAC %u-bit, %u channel%s, %u frames of %u\n", depth, channels, channels > 1 ? "s" : "", count, frame_length);
    CHECK(codec_is_alac(path));
    CHECK(strcmp(codec_format_name(path), "MPEG-4 audio (Apple Lossless)") == 0);
    n = decode_all(path, out, 20000, &codec);
    CHECK_INT(codec.channels, (int)channels);
    CHECK_INT(codec.rate, 44100);
    CHECK_INT(codec.length, total);
    CHECK_INT(n, total);
    for (i = 0; i < n; i++)
        for (ch = 0; ch < channels; ch++)
            bad += out[i * channels + ch] != (short)(alac_source((unsigned)i, ch, depth) >> (depth - 16));
    CHECK_INT(bad, 0);

    /* Seeking: into the middle of a frame, and back to the start. */
    memset(&codec, 0, sizeof codec);
    CHECK(codec_open(path, &codec));
    if (!codec.read)
        return;
    CHECK(codec.seek(codec.state, total / 2 + 3));
    CHECK_INT(codec.read(codec.state, out, 100), 100);
    for (i = 0, bad = 0; i < 100; i++)
        bad += out[i * channels] != (short)(alac_source((unsigned)(total / 2 + 3 + i), 0, depth) >> (depth - 16));
    CHECK_INT(bad, 0);
    CHECK(codec.seek(codec.state, 0));
    CHECK_INT(codec.read(codec.state, out, 1), 1);
    CHECK(out[0] == (short)(alac_source(0, 0, depth) >> (depth - 16)));
    codec.close(codec.state);
}

/* Files from Apple's own encoder (compressed frames, unlike the ones above):
 * sfx-alac.m4a is sfx.flac; sfx-alac24.m4a is 24-bit stereo with sfx.flac
 * in the top 16 bits on the left, and on the right the same 7 frames later
 * at 3/4 of the level, both with noise in the low 8 bits. */
static void check_alac_encoded(const char *media, const char *file, int stereo)
{
    static short flac[10240], out[12000 * 2];
    char path[512];
    ma_decoder decoder;
    ma_decoder_config config = ma_decoder_config_init(ma_format_s16, 1, 0);
    ma_uint64 flac_n = 0;
    size_t n, i, bad = 0, channels = stereo ? 2 : 1;
    Codec codec;

    printf("  %s\n", file);
    snprintf(path, sizeof path, "%s/sfx.flac", media);
    CHECK(ma_decoder_init_file(path, &config, &decoder) == MA_SUCCESS);
    ma_decoder_read_pcm_frames(&decoder, flac, 10240, &flac_n);
    ma_decoder_uninit(&decoder);
    CHECK_INT(flac_n, 10240);

    snprintf(path, sizeof path, "%s/%s", media, file);
    CHECK(codec_is_alac(path));
    n = decode_all(path, out, 12000, &codec);
    CHECK_INT(codec.channels, (int)channels);
    CHECK_INT(codec.length, 10240);
    CHECK_INT(n, 10240);
    for (i = 0; i < n; i++) {
        bad += out[i * channels] != flac[i];
        if (stereo)     /* floor(x * 3 / 4) */
            bad += out[i * 2 + 1] != (i < 7 ? 0 : (short)((flac[i - 7] * 3 - (flac[i - 7] < 0 ? 3 : 0)) / 4));
    }
    CHECK_INT(bad, 0);

    memset(&codec, 0, sizeof codec);
    CHECK(codec_open(path, &codec));
    if (!codec.read)
        return;
    CHECK(codec.seek(codec.state, 5000));
    CHECK_INT(codec.read(codec.state, out, 100), 100);
    for (i = 0, bad = 0; i < 100; i++)
        bad += out[i * channels] != flac[5000 + i];
    CHECK_INT(bad, 0);
    codec.close(codec.state);
}

/* Damaged and random input: nothing may be read or written out of bounds
 * (the address checker would stop the test), and decoding must end. */
static void check_alac_damage(void)
{
    static unsigned char frames[1 << 16], file[1 << 17];
    static short out[8192 * 2];
    static BitWriter w;
    size_t sizes[8], used, size, n;
    unsigned long seed = 4321;
    const char *path = test_path("damaged.m4a");
    FILE *f;
    int round, i;
    Codec codec;

#define NEXT() (seed = seed * 1103515245ul + 12345ul, (unsigned)(seed >> 16) & 0x7FFF)
    /* Compressed frames of random content, with frame lengths both shorter
     * and longer than the predictor's order. */
    for (round = 0; round < 400; round++) {
        unsigned channels = 1 + NEXT() % 2, depth = NEXT() % 3 == 0 ? 24 : 16;
        unsigned frame_length = NEXT() % 3 ? 1 + NEXT() % 12 : 4096, count = 1 + NEXT() % 4, k;

        for (used = 0, k = 0; k < count; k++) {
            unsigned ch, c, partial = NEXT() % 4 == 0, noise;
            /* As long as a frame may be: no longer than its samples
             * uncompressed and a little more (see codec_alac.c). */
            unsigned limit = frame_length * channels * 4 + 64;

            w.bits = 0;
            put_bits(&w, channels == 2 ? 1 : 0, 3);
            put_bits(&w, 0, 16);
            put_bits(&w, (partial ? 8 : 0) | (NEXT() % 3 << 1), 4);    /* partial, shift; compressed */
            if (partial)
                put_bits(&w, NEXT() % (frame_length + 2), 32);
            put_bits(&w, NEXT() % 32, 8);           /* mix bits, mix res */
            put_bits(&w, NEXT(), 8);
            for (ch = 0; ch < channels; ch++) {
                unsigned coefs = NEXT() % 32;

                if (coefs * 2 * channels + 24 > limit)      /* leave room for some residuals */
                    coefs = (limit - 24) / (2 * channels);
                put_bits(&w, NEXT(), 8);            /* mode, denshift */
                put_bits(&w, (NEXT() % 8) << 5 | coefs, 8);     /* pb factor, coefficients */
                for (c = 0; c < coefs; c++)
                    put_bits(&w, NEXT(), 16);
            }
            /* Mostly zeros: zeros are valid entropy-coded data (all
             * residuals 0), so the predictor gets to run. */
            noise = NEXT() % 2;
            for (c = 0; c < 200 + NEXT() % 2000 && (w.bits + 7) / 8 + 1 <= limit; c++)
                put_bits(&w, noise && NEXT() % 8 == 0 ? NEXT() : 0, 8);
            sizes[k] = (w.bits + 7) / 8;
            memcpy(frames + used, w.data, sizes[k]);
            used += sizes[k];
        }
        write_alac_mp4(path, frames, sizes, count, frame_length, frame_length, channels, depth, 44100);
        decode_all(path, out, 8192, &codec);
    }

    /* A stereo element in a mono file: there is no second channel to put
     * it in, so the frame ends there. */
    w.bits = 0;
    put_bits(&w, 1, 3);
    put_bits(&w, 0, 16);
    put_bits(&w, 1, 4);
    for (i = 0; i < 2 * 100; i++)
        put_bits(&w, 0x1234, 16);
    put_bits(&w, 7, 3);
    sizes[0] = (w.bits + 7) / 8;
    write_alac_mp4(path, w.data, sizes, 1, 100, 100, 1, 16, 44100);
    CHECK_INT(decode_all(path, out, 8192, &codec), 0);

    /* Good files with bytes changed anywhere, or cut short. */
    for (round = 0; round < 1000; round++) {
        unsigned channels = 1 + round % 2, depth = round % 3 ? 16 : 24;

        for (used = 0, i = 0; i < 3; i++) {
            sizes[i] = escape_frame(frames + used, (unsigned)i * 300, i == 2 ? 100 : 300, i == 2, i == 1, channels, depth);
            used += sizes[i];
        }
        write_alac_mp4(path, frames, sizes, 3, 300, 100, channels, depth, 44100);
        f = fopen(path, "rb");
        size = f ? fread(file, 1, sizeof file, f) : 0;
        if (f)
            fclose(f);
        for (i = 0; i < 1 + (int)(NEXT() % 8); i++) {
            size_t at = NEXT() % size;

            file[at] = (unsigned char)NEXT();
        }
        if (NEXT() % 4 == 0)
            size = 1 + NEXT() % size;
        test_write(path, file, size);
        n = decode_all(path, out, 8192, &codec);
        CHECK(n <= 8192);
    }
#undef NEXT
}

/* A copy of a sample file with a 32-bit field changed, `offset` bytes after
 * the first occurrence of `marker`; little endian (Ogg) or big (MP4). */
static int write_altered(const char *media, const char *file, const char *marker, size_t marker_len,
                         size_t offset, unsigned long value, int big_endian, const char *out)
{
    static unsigned char data[65536];
    char path[512];
    unsigned char *at;
    size_t size;
    FILE *f;

    snprintf(path, sizeof path, "%s/%s", media, file);
    f = fopen(path, "rb");
    size = f ? fread(data, 1, sizeof data, f) : 0;
    if (f)
        fclose(f);
    at = size ? memmem(data, size, marker, marker_len) : NULL;
    CHECK(at != NULL && at + offset + 4 <= data + size);
    if (!at || at + offset + 4 > data + size)
        return 0;
    at += offset;
    if (big_endian) {
        put32(at, value);
    } else {
        at[0] = (unsigned char)value;
        at[1] = (unsigned char)(value >> 8);
        at[2] = (unsigned char)(value >> 16);
        at[3] = (unsigned char)(value >> 24);
    }
    test_write(out, data, size);
    return 1;
}

static double seconds_now(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* Header fields of damaged files that once crashed or froze the player
 * (see the patches in third_party/). Each file must be turned down, and
 * quickly. */
static void check_damaged_headers(const char *media)
{
    /* In the Vorbis comment header ("\3vorbis", the vendor's name, then the
     * number of comments), sfx-vorbis.ogg has 12 bytes of vendor
     * ("Lavf61.1.100") and one comment. */
    static const char comments[] = "\3vorbis";
    const size_t count_at = 7 + 4 + 12;
    const char *path = test_path("damaged.ogg");
    double start;
    Codec codec;

    printf("  damaged headers\n");
    memset(&codec, 0, sizeof codec);

    /* A hundred comments: the second one's length is read past the end of
     * the packet, comes out huge, and its memory cannot be had. Freeing
     * what was allocated must not touch the 98 entries after it, which
     * were never set (the address checker fills new memory with garbage,
     * so freeing one of them stops the test). */
    if (write_altered(media, "sfx-vorbis.ogg", comments, 7, count_at, 100, 0, path))
        CHECK(!codec_open(path, &codec));
    /* So many comments that not even the list of them can be allocated. */
    if (write_altered(media, "sfx-vorbis.ogg", comments, 7, count_at, 0x7FFFFFFF, 0, path))
        CHECK(!codec_open(path, &codec));
    /* A comment of 512 MB in a packet of a few hundred bytes. Its bytes
     * used to be "read" past the end, one call each: seconds, the player
     * frozen. */
    if (write_altered(media, "sfx-vorbis.ogg", comments, 7, count_at + 4, 0x20000000, 0, path)) {
        start = seconds_now();
        CHECK(!codec_open(path, &codec));
        CHECK(seconds_now() - start < 1.0);
    }
    /* No vendor, then a count whose table (a pointer each) is a few bytes
     * over 4 GB: cut down to an int, that was 8 bytes, and two empty
     * comments after it had the second pointer written past its end (the
     * address checker stops the test there). Found by fuzzing. */
    {
        static unsigned char data[65536];
        char source[512];
        unsigned char *at;
        size_t size;
        FILE *f;

        snprintf(source, sizeof source, "%s/sfx-vorbis.ogg", media);
        f = fopen(source, "rb");
        size = f ? fread(data, 1, sizeof data, f) : 0;
        if (f)
            fclose(f);
        at = size ? memmem(data, size, comments, 7) : NULL;
        CHECK(at != NULL && at + 7 + 16 <= data + size);
        if (at && at + 7 + 16 <= data + size) {
            static const unsigned char header[16] = {
                0, 0, 0, 0,                 /* vendor: 0 bytes */
                0x01, 0, 0, 0x20,           /* 0x20000001 comments */
                0, 0, 0, 0, 0, 0, 0, 0,     /* two of 0 bytes */
            };

            memcpy(at + 7, header, sizeof header);
            test_write(path, data, size);
            CHECK(!codec_open(path, &codec));
        }
    }

    /* An MP4 whose sample size table ("stsz": version and flags, a size
     * for all samples, the count) claims four million samples of their own
     * size, with ten there. It used to be read a byte at a time past the
     * end of the box, a system call each: about 13 s, the player frozen. */
    path = test_path("damaged.mp4");
    if (write_altered(media, "sfx-aac.mp4", "stsz", 4, 12, 0x400000, 1, path)) {
        start = seconds_now();
        if (codec_open(path, &codec))
            codec.close(codec.state);
        CHECK(seconds_now() - start < 3.0);
    }

    /* The other tables (version and flags, then the count) claiming as
     * many entries as minimp4 lets them have memory for (256 MB). Past the
     * end of the box each entry was read as zeros: half a second here,
     * several on an old PC, found by fuzzing. They now end where the box
     * does, in a few milliseconds. */
    {
        static const struct { const char *name; unsigned long count; } tables[] = {
            { "stts", 0x4000000 },      /* 4 bytes an entry */
            { "stsc", 0x1500000 },      /* 12 */
            { "stco", 0x2000000 },      /* 8 */
        };
        size_t i;

        for (i = 0; i < sizeof tables / sizeof tables[0]; i++) {
            if (!write_altered(media, "sfx-aac.mp4", tables[i].name, 4, 8, tables[i].count, 1, path))
                continue;
            start = seconds_now();
            if (codec_open(path, &codec))
                codec.close(codec.state);
            CHECK(seconds_now() - start < 0.15);
        }
    }
}

/* MP2 and AIFF, which miniaudio decodes: named after what is in them, and
 * played whole. The MP2 is silence (no bits allocated to any band), the
 * AIFF a short ramp, both written here. */
static void check_mp2_aiff(void)
{
    const char *path;
    int rate, channels, i;
    double length;
    Bytes b;

    printf("  MP2, AIFF\n");
    /* 100 frames of MPEG-1 Layer II, 128 kbit/s, 44.1 kHz, mono: 417 bytes
     * and 1152 samples each. */
    memset(&b, 0, sizeof b);
    for (i = 0; i < 100; i++) {
        static unsigned char frame[417] = { 0xFF, 0xFD, 0x80, 0xC4 };

        bytes_add(&b, frame, sizeof frame);
    }
    path = test_path("silence.mp2");
    bytes_save(&b, path);
    CHECK_STR(codec_format_name(path), "MP2");
    CHECK(audio_probe(path, &rate, &channels, &length));
    CHECK_INT(rate, 44100);
    CHECK_INT(channels, 1);
    CHECK(length > 2.6 && length < 2.62);       /* 115200 samples */

    /* AIFF: big-endian chunks, the rate as an 80-bit float; 4410 stereo
     * frames of 16 bits. */
    memset(&b, 0, sizeof b);
    bytes_str(&b, "FORM");
    bytes_be32(&b, 4 + 8 + 18 + 8 + 8 + 4410 * 4);
    bytes_str(&b, "AIFFCOMM");
    bytes_be32(&b, 18);
    bytes_u8(&b, 0); bytes_u8(&b, 2);                   /* channels */
    bytes_be32(&b, 4410);                               /* frames */
    bytes_u8(&b, 0); bytes_u8(&b, 16);                  /* bits */
    {
        static const unsigned char rate44100[10] = { 0x40, 0x0E, 0xAC, 0x44 };

        bytes_add(&b, rate44100, sizeof rate44100);
    }
    bytes_str(&b, "SSND");
    bytes_be32(&b, 8 + 4410 * 4);
    bytes_be32(&b, 0);
    bytes_be32(&b, 0);
    for (i = 0; i < 4410 * 2; i++) {
        bytes_u8(&b, (unsigned)(i & 0xFF));
        bytes_u8(&b, 0);
    }
    path = test_path("ramp.aiff");
    bytes_save(&b, path);
    CHECK_STR(codec_format_name(path), "AIFF");
    CHECK(audio_probe(path, &rate, &channels, &length));
    CHECK_INT(rate, 44100);
    CHECK_INT(channels, 2);
    CHECK(length > 0.099 && length < 0.101);

    /* The other MPEG layers are told apart by their headers. */
    {
        static const unsigned char layer1[16] = { 0xFF, 0xFF, 0x90 }, layer3[16] = { 0xFF, 0xFB, 0x90 };

        test_write(test_path("one.mpa"), layer1, sizeof layer1);
        CHECK_STR(codec_format_name(test_path("one.mpa")), "MP1");
        test_write(test_path("three.mpa"), layer3, sizeof layer3);
        CHECK_STR(codec_format_name(test_path("three.mpa")), "MP3");
    }
}

int main(int argc, char **argv)
{
    char path[512];
    const char *media = argc > 1 ? argv[1] : "tests/media", *mod;
    Codec codec;

    test_begin("codecs");

    snprintf(path, sizeof path, "%s/sfx-opus.ogg", media);
    check_file(path, 2, 48000, 9288);       /* Opus always decodes to 48 kHz stereo */
    snprintf(path, sizeof path, "%s/sfx-vorbis.ogg", media);
    check_file(path, 1, 48000, 4096);
    snprintf(path, sizeof path, "%s/sfx-aac.mp4", media);
    check_file(path, 2, 48000, 9216);
    snprintf(path, sizeof path, "%s/sfx.aac", media);
    check_file(path, 2, 48000, 9216);
    check_gapless_aac(media);
    check_gapless_ogg(media, "sfx-vorbis.ogg");
    check_gapless_ogg(media, "sfx-opus.ogg");
    check_alac(2, 16, 4096, 9192);
    check_alac(1, 16, 4096, 4096);          /* exactly one full frame */
    check_alac(2, 24, 1000, 3500);
    check_alac(1, 20, 333, 1000);
    check_alac_encoded(media, "sfx-alac.m4a", 0);
    check_alac_encoded(media, "sfx-alac24.m4a", 1);
    check_alac_damage();
    check_damaged_headers(media);
    check_mp2_aiff();

    mod = test_path("generated.mod");
    test_write_mod(mod, "Generated");
    check_file(mod, 2, 44100, 0);

    /* Formats the codec layer leaves to miniaudio, and junk, are declined. */
    memset(&codec, 0, sizeof codec);
    snprintf(path, sizeof path, "%s/sfx.mp3", media);
    CHECK(!codec_open(path, &codec));
    snprintf(path, sizeof path, "%s/sfx.flac", media);
    CHECK(!codec_open(path, &codec));
    CHECK(!codec_open(test_path("missing.ogg"), &codec));
    test_write(test_path("junk.ogg"), "OggS and then nothing useful at all, really", 43);
    CHECK(!codec_open(test_path("junk.ogg"), &codec));
    /* Recognised as Vorbis or Opus from the first page, but broken beyond
     * it: the decoder gives up, and the file must be closed exactly once. */
    {
        static const char vorbis[] =
            "OggS\0\2\0\0\0\0\0\0\0\0\1\0\0\0\0\0\0\0\0\0\0\0\1\x1E\1vorbis and no more than this, sadly";
        static const char opus[] =
            "OggS\0\2\0\0\0\0\0\0\0\0\1\0\0\0\0\0\0\0\0\0\0\0\1\x13OpusHead and no more than this, sadly";

        test_write(test_path("broken-vorbis.ogg"), vorbis, sizeof vorbis - 1);
        CHECK(!codec_open(test_path("broken-vorbis.ogg"), &codec));
        test_write(test_path("broken-opus.ogg"), opus, sizeof opus - 1);
        CHECK(!codec_open(test_path("broken-opus.ogg"), &codec));
    }
    test_write(test_path("junk.mod"), "not a module", 12);
    CHECK(!codec_open(test_path("junk.mod"), &codec));
    test_write(test_path("junk.m4a"), "\0\0\0\x18" "ftypM4A \0\0\0\0junkjunkjunk", 24);
    CHECK(!codec_open(test_path("junk.m4a"), &codec));
    test_write(test_path("junk.aac"), "\xFF\xF1 not really adts", 18);
    CHECK(!codec_open(test_path("junk.aac"), &codec));
    return test_end();
}
