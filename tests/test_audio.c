/* The playback engine: opening each format, position and seeking, the
 * equaliser path and gapless hand-over. This test opens the sound device
 * and plays for a few seconds, with the volume at zero and near-silent
 * input, so nothing is heard. On a machine without sound hardware
 * miniaudio falls back to its null device and the test still runs.
 *
 *     build/test/test_audio tests/media
 */
#include "audio.h"
#include "tags.h"
#include "test.h"

static void sleep_ms(int ms)
{
    usleep((useconds_t)ms * 1000);
}

static void test_formats(const char *media)
{
    static const struct { const char *file; int rate, channels; double seconds; } files[] = {
        { "sfx.mp3", 48000, 1, 0.217 }, { "sfx.flac", 48000, 1, 0.21 }, { "sfx-opus.ogg", 48000, 2, 0.19 },
        { "sfx-vorbis.ogg", 48000, 1, 0.085 }, { "sfx-aac.mp4", 48000, 2, 0.19 }, { "sfx.aac", 48000, 2, 0.19 },
    };
    char path[512];
    size_t i;

    for (i = 0; i < sizeof files / sizeof files[0]; i++) {
        snprintf(path, sizeof path, "%s/%s", media, files[i].file);
        CHECK(audio_open(path));
        printf("  %-16s %.3f s\n", files[i].file, audio_length());
        CHECK_INT(audio_sample_rate(), files[i].rate);
        CHECK_INT(audio_channels(), files[i].channels);
        CHECK(fabs(audio_length() - files[i].seconds) < 0.03);
        CHECK_INT(audio_state(), AUDIO_STOPPED);
    }
    CHECK(!audio_open(test_path("missing.mp3")));
    test_write(test_path("junk.mp3"), "this is not audio in any format", 31);
    CHECK(!audio_open(test_path("junk.mp3")));
}

/* Gapless MP3: sfx.mp3 is sfx.flac (10240 frames at 48 kHz) encoded by
 * ffmpeg, whose LAME header gives the delay, 576, but a padding of 0, as
 * ffmpeg writes it when it cannot go back to fill it in. With the true
 * padding put in (10 frames of 1152 = 576 + 10240 + 704), what is left
 * after trimming must be exactly as long as the FLAC: not 11 ms longer
 * (the decoder's latency trimmed only at the start) nor 24 ms (no
 * padding trimmed), nor 47 ms (nothing trimmed). Without the header, the
 * file plays untrimmed. */
static void test_gapless_mp3(const char *media)
{
    char path[512];
    unsigned char data[8192], *lame;
    size_t size;
    FILE *f;

    snprintf(path, sizeof path, "%s/sfx.mp3", media);
    f = fopen(path, "rb");
    CHECK(f != NULL);
    if (!f)
        return;
    size = fread(data, 1, sizeof data, f);
    fclose(f);
    CHECK(size < sizeof data);
    lame = memmem(data, size, "Lavc", 4);
    CHECK(lame != NULL);
    if (!lame)
        return;
    CHECK_INT(lame[21] << 4 | lame[22] >> 4, 576);
    lame[22] = 704 >> 8;
    lame[23] = 704 & 0xFF;
    test_write(test_path("padded.mp3"), data, size);
    CHECK(audio_open(test_path("padded.mp3")));
    printf("  gapless mp3      %.5f s, flac %.5f s\n", audio_length(), 10240 / 48000.0);
    CHECK(fabs(audio_length() - 10240 / 48000.0) < 0.0005);

    memcpy(lame - 120, "Xxxx", 4);                  /* "Info" no more */
    test_write(test_path("plain.mp3"), data, size);
    CHECK(audio_open(test_path("plain.mp3")));
    CHECK(fabs(audio_length() - 12672 / 48000.0) < 0.0005);
}

static void test_transport(void)
{
    const char *wav = test_path("tone.wav");
    static const float bands[AUDIO_EQ_BANDS] = { 12, -12, 6, 0, 0, -6, 3, 0, 12, -12 };
    float vis[AUDIO_VIS_SAMPLES];
    double before;

    test_write_wav(wav, 3.0, 440, 60);
    CHECK(audio_open(wav));
    CHECK(fabs(audio_length() - 3.0) < 0.01);
    audio_set_eq(1, 3.0f, bands);
    audio_set_balance(-0.5f);
    audio_play();
    CHECK_INT(audio_state(), AUDIO_PLAYING);
    sleep_ms(400);
    /* what is heard: less what the device still holds */
    CHECK(audio_position() > 0.1 && audio_position() < 0.8);
    audio_get_vis(vis);

    audio_pause();
    CHECK_INT(audio_state(), AUDIO_PAUSED);
    before = audio_position();
    sleep_ms(200);
    CHECK(audio_position() == before);
    audio_pause();                          /* resumes */
    CHECK_INT(audio_state(), AUDIO_PLAYING);

    audio_seek(2.0);
    sleep_ms(200);
    CHECK(audio_position() >= 2.0 && audio_position() < 2.6);
    audio_seek(-5);
    CHECK(audio_position() < 0.3);
    audio_seek(1000);                       /* past the end: clamped, then finishes */
    sleep_ms(300);
    CHECK(audio_take_finished());
    CHECK(!audio_take_finished());          /* reported once */
    CHECK_INT(audio_state(), AUDIO_STOPPED);

    audio_stop();
    audio_set_eq(0, 0, bands);
    audio_set_balance(0);
}

/* The loudest of the visualiser's last samples, in 16-bit steps. */
static int vis_peak(void)
{
    float vis[AUDIO_VIS_SAMPLES], peak = 0;
    int i;

    audio_get_vis(vis);
    for (i = 0; i < AUDIO_VIS_SAMPLES; i++)
        if (fabsf(vis[i]) > peak)
            peak = fabsf(vis[i]);
    return (int)(peak * 32768 + 0.5f);
}

/* ReplayGain from an APEv2 tag after the WAV data, applied as the samples
 * are played: changing mode takes effect at once, and after a gapless
 * hand-over the next file's own gain (none) counts. */
static void test_replaygain(void)
{
    const char *tagged = test_path("rg.wav"), *plain = test_path("plain.wav");
    static const char value[] = "-12.0412 dB", key[] = "REPLAYGAIN_TRACK_GAIN";
    Bytes b = { NULL, 0, 0 };
    FILE *f;

    test_write_wav(tagged, 1.0, 440, 80);
    test_write_wav(plain, 1.5, 440, 80);
    bytes_le32(&b, sizeof value - 1);
    bytes_le32(&b, 0);
    bytes_add(&b, key, sizeof key);
    bytes_add(&b, value, sizeof value - 1);
    bytes_str(&b, "APETAGEX");
    bytes_le32(&b, 2000);
    bytes_le32(&b, b.size - 12 + 32);      /* the items and this footer */
    bytes_le32(&b, 1);
    bytes_le32(&b, 0);
    bytes_add(&b, NULL, 8);
    f = fopen(tagged, "ab");
    CHECK(f && fwrite(b.data, 1, b.size, f) == b.size);
    if (f)
        fclose(f);
    free(b.data);

    CHECK(audio_open(tagged));
    audio_play();
    sleep_ms(250);
    CHECK(abs(vis_peak() - 80) <= 1);           /* off: as it is */
    audio_set_replaygain(REPLAYGAIN_ALBUM);     /* no album gain: the track's */
    sleep_ms(250);
    CHECK(abs(vis_peak() - 20) <= 1);
    CHECK_INT(audio_queue_next(plain), 1);
    sleep_ms(1100);
    CHECK(audio_take_advanced());
    CHECK(abs(vis_peak() - 80) <= 1);
    audio_stop();
    audio_set_replaygain(REPLAYGAIN_OFF);
}

/* Changing the output device while playing keeps the track, the position
 * and playback going; a name that is not there means the default. */
static void test_devices(void)
{
    static char names[16][AUDIO_DEVICE_NAME];
    const char *wav = test_path("devices.wav");
    int count = audio_list_devices(names, 16), i;
    double before;

    printf("  %d output devices%s%s\n", count, count ? ", the first: " : "", count ? names[0] : "");
    CHECK(count >= 1);
    test_write_wav(wav, 4.0, 440, 60);
    CHECK(audio_open(wav));
    audio_play();
    sleep_ms(300);
    for (i = 0; i <= count && i < 3; i++) {
        before = audio_position();
        CHECK(audio_set_device(i < count ? names[i] : "no such device"));
        CHECK_INT(audio_state(), AUDIO_PLAYING);
        sleep_ms(300);
        /* on from where it was: less what the old device still held */
        CHECK(audio_position() > before && audio_position() < before + 0.6);
        CHECK(fabs(audio_length() - 4.0) < 0.01);
    }
    /* The device goes away while playing: playback goes on, on the
     * default device, from about where it was. */
    before = audio_position();
    audio_test_lose_device();
    sleep_ms(100);
    audio_update();
    CHECK_INT(audio_state(), AUDIO_PLAYING);
    sleep_ms(300);
    CHECK(audio_position() > before + 0.1);
    /* Stopping on purpose is not a loss: it stays stopped. */
    audio_pause();
    sleep_ms(50);
    audio_update();
    CHECK_INT(audio_state(), AUDIO_PAUSED);
    before = audio_position();
    sleep_ms(200);
    CHECK(fabs(audio_position() - before) < 0.01);
    /* The device goes away while paused, which nothing reports: resuming
     * finds it gone and plays on another, rather than seeming to play. */
    audio_test_break_device();
    audio_pause();
    CHECK_INT(audio_state(), AUDIO_PLAYING);
    sleep_ms(300);
    CHECK(audio_position() > before + 0.1);
    /* No device left at all. Paused, it stays paused where it was;
     * playing, it stops; and Play does not seem to play. */
    audio_pause();
    before = audio_position();
    audio_test_no_devices(1);
    audio_test_break_device();
    audio_pause();
    CHECK_INT(audio_state(), AUDIO_PAUSED);
    CHECK(!audio_have_device());
    CHECK(fabs(audio_position() - before) < 0.01);
    audio_stop();
    audio_play();
    CHECK_INT(audio_state(), AUDIO_STOPPED);
    CHECK(!audio_set_device(""));
    /* One is plugged in: the next Play finds it. */
    audio_test_no_devices(0);
    audio_play();
    CHECK_INT(audio_state(), AUDIO_PLAYING);
    CHECK(audio_have_device());
    sleep_ms(300);
    CHECK(audio_position() > 0.1);
    audio_test_no_devices(1);
    audio_test_lose_device();
    sleep_ms(100);
    audio_update();
    CHECK_INT(audio_state(), AUDIO_STOPPED);
    CHECK(!audio_have_device());
    audio_test_no_devices(0);
    CHECK(audio_set_device(""));
    CHECK(audio_have_device());
}

/* Two tones of 1.0 and 1.2 seconds queued back to back must take 2.2
 * seconds in total: any gap between them would show up as extra time. */
static void test_gapless(void)
{
    const char *first = test_path("first.wav"), *second = test_path("second.wav");
    int advanced_at = -1, finished_at = -1, tick;

    test_write_wav(first, 1.0, 440, 60);
    test_write_wav(second, 1.2, 880, 60);
    CHECK(audio_open(first));
    CHECK_INT(audio_queue_next(second), 1);
    CHECK(!audio_take_advanced());
    audio_play();
    for (tick = 0; tick < 400 && finished_at < 0; tick++) {    /* 10 ms steps */
        sleep_ms(10);
        if (audio_take_advanced()) {
            advanced_at = tick;
            CHECK(fabs(audio_length() - 1.2) < 0.01);       /* now reporting the second track */
            CHECK(audio_position() < 0.3);
            CHECK_INT(audio_state(), AUDIO_PLAYING);
            CHECK_INT(audio_queue_next(NULL), 0);
        }
        if (audio_take_finished())
            finished_at = tick;
    }
    printf("  advanced after %.2f s, finished after %.2f s\n", advanced_at / 100.0, finished_at / 100.0);
    CHECK(advanced_at >= 85 && advanced_at <= 125);
    CHECK(finished_at >= 205 && finished_at <= 250);

    /* A queued track can be cancelled or replaced at any moment. */
    CHECK(audio_open(first));
    audio_play();
    for (tick = 0; tick < 60; tick++) {
        audio_queue_next(tick % 3 ? second : NULL);
        audio_take_advanced();
        sleep_ms(3);
    }
    audio_stop();
    CHECK_INT(audio_queue_next(NULL), 0);
}

/* Plays the loaded track to its end; returns 1 if it moved on to a queued
 * one (then *length is that track's), 0 if it just finished. */
static int play_out(double *length)
{
    int tick;

    audio_play();
    for (tick = 0; tick < 300; tick++) {    /* 10 ms steps */
        sleep_ms(10);
        if (audio_take_advanced()) {
            *length = audio_length();
            audio_stop();
            audio_take_finished();
            return 1;
        }
        if (audio_take_finished())
            return 0;
    }
    CHECK(!"the track neither ended nor moved on");
    return 0;
}

/* The queued track is opened in the background, so requests can overtake
 * one another and the track being played can change meanwhile. */
static void test_queue_background(const char *media)
{
    const char *first = test_path("first.wav"), *second = test_path("second.wav");
    const char *third = test_path("third.wav");
    double length = 0;
    char mp3[1024];
    int i;

    snprintf(mp3, sizeof mp3, "%s/sfx.mp3", media);
    test_write_wav(third, 0.5, 660, 60);

    /* The latest request is the one handed over to, even one made while
     * an earlier file is still being opened. */
    CHECK(audio_open(first));
    CHECK_INT(audio_queue_next(third), 1);
    CHECK_INT(audio_queue_next(second), 1);
    CHECK(play_out(&length));
    CHECK(fabs(length - 1.2) < 0.01);

    /* Cancelled, perhaps while being opened: the track just ends. */
    CHECK(audio_open(third));
    CHECK_INT(audio_queue_next(second), 1);
    CHECK_INT(audio_queue_next(NULL), 0);
    CHECK(!play_out(&length));

    /* A file that cannot be opened is taken on, but never handed over to. */
    CHECK(audio_open(third));
    CHECK_INT(audio_queue_next(test_path("missing.wav")), 1);
    CHECK(!play_out(&length));

    /* Loading another track drops what was being prepared for the last. */
    CHECK(audio_open(first));
    CHECK_INT(audio_queue_next(second), 1);
    CHECK(audio_open(third));
    CHECK(!play_out(&length));
    CHECK(fabs(audio_length() - 0.5) < 0.01);

    /* Requests and loads in quick succession, then one that stands. */
    for (i = 0; i < 50; i++) {
        if (i % 7 == 0)
            CHECK(audio_open(i % 2 ? first : third));
        audio_queue_next(i % 3 == 0 ? NULL : i % 3 == 1 ? second : first);
    }
    CHECK(audio_open(third));
    CHECK_INT(audio_queue_next(second), 1);
    CHECK(play_out(&length));
    CHECK(fabs(length - 1.2) < 0.01);

    /* Looking into a file leaves what is playing alone. */
    {
        int rate = 0, channels = 0;
        double probed = 0;

        CHECK(audio_open(third));
        CHECK(audio_probe(first, &rate, &channels, &probed));
        CHECK(fabs(probed - 1.0) < 0.01);
        CHECK(rate > 0 && channels > 0);
        CHECK(fabs(audio_length() - 0.5) < 0.01);
        CHECK(!audio_probe(test_path("missing.wav"), &rate, &channels, NULL));
    }

    /* An MP3 is read from end to end when opened, which the background does
     * in small steps. The result must be whole, and play and wind as usual. */
    {
        const char *longer = test_path("longer.mp3");
        double expected = 0, probed = 0;
        int rate, channels, copies;
        char data[8192];
        FILE *in = fopen(mp3, "rb"), *out = fopen(longer, "wb");
        size_t size = in ? fread(data, 1, sizeof data, in) : 0;

        CHECK(in && out && size > 0);
        for (copies = 0; out && copies < 400; copies++)
            fwrite(data, 1, size, out);
        if (in)
            fclose(in);
        if (out)
            fclose(out);
        CHECK(audio_probe(longer, &rate, &channels, &expected));
        CHECK(expected > 10);
        CHECK(audio_open(first));
        CHECK_INT(audio_queue_next(longer), 1);
        CHECK(play_out(&probed));
        CHECK(fabs(probed - expected) < 0.01);
        audio_seek(expected / 2);
        CHECK(fabs(audio_position() - expected / 2) < 0.1);

        /* Given up part way, it makes room for the next request at once. */
        CHECK(audio_open(first));
        CHECK_INT(audio_queue_next(longer), 1);
        sleep_ms(5);
        CHECK_INT(audio_queue_next(second), 1);
        CHECK(play_out(&probed));
        CHECK(fabs(probed - 1.2) < 0.01);
    }

    /* Shutting down while a file is being opened waits for it (checked by
     * the sanitizers: nothing is used after it is gone). */
    CHECK(audio_open(third));
    CHECK_INT(audio_queue_next(second), 1);
}

/* Waits for a file opened in the background: 1 opened, 0 failed. */
static int wait_opened(void)
{
    int waited;

    for (waited = 0; waited < 5000; waited += 5) {
        audio_update();
        if (audio_take_opened())
            return 1;
        if (audio_take_failed())
            return 0;
        sleep_ms(5);
    }
    return -1;
}

/* Opening in the background: play can be pressed before the file is open,
 * a file that cannot be played says so afterwards, and a newer choice
 * overtakes one still being opened. */
static void test_begin_open(const char *media)
{
    const char *one = test_path("one.wav"), *two = test_path("two.wav"), *bad = test_path("bad.mp3");
    char path[512];

    test_write_wav(one, 1.5, 440, 60);
    test_write_wav(two, 2.5, 660, 60);
    test_write(bad, "ID3 and then nothing that is audio", 34);

    CHECK(audio_begin_open(one));
    audio_play();                       /* before it is open: playback starts once it is */
    CHECK_INT(wait_opened(), 1);
    CHECK(fabs(audio_length() - 1.5) < 0.01);
    CHECK_INT(audio_state(), AUDIO_PLAYING);
    CHECK(!audio_opening());
    sleep_ms(300);
    CHECK(audio_position() > 0.1);

    CHECK(audio_begin_open(bad));
    CHECK_INT(wait_opened(), 0);
    CHECK_INT(audio_state(), AUDIO_STOPPED);
    CHECK(audio_length() == 0);

    /* A long MP3 opened, then straight away another file: the second wins
     * and the first is never reported. */
    snprintf(path, sizeof path, "%s/sfx.mp3", media);
    CHECK(audio_begin_open(path));
    CHECK(audio_begin_open(two));
    CHECK_INT(wait_opened(), 1);
    CHECK(fabs(audio_length() - 2.5) < 0.01);
    sleep_ms(100);
    CHECK(!audio_take_opened() && !audio_take_failed());

    /* Opened and then stopped before it was open: it stays stopped. */
    CHECK(audio_begin_open(one));
    audio_play();
    audio_stop();
    CHECK_INT(wait_opened(), 1);
    CHECK_INT(audio_state(), AUDIO_STOPPED);

    /* The gapless queue leaves a track being opened alone. */
    CHECK(audio_begin_open(two));
    CHECK_INT(audio_queue_next(one), 0);
    CHECK_INT(wait_opened(), 1);
    CHECK(fabs(audio_length() - 2.5) < 0.01);
    audio_stop();
}

int main(int argc, char **argv)
{
    const char *media = argc > 1 ? argv[1] : "tests/media";

    test_begin("audio");
    if (!audio_init()) {
        printf("  no audio device available: skipped\n");
        return test_end();
    }
    audio_set_volume(0);
    test_formats(media);
    test_gapless_mp3(media);
    test_transport();
    test_replaygain();
    test_devices();
    test_gapless();
    test_queue_background(media);
    test_begin_open(media);
    audio_shutdown();
    return test_end();
}
