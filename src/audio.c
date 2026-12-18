#include "audio.h"

#include "codec.h"
#include "platform.h"
#include "stream.h"
#include "cd.h"
#include "tags.h"
#include "util.h"

#include <ctype.h>

/* Only the device and decoding parts of miniaudio are needed. */
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MINIAUDIO_IMPLEMENTATION
#include "../third_party/miniaudio.h"

/* Everything is converted to one fixed output format by the decoder. */
#define OUT_FORMAT   ma_format_s16
#define OUT_CHANNELS 2
#define OUT_RATE     44100
/* How much audio is handed to the device at a time. The library's default
 * of about 10 ms means some 90 wake-ups a second, each a round trip to the
 * sound server, which was most of what the audio thread cost. At 50 ms the
 * player still reacts at once to the ear and the visualiser stays fluid. */
#define PERIOD_MS    50
/* Windows 95, 98 and Me hold up every program's sound while a window is
 * minimised or restored (their animation of it takes a quarter of a second
 * or so). The library's default of three periods in hand runs out
 * meanwhile. More is not better: volume and equaliser are heard that much
 * later. */
#define PERIODS_9X   10
/* MP3 has no index: without a table of positions, seeking means decoding
 * from the start of the file to the target, which took most of a second
 * for a long track and was heard as a stutter. The table is made when the
 * file is opened, at the cost of one more quick pass over it. */
#define SEEK_POINTS  256
/* Opening the next track in the background gives way to everything else:
 * after each read it sleeps for as long as it has just worked. On one slow
 * processor it would otherwise take every other time slice, and the windows
 * would stutter. A low priority alone does not prevent that where the disk
 * is read by the processor itself (PIO), inside the driver. After
 * PACE_LIMIT_MS the file is wanted more than smoothness, so it hurries. */
#define PACE_LIMIT_MS     15000
#define SHUTDOWN_WAIT_MS  1000      /* for a file still being opened, at exit */
#define PACE_MAX_SLEEP_MS 50
/* Streams. Playback starts once about two seconds of audio are buffered,
 * pauses to refill when less than one device period's worth is left, and
 * resumes at one second's worth. */
#define STREAM_LOW_BYTES   4096
#define STREAM_DEFAULT_PREBUFFER (32 * 1024)    /* when the station does not state its bitrate */
#define STREAM_HEAD        64       /* enough of the start to tell the formats apart */
#define STREAM_INIT_WAIT_MS 3000    /* longest wait for the start of a file while its format is read */
#define STREAM_RATE_FIRST_S 8       /* when the bitrate of a stream that states none is measured, */
#define STREAM_RATE_AGAIN_S 60      /* and measured again */
#define GAIN_UNITY   256        /* balance gains are 8.8 fixed point */
#define EQ_Q         1.2f       /* width of each equaliser band */
#define EQ_FLAT_DB   0.05f      /* a band set closer to 0 dB than this is skipped */

static ma_context context;  /* lists the output devices and opens them */
static int have_context;
static ma_device device;
static int have_device;     /* the device was opened; without one nothing plays, but nothing breaks */
static char device_wanted[AUDIO_DEVICE_NAME];  /* the name asked for; empty for the default */
static volatile int device_stopped;    /* the device stopped: on purpose, or it went away */
static int no_devices;      /* for the tests: as if the computer had none */
static float master_volume = 1;     /* kept for a device opened anew */
static int have_lock;
static ma_mutex lock;       /* guards everything below */

/* Two decoder slots: the track being played and, for gapless playback, the
 * one queued to follow it. The audio thread switches slots the moment the
 * current track runs out, without waiting for the main thread. */
typedef struct {
    ma_decoder decoder;
    int loaded;
    ma_uint64 length;       /* frames at OUT_RATE, 0 if unknown */
    int rate, channels;     /* of the source file */
    ReplayGain rg;          /* from the file's tags */
    int64_t audio_bytes;    /* of a file, less its tags and the like (tags_audio_bytes) */
    /* For a web address: */
    Stream *stream;
    int pending;            /* still connecting; the decoder is set up by audio_update() */
    int buffering;          /* ran dry: silence until the buffer has refilled */
    int waiting;            /* reads may wait for data (while the decoder is being set up) */
    int starved;            /* ... and did so in vain */
    int refused;            /* not what it claimed to be: reads yield nothing */
    int measured_kbps, measured_twice;  /* the bitrate of a stream that does not state one */
    int own_codec;          /* decoded by one of ours (see stream_kind), which may know titles */
    unsigned char head[STREAM_HEAD];    /* the first bytes, read ahead to see what it is */
    size_t head_len, head_pos;
} Slot;

static Slot slots[2];
static int current;         /* index of the slot being played */
/* The slot being played, for the main thread outside the lock: `current`
 * changes under the lock, in the audio thread (a gapless hand-over) and in
 * the preparing thread (a track opened to play at once). */
static Slot *playing_slot(void)
{
    return &slots[__atomic_load_n(&current, __ATOMIC_ACQUIRE)];
}
static int queued;          /* the other slot holds the next track */
/* The next track is opened by a thread of its own (see audio_queue_next):
 * opening can take seconds on a slow machine, an MP3 being read from end
 * to end. While `preparing` is set, that thread alone may touch the other
 * slot, and `current` stays put, since it changes only while `queued` is
 * set. A newer request waiting for the thread (`wanted`: a path, or NULL
 * for none) is marked by `rewanted`; the thread takes it up once the file
 * in hand is open. */
static int preparing;
static int rewanted;
static char *wanted;
static int wanted_now;      /* `wanted` is to play at once (audio_begin_open), not to follow */
/* A track asked for with audio_begin_open() is opened by that thread too,
 * into the other slot, which then becomes the current one (the current
 * slot is empty meanwhile, so the audio thread plays silence). */
static int opening;         /* such a track is being opened */
static int opened;          /* ... and is open now: see audio_take_opened() */
static int open_failed;     /* ... or could not be: the device is to be stopped */
static int advanced;        /* playback moved on to the queued track */
static int state = AUDIO_STOPPED;
static int finished;
static int failed;          /* a stream could not be opened or understood, */
static char error[160];     /* and why */
static int seeking;         /* the main thread is moving the decoder: play silence meanwhile */
static int gain_left = GAIN_UNITY, gain_right = GAIN_UNITY;
static int replaygain_mode;     /* REPLAYGAIN_* */
/* What was sent to the device, for the visualiser. It shows what is being
 * heard, so it keeps more than it shows: the device's queue as well. */
#define VIS_HISTORY  32768
static float vis[VIS_HISTORY];
static unsigned vis_pos;
static ma_uint32 device_lag;    /* frames, at OUT_RATE, the device holds before they are heard */
static ma_uint64 fed;           /* frames read from the current decoder since its position was set */

/* Equaliser: one peaking biquad per band, per channel. */
typedef struct {
    float b0, b1, b2, a1, a2;
    float z1[OUT_CHANNELS], z2[OUT_CHANNELS];
    int active;
} Biquad;

static const float eq_freqs[AUDIO_EQ_BANDS] = {
    60, 170, 310, 600, 1000, 3000, 6000, 12000, 14000, 16000 };
static Biquad eq[AUDIO_EQ_BANDS];
static int eq_enabled;
static float eq_preamp = 1.0f;

static void apply_eq(ma_int16 *samples, ma_uint32 frame_count)
{
    ma_uint32 i;
    int ch, band;

    for (i = 0; i < frame_count; i++) {
        for (ch = 0; ch < OUT_CHANNELS; ch++) {
            /* The tiny offset keeps filter state out of slow denormals. */
            float x = (float)samples[i * OUT_CHANNELS + ch] * eq_preamp + 1e-18f;

            for (band = 0; band < AUDIO_EQ_BANDS; band++) {
                Biquad *f = &eq[band];
                float y;

                if (!f->active)
                    continue;
                y = f->b0 * x + f->z1[ch];
                f->z1[ch] = f->b1 * x - f->a1 * y + f->z2[ch];
                f->z2[ch] = f->b2 * x - f->a2 * y;
                x = y;
            }
            samples[i * OUT_CHANNELS + ch] = (ma_int16)(x > 32767.0f ? 32767.0f : x < -32768.0f ? -32768.0f : x);
        }
    }
}

/* --- Extra decoders, plugged into miniaudio as a custom backend ------------ */

typedef struct {
    ma_data_source_base base;
    Codec codec;
    ma_uint64 cursor;
} CodecSource;

static ma_result codec_source_read(ma_data_source *source, void *out, ma_uint64 frame_count, ma_uint64 *frames_read)
{
    CodecSource *s = (CodecSource *)source;
    size_t got = s->codec.read(s->codec.state, out, (size_t)frame_count);

    s->cursor += got;
    if (frames_read)
        *frames_read = got;
    return got ? MA_SUCCESS : MA_AT_END;
}

static ma_result codec_source_seek(ma_data_source *source, ma_uint64 frame)
{
    CodecSource *s = (CodecSource *)source;

    if (!s->codec.seek(s->codec.state, frame))
        return MA_ERROR;
    s->cursor = frame;
    return MA_SUCCESS;
}

static ma_result codec_source_format(ma_data_source *source, ma_format *format, ma_uint32 *channels,
                                     ma_uint32 *rate, ma_channel *channel_map, size_t channel_map_cap)
{
    CodecSource *s = (CodecSource *)source;

    if (format)
        *format = ma_format_s16;
    if (channels)
        *channels = (ma_uint32)s->codec.channels;
    if (rate)
        *rate = (ma_uint32)s->codec.rate;
    if (channel_map)
        ma_channel_map_init_standard(ma_standard_channel_map_default, channel_map, channel_map_cap,
                                     (ma_uint32)s->codec.channels);
    return MA_SUCCESS;
}

static ma_result codec_source_cursor(ma_data_source *source, ma_uint64 *cursor)
{
    *cursor = ((CodecSource *)source)->cursor;
    return MA_SUCCESS;
}

static ma_result codec_source_length(ma_data_source *source, ma_uint64 *length)
{
    *length = ((CodecSource *)source)->codec.length;
    return MA_SUCCESS;
}

static ma_data_source_vtable codec_source_vtable = {
    codec_source_read, codec_source_seek, codec_source_format, codec_source_cursor, codec_source_length,
    NULL, 0
};

/* miniaudio hands a custom backend read/seek callbacks, but our codecs open
 * the file themselves; the path travels in the user data pointer. */
static ma_result codec_backend_init(void *user_data, ma_read_proc on_read, ma_seek_proc on_seek, ma_tell_proc on_tell,
                                    void *io_user_data, const ma_decoding_backend_config *config,
                                    const ma_allocation_callbacks *alloc, ma_data_source **backend)
{
    ma_data_source_config source_config = ma_data_source_config_init();
    CodecSource *s = calloc(1, sizeof *s);

    (void)on_read;
    (void)on_seek;
    (void)on_tell;
    (void)io_user_data;
    (void)config;
    (void)alloc;
    if (!s)
        return MA_OUT_OF_MEMORY;
    source_config.vtable = &codec_source_vtable;
    if (!codec_open(user_data, &s->codec) || ma_data_source_init(&source_config, &s->base) != MA_SUCCESS) {
        if (s->codec.close)
            s->codec.close(s->codec.state);
        free(s);
        return MA_NO_BACKEND;
    }
    *backend = s;
    return MA_SUCCESS;
}

static void codec_backend_uninit(void *user_data, ma_data_source *backend, const ma_allocation_callbacks *alloc)
{
    CodecSource *s = (CodecSource *)backend;

    (void)user_data;
    (void)alloc;
    s->codec.close(s->codec.state);
    ma_data_source_uninit(&s->base);
    free(s);
}

static ma_decoding_backend_vtable codec_backend = {
    codec_backend_init, NULL, NULL, NULL, codec_backend_uninit
};

/* --- Gapless MP3 ---------------------------------------------------------------
 * An MP3 starts with silence the encoder added (its "delay") and ends with
 * padding to fill the last frame: a gap at every change of track. Encoders
 * since LAME 3.90, and ffmpeg's, write both numbers into a header in the
 * first frame ("Xing" or "Info", followed by the LAME extension). For such
 * a file, miniaudio's own MP3 decoder is used through this wrapper, which
 * drops them, counting in the file's own frames before any resampling;
 * files without the header take miniaudio's usual way. What is dropped at
 * the start is more than the delay: this decoder also puts out the header
 * frame (as silence) and has a latency of its own, the 529 frames all MP3
 * decoders have, which also moves the end: there only the padding less
 * those 529 is dropped. tests/test_audio.c checks it against a FLAC copy. */

#define MP3_DECODER_DELAY 529

typedef struct {
    ma_data_source_base base;
    ma_mp3 mp3;
    ma_uint64 skip, length, cursor;     /* frames of the file */
} Mp3Source;

/* From the start of the file: the frames to drop at the start and at the
 * end. 0 if there is no such header. */
static int mp3_gapless_header(ma_read_proc on_read, ma_seek_proc on_seek, void *io, ma_uint64 *skip,
                              ma_uint64 *trim)
{
    unsigned char b[200];
    size_t got = 0, at;
    unsigned long flags;
    int mpeg1, mono, frame;
    ma_uint64 padding;

    if (on_read(io, b, 10, &got) != MA_SUCCESS || got != 10)
        return 0;
    if (memcmp(b, "ID3", 3) == 0) {         /* a tag first: skip it */
        ma_int64 tag = (ma_int64)(b[6] & 0x7F) << 21 | (b[7] & 0x7F) << 14 | (b[8] & 0x7F) << 7 | (b[9] & 0x7F);

        if (on_seek(io, tag + (b[5] & 0x10 ? 10 : 0), ma_seek_origin_current) != MA_SUCCESS ||
            on_read(io, b, sizeof b, &got) != MA_SUCCESS)
            return 0;
    } else if (on_read(io, b + 10, sizeof b - 10, &got) != MA_SUCCESS || (got += 10) == 0) {
        return 0;
    }
    /* A layer III frame header: its version and channels say where the
     * Xing header starts, after the side information. */
    if (got < 4 || b[0] != 0xFF || (b[1] & 0xE0) != 0xE0 || (b[1] >> 1 & 3) != 1 || (b[1] >> 3 & 3) == 1)
        return 0;
    mpeg1 = (b[1] >> 3 & 3) == 3;
    frame = mpeg1 ? 1152 : 576;
    mono = b[3] >> 6 == 3;
    at = 4 + (b[1] & 1 ? 0 : 2) + (mpeg1 ? (mono ? 17 : 32) : (mono ? 9 : 17));  /* after a CRC, if any */
    if (at + 8 > got || (memcmp(b + at, "Xing", 4) != 0 && memcmp(b + at, "Info", 4) != 0))
        return 0;
    flags = (unsigned long)b[at + 4] << 24 | (unsigned long)b[at + 5] << 16 | (unsigned long)b[at + 6] << 8 | b[at + 7];
    at += 8 + (flags & 1 ? 4 : 0) + (flags & 2 ? 4 : 0) + (flags & 4 ? 100 : 0) + (flags & 8 ? 4 : 0);
    /* The LAME extension: the encoder's name ("LAME3.100", "Lavc58.13"),
     * and 21 bytes in, the delay and the padding, 12 bits each. */
    if (at + 24 > got || !isalpha(b[at]) || !isalpha(b[at + 1]) || !isalpha(b[at + 2]) || !isalpha(b[at + 3]))
        return 0;
    *skip = frame + ((ma_uint64)b[at + 21] << 4 | b[at + 22] >> 4) + MP3_DECODER_DELAY;
    padding = (ma_uint64)(b[at + 22] & 15) << 8 | b[at + 23];
    *trim = padding > MP3_DECODER_DELAY ? padding - MP3_DECODER_DELAY : 0;
    return 1;
}

static ma_result mp3_source_read(ma_data_source *source, void *out, ma_uint64 frame_count, ma_uint64 *frames_read)
{
    Mp3Source *s = (Mp3Source *)source;
    ma_uint64 left = s->length - s->cursor, got = 0;

    if (frame_count > left)
        frame_count = left;         /* the padding is never read */
    if (frame_count)
        ma_mp3_read_pcm_frames(&s->mp3, out, frame_count, &got);
    s->cursor += got;
    if (frames_read)
        *frames_read = got;
    return got ? MA_SUCCESS : MA_AT_END;
}

static ma_result mp3_source_seek(ma_data_source *source, ma_uint64 frame)
{
    Mp3Source *s = (Mp3Source *)source;
    ma_result result;

    if (frame > s->length)
        frame = s->length;
    result = ma_mp3_seek_to_pcm_frame(&s->mp3, s->skip + frame);
    if (result == MA_SUCCESS)
        s->cursor = frame;
    return result;
}

static ma_result mp3_source_format(ma_data_source *source, ma_format *format, ma_uint32 *channels,
                                   ma_uint32 *rate, ma_channel *channel_map, size_t channel_map_cap)
{
    return ma_mp3_get_data_format(&((Mp3Source *)source)->mp3, format, channels, rate, channel_map, channel_map_cap);
}

static ma_result mp3_source_cursor(ma_data_source *source, ma_uint64 *cursor)
{
    *cursor = ((Mp3Source *)source)->cursor;
    return MA_SUCCESS;
}

static ma_result mp3_source_length(ma_data_source *source, ma_uint64 *length)
{
    *length = ((Mp3Source *)source)->length;
    return MA_SUCCESS;
}

static ma_data_source_vtable mp3_source_vtable = {
    mp3_source_read, mp3_source_seek, mp3_source_format, mp3_source_cursor, mp3_source_length, NULL, 0
};

static ma_result mp3_backend_init(void *user_data, ma_read_proc on_read, ma_seek_proc on_seek, ma_tell_proc on_tell,
                                  void *io_user_data, const ma_decoding_backend_config *config,
                                  const ma_allocation_callbacks *alloc, ma_data_source **backend)
{
    ma_data_source_config source_config = ma_data_source_config_init();
    ma_uint64 skip, trim, total;
    Mp3Source *s;

    (void)user_data;
    if (!on_read || !on_seek || !mp3_gapless_header(on_read, on_seek, io_user_data, &skip, &trim) ||
        on_seek(io_user_data, 0, ma_seek_origin_start) != MA_SUCCESS)
        return MA_NO_BACKEND;
    s = calloc(1, sizeof *s);
    if (!s)
        return MA_OUT_OF_MEMORY;
    if (ma_mp3_init(on_read, on_seek, on_tell, io_user_data, config, alloc, &s->mp3) != MA_SUCCESS) {
        free(s);
        return MA_NO_BACKEND;
    }
    source_config.vtable = &mp3_source_vtable;
    /* Counted, not taken from the header, which is wrong for files joined
     * together. It reads the whole file, as opening any MP3 always has. */
    if (ma_mp3_get_length_in_pcm_frames(&s->mp3, &total) != MA_SUCCESS || total <= skip + trim ||
        ma_mp3_seek_to_pcm_frame(&s->mp3, skip) != MA_SUCCESS ||
        ma_data_source_init(&source_config, &s->base) != MA_SUCCESS) {
        ma_mp3_uninit(&s->mp3, alloc);
        free(s);
        return MA_NO_BACKEND;
    }
    s->skip = skip;
    s->length = total - skip - trim;
    *backend = s;
    return MA_SUCCESS;
}

static void mp3_backend_uninit(void *user_data, ma_data_source *backend, const ma_allocation_callbacks *alloc)
{
    Mp3Source *s = (Mp3Source *)backend;

    (void)user_data;
    ma_mp3_uninit(&s->mp3, alloc);
    ma_data_source_uninit(&s->base);
    free(s);
}

static ma_decoding_backend_vtable mp3_backend = {
    mp3_backend_init, NULL, NULL, NULL, mp3_backend_uninit
};
/* Our codecs first: a CD track has no file for the MP3 check to read, nor
 * to rewind afterwards, and miniaudio gives up if it cannot rewind. */
static ma_decoding_backend_vtable *custom_backends[] = { &codec_backend, &mp3_backend };

/* The same for a station sending AAC, Vorbis or Opus; the user data is the
 * Slot, whose stream the decoder draws on through stream_feed(). */
static size_t stream_feed(void *user, void *out, size_t size);
static int stream_codec_open(void *slot, Codec *codec);

static ma_result stream_backend_init(void *user_data, ma_read_proc on_read, ma_seek_proc on_seek,
                                     ma_tell_proc on_tell, void *io_user_data,
                                     const ma_decoding_backend_config *config,
                                     const ma_allocation_callbacks *alloc, ma_data_source **backend)
{
    ma_data_source_config source_config = ma_data_source_config_init();
    CodecSource *s = calloc(1, sizeof *s);

    (void)on_read;
    (void)on_seek;
    (void)on_tell;
    (void)io_user_data;
    (void)config;
    (void)alloc;
    if (!s)
        return MA_OUT_OF_MEMORY;
    source_config.vtable = &codec_source_vtable;
    if (!stream_codec_open(user_data, &s->codec)) {
        free(s);
        return MA_NO_BACKEND;
    }
    if (ma_data_source_init(&source_config, &s->base) != MA_SUCCESS) {
        s->codec.close(s->codec.state);
        free(s);
        return MA_NO_BACKEND;
    }
    *backend = s;
    return MA_SUCCESS;
}

static ma_decoding_backend_vtable stream_backend = {
    stream_backend_init, NULL, NULL, NULL, codec_backend_uninit
};
static ma_decoding_backend_vtable *stream_backends[] = { &stream_backend };

/* --- File access for miniaudio's own decoders -------------------------------
 * A minimal read-only "virtual file system" over plat_fopen(), so WAV, FLAC
 * and MP3 files open by their UTF-8 path on every platform. */

static ma_result vfs_open(ma_vfs *vfs, const char *path, ma_uint32 mode, ma_vfs_file *file)
{
    (void)vfs;
    if (mode & MA_OPEN_MODE_WRITE)
        return MA_ACCESS_DENIED;
    *file = plat_fopen(path, "rb");
    return *file ? MA_SUCCESS : MA_DOES_NOT_EXIST;
}

static ma_result vfs_close(ma_vfs *vfs, ma_vfs_file file)
{
    (void)vfs;
    fclose(file);
    return MA_SUCCESS;
}

static ma_result vfs_read(ma_vfs *vfs, ma_vfs_file file, void *dst, size_t size, size_t *bytes_read)
{
    size_t got = fread(dst, 1, size, file);

    (void)vfs;
    if (bytes_read)
        *bytes_read = got;
    return got == size ? MA_SUCCESS : feof((FILE *)file) ? MA_AT_END : MA_IO_ERROR;
}

static ma_result vfs_seek(ma_vfs *vfs, ma_vfs_file file, ma_int64 offset, ma_seek_origin origin)
{
    (void)vfs;
    return plat_fseek(file, offset, origin == ma_seek_origin_start ? SEEK_SET :
                                    origin == ma_seek_origin_end ? SEEK_END : SEEK_CUR) == 0 ? MA_SUCCESS : MA_ERROR;
}

static ma_result vfs_tell(ma_vfs *vfs, ma_vfs_file file, ma_int64 *cursor)
{
    int64_t pos = plat_ftell(file);

    (void)vfs;
    *cursor = pos;
    return pos < 0 ? MA_ERROR : MA_SUCCESS;
}

static ma_result vfs_info(ma_vfs *vfs, ma_vfs_file file, ma_file_info *info)
{
    int64_t pos = plat_ftell(file), size;

    (void)vfs;
    if (pos < 0 || plat_fseek(file, 0, SEEK_END) != 0)
        return MA_ERROR;
    size = plat_ftell(file);
    plat_fseek(file, pos, SEEK_SET);
    info->sizeInBytes = (ma_uint64)(size < 0 ? 0 : size);
    return MA_SUCCESS;
}

static ma_vfs_callbacks file_vfs = {
    vfs_open, NULL, vfs_close, vfs_read, NULL, vfs_seek, vfs_tell, vfs_info
};

/* The same for the preparing thread while it opens a file (and only then:
 * see open_slot()). Used by that thread alone. */
static uint32_t pace_started, pace_woke;
static int pace_over;
static int pacing;          /* off for a track that is to play at once: it can still be overtaken */

static void pace_begin(void)
{
    pace_started = pace_woke = plat_ticks_ms();
    pace_over = 0;
    plat_thread_give_way(1);
}

static void pace_end(void)
{
    plat_thread_give_way(0);
}

static ma_result vfs_read_paced(ma_vfs *vfs, ma_vfs_file file, void *dst, size_t size, size_t *bytes_read)
{
    ma_result result;
    uint32_t now, worked;

    /* Overtaken by a newer request, so whatever comes of this is thrown
     * away: end the file here, and with it the scan. */
    if (__atomic_load_n(&rewanted, __ATOMIC_RELAXED)) {
        if (bytes_read)
            *bytes_read = 0;
        return MA_AT_END;
    }
    result = vfs_read(vfs, file, dst, size, bytes_read);
    if (pace_over || !pacing)
        return result;
    now = plat_ticks_ms();
    if (now - pace_started >= PACE_LIMIT_MS) {
        pace_over = 1;
        plat_thread_give_way(0);
        return result;
    }
    worked = now - pace_woke;
    plat_sleep_ms(worked < 1 ? 1 : worked > PACE_MAX_SLEEP_MS ? PACE_MAX_SLEEP_MS : (int)worked);
    pace_woke = plat_ticks_ms();
    return result;
}

static ma_vfs_callbacks paced_vfs = {
    vfs_open, NULL, vfs_close, vfs_read_paced, NULL, vfs_seek, vfs_tell, vfs_info
};

/* --- Streams -----------------------------------------------------------------
 * A web address is fetched by a Stream (stream.c) into a buffer, and the
 * decoder reads from that buffer through these callbacks. The audio thread
 * must never wait for the network, so it only decodes while the buffer
 * holds enough (see data_callback); the reads here never wait, except while
 * the decoder is first being set up on the main thread. */

static ma_result stream_on_read(ma_decoder *decoder, void *out, size_t size, size_t *bytes_read)
{
    size_t got = stream_feed(decoder->pUserData, out, size);

    if (bytes_read)
        *bytes_read = got;
    return got == size ? MA_SUCCESS : MA_AT_END;
}

static size_t stream_feed(void *user, void *out, size_t size)
{
    Slot *slot = user;
    size_t done = slot->head_len - slot->head_pos;

    if (slot->refused)
        return 0;
    if (done) {             /* what was read ahead comes first */
        if (done > size)
            done = size;
        memcpy(out, slot->head + slot->head_pos, done);
        slot->head_pos += done;
    }
    if (done < size)
        done += slot->waiting ? stream_read_wait(slot->stream, (char *)out + done, size - done, STREAM_INIT_WAIT_MS)
                              : stream_read(slot->stream, (char *)out + done, size - done);
    if (slot->waiting && done < size)
        slot->starved = 1;
    return done;
}

enum { KIND_MINIAUDIO, KIND_AAC, KIND_VORBIS, KIND_OPUS, KIND_UNKNOWN };

/* What a stream holds. Ogg is told by its first page, whatever the server
 * calls it; AAC by the server's word or the address, since a station may be
 * joined in the middle of a frame. */
static int stream_kind(const Slot *slot)
{
    const char *type = stream_content_type(slot->stream);

    if (slot->head_len >= 36 && memcmp(slot->head, "OggS", 4) == 0) {
        if (memcmp(slot->head + 28, "OpusHead", 8) == 0)
            return KIND_OPUS;
        if (memcmp(slot->head + 29, "vorbis", 6) == 0)
            return KIND_VORBIS;
        return KIND_UNKNOWN;        /* FLAC or something else in Ogg */
    }
    if (strstr(type, "aac") || (!type[0] && path_has_extension(stream_url(slot->stream), ".aac")))
        return KIND_AAC;
    return KIND_MINIAUDIO;
}

static int stream_codec_open(void *user, Codec *codec)
{
    Slot *slot = user;
    int kind = stream_kind(slot);
    int ok = kind == KIND_AAC ? codec_open_aac_stream(stream_feed, slot, codec)
           : kind == KIND_VORBIS ? codec_open_vorbis_stream(stream_feed, slot, codec)
           : kind == KIND_OPUS && codec_open_opus_stream(stream_feed, slot, codec);

    /* If not, miniaudio goes on to try its own decoders; they get nothing. */
    slot->refused = !ok;
    return ok;
}

static ma_result stream_on_seek(ma_decoder *decoder, ma_int64 offset, ma_seek_origin origin)
{
    (void)decoder;
    (void)offset;
    (void)origin;
    return MA_ERROR;        /* what has been played is gone */
}

/* Bytes to have in hand before playing: two seconds' worth. */
static size_t stream_prebuffer(const Stream *stream)
{
    int kbps = stream_bitrate(stream);
    size_t bytes = kbps > 0 ? (size_t)kbps * 250 : STREAM_DEFAULT_PREBUFFER;

    return bytes < 8 * 1024 ? 8 * 1024 : bytes > 64 * 1024 ? 64 * 1024 : bytes;
}

/* Which of miniaudio's decoders a stream is for, from what the server calls
 * it and, failing that, from the address. MP4 files are not supported: they
 * cannot be read front to back. */
static ma_encoding_format stream_format(const Stream *stream)
{
    const char *type = stream_content_type(stream), *url = stream_url(stream);

    if (strstr(type, "mp4") || strstr(type, "m4a"))
        return ma_encoding_format_unknown;
    if (strstr(type, "flac") || (!type[0] && path_has_extension(url, ".flac")))
        return ma_encoding_format_flac;
    if (strstr(type, "wav") || (!type[0] && path_has_extension(url, ".wav")))
        return ma_encoding_format_wav;
    return ma_encoding_format_mp3;
}

/* Sets up the decoder of a stream that has connected. Main thread. */
static int open_stream_decoder(Slot *slot)
{
    ma_decoder_config config = ma_decoder_config_init(OUT_FORMAT, OUT_CHANNELS, OUT_RATE);
    ma_format format;
    ma_uint32 channels, rate;
    ma_result result;

    int kind;

    slot->refused = slot->starved = 0;
    slot->waiting = 1;
    slot->head_pos = 0;
    slot->head_len = stream_read_wait(slot->stream, slot->head, sizeof slot->head, STREAM_INIT_WAIT_MS);
    kind = stream_kind(slot);
    slot->own_codec = kind != KIND_MINIAUDIO;
    if (kind == KIND_UNKNOWN) {
        slot->waiting = 0;
        return 0;
    } else if (slot->own_codec) {
        config.ppCustomBackendVTables = stream_backends;
        config.customBackendCount = 1;
        config.pCustomBackendUserData = slot;
    } else {
        config.encodingFormat = stream_format(slot->stream);
        if (config.encodingFormat == ma_encoding_format_unknown)
            return 0;
    }
    slot->waiting = 1;
    result = ma_decoder_init(stream_on_read, stream_on_seek, slot, &config, &slot->decoder);
    slot->waiting = 0;
    if (result != MA_SUCCESS)
        return 0;
    slot->rate = OUT_RATE;
    slot->channels = OUT_CHANNELS;
    if (ma_data_source_get_data_format(slot->decoder.pBackend, &format, &channels, &rate, NULL, 0) == MA_SUCCESS) {
        slot->rate = (int)rate;
        slot->channels = (int)channels;
    }
    slot->length = 0;       /* a station has none; a file's is not worked out */
    return 1;
}

/* Puts into words why open_stream_decoder() failed. */
static void describe_stream_error(const Slot *slot)
{
    const char *type = stream_content_type(slot->stream);

    if (!slot->head_len)
        snprintf(error, sizeof error, "the server sent no audio");
    else if (slot->starved && stream_state(slot->stream) == STREAM_OPEN)
        snprintf(error, sizeof error, "the audio came too slowly");
    else if (type[0])
        snprintf(error, sizeof error, "unsupported or damaged audio (%s)", type);
    else
        snprintf(error, sizeof error, "unsupported or damaged audio");
}

/* --- Playback --------------------------------------------------------------- */

/* ReplayGain: the slot's factor, applied before anything else. */
static void apply_replaygain(const Slot *slot, ma_int16 *samples, ma_uint64 frames)
{
    float factor = replaygain_factor(&slot->rg, replaygain_mode);
    ma_uint64 i;

    if (factor == 1)
        return;
    /* The factor keeps the tagged peak in range, but a tag can be wrong. */
    for (i = 0; i < frames * OUT_CHANNELS; i++) {
        float x = (float)samples[i] * factor;

        samples[i] = (ma_int16)(x > 32767.0f ? 32767.0f : x < -32768.0f ? -32768.0f : x);
    }
}

static void data_callback(ma_device *dev, void *output, const void *input, ma_uint32 frame_count)
{
    ma_int16 *samples = output;
    ma_uint64 got = 0;
    ma_uint32 i;
    int ready, given_up = 0;

    (void)dev;
    (void)input;
    ma_mutex_lock(&lock);
    ready = slots[current].loaded && state == AUDIO_PLAYING && !seeking;
    if (ready && slots[current].stream) {
        /* Never decode from a buffer that might run out part way: wait
         * (in silence) until it has refilled, unless no more is coming. */
        Slot *slot = &slots[current];
        size_t have = stream_buffered(slot->stream);
        int over = stream_state(slot->stream) >= STREAM_ENDED;

        /* A station that could not be reached again: the little that is
         * left would be a blip after all the silence. */
        given_up = over && slot->buffering && stream_lost(slot->stream);

        /* Half the opening amount is enough to resume on: the decoder took
         * a good part of that for itself when it started. */
        slot->buffering = !over && have < (slot->buffering ? stream_prebuffer(slot->stream) / 2 : STREAM_LOW_BYTES);
        ready = !slot->buffering;
    }
    if (ready) {
        if (!given_up)
            ma_decoder_read_pcm_frames(&slots[current].decoder, output, frame_count, &got);
        fed += got;
        apply_replaygain(&slots[current], samples, got);
        if (got < frame_count && queued) {
            /* Gapless hand-over: fill the rest of this buffer from the next track. */
            ma_uint64 more = 0;

            __atomic_store_n(&current, current ^ 1, __ATOMIC_RELEASE);
            queued = 0;
            advanced = 1;
            ma_decoder_read_pcm_frames(&slots[current].decoder, samples + got * OUT_CHANNELS,
                                       frame_count - got, &more);
            apply_replaygain(&slots[current], samples + got * OUT_CHANNELS, more);
            fed = more;
            got += more;
        } else if (got < frame_count && slots[current].stream &&
                   stream_state(slots[current].stream) < STREAM_ENDED) {
            slots[current].buffering = 1;       /* ran dry within this very period */
        } else if (got < frame_count) {
            state = AUDIO_STOPPED;
            finished = 1;
            if (!slots[current].stream)
                ma_decoder_seek_to_pcm_frame(&slots[current].decoder, 0);
        }
    }
    if (eq_enabled)
        apply_eq(samples, (ma_uint32)got);
    /* The silence after `got` too (miniaudio hands the buffer over
     * silenced), so that the history keeps time with the device. */
    for (i = 0; i < frame_count; i++) {
        vis[vis_pos] = (samples[i * 2] + samples[i * 2 + 1]) / 65536.0f;    /* mono, -1..1 */
        vis_pos = (vis_pos + 1) % VIS_HISTORY;
    }
    if (gain_left != GAIN_UNITY || gain_right != GAIN_UNITY) {
        for (i = 0; i < (ma_uint32)got; i++) {
            samples[i * 2] = (ma_int16)(samples[i * 2] * gain_left / GAIN_UNITY);
            samples[i * 2 + 1] = (ma_int16)(samples[i * 2 + 1] * gain_right / GAIN_UNITY);
        }
    }
    ma_mutex_unlock(&lock);
}

/* A device's name as UTF-8: DirectSound and WinMM give it in the system's
 * code page, the other backends already in UTF-8. */
static void device_name(const ma_device_info *info, char *out, size_t size)
{
#ifdef _WIN32
    if (context.backend != ma_backend_wasapi) {
        plat_ansi_to_utf8(info->name, out, size);
        return;
    }
#endif
    snprintf(out, size, "%s", info->name);
}

/* miniaudio's thread tells that the device stopped. That happens on every
 * ma_device_stop() too; audio_update() sorts the cases out. */
static void device_notification(const ma_device_notification *notification)
{
    if (notification->type == ma_device_notification_type_stopped)
        device_stopped = 1;
}

/* Opens the output device of that name, or the system's default for NULL
 * or "" or a device that is not there (any more). */
static int open_device(const char *name)
{
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    ma_device_info *infos;
    ma_uint32 count, i;

    config.playback.format = OUT_FORMAT;
    config.playback.channels = OUT_CHANNELS;
    config.sampleRate = OUT_RATE;
    config.periodSizeInMilliseconds = PERIOD_MS;
#ifdef _WIN32
    if (GetVersion() & 0x80000000u)
        config.periods = PERIODS_9X;
#endif
    config.dataCallback = data_callback;
    config.notificationCallback = device_notification;
    if (name != device_wanted)
        snprintf(device_wanted, sizeof device_wanted, "%s", name ? name : "");
    if (!have_context || no_devices)
        return 0;
    if (name && name[0] && ma_context_get_devices(&context, &infos, &count, NULL, NULL) == MA_SUCCESS)
        for (i = 0; i < count && !config.playback.pDeviceID; i++) {
            char found[AUDIO_DEVICE_NAME];

            device_name(&infos[i], found, sizeof found);
            if (strcmp(found, name) == 0)
                config.playback.pDeviceID = &infos[i].id;
        }
    if (ma_device_init(&context, &config, &device) != MA_SUCCESS) {
        config.playback.pDeviceID = NULL;
        if (ma_device_init(&context, &config, &device) != MA_SUCCESS)
            return 0;
    }
    ma_device_set_master_volume(&device, master_volume);
    device_lag = device.playback.internalSampleRate == 0 ? 0 :
                 (ma_uint32)((ma_uint64)device.playback.internalPeriodSizeInFrames * device.playback.internalPeriods *
                             OUT_RATE / device.playback.internalSampleRate);
    if (device_lag > VIS_HISTORY - AUDIO_VIS_SAMPLES)
        device_lag = VIS_HISTORY - AUDIO_VIS_SAMPLES;
    return 1;
}

/* Opens a device in the sound system in use or, if that has none (any
 * more), in the first that has one. Each backend is tried in turn, as
 * miniaudio's own ma_device_init() does: one can load and still have no
 * device. miniaudio's last, the "null" one, plays to nowhere and always
 * works. It would hide that there is no device, so only the tests ask for
 * it, to run on build servers. */
static int connect_device(const char *name)
{
    ma_backend backend, last = getenv("AMPLITUDE_NULL_AUDIO") ? ma_backend_null : ma_backend_custom;

    if (open_device(name))
        return 1;
    if (have_context)
        ma_context_uninit(&context);
    have_context = 0;
    for (backend = 0; backend <= last && !no_devices; backend++) {
        have_context = ma_context_init(&backend, 1, NULL, &context) == MA_SUCCESS;
        if (open_device(name))
            return 1;
        if (have_context)
            ma_context_uninit(&context);
        have_context = 0;
    }
    return 0;
}

int audio_init_device(const char *name)
{
    if (ma_mutex_init(&lock) != MA_SUCCESS)
        return 0;
    have_lock = 1;
    /* The lock stays even if there is no device: the player carries on
     * (showing "no audio device") and the other functions still take it. */
    have_device = connect_device(name);
    return have_device;
}

int audio_have_device(void)
{
    return have_device;
}

int audio_init(void)
{
    return audio_init_device(NULL);
}

int audio_list_devices(char names[][AUDIO_DEVICE_NAME], int max)
{
    ma_device_info *infos;
    ma_uint32 count, i;
    int n = 0;

    if (!have_context || ma_context_get_devices(&context, &infos, &count, NULL, NULL) != MA_SUCCESS)
        return 0;
    for (i = 0; i < count && n < max; i++)
        device_name(&infos[i], names[n++], AUDIO_DEVICE_NAME);
    return n;
}

int audio_set_device(const char *name)
{
    int running = have_device && ma_device_is_started(&device);

    /* Only the device changes: the decoders, and with them the position,
     * stay as they are. What the old device had not yet played is lost. */
    if (have_device)
        ma_device_uninit(&device);
    have_device = connect_device(name);
    if (have_device && running)
        ma_device_start(&device);
    return have_device;
}

static ma_result nothing_to_read(ma_decoder *decoder, void *out, size_t size, size_t *bytes_read)
{
    (void)decoder;
    (void)out;
    (void)size;
    if (bytes_read)
        *bytes_read = 0;
    return MA_AT_END;
}

static ma_result nothing_to_seek(ma_decoder *decoder, ma_int64 offset, ma_seek_origin origin)
{
    (void)decoder;
    (void)offset;
    (void)origin;
    return MA_ERROR;
}

/* Sets up a decoder for a file, with a seek table of `seek_points` where
 * the format needs one (MP3), and finds the file's own format. */
static int init_decoder(ma_decoder *decoder, ma_vfs_callbacks *vfs, const char *path, ma_uint32 seek_points,
                        int *rate, int *channels)
{
    ma_decoder_config config = ma_decoder_config_init(OUT_FORMAT, OUT_CHANNELS, OUT_RATE);
    ma_format format;
    ma_uint32 file_channels, file_rate;

    /* miniaudio tries our codecs first, then its built-in WAV/FLAC/MP3. */
    config.ppCustomBackendVTables = custom_backends;
    config.customBackendCount = sizeof custom_backends / sizeof custom_backends[0];
    config.pCustomBackendUserData = (void *)path;
    config.seekPointCount = seek_points;
    /* A CD track is no file for miniaudio to open: only our codec, which
     * goes by the path alone, can do anything with it. */
    if ((path_is_cd(path) ? ma_decoder_init(nothing_to_read, nothing_to_seek, NULL, &config, decoder)
                          : ma_decoder_init_vfs(vfs, path, &config, decoder)) != MA_SUCCESS)
        return 0;

    *rate = OUT_RATE;
    *channels = OUT_CHANNELS;
    if (ma_data_source_get_data_format(decoder->pBackend, &format, &file_channels, &file_rate, NULL, 0) == MA_SUCCESS) {
        *rate = (int)file_rate;
        *channels = (int)file_channels;
    }
    return 1;
}

int audio_probe(const char *path, int *rate, int *channels, double *length)
{
    ma_decoder decoder;
    ma_uint64 frames;

    if (path_is_url(path) || !init_decoder(&decoder, &file_vfs, path, 0, rate, channels))
        return 0;
    if (length)
        *length = ma_decoder_get_length_in_pcm_frames(&decoder, &frames) == MA_SUCCESS ? (double)frames / OUT_RATE : 0;
    ma_decoder_uninit(&decoder);
    return 1;
}

/* Opens a file into a slot the audio thread is not using. `vfs` is what it
 * is read through meanwhile; from then on it is always file_vfs, so that
 * playing it never waits. */
static int open_slot(Slot *slot, ma_vfs_callbacks *vfs, const char *path)
{
    if (!init_decoder(&slot->decoder, vfs, path, SEEK_POINTS, &slot->rate, &slot->channels))
        return 0;
    if (ma_decoder_get_length_in_pcm_frames(&slot->decoder, &slot->length) != MA_SUCCESS)
        slot->length = 0;
    if (!path_is_cd(path)) {
        slot->decoder.data.vfs.pVFS = &file_vfs;
        tags_read_replaygain(path, &slot->rg);
        slot->audio_bytes = tags_audio_bytes(path);     /* here, not on the main thread */
    }
    slot->loaded = 1;
    return 1;
}

static void close_slot(Slot *slot)
{
    if (slot->loaded)
        ma_decoder_uninit(&slot->decoder);
    if (slot->stream)
        stream_close(slot->stream);
    slot->stream = NULL;
    slot->loaded = slot->pending = slot->buffering = slot->own_codec = 0;
    slot->measured_kbps = slot->measured_twice = 0;
    slot->head_len = slot->head_pos = 0;
    slot->length = 0;
    slot->audio_bytes = 0;
    memset(&slot->rg, 0, sizeof slot->rg);
}

static void set_wanted(const char *path, int now);

/* Stops the device and discards audio sent but not yet played. Other
 * backends do this themselves; PulseAudio keeps it, and it would play
 * before the next track. (Pause wants it kept: it calls ma_device_stop.)
 * Once ma_device_stop returns, miniaudio's thread leaves the stream alone. */
static void stop_device(void)
{
    ma_device_stop(&device);
#ifdef MA_HAS_PULSEAUDIO
    if (have_device && device.pContext->backend == ma_backend_pulseaudio && device.pulse.pStreamPlayback) {
        ma_pa_operation *op = ((ma_pa_stream_flush_proc)device.pContext->pulse.pa_stream_flush)(
            (ma_pa_stream *)device.pulse.pStreamPlayback, NULL, NULL);

        if (op)
            ma_wait_for_operation_and_unref__pulse(device.pContext, device.pulse.pMainLoop, op);
    }
#endif
}

static void close_all(void)
{
    stop_device();
    ma_mutex_lock(&lock);
    close_slot(&slots[current]);
    /* A track being opened for later is now wrong; its thread is told so,
     * and closes it itself. */
    if (preparing)
        set_wanted(NULL, 0);
    else
        close_slot(&slots[current ^ 1]);
    queued = 0;
    advanced = 0;
    opening = opened = open_failed = 0;
    state = AUDIO_STOPPED;
    finished = 0;
    failed = 0;
    error[0] = '\0';
    memset(vis, 0, sizeof vis);
    ma_mutex_unlock(&lock);
}

void audio_shutdown(void)
{
    int busy = 1, waited;

    if (!have_lock)
        return;
    close_all();
    /* The preparing thread uses the lock and the slot: wait until it is
     * done, but not for ever. A damaged file can keep a decoder busy for
     * long, and none of them can be interrupted; then the lock and the
     * memory are left to it, and the thread ends with the program. */
    for (waited = 0; busy && waited < SHUTDOWN_WAIT_MS; waited += 10) {
        ma_mutex_lock(&lock);
        busy = preparing;
        ma_mutex_unlock(&lock);
        if (busy)
            plat_sleep_ms(10);
    }
    if (have_device)
        ma_device_uninit(&device);
    if (have_context)
        ma_context_uninit(&context);
    have_device = have_context = 0;
    if (busy)
        return;
    free(wanted);
    wanted = NULL;
    ma_mutex_uninit(&lock);
    have_lock = 0;
}

int audio_open(const char *path)
{
    Slot *slot = &slots[current];

    close_all();    /* the device is stopped, so the slots are ours */
    if (!path_is_url(path))
        return open_slot(slot, &file_vfs, path);
    /* A web address: connecting happens in the background, and the rest
     * follows in audio_update(). */
    slot->stream = stream_open(path);
    slot->pending = slot->stream != NULL;
    if (!slot->stream)
        snprintf(error, sizeof error, "not enough memory");
    slot->rate = slot->channels = 0;
    return slot->pending;
}

static void prepare(void *arg);

int audio_begin_open(const char *path)
{
    int start;

    /* A stream connects in the background anyway. */
    if (path_is_url(path))
        return audio_open(path);
    close_all();
    ma_mutex_lock(&lock);
    set_wanted(path, 1);
    opening = wanted != NULL;
    start = opening && !preparing;      /* else the running thread takes it up */
    if (start)
        preparing = 1;
    ma_mutex_unlock(&lock);
    if (!opening)
        return 0;
    if (!start || plat_thread_start(prepare, NULL))
        return 1;
    /* No thread to be had: here and now, as audio_open() does. */
    ma_mutex_lock(&lock);
    free(wanted);
    wanted = NULL;
    rewanted = 0;
    preparing = opening = 0;
    ma_mutex_unlock(&lock);
    if (!open_slot(&slots[current], &file_vfs, path))
        return 0;
    ma_mutex_lock(&lock);
    opened = 1;             /* told as if from the thread */
    ma_mutex_unlock(&lock);
    return 1;
}

int audio_opening(void)
{
    int now;

    ma_mutex_lock(&lock);
    now = opening;
    ma_mutex_unlock(&lock);
    return now;
}

int audio_take_opened(void)
{
    int was;

    ma_mutex_lock(&lock);
    was = opened;
    opened = 0;
    ma_mutex_unlock(&lock);
    return was;
}

/* A device that stopped while the player was playing has gone away (a USB
 * or Bluetooth one unplugged, say). Opened again, it is the same one if it
 * is back or else the system's default, and playback goes on from where it
 * was. With no device at all, playback stops. */
void audio_test_lose_device(void)
{
    if (have_device)
        ma_device_stop(&device);
}

/* For the tests: the device is gone while paused, so starting it fails. */
void audio_test_break_device(void)
{
    if (have_device)
        ma_device_uninit(&device);      /* have_device stays set, as for a device unplugged */
}

/* For the tests: no device can be opened, or (with 0) again can. */
void audio_test_no_devices(int none)
{
    no_devices = none;
}

/* Starts the device. One that went away meanwhile (unplugged while paused,
 * say, when nothing reports it) fails to start: then the chosen one or the
 * default is opened anew. Returns 0 if there is none at all; the next
 * Play tries again. */
static int start_device(void)
{
    if (!have_device)
        have_device = connect_device(device_wanted);
    if (!have_device || ma_device_start(&device) == MA_SUCCESS)
        return have_device;
    ma_device_uninit(&device);
    have_device = connect_device(device_wanted);
    device_stopped = 0;         /* the old device's last word */
    if (have_device)
        ma_device_start(&device);
    return have_device;
}

static void check_device(void)
{
    int playing;

    if (!device_stopped)
        return;
    device_stopped = 0;
    ma_mutex_lock(&lock);
    playing = state == AUDIO_PLAYING;
    ma_mutex_unlock(&lock);
    if (!playing || !have_device || ma_device_is_started(&device))
        return;
    ma_device_uninit(&device);
    have_device = connect_device(device_wanted);
    device_stopped = 0;         /* the old device's last word */
    if (have_device) {
        ma_device_start(&device);
        return;
    }
    ma_mutex_lock(&lock);
    state = AUDIO_STOPPED;
    ma_mutex_unlock(&lock);
}

void audio_update(void)
{
    Slot *slot = playing_slot();
    int status, ok;

    check_device();
    ma_mutex_lock(&lock);
    status = open_failed;
    open_failed = 0;
    ma_mutex_unlock(&lock);
    if (status)
        stop_device();      /* a file that could not be opened: no more silence */
    if (!slot->pending)
        return;
    status = stream_state(slot->stream);
    if (status == STREAM_CONNECTING)
        return;
    if (status == STREAM_OPEN && stream_buffered(slot->stream) < stream_prebuffer(slot->stream))
        return;     /* connected; filling up */
    ok = status != STREAM_FAILED && open_stream_decoder(slot);
    if (status == STREAM_FAILED)
        snprintf(error, sizeof error, "%s", stream_error(slot->stream));
    else if (!ok)
        describe_stream_error(slot);
    ma_mutex_lock(&lock);
    slot->pending = 0;
    if (ok) {
        slot->loaded = 1;
    } else {
        stream_close(slot->stream);
        slot->stream = NULL;
        state = AUDIO_STOPPED;
        failed = 1;
    }
    ma_mutex_unlock(&lock);
    if (!ok)
        ma_device_stop(&device);
}

int audio_take_failed(void)
{
    int was;

    /* Under the lock: the thread opening a track sets it too, and a failure
     * cleared here unseen would leave the player waiting for nothing. */
    ma_mutex_lock(&lock);
    was = failed;
    failed = 0;
    ma_mutex_unlock(&lock);
    return was;
}

const char *audio_error(void)
{
    return error;
}

int audio_is_stream(void)
{
    return playing_slot()->stream != NULL;
}

int audio_buffering(void)
{
    return playing_slot()->pending || (playing_slot()->buffering && state == AUDIO_PLAYING);
}

int audio_stream_title(char *out, size_t size)
{
    Slot *slot = playing_slot();
    int got = 0;

    if (!slot->stream || slot->pending)
        return 0;
    if (stream_take_title(slot->stream, out, size))
        return 1;
    /* Ogg stations put the title in the audio itself, where the decoder
     * finds it (on the audio thread, hence the lock). */
    ma_mutex_lock(&lock);
    if (slot->loaded && slot->own_codec) {
        Codec *codec = &((CodecSource *)slot->decoder.pBackend)->codec;

        got = codec->take_title && codec->take_title(codec->state, out, size);
    }
    ma_mutex_unlock(&lock);
    return got;
}

const char *audio_stream_name(void)
{
    return playing_slot()->stream && !playing_slot()->pending ? stream_name(playing_slot()->stream) : "";
}

/* Frames sent to the device and not yet heard. Paused or stopped, it has
 * played what it held, or dropped it. Call with the lock held. */
static ma_uint32 unheard(void)
{
    return state == AUDIO_PLAYING ? device_lag : 0;
}

/* The same, of the current track since its position was set (by a seek,
 * Play, Pause or a new track): the time shown starts where it was set and
 * does not go back to the sound still queued before it. */
static ma_uint32 unheard_of_track(void)
{
    ma_uint32 lag = unheard();

    return fed < lag ? (ma_uint32)fed : lag;
}

/* How far the decoder has got, which is ahead of what is heard. */
static double decoded_seconds(void)
{
    ma_uint64 cursor = 0;

    ma_mutex_lock(&lock);
    if (slots[current].loaded)
        ma_decoder_get_cursor_in_pcm_frames(&slots[current].decoder, &cursor);
    ma_mutex_unlock(&lock);
    return (double)cursor / OUT_RATE;
}

int audio_stream_bitrate(void)
{
    Slot *slot = playing_slot();
    double seconds;
    int stated;

    if (!slot->stream || slot->pending)
        return 0;
    stated = stream_bitrate(slot->stream);
    if (stated || !slot->loaded)
        return stated;
    if (slot->measured_twice)
        return slot->measured_kbps;
    /* Not stated (Ogg stations seldom do): what has been taken from the
     * stream, over the time it has played for. Worked out twice, early and
     * again when the figure has settled, and then left alone. */
    seconds = decoded_seconds();
    if ((seconds >= STREAM_RATE_FIRST_S && !slot->measured_kbps) ||
        (seconds >= STREAM_RATE_AGAIN_S && !slot->measured_twice)) {
        slot->measured_twice = slot->measured_kbps != 0;
        slot->measured_kbps = (int)((double)stream_consumed(slot->stream) * 8.0 / seconds / 1000.0 + 0.5);
    }
    return slot->measured_kbps;
}

/* Replaces the request waiting for the preparing thread (NULL: none).
 * Under the lock. Without the memory for the path it asks for none. */
static void set_wanted(const char *path, int now)
{
    size_t size = path ? strlen(path) + 1 : 0;

    free(wanted);
    wanted = size ? malloc(size) : NULL;
    wanted_now = now;
    if (wanted)
        memcpy(wanted, path, size);
    __atomic_store_n(&rewanted, 1, __ATOMIC_RELAXED);   /* vfs_read_paced() looks without the lock */
}

/* The preparing thread: opens the requested file into the other slot and
 * queues it, unless a newer request arrived meanwhile, in which case that
 * one is opened instead. */
static void prepare(void *arg)
{
    (void)arg;
    ma_mutex_lock(&lock);
    while (rewanted) {
        char *path = wanted;
        Slot *other = &slots[current ^ 1];
        int ok, now = wanted_now;

        wanted = NULL;
        rewanted = 0;
        ma_mutex_unlock(&lock);
        /* A track to follow is opened slowly, leaving the machine to the
         * one playing; one asked for now, at full speed. */
        pacing = !now;
        if (pacing)
            pace_begin();
        ok = path && open_slot(other, &paced_vfs, path);
        if (pacing)
            pace_end();     /* before the lock: the audio thread may be waiting for it */
        ma_mutex_lock(&lock);
        if (rewanted) {
            /* Overtaken. Closing needs no lock: the slot is still ours. */
            ma_mutex_unlock(&lock);
            if (ok)
                close_slot(other);
            ma_mutex_lock(&lock);
        } else if (ok && now) {
            __atomic_store_n(&current, current ^ 1, __ATOMIC_RELEASE);     /* it was empty: playback starts here */
            fed = 0;
            opening = 0;
            opened = 1;
        } else if (ok) {
            queued = 1;
        } else if (path && now) {
            opening = 0;
            failed = open_failed = 1;
            state = AUDIO_STOPPED;
        }
        free(path);
    }
    preparing = 0;
    ma_mutex_unlock(&lock);
}

int audio_queue_next(const char *path)
{
    Slot *other;

    /* Streams take no part in gapless hand-overs: one cannot be opened
     * ahead of time, and a station does not end. */
    if (path && (path_is_url(path) || slots[current].stream || !slots[current].loaded))
        path = NULL;

    /* Once `queued` is clear the audio thread leaves the other slot alone. */
    ma_mutex_lock(&lock);
    if (opening) {
        /* The thread and the other slot are busy with the track to play. */
        ma_mutex_unlock(&lock);
        return 0;
    }
    if (advanced) {
        /* The queued track has just started; the caller must take note of
         * that before it replaces what it believes is still queued. */
        ma_mutex_unlock(&lock);
        return -1;
    }
    queued = 0;
    if (preparing) {
        /* The thread takes this up once it has opened the file in hand. */
        set_wanted(path, 0);
        ma_mutex_unlock(&lock);
        return path != NULL;
    }
    other = &slots[current ^ 1];
    ma_mutex_unlock(&lock);

    close_slot(other);      /* a cancelled track, or the one that just finished */
    if (!path)
        return 0;

    ma_mutex_lock(&lock);
    set_wanted(path, 0);
    preparing = 1;
    ma_mutex_unlock(&lock);
    if (plat_thread_start(prepare, NULL))
        return 1;
    /* No thread to be had: open it here and now, as before. */
    ma_mutex_lock(&lock);
    free(wanted);
    wanted = NULL;
    rewanted = 0;
    preparing = 0;
    ma_mutex_unlock(&lock);
    if (!open_slot(other, &file_vfs, path))
        return 0;
    ma_mutex_lock(&lock);
    queued = 1;
    ma_mutex_unlock(&lock);
    return 1;
}

int audio_take_advanced(void)
{
    int was;

    ma_mutex_lock(&lock);
    was = advanced;
    advanced = 0;
    ma_mutex_unlock(&lock);
    return was;
}

void audio_play(void)
{
    int ok;

    ma_mutex_lock(&lock);
    ok = slots[current].loaded || slots[current].pending || opening;
    if (ok) {
        if (state != AUDIO_PAUSED && slots[current].loaded && !slots[current].stream)
            ma_decoder_seek_to_pcm_frame(&slots[current].decoder, 0);
        state = AUDIO_PLAYING;
        finished = 0;
        fed = 0;
    }
    ma_mutex_unlock(&lock);
    /* Without a device (it went away, or there was none at the start),
     * Play looks for one again: it may have been plugged in since. Still
     * none: nothing plays. */
    if (ok && !start_device())
        audio_stop();
}

void audio_pause(void)
{
    int now;

    ma_mutex_lock(&lock);
    if (state == AUDIO_PLAYING)
        state = AUDIO_PAUSED;
    else if (state == AUDIO_PAUSED)
        state = AUDIO_PLAYING;
    now = state;
    fed = 0;
    ma_mutex_unlock(&lock);

    if (now == AUDIO_PAUSED) {
        ma_device_stop(&device);
    } else if (now == AUDIO_PLAYING && !start_device()) {
        ma_mutex_lock(&lock);
        state = AUDIO_PAUSED;       /* no device: it stays where it was */
        ma_mutex_unlock(&lock);
    }
}

void audio_stop(void)
{
    stop_device();
    ma_mutex_lock(&lock);
    if (slots[current].loaded && !slots[current].stream)
        ma_decoder_seek_to_pcm_frame(&slots[current].decoder, 0);
    state = AUDIO_STOPPED;
    memset(vis, 0, sizeof vis);
    ma_mutex_unlock(&lock);
}

int audio_state(void)
{
    return state;
}

int audio_take_finished(void)
{
    int was;

    ma_mutex_lock(&lock);
    was = finished;
    finished = 0;
    ma_mutex_unlock(&lock);
    return was;
}

void audio_set_volume(float volume)
{
    master_volume = volume;
    ma_device_set_master_volume(&device, volume);
}

void audio_set_balance(float balance)
{
    ma_mutex_lock(&lock);
    gain_left = balance > 0 ? (int)((1 - balance) * GAIN_UNITY) : GAIN_UNITY;
    gain_right = balance < 0 ? (int)((1 + balance) * GAIN_UNITY) : GAIN_UNITY;
    ma_mutex_unlock(&lock);
}

void audio_set_replaygain(int mode)
{
    ma_mutex_lock(&lock);
    replaygain_mode = mode;
    ma_mutex_unlock(&lock);
}

void audio_set_eq(int enabled, float preamp_db, const float bands_db[AUDIO_EQ_BANDS])
{
    int band;

    ma_mutex_lock(&lock);
    eq_enabled = enabled;
    eq_preamp = powf(10.0f, preamp_db / 20.0f);
    for (band = 0; band < AUDIO_EQ_BANDS; band++) {
        /* Peaking filter from the RBJ audio EQ cookbook. */
        Biquad *f = &eq[band];
        float a = powf(10.0f, bands_db[band] / 40.0f);
        float w0 = 2.0f * PI_F * eq_freqs[band] / OUT_RATE;
        float alpha = sinf(w0) / (2.0f * EQ_Q);
        float a0 = 1.0f + alpha / a;

        f->b0 = (1.0f + alpha * a) / a0;
        f->b1 = f->a1 = -2.0f * cosf(w0) / a0;
        f->b2 = (1.0f - alpha * a) / a0;
        f->a2 = (1.0f - alpha / a) / a0;
        f->active = bands_db[band] > EQ_FLAT_DB || bands_db[band] < -EQ_FLAT_DB;
        if (!f->active || !enabled) {
            memset(f->z1, 0, sizeof f->z1);
            memset(f->z2, 0, sizeof f->z2);
        }
    }
    ma_mutex_unlock(&lock);
}

void audio_seek(double seconds)
{
    ma_uint64 frame;

    if (seconds < 0)
        seconds = 0;
    frame = (ma_uint64)(seconds * OUT_RATE);
    ma_mutex_lock(&lock);
    if (!slots[current].loaded || slots[current].stream) {      /* a stream cannot be wound */
        ma_mutex_unlock(&lock);
        return;
    }
    if (slots[current].length && frame >= slots[current].length)
        frame = slots[current].length - 1;
    /* The seek itself runs without the lock, so that a slow one cannot
     * hold up the audio thread (the device would repeat its last buffer
     * until it got an answer). While `seeking` is set the audio thread
     * leaves the decoder alone and plays silence; every other use of the
     * decoder is on this thread. */
    seeking = 1;
    ma_mutex_unlock(&lock);
    ma_decoder_seek_to_pcm_frame(&slots[current].decoder, frame);
    ma_mutex_lock(&lock);
    seeking = 0;
    fed = 0;
    ma_mutex_unlock(&lock);
}

double audio_position(void)
{
    ma_uint64 cursor = 0;
    ma_uint32 lag;

    ma_mutex_lock(&lock);
    if (slots[current].loaded)
        ma_decoder_get_cursor_in_pcm_frames(&slots[current].decoder, &cursor);
    lag = unheard_of_track();
    ma_mutex_unlock(&lock);
    return cursor > lag ? (double)(cursor - lag) / OUT_RATE : 0;
}

int audio_file_kbps(void)
{
    const Slot *slot = playing_slot();
    double seconds = (double)slot->length / OUT_RATE;

    return slot->loaded && !slot->stream && slot->audio_bytes > 0 && seconds > 0
               ? (int)((double)slot->audio_bytes * 8.0 / seconds / 1000.0 + 0.5) : 0;
}

double audio_length(void)
{
    return (double)playing_slot()->length / OUT_RATE;
}

int audio_sample_rate(void)
{
    return playing_slot()->rate;
}

int audio_channels(void)
{
    return playing_slot()->channels;
}

void audio_get_vis(float out[AUDIO_VIS_SAMPLES])
{
    unsigned i, start;

    ma_mutex_lock(&lock);
    start = vis_pos + VIS_HISTORY - unheard() - AUDIO_VIS_SAMPLES;
    for (i = 0; i < AUDIO_VIS_SAMPLES; i++)
        out[i] = vis[(start + i) % VIS_HISTORY];
    ma_mutex_unlock(&lock);
}
