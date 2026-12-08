/* Built-in equaliser presets. */
#ifndef PRESETS_H
#define PRESETS_H

#define PRESET_BANDS 10

typedef struct {
    const char *name;
    signed char gain[PRESET_BANDS];     /* tenths of a dB, 60 Hz .. 16 kHz */
} Preset;

extern const Preset presets[];
extern const int preset_count;

/* Picks the preset that suits a genre tag ("Rock", "(17)", "Hard Rock;Metal",
 * ...). Returns its index, or -1 if nothing fits. */
int preset_for_genre(const char *genre);

/* Presets in Winamp's .eqf format, which is also that of a library of them
 * such as winamp.q1: the same thing with several presets in a row. */
#define EQF_NAME_MAX 64
typedef struct {
    char name[EQF_NAME_MAX];            /* UTF-8 */
    float preamp, gain[PRESET_BANDS];   /* dB, -12 .. 12 */
} EqfPreset;

/* Reads up to `max` presets. Returns how many, or -1 if the file cannot be
 * read or is not in that format. */
int eqf_load(const char *path, EqfPreset *out, int max);
/* Writes `count` presets (none makes an empty library). Returns 0 if the
 * file cannot be written. */
int eqf_save(const char *path, const EqfPreset *list, int count);

#endif
