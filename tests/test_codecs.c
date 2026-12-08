/* The decoders in codec_*.c, run on the sample files in tests/media and on
 * a module generated here. No sound device is involved.
 *
 *     build/test/test_codecs tests/media
 */
#include "codec.h"
#include "test.h"

#include "../third_party/miniaudio.h"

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
