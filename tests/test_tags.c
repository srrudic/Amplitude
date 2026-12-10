/* Tag reading: every supported container, text encodings, and robustness
 * against damaged files. All inputs are assembled here, byte by byte. */
#include "tags.h"
#include "test.h"

static char artist[256], title[256], genre[64];

static ReplayGain rg;
static TagInfo info;

/* Reads a file's tags every way there is; `info` must agree with the
 * others on what they share. */
static int read_tags(const char *path)
{
    int found = tags_read(path, artist, sizeof artist, title, sizeof title);

    tags_read_genre(path, genre, sizeof genre);
    tags_read_replaygain(path, &rg);
    tags_read_info(path, &info);
    CHECK_STR(info.title, title);
    CHECK_STR(info.artist, artist);
    CHECK_STR(info.genre, genre);
    return found;
}

#define CHECK_NEAR(a, b) CHECK((a) > (b) - 0.001f && (a) < (b) + 0.001f)

/* --- ID3 --------------------------------------------------------------------- */

static void syncsafe(Bytes *b, unsigned long n)
{
    bytes_u8(b, n >> 21 & 127);
    bytes_u8(b, n >> 14 & 127);
    bytes_u8(b, n >> 7 & 127);
    bytes_u8(b, n & 127);
}

/* One ID3v2 frame; `version` selects the header layout. */
static void id3_frame(Bytes *b, int version, const char *id, const void *body, size_t size)
{
    bytes_str(b, id);
    if (version == 2) {
        bytes_u8(b, (unsigned)(size >> 16));
        bytes_u8(b, (unsigned)(size >> 8));
        bytes_u8(b, (unsigned)size);
    } else {
        if (version == 4)
            syncsafe(b, size);
        else
            bytes_be32(b, size);
        bytes_le16(b, 0);
    }
    bytes_add(b, body, size);
}

/* Wraps frames in an ID3v2 header, follows them with a little fake audio
 * and optionally an ID3v1 tag, and saves the result. */
static void id3_save(const char *path, int version, Bytes *frames, const unsigned char *v1)
{
    static const unsigned char audio[] = { 0xFF, 0xFB, 0x90, 0x00, 0, 0, 0, 0, 0, 0, 0, 0 };
    Bytes b = { NULL, 0, 0 };

    if (version) {
        bytes_str(&b, "ID3");
        bytes_u8(&b, (unsigned)version);
        bytes_le16(&b, 0);
        syncsafe(&b, frames->size);
        bytes_add(&b, frames->data, frames->size);
    }
    bytes_add(&b, audio, sizeof audio);
    if (v1)
        bytes_add(&b, v1, 128);
    free(frames->data);
    memset(frames, 0, sizeof *frames);
    bytes_save(&b, path);
}

static void test_id3(void)
{
    /* "Čaj – “Žaba”" as UTF-16 little endian with a byte order mark */
    static const unsigned char utf16_title[] = {
        1, 0xFF, 0xFE, 0x0C, 0x01, 'a', 0, 'j', 0, ' ', 0, 0x13, 0x20, ' ', 0,
        0x1C, 0x20, 0x7D, 0x01, 'a', 0, 'b', 0, 'a', 0, 0x1D, 0x20 };
    static const unsigned char utf16be_artist[] = { 2, 0x04, 0x1A, 0x04, 0x38, 0x04, 0x3D, 0x04, 0x3E };  /* Кино */
    unsigned char picture[3000], v1[128];
    Bytes frames = { NULL, 0, 0 };
    const char *path;

    /* v2.3: a large picture frame before the text frames must be skipped. */
    memset(picture, 0x55, sizeof picture);
    id3_frame(&frames, 3, "APIC", picture, sizeof picture);
    id3_frame(&frames, 3, "TIT2", utf16_title, sizeof utf16_title);
    id3_frame(&frames, 3, "TPE1", "\0Bj\xF6rk", 6);                 /* Latin-1 */
    id3_frame(&frames, 3, "TCON", "\0Techno", 7);
    id3_frame(&frames, 3, "TALB", "\0Homogenic", 10);
    id3_frame(&frames, 3, "TYER", "\0" "1997", 5);
    id3_frame(&frames, 3, "TRCK", "\0" "3/10", 5);
    /* Comments: one a program left (with a description), then the user's
     * (none), in UTF-16 with byte order marks on both parts. */
    id3_frame(&frames, 3, "COMM", "\0engiTunNORM\0 0000 1234", 24);
    {
        static const unsigned char comment[] = { 1, 'e', 'n', 'g', 0xFF, 0xFE, 0, 0, 0xFF, 0xFE, 'H', 0, 'i', 0, '!', 0 };

        id3_frame(&frames, 3, "COMM", comment, sizeof comment);
    }
    path = test_path("v23.mp3");
    id3_save(path, 3, &frames, NULL);
    CHECK(read_tags(path));
    CHECK_STR(title, "Čaj – “Žaba”");
    CHECK_STR(artist, "Björk");
    CHECK_STR(genre, "Techno");
    CHECK_STR(info.album, "Homogenic");
    CHECK_STR(info.year, "1997");
    CHECK_STR(info.track, "3/10");
    CHECK_STR(info.comment, "Hi!");

    /* v2.4: syncsafe frame sizes, UTF-8 and UTF-16BE, trailing NUL. */
    id3_frame(&frames, 4, "TPE1", utf16be_artist, sizeof utf16be_artist);
    id3_frame(&frames, 4, "TIT2", "\3Se\xC3\xB1orita\0", 12);
    id3_frame(&frames, 4, "TDRC", "\3" "2019-06-21", 11);
    id3_frame(&frames, 4, "COMM", "\3eng\0Una nota", 13);
    path = test_path("v24.mp3");
    id3_save(path, 4, &frames, NULL);
    CHECK(read_tags(path));
    CHECK_STR(artist, "Кино");
    CHECK_STR(title, "Señorita");
    CHECK_STR(genre, "");
    CHECK_STR(info.year, "2019-06-21");
    CHECK_STR(info.comment, "Una nota");
    CHECK_STR(info.album, "");
    CHECK_STR(info.track, "");

    /* v2.2: three-letter frame ids and three-byte sizes. */
    id3_frame(&frames, 2, "TT2", "\0  Old Style  ", 14);
    id3_frame(&frames, 2, "TP1", "\0Someone", 8);
    id3_frame(&frames, 2, "TCO", "\0(17)", 5);
    id3_frame(&frames, 2, "TAL", "\0Older", 6);
    id3_frame(&frames, 2, "TYE", "\0" "1999", 5);
    id3_frame(&frames, 2, "TRK", "\0" "7", 2);
    id3_frame(&frames, 2, "COM", "\0eng\0Two-two", 12);
    path = test_path("v22.mp3");
    id3_save(path, 2, &frames, NULL);
    CHECK(read_tags(path));
    CHECK_STR(title, "Old Style");        /* blanks trimmed */
    CHECK_STR(artist, "Someone");
    CHECK_STR(genre, "(17)");
    CHECK_STR(info.album, "Older");
    CHECK_STR(info.year, "1999");
    CHECK_STR(info.track, "7");
    CHECK_STR(info.comment, "Two-two");

    /* v1 only, with a numbered genre. */
    memset(v1, 0, sizeof v1);
    memcpy(v1, "TAG", 3);
    memcpy(v1 + 3, "Thirty Char Title", 17);
    memcpy(v1 + 33, "V1 Artist                     ", 30);
    memcpy(v1 + 63, "V1 Album", 8);
    memcpy(v1 + 93, "1985", 4);
    memcpy(v1 + 97, "A comment of 28 characters.!", 28);
    v1[126] = 12;           /* ID3v1.1: a track number after a zero byte */
    v1[127] = 32;
    path = test_path("v1.mp3");
    id3_save(path, 0, &frames, v1);
    CHECK(read_tags(path));
    CHECK_STR(title, "Thirty Char Title");
    CHECK_STR(artist, "V1 Artist");
    CHECK_STR(genre, "(32)");
    CHECK_STR(info.album, "V1 Album");
    CHECK_STR(info.year, "1985");
    CHECK_STR(info.comment, "A comment of 28 characters.!");
    CHECK_STR(info.track, "12");

    /* v2 wins over v1, but v1 still supplies a genre v2 lacks. */
    id3_frame(&frames, 3, "TIT2", "\0From v2", 8);
    path = test_path("both.mp3");
    id3_save(path, 3, &frames, v1);
    CHECK(read_tags(path));
    CHECK_STR(title, "From v2");
    CHECK_STR(artist, "");
    CHECK_STR(genre, "(32)");
    CHECK_STR(info.album, "V1 Album");

    path = test_path("none.mp3");
    id3_save(path, 0, &frames, NULL);
    CHECK(!read_tags(path));
    CHECK(!tags_read_info(path, &info));
    CHECK(!read_tags(test_path("does-not-exist.mp3")));
    CHECK(!tags_read_info(test_path("does-not-exist.mp3"), &info));
    CHECK_STR(title, "");
}

/* Unsynchronisation: a 0x00 put in after every 0xFF. */
static void unsync_add(Bytes *out, const unsigned char *data, size_t size)
{
    size_t i;

    for (i = 0; i < size; i++) {
        bytes_u8(out, data[i]);
        if (data[i] == 0xFF)
            bytes_u8(out, 0);
    }
}

/* Tags written unsynchronised: in ID3v2.3 the whole tag after its header
 * (the frame sizes count the bytes as they were before), in ID3v2.4 each
 * frame by itself, with its length before that in front. A UTF-16 byte
 * order mark (FF FE) is what most often needs it. */
static void test_id3_unsync(void)
{
    static const unsigned char audio[] = { 0xFF, 0xFB, 0x90, 0x00, 0, 0, 0, 0, 0, 0, 0, 0 };
    static const unsigned char title16[] = { 1, 0xFF, 0xFE, 0x0C, 0x01, 'a', 0, 'j', 0 };      /* Čaj */
    static const unsigned char artist16[] = { 1, 0xFF, 0xFE, 'Y', 0, 0xFF, 0x00, 'u', 0 };     /* Yÿu */
    Bytes frames = { NULL, 0, 0 }, b = { NULL, 0, 0 }, body = { NULL, 0, 0 };
    unsigned char picture[300];
    const char *path = test_path("unsync23.mp3");

    memset(picture, 0xFF, sizeof picture);      /* doubles in size: the frames after it must still be found */
    id3_frame(&frames, 3, "APIC", picture, sizeof picture);
    id3_frame(&frames, 3, "TIT2", title16, sizeof title16);
    id3_frame(&frames, 3, "TPE1", artist16, sizeof artist16);
    bytes_str(&b, "ID3");
    bytes_u8(&b, 3);
    bytes_u8(&b, 0);
    bytes_u8(&b, 0x80);
    unsync_add(&body, frames.data, frames.size);
    syncsafe(&b, body.size);
    bytes_add(&b, body.data, body.size);
    bytes_add(&b, audio, sizeof audio);
    bytes_save(&b, path);
    CHECK(read_tags(path));
    CHECK_STR(title, "\xC4\x8C" "aj");
    CHECK_STR(artist, "Y\xC3\xBFu");
    CHECK(tags_audio_bytes(path) == (int64_t)sizeof audio);
    free(frames.data);
    free(body.data);
    memset(&frames, 0, sizeof frames);
    memset(&b, 0, sizeof b);
    memset(&body, 0, sizeof body);

    /* v2.4: the title's frame unsynchronised with its length in front
     * (flags 0x03); the artist's plain. */
    path = test_path("unsync24.mp3");
    syncsafe(&body, sizeof title16);
    unsync_add(&body, title16, sizeof title16);
    bytes_str(&frames, "TIT2");
    syncsafe(&frames, body.size);
    bytes_u8(&frames, 0);
    bytes_u8(&frames, 0x03);
    bytes_add(&frames, body.data, body.size);
    id3_frame(&frames, 4, "TPE1", "\3Kino", 5);
    free(body.data);
    id3_save(path, 4, &frames, NULL);
    CHECK(read_tags(path));
    CHECK_STR(title, "\xC4\x8C" "aj");
    CHECK_STR(artist, "Kino");

    /* A compressed frame cannot be read: passed over, not shown as noise. */
    path = test_path("compressed.mp3");
    bytes_str(&frames, "TIT2");
    bytes_be32(&frames, 9);
    bytes_u8(&frames, 0);
    bytes_u8(&frames, 0x80);
    bytes_add(&frames, "\0\0\0\x20x\x9C+I-", 9);
    id3_frame(&frames, 3, "TPE1", "\0Kino", 5);
    id3_save(path, 3, &frames, NULL);
    read_tags(path);
    CHECK_STR(title, "");
    CHECK_STR(artist, "Kino");
}

/* --- Vorbis comments: FLAC, Ogg Vorbis, Opus ---------------------------------- */

static void vorbis_comments(Bytes *b, const char *const *entries, int count, size_t padding)
{
    int i;

    bytes_le32(b, 6);
    bytes_str(b, "vendor");
    bytes_le32(b, (unsigned long)count + (padding ? 1 : 0));
    for (i = 0; i < count; i++) {
        bytes_le32(b, strlen(entries[i]));
        bytes_str(b, entries[i]);
    }
    if (padding) {              /* stands in for embedded cover art */
        bytes_le32(b, padding);
        bytes_add(b, NULL, padding);
    }
}

/* Splits a packet into Ogg pages of at most 255 segments. */
static void ogg_packet(Bytes *out, const Bytes *packet, int first)
{
    size_t pos = 0;
    int done = 0;

    while (!done) {
        unsigned char lacing[255];
        int segments = 0, i;
        size_t page_bytes = 0;

        while (segments < 255 && !done) {
            size_t left = packet->size - pos - page_bytes;

            lacing[segments] = (unsigned char)(left >= 255 ? 255 : left);
            page_bytes += lacing[segments];
            done = lacing[segments++] < 255;
        }
        bytes_str(out, "OggS");
        bytes_u8(out, 0);
        bytes_u8(out, first ? 2 : 0);
        bytes_add(out, NULL, 20);
        bytes_u8(out, (unsigned)segments);
        for (i = 0; i < segments; i++)
            bytes_u8(out, lacing[i]);
        bytes_add(out, packet->data + pos, page_bytes);
        pos += page_bytes;
        first = 0;
    }
}

static void test_vorbis_comments(void)
{
    static const char *const entries[] = {
        "ALBUM=Takk", "artist=Sigur R\xC3\xB3s", "TITLE=Hopp\xC3\xADpolla", "TITLE=second is ignored", "Genre=Post-Rock",
        "TRACKTOTAL=11", "tracknumber=2", "DATE=2005", "COMMENT=Recorded at Sundlaugin" };
    const int count = (int)(sizeof entries / sizeof entries[0]);
    Bytes b = { NULL, 0, 0 }, packet = { NULL, 0, 0 }, head = { NULL, 0, 0 };
    const char *path;

    /* FLAC: stream info block, then the comment block marked as last. */
    vorbis_comments(&packet, entries, count, 0);
    bytes_str(&b, "fLaC");
    bytes_be32(&b, 34);
    bytes_add(&b, NULL, 34);
    bytes_be32(&b, 0x84000000ul | packet.size);
    bytes_add(&b, packet.data, packet.size);
    path = test_path("a.flac");
    bytes_save(&b, path);
    CHECK(read_tags(path));
    CHECK_STR(artist, "Sigur Rós");
    CHECK_STR(title, "Hoppípolla");
    CHECK_STR(genre, "Post-Rock");
    CHECK_STR(info.album, "Takk");
    CHECK_STR(info.track, "2/11");        /* the count came first */
    CHECK_STR(info.year, "2005");
    CHECK_STR(info.comment, "Recorded at Sundlaugin");
    free(packet.data);
    memset(&packet, 0, sizeof packet);

    /* Ogg Vorbis: a comment packet large enough to span several pages. */
    bytes_str(&head, "\x01vorbis");
    bytes_add(&head, NULL, 23);
    ogg_packet(&b, &head, 1);
    bytes_str(&packet, "\x03vorbis");
    vorbis_comments(&packet, entries, count, 150000);
    ogg_packet(&b, &packet, 0);
    path = test_path("a.ogg");
    bytes_save(&b, path);
    CHECK(read_tags(path));
    CHECK_STR(artist, "Sigur Rós");
    CHECK_STR(title, "Hoppípolla");
    free(packet.data);
    free(head.data);
    memset(&packet, 0, sizeof packet);
    memset(&head, 0, sizeof head);

    /* Opus: same comments under a different packet signature. */
    bytes_str(&head, "OpusHead");
    bytes_add(&head, NULL, 11);
    ogg_packet(&b, &head, 1);
    bytes_str(&packet, "OpusTags");
    vorbis_comments(&packet, entries, count, 0);
    ogg_packet(&b, &packet, 0);
    path = test_path("a.opus");
    bytes_save(&b, path);
    CHECK(read_tags(path));
    CHECK_STR(title, "Hoppípolla");
    CHECK_STR(genre, "Post-Rock");
    CHECK_STR(info.album, "Takk");
    free(packet.data);
    free(head.data);
}

/* --- MP4 --------------------------------------------------------------------- */

static void atom(Bytes *out, const char *type, const Bytes *body)
{
    bytes_be32(out, body->size + 8);
    bytes_add(out, type, 4);
    bytes_add(out, body->data, body->size);
}

static void mp4_item(Bytes *ilst, const char *type, const char *text)
{
    Bytes data = { NULL, 0, 0 }, item = { NULL, 0, 0 };

    bytes_be32(&data, 1);       /* UTF-8 */
    bytes_be32(&data, 0);
    bytes_str(&data, text);
    atom(&item, "data", &data);
    atom(ilst, type, &item);
    free(data.data);
    free(item.data);
}

static void test_mp4(void)
{
    Bytes ilst = { NULL, 0, 0 }, meta = { NULL, 0, 0 }, udta = { NULL, 0, 0 }, moov = { NULL, 0, 0 };
    Bytes file = { NULL, 0, 0 }, body = { NULL, 0, 0 };
    const char *path = test_path("a.m4a");

    mp4_item(&ilst, "\xA9" "alb", "Album");
    mp4_item(&ilst, "\xA9nam", "D\xC3\xA9j\xC3\xA0 Vu");
    mp4_item(&ilst, "\xA9" "ART", "Beyonc\xC3\xA9");
    mp4_item(&ilst, "\xA9gen", "Pop");
    mp4_item(&ilst, "\xA9" "day", "2003-06-24T07:00:00Z");
    mp4_item(&ilst, "\xA9" "cmt", "Bonus");
    {
        /* The track number: binary, 3 of 15. */
        static const unsigned char number[] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 15, 0, 0 };
        Bytes data = { NULL, 0, 0 }, item = { NULL, 0, 0 };

        bytes_add(&data, number, sizeof number);
        atom(&item, "data", &data);
        atom(&ilst, "trkn", &item);
        free(data.data);
        free(item.data);
    }
    bytes_be32(&meta, 0);                       /* version and flags */
    bytes_add(&body, NULL, 25);
    atom(&meta, "hdlr", &body);
    atom(&meta, "ilst", &ilst);
    atom(&udta, "meta", &meta);
    body.size = 0;
    bytes_add(&body, NULL, 100);
    atom(&moov, "mvhd", &body);
    atom(&moov, "udta", &udta);

    body.size = 0;
    bytes_str(&body, "M4A ");
    bytes_be32(&body, 0);
    atom(&file, "ftyp", &body);
    body.size = 0;
    bytes_add(&body, NULL, 3000);               /* audio comes before the metadata */
    atom(&file, "mdat", &body);
    atom(&file, "moov", &moov);
    bytes_save(&file, path);
    free(ilst.data);
    free(meta.data);
    free(udta.data);
    free(moov.data);
    free(body.data);

    CHECK(read_tags(path));
    CHECK_STR(title, "Déjà Vu");
    CHECK_STR(artist, "Beyoncé");
    CHECK_STR(genre, "Pop");
    CHECK_STR(info.album, "Album");
    CHECK_STR(info.year, "2003-06-24T07:00:00Z");
    CHECK_STR(info.comment, "Bonus");
    CHECK_STR(info.track, "3/15");
}

/* A file over 4 GB: its audio box has a 64-bit size, and the tags come
 * after it, past where a 32-bit offset can reach. (Sparse: the audio takes
 * no room on the disk.) */
static void test_mp4_over_4gb(void)
{
    const uint64_t audio = 5ull << 30;          /* 5 GB */
    Bytes ilst = { NULL, 0, 0 }, meta = { NULL, 0, 0 }, udta = { NULL, 0, 0 }, moov = { NULL, 0, 0 };
    Bytes head = { NULL, 0, 0 }, body = { NULL, 0, 0 }, tail = { NULL, 0, 0 };
    const char *path = test_path("big.m4a");
    FILE *f;

    mp4_item(&ilst, "\xA9nam", "Far Away");
    bytes_be32(&meta, 0);
    atom(&meta, "ilst", &ilst);
    atom(&udta, "meta", &meta);
    atom(&moov, "udta", &udta);
    atom(&tail, "moov", &moov);

    bytes_str(&body, "M4A ");
    bytes_be32(&body, 0);
    atom(&head, "ftyp", &body);
    bytes_be32(&head, 1);                       /* the size is in the next 8 bytes */
    bytes_str(&head, "mdat");
    bytes_be32(&head, (unsigned long)((audio + 16) >> 32));
    bytes_be32(&head, (unsigned long)((audio + 16) & 0xFFFFFFFF));

    f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f) {
        fwrite(head.data, 1, head.size, f);
        CHECK(fseeko(f, (off_t)(head.size + audio), SEEK_SET) == 0);
        fwrite(tail.data, 1, tail.size, f);
        fclose(f);
        CHECK(read_tags(path));
        CHECK_STR(title, "Far Away");
        CHECK(tags_audio_bytes(path) == (int64_t)audio);
    }
    remove(path);
    free(ilst.data);
    free(meta.data);
    free(udta.data);
    free(moov.data);
    free(head.data);
    free(body.data);
    free(tail.data);
}

/* --- ReplayGain --------------------------------------------------------------- */

static void mp4_freeform(Bytes *ilst, const char *name, const char *text)
{
    Bytes body = { NULL, 0, 0 }, item = { NULL, 0, 0 }, data = { NULL, 0, 0 };

    bytes_be32(&body, 0);
    bytes_str(&body, "com.apple.iTunes");
    atom(&item, "mean", &body);
    body.size = 0;
    bytes_be32(&body, 0);
    bytes_str(&body, name);
    atom(&item, "name", &body);
    bytes_be32(&data, 1);
    bytes_be32(&data, 0);
    bytes_str(&data, text);
    atom(&item, "data", &data);
    atom(ilst, "----", &item);
    free(body.data);
    free(item.data);
    free(data.data);
}

static void ape_item(Bytes *b, const char *key, const char *value)
{
    bytes_le32(b, strlen(value));
    bytes_le32(b, 0);
    bytes_str(b, key);
    bytes_u8(b, 0);
    bytes_str(b, value);
}

static void test_replaygain(void)
{
    /* TXXX in UTF-16 with byte order marks, as foobar2000 writes it:
     * "replaygain_track_gain" = "-7.25 dB" */
    static const char *const keys[] = { "replaygain_track_gain", "-7.25 dB" };
    Bytes frames = { NULL, 0, 0 }, body = { NULL, 0, 0 }, b = { NULL, 0, 0 };
    Bytes ilst = { NULL, 0, 0 }, meta = { NULL, 0, 0 }, udta = { NULL, 0, 0 }, moov = { NULL, 0, 0 };
    const char *path;
    unsigned char picture[2000];
    size_t i, k;

    bytes_u8(&body, 1);
    for (k = 0; k < 2; k++) {
        bytes_u8(&body, 0xFF);
        bytes_u8(&body, 0xFE);
        for (i = 0; keys[k][i]; i++)
            bytes_le16(&body, (unsigned char)keys[k][i]);
        bytes_le16(&body, 0);
    }
    id3_frame(&frames, 4, "TXXX", body.data, body.size);
    body.size = 0;
    bytes_u8(&body, 0);                 /* Latin-1 */
    bytes_str(&body, "REPLAYGAIN_TRACK_PEAK");
    bytes_u8(&body, 0);
    bytes_str(&body, "0.5");
    id3_frame(&frames, 4, "TXXX", body.data, body.size);
    body.size = 0;
    bytes_u8(&body, 3);                 /* UTF-8; an unrelated one */
    bytes_str(&body, "MusicBrainz Album Id");
    bytes_u8(&body, 0);
    bytes_str(&body, "1.5");
    id3_frame(&frames, 4, "TXXX", body.data, body.size);
    path = test_path("rg.mp3");
    id3_save(path, 4, &frames, NULL);
    CHECK(tags_read_replaygain(path, &rg));
    CHECK(rg.has_track && !rg.has_album);
    CHECK_NEAR(rg.track_gain, -7.25f);
    CHECK_NEAR(rg.track_peak, 0.5f);
    CHECK_NEAR(rg.album_gain, 0);

    /* Vorbis comments in FLAC, any case */
    {
        static const char *const entries[] = {
            "TITLE=x", "REPLAYGAIN_ALBUM_GAIN=+3.10 dB", "replaygain_album_peak=0.988525",
            "REPLAYGAIN_TRACK_GAIN=-1 dB", "REPLAYGAIN_TRACK_PEAK=junk" };

        body.size = 0;
        vorbis_comments(&body, entries, 5, 0);
        bytes_str(&b, "fLaC");
        bytes_be32(&b, 0x84000000ul | body.size);
        bytes_add(&b, body.data, body.size);
        path = test_path("rg.flac");
        bytes_save(&b, path);
        CHECK(tags_read_replaygain(path, &rg));
        CHECK(rg.has_track && rg.has_album);
        CHECK_NEAR(rg.album_gain, 3.1f);
        CHECK_NEAR(rg.album_peak, 0.988525f);
        CHECK_NEAR(rg.track_gain, -1);
        CHECK_NEAR(rg.track_peak, 0);       /* not a number: as if missing */
    }

    /* Opus: R128 gains in 1/256 dB towards -23 LUFS */
    {
        static const char *const entries[] = { "R128_TRACK_GAIN=-2560", "R128_ALBUM_GAIN=512" };
        Bytes head = { NULL, 0, 0 };

        bytes_str(&head, "OpusHead");
        bytes_add(&head, NULL, 11);
        ogg_packet(&b, &head, 1);
        body.size = 0;
        bytes_str(&body, "OpusTags");
        vorbis_comments(&body, entries, 2, 0);
        ogg_packet(&b, &body, 0);
        path = test_path("rg.opus");
        bytes_save(&b, path);
        CHECK(tags_read_replaygain(path, &rg));
        CHECK_NEAR(rg.track_gain, -5);
        CHECK_NEAR(rg.album_gain, 7);
        free(head.data);
    }

    /* MP4 free-form items */
    mp4_freeform(&ilst, "replaygain_track_gain", "-4.50 dB");
    mp4_freeform(&ilst, "iTunNORM", "00000123");
    mp4_freeform(&ilst, "replaygain_album_gain", "-5.00 dB");
    bytes_be32(&meta, 0);
    atom(&meta, "ilst", &ilst);
    atom(&udta, "meta", &meta);
    atom(&moov, "udta", &udta);
    body.size = 0;
    bytes_str(&body, "M4A ");
    bytes_be32(&body, 0);
    atom(&b, "ftyp", &body);
    atom(&b, "moov", &moov);
    path = test_path("rg.m4a");
    bytes_save(&b, path);
    CHECK(tags_read_replaygain(path, &rg));
    CHECK_NEAR(rg.track_gain, -4.5f);
    CHECK_NEAR(rg.album_gain, -5);

    /* APEv2 before an ID3v1 tag, as mp3gain writes it; a picture first */
    {
        static const unsigned char audio[] = { 0xFF, 0xFB, 0x90, 0x00, 0, 0, 0, 0 };
        Bytes items = { NULL, 0, 0 };
        unsigned char v1[128];

        memset(picture, 0xAA, sizeof picture);
        bytes_le32(&items, sizeof picture);
        bytes_le32(&items, 2);
        bytes_str(&items, "Cover Art (Front)");
        bytes_u8(&items, 0);
        bytes_add(&items, picture, sizeof picture);
        ape_item(&items, "MP3GAIN_MINMAX", "080,210");
        ape_item(&items, "REPLAYGAIN_TRACK_GAIN", "-8.920000 dB");
        ape_item(&items, "REPLAYGAIN_TRACK_PEAK", "1.044129");
        bytes_add(&b, audio, sizeof audio);
        bytes_add(&b, items.data, items.size);
        bytes_str(&b, "APETAGEX");
        bytes_le32(&b, 2000);
        bytes_le32(&b, items.size + 32);
        bytes_le32(&b, 4);
        bytes_le32(&b, 0);
        bytes_add(&b, NULL, 8);
        memset(v1, 0, sizeof v1);
        memcpy(v1, "TAG", 3);
        v1[127] = 255;
        bytes_add(&b, v1, sizeof v1);
        path = test_path("rg-ape.mp3");
        bytes_save(&b, path);
        CHECK(tags_read_replaygain(path, &rg));
        CHECK_NEAR(rg.track_gain, -8.92f);
        CHECK_NEAR(rg.track_peak, 1.044129f);
        free(items.data);
    }

    /* None */
    CHECK(!tags_read_replaygain(test_path("v1.mp3"), &rg));
    CHECK(!rg.has_track && !rg.has_album);

    free(body.data);
    free(ilst.data);
    free(meta.data);
    free(udta.data);
    free(moov.data);
}

static void test_replaygain_factor(void)
{
    ReplayGain g;

    memset(&g, 0, sizeof g);
    CHECK(replaygain_factor(&g, REPLAYGAIN_TRACK) == 1);       /* no tags */
    g.has_track = 1;
    g.track_gain = -6.0206f;
    CHECK(replaygain_factor(&g, REPLAYGAIN_OFF) == 1);
    CHECK_NEAR(replaygain_factor(&g, REPLAYGAIN_TRACK), 0.5f);
    CHECK_NEAR(replaygain_factor(&g, REPLAYGAIN_ALBUM), 0.5f);  /* falls back to track */
    g.has_album = 1;
    g.album_gain = -12.0412f;
    CHECK_NEAR(replaygain_factor(&g, REPLAYGAIN_ALBUM), 0.25f);
    g.has_track = 0;
    CHECK_NEAR(replaygain_factor(&g, REPLAYGAIN_TRACK), 0.25f); /* and the other way */
    /* A boost: only as far as the peak allows, a missing peak being full scale */
    g.has_track = 1;
    g.track_gain = 6.0206f;
    CHECK_NEAR(replaygain_factor(&g, REPLAYGAIN_TRACK), 1);
    g.track_peak = 0.8f;
    CHECK_NEAR(replaygain_factor(&g, REPLAYGAIN_TRACK), 1.25f);
    g.track_peak = 0.25f;
    CHECK_NEAR(replaygain_factor(&g, REPLAYGAIN_TRACK), 2);
}

static void test_module_and_text(void)
{
    const char *path = test_path("song.mod");
    char out[16];

    test_write_mod(path, "Test Module");
    CHECK(read_tags(path));
    CHECK_STR(title, "Test Module");
    CHECK_STR(artist, "");

    /* Invalid UTF-8 falls back to Latin-1; controls become blanks; output
     * never ends in the middle of a character. */
    text_to_utf8(out, sizeof out, (const unsigned char *)"a\xE9\x01z", 4, TEXT_UTF8);
    CHECK_STR(out, "a\xC3\xA9 z");
    text_to_utf8(out, 6, (const unsigned char *)"\xC4\x8C\xC4\x8C\xC4\x8C\xC4\x8C", 8, TEXT_UTF8);
    CHECK_STR(out, "\xC4\x8C\xC4\x8C");
    text_to_utf8(out, sizeof out, (const unsigned char *)"\x3D\xD8\x00\xDE" "A\0", 6, TEXT_UTF16);
    CHECK_STR(out, "\xEF\xBF\xBD" "A");     /* surrogate pair -> replacement character */
}

/* --- Damaged input ------------------------------------------------------------ */

/* Corrupts and truncates copies of the valid files many times over. The
 * only requirement is to survive; the sanitizers do the checking. */
static void test_fuzz(void)
{
    static const char *const sources[] = { "v23.mp3", "v24.mp3", "v22.mp3", "v1.mp3", "a.flac", "a.ogg", "a.opus", "a.m4a",
                                           "rg.mp3", "rg-ape.mp3", "rg.m4a", "rg.flac" };
    static const char *const names[] = { "fuzz.mp3", "fuzz.flac", "fuzz.ogg", "fuzz.m4a", "fuzz.it", "fuzz.xm" };
    unsigned long seed = 12345;
    int round;

    for (round = 0; round < 1500; round++) {
        const char *path = test_path(names[round % 6]);
        FILE *f = fopen(test_path(sources[round % 12]), "rb");
        unsigned char *data;
        long size;
        int i, edits;

        CHECK(f != NULL);
        if (!f)
            return;
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        fseek(f, 0, SEEK_SET);
        data = malloc((size_t)size);
        CHECK(fread(data, 1, (size_t)size, f) == (size_t)size);
        fclose(f);

#define NEXT() (seed = seed * 1103515245ul + 12345ul, (seed >> 16) & 0x7FFF)
        edits = 1 + (int)(NEXT() % 12);
        for (i = 0; i < edits; i++) {
            static const unsigned char nasty[] = { 0x00, 0x01, 0x7F, 0x80, 0xFF };
            long where = (long)(NEXT() % (unsigned long)(size < 400 ? size : 400));

            if (NEXT() % 2)
                where = size - 1 - where;   /* the end: ID3v1, APEv2 */

            data[where] = NEXT() % 2 ? nasty[NEXT() % 5] : (unsigned char)NEXT();
        }
        if (NEXT() % 5 < 2)
            size = 1 + (long)(NEXT() % (unsigned long)size);
#undef NEXT
        test_write(path, data, (size_t)size);
        free(data);
        read_tags(path);
    }
}

/* Reads a sample file whole. */
static size_t load(const char *media, const char *name, unsigned char *out, size_t max)
{
    char path[512];
    size_t size;
    FILE *f;

    snprintf(path, sizeof path, "%s/%s", media, name);
    f = fopen(path, "rb");
    size = f ? fread(out, 1, max, f) : 0;
    if (f)
        fclose(f);
    CHECK(size > 0 && size < max);
    return size;
}

/* The size of the audio, for the bitrate: what tags and pictures around it
 * add is left out. MP3 and FLAC are built here around the sample audio,
 * with a 100 kB picture; the expected sizes of the other samples come
 * from walking their structure by hand. */
static void test_audio_bytes(const char *media)
{
    static unsigned char data[20000], picture[100000];
    const char *path = test_path("pictured");
    Bytes b = { NULL, 0, 0 };
    size_t size;
    char name[512];

    /* MP3: ID3v2 with the picture (and 12 bytes of audio id3_save puts
     * after it), the audio, an APEv2 tag (footer only) and an ID3v1 tag.
     * sfx.mp3's own ID3v2 tag is 45 bytes. */
    size = load(media, "sfx.mp3", data, sizeof data);
    {
        Bytes frames = { NULL, 0, 0 };

        id3_frame(&frames, 3, "APIC", picture, sizeof picture);
        id3_save(path, 3, &frames, NULL);
    }
    {
        FILE *f = fopen(path, "ab");
        unsigned char ape[32] = "APETAGEX";
        static const unsigned char v1[128] = "TAG";

        ape[8] = 0xD0;          /* version 2000 */
        ape[9] = 0x07;
        ape[12] = 32 + 20;      /* the items and this footer */
        CHECK(f != NULL);
        if (f) {
            fwrite(data + 45, 1, size - 45, f);
            fwrite("0123456789abcdefghij", 1, 20, f);       /* the APE items */
            fwrite(ape, 1, 32, f);
            fwrite(v1, 1, 128, f);
            fclose(f);
        }
    }
    CHECK_INT(tags_audio_bytes(path), 12 + size - 45);

    /* FLAC: a PICTURE block put after STREAMINFO. */
    size = load(media, "sfx.flac", data, sizeof data);
    bytes_add(&b, data, 4 + 4 + 34);        /* "fLaC", STREAMINFO (not the last block) */
    bytes_u8(&b, 6);                         /* PICTURE */
    bytes_u8(&b, (unsigned)(sizeof picture >> 16));
    bytes_u8(&b, (unsigned)(sizeof picture >> 8 & 0xFF));
    bytes_u8(&b, (unsigned)(sizeof picture & 0xFF));
    bytes_add(&b, picture, sizeof picture);
    bytes_add(&b, data + 42, size - 42);
    bytes_save(&b, path);
    CHECK_INT(tags_audio_bytes(path), 4835);

    /* The samples as they are. */
    snprintf(name, sizeof name, "%s/sfx-opus.ogg", media);
    CHECK_INT(tags_audio_bytes(name), 3106);
    snprintf(name, sizeof name, "%s/sfx-vorbis.ogg", media);
    CHECK_INT(tags_audio_bytes(name), 509);
    snprintf(name, sizeof name, "%s/sfx-aac.mp4", media);
    CHECK_INT(tags_audio_bytes(name), 2008);
    snprintf(name, sizeof name, "%s/sfx.mp3", media);
    CHECK_INT(tags_audio_bytes(name), 3168);
    CHECK_INT(tags_audio_bytes(test_path("missing.mp3")), -1);
}

int main(int argc, char **argv)
{
    test_begin("tags");
    test_audio_bytes(argc > 1 ? argv[1] : "tests/media");
    test_id3();
    test_id3_unsync();
    test_vorbis_comments();
    test_mp4();
    test_mp4_over_4gb();
    test_replaygain();
    test_replaygain_factor();
    test_module_and_text();
    test_fuzz();
    return test_end();
}
