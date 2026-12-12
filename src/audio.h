/* Playback engine: one output device, one decoder at a time. */
#ifndef AUDIO_H
#define AUDIO_H

#include <stddef.h>

enum { AUDIO_STOPPED, AUDIO_PLAYING, AUDIO_PAUSED };

#define AUDIO_VIS_SAMPLES 512
#define AUDIO_EQ_BANDS    10
#define AUDIO_EQ_MAX_DB   12.0f

#define AUDIO_DEVICE_NAME 256      /* bytes, with the NUL */

int    audio_init(void);                /* on the system's default output device */
/* The same on the output device of that name; the default if it is not there. */
int    audio_init_device(const char *name);
/* 0 if no output device could be opened when last tried: at the start, when
 * the one in use went away, or by Play, which tries again every time. Until
 * there is one nothing plays, and everything else works. */
int    audio_have_device(void);
/* Names of the output devices, as UTF-8. */
int    audio_list_devices(char names[][AUDIO_DEVICE_NAME], int max);
/* Moves playback to the device of that name, or the default for "" (or if
 * that one cannot be opened), keeping the track and position. Returns 0 if
 * no device could be opened at all. */
int    audio_set_device(const char *name);
/* For the tests: the device stops as an unplugged one would, unasked. */
void   audio_test_lose_device(void);
/* For the tests: the device goes away while paused, so starting it fails. */
void   audio_test_break_device(void);
/* For the tests: no device can be opened, or (with 0) again can. */
void   audio_test_no_devices(int none);
void   audio_shutdown(void);

/* Loads a file, replacing whatever was loaded. Does not start playback. */
int    audio_open(const char *path);
/* The same in the background, so that a file that takes long to open (a
 * long MP3 read through for its length, a CD spinning up, a damaged file)
 * leaves the player responsive. Returns at once: 0 only if it is clear
 * already that nothing comes of it. Meanwhile audio_opening() is 1, Play
 * plays silence, and the length is 0; then audio_take_opened() returns 1
 * once, or, if the file cannot be played after all, audio_take_failed().
 * Anything opened later (either way) overtakes it. */
int    audio_begin_open(const char *path);
int    audio_opening(void);
int    audio_take_opened(void);
void   audio_play(void);
void   audio_pause(void);       /* toggles between paused and playing */
void   audio_stop(void);
int    audio_state(void);
/* Returns 1 once after the current track has played to its end. */
int    audio_take_finished(void);

/* Web addresses (http and https) open like files, but connecting and
 * buffering happen in the background: audio_open() succeeds at once and
 * audio_update(), called every frame, completes the job when enough has
 * arrived. If that fails, audio_take_failed() returns 1 once, and
 * audio_error() says why until something else is opened. Streams have
 * no length and cannot be wound or queued for a gapless change. */
void   audio_update(void);
int    audio_take_failed(void);
const char *audio_error(void);          /* a few words, or "" (always for a file) */
int    audio_is_stream(void);
int    audio_buffering(void);       /* connecting, or run dry and refilling */
/* What a station says it is playing, when that has changed (UTF-8). */
int    audio_stream_title(char *out, size_t size);
const char *audio_stream_name(void);    /* the station's name, or "" */
/* kbit/s: as stated by the station; if it states none, as measured once
 * some seconds have been played; 0 until then. */
int    audio_stream_bitrate(void);

/* Gapless playback: prepares `path` to start the instant the current track
 * ends (NULL cancels). The file is opened in the background, which can take
 * a while: until it is ready, the current track ending is reported by
 * audio_take_finished() as usual. A later call replaces an earlier one
 * still being opened. Returns 1 if it is being queued, 0 if not, and -1 if
 * the previously queued track has started and audio_take_advanced() must be
 * called first. */
int    audio_queue_next(const char *path);
/* Returns 1 once after playback has moved on to the queued track. */
int    audio_take_advanced(void);

/* Looks into a file without playing it: the file's sample rate and channel
 * count and, if `length` is given, its length in seconds (0 if unknown),
 * which for some formats (MP3) means reading all of it. Independent of what
 * is playing. Returns 0 if the file cannot be decoded. */
int    audio_probe(const char *path, int *rate, int *channels, double *length);

void   audio_set_volume(float volume);  /* 0.0 .. 1.0 */
void   audio_set_balance(float balance);/* -1.0 (left) .. 1.0 (right) */
/* ReplayGain from the files' tags: REPLAYGAIN_OFF, _TRACK or _ALBUM (tags.h). */
void   audio_set_replaygain(int mode);
/* Ten-band equaliser; preamp and band gains in dB (+-AUDIO_EQ_MAX_DB). */
void   audio_set_eq(int enabled, float preamp_db, const float bands_db[AUDIO_EQ_BANDS]);
void   audio_seek(double seconds);
double audio_position(void);            /* seconds */
double audio_length(void);              /* seconds, 0 if unknown */
/* A file's average bitrate in kbit/s, from the size of its audio and its
 * length; 0 for a stream, a CD or when unknown. */
int    audio_file_kbps(void);
int    audio_sample_rate(void);         /* of the source file, Hz */
int    audio_channels(void);            /* of the source file */

/* Copies the most recently played mono samples (-1..1) for visualisation. */
void   audio_get_vis(float out[AUDIO_VIS_SAMPLES]);

#endif
