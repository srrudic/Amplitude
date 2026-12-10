/* Saving a file so that it is never left half written: the new contents go
 * to "<name>.tmp", which replaces the file only once all of it is written.
 * A full disk, a crash or a power cut while saving leaves the old file as it
 * was (at worst, on Windows 9x, the new one under the temporary name,
 * which save_recover() puts back). */
#ifndef SAVE_H
#define SAVE_H

#include "platform.h"

#include <stdio.h>

/* Opens the temporary file; `temp` receives its name. NULL on failure. */
static inline FILE *save_begin(const char *path, const char *mode, char *temp, size_t temp_size)
{
    int len = snprintf(temp, temp_size, "%s.tmp", path);

    return len > 0 && (size_t)len < temp_size ? plat_fopen(temp, mode) : NULL;
}

/* Closes the temporary file and, if everything was written (`ok`, and no
 * error on the stream), puts it in place of `path`; otherwise deletes it.
 * Returns 1 if the file was saved. */
static inline int save_end(FILE *f, int ok, const char *temp, const char *path)
{
    ok = ok && !ferror(f);
    ok = fclose(f) == 0 && ok;
    ok = ok && plat_replace_file(temp, path);
    if (!ok)
        plat_remove_file(temp);
    return ok;
}

/* On Windows 9x a crash between removing the old file and renaming the new
 * one leaves only "<name>.tmp", complete: at the next start it is put back
 * under its name. Nothing happens if the file itself is there. */
static inline void save_recover(const char *path)
{
    char temp[4200];
    FILE *f;
    int len = snprintf(temp, sizeof temp, "%s.tmp", path);

    if (len <= 0 || (size_t)len >= sizeof temp)
        return;
    if ((f = plat_fopen(path, "rb")) != NULL) {
        fclose(f);
        return;
    }
    if ((f = plat_fopen(temp, "rb")) == NULL)
        return;
    fclose(f);
    plat_replace_file(temp, path);
}

#endif
