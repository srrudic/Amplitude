/* Stand-ins for the platform functions that portable modules call, so unit
 * tests need neither a display nor the real platform layer. */
#include "platform.h"

#include <stdio.h>
#include <time.h>

FILE *plat_fopen(const char *path, const char *mode)
{
    return fopen(path, mode);
}

int plat_replace_file(const char *from, const char *to)
{
    return rename(from, to) == 0;
}

int plat_remove_file(const char *path)
{
    return remove(path) == 0;
}

int plat_fseek(FILE *f, int64_t offset, int whence)
{
    return fseeko(f, (off_t)offset, whence);
}

int64_t plat_ftell(FILE *f)
{
    return (int64_t)ftello(f);
}

uint32_t plat_ticks_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}
