#include "codec.h"
#include "cd.h"
#include "platform.h"
#include "util.h"

#include <stdio.h>
#include <string.h>

int codec_open(const char *path, Codec *codec)
{
    unsigned char head[64];
    FILE *f;
    size_t got;

    if (path_is_cd(path))
        return codec_open_cd(path, codec);
    f = plat_fopen(path, "rb");
    if (!f)
        return 0;
    memset(head, 0, sizeof head);
    got = fread(head, 1, sizeof head, f);
    fclose(f);
    if (got < 16)
        return 0;

    /* Ogg: the first packet names the codec. */
    if (memcmp(head, "OggS", 4) == 0) {
        if (memcmp(head + 28, "OpusHead", 8) == 0)
            return codec_open_opus(path, codec);
        if (memcmp(head + 29, "vorbis", 6) == 0)
            return codec_open_vorbis(path, codec);
        return 0;
    }
    if (memcmp(head + 4, "ftyp", 4) == 0)
        return codec_open_aac(path, codec) || codec_open_alac(path, codec);
    if (path_has_extension(path, ".aac"))
        return codec_open_aac(path, codec);
    if (path_has_extension(path, ".mod") || path_has_extension(path, ".xm") ||
        path_has_extension(path, ".s3m") || path_has_extension(path, ".it"))
        return codec_open_module(path, codec);
    return 0;
}

const char *codec_format_name(const char *path)
{
    unsigned char head[64];
    FILE *f;
    size_t got;

    if (path_is_cd(path))
        return "Audio CD";
    if (path_is_url(path))
        return "Internet stream";
    f = plat_fopen(path, "rb");
    if (!f)
        return "Unknown";
    memset(head, 0, sizeof head);
    got = fread(head, 1, sizeof head, f);
    fclose(f);
    if (got < 16)
        return "Unknown";
    if (memcmp(head, "OggS", 4) == 0) {
        if (memcmp(head + 28, "OpusHead", 8) == 0)
            return "Ogg Opus";
        if (memcmp(head + 29, "vorbis", 6) == 0)
            return "Ogg Vorbis";
        if (memcmp(head + 29, "FLAC", 4) == 0)
            return "Ogg FLAC";
        return "Ogg";
    }
    if (memcmp(head, "fLaC", 4) == 0)
        return "FLAC";
    if (memcmp(head, "RIFF", 4) == 0 && memcmp(head + 8, "WAVE", 4) == 0)
        return "WAV";
    if (memcmp(head, "FORM", 4) == 0 && (memcmp(head + 8, "AIFF", 4) == 0 || memcmp(head + 8, "AIFC", 4) == 0))
        return "AIFF";
    if (memcmp(head + 4, "ftyp", 4) == 0)
        return codec_is_alac(path) ? "MPEG-4 audio (Apple Lossless)" : "MPEG-4 audio (AAC)";
    if (path_has_extension(path, ".aac"))
        return "AAC";
    if (path_has_extension(path, ".mod"))
        return "Module (MOD)";
    if (path_has_extension(path, ".xm"))
        return "Module (XM)";
    if (path_has_extension(path, ".s3m"))
        return "Module (S3M)";
    if (path_has_extension(path, ".it"))
        return "Module (IT)";
    /* MPEG audio: straight away a frame header (11 bits set), or an ID3 tag. */
    if (head[0] == 0xFF && (head[1] & 0xE0) == 0xE0) {
        /* The layer is in the header: 3 is MP3, 2 MP2, 1 MP1. */
        int layer = 4 - ((head[1] >> 1) & 3);

        return layer == 2 ? "MP2" : layer == 1 ? "MP1" : "MP3";
    }
    if (memcmp(head, "ID3", 3) == 0)
        return path_has_extension(path, ".mp2") || path_has_extension(path, ".mpa") ? "MP2" : "MP3";
    return "Unknown";
}

void codec_format_title(char *out, size_t size, const char *artist, const char *title)
{
    if (artist && *artist && title && *title)
        snprintf(out, size, "%s - %s", artist, title);
    else
        snprintf(out, size, "%s", title && *title ? title : artist ? artist : "");
}
