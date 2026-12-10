/* Settings, playlist and presets: the modules that are pure data. */
#include "config.h"
#include "playlist.h"
#include "presets.h"
#include "theme.h"
#include "test.h"

static void test_config_round_trip(void)
{
    Config saved, loaded;
    const char *path = test_path("amplitude.ini");
    int i;

    config_defaults(&saved);
    saved.volume = 37;
    saved.balance = -40;
    saved.shuffle = saved.eq_on = saved.eq_auto = 1;
    saved.scale = 175;
    saved.color = 0x0AB1C2;
    saved.track = 12;
    saved.vis_mode = 2;
    saved.time_remaining = 1;
    saved.pl_w = 325;
    saved.pl_h = 290;
    saved.has_layout = 1;
    saved.main_x = -5;
    saved.main_y = 300;
    saved.eq_visible = 1;
    saved.eq_y = 116;
    saved.pl_x = 275;
    for (i = 0; i < CONFIG_EQ_SLIDERS; i++)
        saved.eq[i] = i * 150 - 700;
    snprintf(saved.skin, sizeof saved.skin, "/skins/Some Skin = odd.wsz");
    CHECK(config_save(&saved, path));

    config_defaults(&loaded);
    CHECK(config_load(&loaded, path));
    CHECK(memcmp(&saved, &loaded, sizeof saved) == 0);
    CHECK_STR(loaded.skin, "/skins/Some Skin = odd.wsz");
}

static const char *command_in(const char *dir, const char *command);

/* Shuffle's rounds: every track once, then none left; a track added in the
 * middle of a round joins it. */
static void test_shuffle_rounds(void)
{
    int seen[6] = { 0 }, i, round, pick;

    playlist_free();
    for (i = 0; i < 5; i++) {
        char path[32];

        snprintf(path, sizeof path, "/music/%d.mp3", i);
        playlist_add(path);
    }
    for (round = 0; round < 50; round++) {
        playlist_random_seed((unsigned long)round);
        playlist_new_round();
        memset(seen, 0, sizeof seen);
        playlist_set_played(2);                 /* the track playing */
        seen[2] = 1;
        for (i = 0; i < 4; i++) {
            pick = playlist_unplayed(2);
            CHECK(pick >= 0 && pick < 5 && !seen[pick]);
            if (pick >= 0 && pick < 5)
                seen[pick] = 1;
            playlist_set_played(pick);
        }
        CHECK_INT(playlist_unplayed(-1), -1);
    }
    playlist_new_round();
    for (i = 0; i < 5; i++)
        playlist_set_played(i);
    playlist_add("/music/new.mp3");
    CHECK_INT(playlist_unplayed(-1), 5);
    CHECK_INT(playlist_unplayed(5), -1);        /* nothing else is left */
    playlist_free();
}

/* Saving goes through "<name>.tmp": nothing of it is left after a save, and
 * a save that cannot be written leaves the old file as it was. */
static void test_save_is_atomic(void)
{
    const char *path = test_path("atomic.ini"), *temp = test_path("atomic.ini.tmp");
    Config config, loaded;
    FILE *f;

    config_defaults(&config);
    config.volume = 11;
    CHECK(config_save(&config, path));
    f = fopen(temp, "r");
    CHECK(f == NULL);
    if (f)
        fclose(f);

    /* A directory where the temporary file would go: it cannot be made. */
    CHECK(system(command_in(test_dir, "mkdir atomic.ini.tmp")) == 0);
    config.volume = 99;
    CHECK(!config_save(&config, path));
    config_defaults(&loaded);
    CHECK(config_load(&loaded, path));
    CHECK_INT(loaded.volume, 11);
    CHECK(system(command_in(test_dir, "rmdir atomic.ini.tmp")) == 0);
}

static void test_config_tolerates_bad_input(void)
{
    Config config;
    const char *path = test_path("bad.ini");
    static const char text[] =
        "volume=9999\nbalance=abc\nnonsense\n=\nscale_percent=-3\neq=5000,-5000,x\nunknown=1\n"
        "pl_w=1\npl_h=99999999999999999999\ncolor=#12345\ncolor=zzzzzz\ncolor=1234567\nvolume";

    test_write(path, text, sizeof text - 1);
    config_defaults(&config);
    CHECK(config_load(&config, path));
    CHECK_INT(config.volume, 100);          /* clamped */
    CHECK_INT(config.scale, 0);
    CHECK_INT(config.eq[0], 1000);
    CHECK_INT(config.eq[1], -1000);
    CHECK_INT(config.pl_w, 275);
    CHECK(config.pl_h <= 2000);
    CHECK_INT(config.color, THEME_DEFAULT_COLOR);      /* malformed colours are ignored */
    CHECK(!config_load(&config, test_path("missing.ini")));

    /* A colour may be written with or without "#", in either letter case. */
    test_write(path, "color=ffb347\n", 13);
    CHECK(config_load(&config, path));
    CHECK_INT(config.color, 0xFFB347);
    test_write(path, "color=#4CE0B3\n", 14);
    CHECK(config_load(&config, path));
    CHECK_INT(config.color, 0x4CE0B3);
}

static int breaths;

static void count_breath(void)
{
    breaths++;
}

/* The whole of a small text file. */
static const char *read_text(const char *path)
{
    static char text[4096];
    FILE *f = fopen(path, "rb");
    size_t size = f ? fread(text, 1, sizeof text - 1, f) : 0;

    if (f)
        fclose(f);
    text[size] = '\0';
    return text;
}

/* A shell command to be run in a directory. */
static const char *command_in(const char *dir, const char *command)
{
    static char line[1024];

    snprintf(line, sizeof line, "cd '%s' && %s", dir, command);
    return line;
}

/* The playlist's tracks by the first letter of their titles: "abcdef". */
static const char *letters(void)
{
    static char text[64];
    int i;

    for (i = 0; i < playlist_count() && i < 63; i++)
        text[i] = playlist_get(i)->title[0];
    text[i] = '\0';
    return text;
}

/* Moving the selected tracks: together, gaps and all, no further than the
 * list goes, with the tracks being kept an eye on followed, and their
 * selection and place in the play queue going with them. */
static void test_move(void)
{
    int follow[3], i;

    for (i = 0; i < 6; i++) {
        char path[32];

        snprintf(path, sizeof path, "/music/%c.mp3", 'a' + i);
        playlist_add(path);
    }
    follow[0] = 0;
    follow[1] = 3;
    follow[2] = 4;
    CHECK_INT(playlist_move_selected(1, follow, 3), 0);    /* nothing selected */
    CHECK_STR(letters(), "abcdef");

    playlist_select(1, 1);
    playlist_select(3, 1);
    playlist_queue_toggle(4);                               /* "e" is to play next */
    CHECK_INT(playlist_move_selected(1, follow, 3), 1);
    CHECK_STR(letters(), "acbedf");
    CHECK_INT(follow[0], 0);
    CHECK_INT(follow[1], 4);                                /* "d" */
    CHECK_INT(follow[2], 3);                                /* "e" */
    CHECK(playlist_get(2)->selected && playlist_get(4)->selected && !playlist_get(3)->selected);
    CHECK_INT(playlist_queue_head(), 3);                    /* still "e" */

    CHECK_INT(playlist_move_selected(5, follow, 3), 1);    /* only as far as the end */
    CHECK_STR(letters(), "acebfd");
    CHECK_INT(playlist_move_selected(1, NULL, 0), 0);
    CHECK_STR(letters(), "acebfd");
    CHECK_INT(playlist_move_selected(-10, follow, 3), -3); /* only as far as the top */
    CHECK_STR(letters(), "badcef");
    CHECK_INT(follow[1], 2);
    CHECK_INT(playlist_queue_head(), 4);
    playlist_free();
}

static void test_playlist(void)
{
    const char *list = test_path("list.m3u"), *copy = test_path("copy.m3u");
    char expected[1200];
    static const char m3u[] =
        "\xEF\xBB\xBF#EXTM3U\r\n#EXTINF:75,Given Title\r\nsub/relative song.mp3\r\n\r\n/abs/Other.Name.flac\n";

    CHECK_INT(playlist_add("/music/Artist - Title.mp3"), 0);
    CHECK_INT(playlist_add("/music/noext"), 1);
    CHECK_INT(playlist_add("C:\\Music\\Windows Path.wav"), 2);
    CHECK_INT(playlist_count(), 3);
    /* No tags (the files do not exist): the title is the bare file name. */
    CHECK_STR(playlist_get(0)->title, "Artist - Title");
    CHECK_STR(playlist_get(1)->title, "noext");
    CHECK_STR(playlist_get(2)->title, "Windows Path");
    CHECK_INT(playlist_get(0)->length, -1);
    CHECK(playlist_get(3) == NULL && playlist_get(-1) == NULL);

    playlist_set_length(1, 200);
    playlist_select_range(2, 1);
    CHECK(!playlist_get(0)->selected && playlist_get(1)->selected && playlist_get(2)->selected);
    playlist_select(1, 0);
    playlist_select_all();
    CHECK(playlist_get(0)->selected && playlist_get(1)->selected);
    playlist_select_range(-1, -1);
    CHECK(!playlist_get(0)->selected && !playlist_get(2)->selected);
    playlist_select(1, 1);
    playlist_invert_selection();
    CHECK(playlist_get(0)->selected && !playlist_get(1)->selected && playlist_get(2)->selected);
    playlist_select_range(-1, -1);

    /* Reordering reports where the followed track went, and a track keeps
     * its length and selection when it moves. Titles: "Artist - Title",
     * "noext", "Windows Path"; file names sort the same way here. */
    playlist_select(2, 1);
    CHECK_INT(playlist_reverse(2), 0);
    CHECK_STR(playlist_get(0)->title, "Windows Path");
    CHECK(playlist_get(0)->selected && !playlist_get(2)->selected);
    CHECK_INT(playlist_get(1)->length, 200);
    CHECK_INT(playlist_sort(PLAYLIST_BY_TITLE, 0), 2);
    CHECK_STR(playlist_get(0)->title, "Artist - Title");
    CHECK_STR(playlist_get(1)->title, "noext");
    CHECK_INT(playlist_reverse(-1), -1);
    CHECK_INT(playlist_sort(PLAYLIST_BY_FILENAME, 2), 0);
    CHECK_STR(playlist_get(2)->title, "Windows Path");
    /* By path: "/music/Artist...", "/music/noext", "C:\\Music..." */
    CHECK_INT(playlist_sort(PLAYLIST_BY_PATH, 1), 1);
    CHECK_STR(playlist_get(2)->title, "Windows Path");
    CHECK_INT(playlist_randomize(1) >= 0 && playlist_count() == 3, 1);
    playlist_sort(PLAYLIST_BY_TITLE, -1);
    CHECK_INT(playlist_get(1)->length, 200);
    playlist_select_range(-1, -1);

    /* The play queue: places count up from 1 in the order tracks were
     * queued, close up when one leaves, and travel with a track that moves. */
    CHECK_INT(playlist_queue_head(), -1);
    playlist_queue_toggle(2);
    playlist_queue_toggle(0);
    playlist_queue_toggle(1);
    CHECK(playlist_get(2)->queue == 1 && playlist_get(0)->queue == 2 && playlist_get(1)->queue == 3);
    CHECK_INT(playlist_queue_head(), 2);
    playlist_queue_toggle(0);                   /* a second toggle takes it out */
    CHECK(playlist_get(2)->queue == 1 && playlist_get(0)->queue == 0 && playlist_get(1)->queue == 2);
    playlist_reverse(-1);                       /* 2 is now first */
    CHECK_INT(playlist_queue_head(), 0);
    playlist_reverse(-1);
    playlist_dequeue(2);
    CHECK_INT(playlist_queue_head(), 1);
    playlist_dequeue(2);                        /* not queued: nothing happens */
    CHECK_INT(playlist_get(1)->queue, 1);
    playlist_queue_toggle(0);
    playlist_remove(1);                         /* removing the head promotes the next */
    CHECK_INT(playlist_count(), 2);
    CHECK_INT(playlist_queue_head(), 0);
    playlist_queue_clear();
    CHECK(playlist_queue_head() == -1 && playlist_get(0)->queue == 0);
    playlist_add("/music/noext");               /* put back what the next checks expect */
    playlist_sort(PLAYLIST_BY_TITLE, -1);
    playlist_set_length(1, 200);

    playlist_remove(0);
    CHECK_INT(playlist_count(), 2);
    CHECK_STR(playlist_get(0)->title, "noext");
    CHECK_INT(playlist_get(0)->length, 200);
    playlist_remove(7);                     /* out of range: ignored */
    CHECK_INT(playlist_count(), 2);
    playlist_free();
    CHECK_INT(playlist_count(), 0);

    /* M3U: byte order mark, comments, CRLF, relative and absolute entries;
     * #EXTINF gives the title and length of the entry after it only. */
    test_write(list, m3u, sizeof m3u - 1);
    CHECK_INT(playlist_load(list, NULL), 2);
    snprintf(expected, sizeof expected, "%s/sub/relative song.mp3", test_dir);
    CHECK_STR(playlist_get(0)->path, expected);
    CHECK_STR(playlist_get(0)->title, "Given Title");
    CHECK_INT(playlist_get(0)->length, 75);
    CHECK_STR(playlist_get(1)->path, "/abs/Other.Name.flac");
    CHECK_STR(playlist_get(1)->title, "Other.Name");
    CHECK_INT(playlist_get(1)->length, -1);
    CHECK(playlist_save(copy));
    playlist_free();
    CHECK_INT(playlist_load(copy, count_breath), 2);
    CHECK_INT(breaths, 0);                      /* too short a list to pause for */
    CHECK_STR(playlist_get(0)->path, expected);
    CHECK_STR(playlist_get(0)->title, "Given Title");     /* titles and lengths come back */
    CHECK_INT(playlist_get(0)->length, 75);
    CHECK_INT(playlist_get(1)->length, -1);

    /* Saving: what lies in the playlist's folder or below it is written
     * relative to it, the rest in full; addresses and CD tracks as they are. */
    playlist_add("http://radio.example/live");
    playlist_add("cdda:///dev/sr0/3");
    snprintf(expected, sizeof expected, "%s/beside.mp3", test_dir);
    playlist_add(expected);
    snprintf(expected, sizeof expected, "%s-elsewhere/not below.mp3", test_dir);   /* only the name begins alike */
    playlist_add(expected);
    /* Tags not read yet: a file name is not saved as if it were the title. */
    CHECK(playlist_save(copy));
    snprintf(expected, sizeof expected,
             "#EXTM3U\n#EXTINF:75,Given Title\nsub/relative song.mp3\n/abs/Other.Name.flac\n"
             "#EXTINF:-1,radio.example/live\nhttp://radio.example/live\n#EXTINF:-1,CD Track 03\ncdda:///dev/sr0/3\n"
             "beside.mp3\n%s-elsewhere/not below.mp3\n", test_dir);
    CHECK_STR(read_text(copy), expected);
    while (playlist_read_tags())    /* none to find: the names stay */
        ;
    CHECK(playlist_save(copy));
    snprintf(expected, sizeof expected,
             "#EXTM3U\n#EXTINF:75,Given Title\nsub/relative song.mp3\n#EXTINF:-1,Other.Name\n/abs/Other.Name.flac\n"
             "#EXTINF:-1,radio.example/live\nhttp://radio.example/live\n#EXTINF:-1,CD Track 03\ncdda:///dev/sr0/3\n"
             "#EXTINF:-1,beside\nbeside.mp3\n#EXTINF:-1,not below\n%s-elsewhere/not below.mp3\n", test_dir);
    CHECK_STR(read_text(copy), expected);
    /* Saved somewhere else, nothing is below it. */
    CHECK(system(command_in(test_dir, "mkdir other")) == 0);
    CHECK(playlist_save(test_path("other/far.m3u")));
    CHECK(strstr(read_text(test_path("other/far.m3u")), "/sub/relative song.mp3\n#EXTINF:-1,Other.Name\n/abs/") != NULL);
    CHECK(strstr(read_text(test_path("other/far.m3u")), "/beside.mp3\n") != NULL);
    playlist_free();

    /* The folder is moved, playlist and all: the relative entries follow. */
    CHECK(system(command_in(test_dir, "mkdir moved && cp copy.m3u moved/")) == 0);
    CHECK_INT(playlist_load(test_path("moved/copy.m3u"), NULL), 6);
    snprintf(expected, sizeof expected, "%s/moved/sub/relative song.mp3", test_dir);
    CHECK_STR(playlist_get(0)->path, expected);
    snprintf(expected, sizeof expected, "%s/moved/beside.mp3", test_dir);
    CHECK_STR(playlist_get(4)->path, expected);
    CHECK_STR(playlist_get(1)->path, "/abs/Other.Name.flac");
    playlist_free();

    /* A list written on Windows separates folders its own way. Here that
     * is taken for a separator only if no file is called exactly so. */
    CHECK(system(command_in(test_dir, "mkdir -p win/a && touch 'win/a/b.mp3' 'win/odd\\name.mp3'")) == 0);
    {
        static const char windows_list[] = "a\\b.mp3\r\nodd\\name.mp3\r\n";

        test_write(test_path("win/list.m3u"), windows_list, sizeof windows_list - 1);
    }
    CHECK_INT(playlist_load(test_path("win/list.m3u"), NULL), 2);
    snprintf(expected, sizeof expected, "%s/win/a/b.mp3", test_dir);
    CHECK_STR(playlist_get(0)->path, expected);
    snprintf(expected, sizeof expected, "%s/win/odd\\name.mp3", test_dir);
    CHECK_STR(playlist_get(1)->path, expected);
    playlist_free();
    CHECK_INT(playlist_load(test_path("missing.m3u"), NULL), 0);

    /* Entries as "file://" addresses, as VLC and Rhythmbox write them, in
     * both kinds of list; one on another computer is left out. */
    {
        static const char uris[] = "#EXTM3U\nfile:///music/My%20Band/%C4%90or%C4%91e%2301.mp3\n"
                                   "FILE://localhost/music/plain.ogg\nfile://server/share/x.mp3\n";
        static const char pls[] = "[playlist]\nFile1=file:///music/a%20b.flac\nTitle1=A B\nNumberOfEntries=1\n";

        test_write(test_path("uris.m3u"), uris, sizeof uris - 1);
        test_write(test_path("uris.pls"), pls, sizeof pls - 1);
    }
    CHECK_INT(playlist_load(test_path("uris.m3u"), NULL), 2);
    CHECK_STR(playlist_get(0)->path, "/music/My Band/\xC4\x90or\xC4\x91" "e#01.mp3");
    CHECK_STR(playlist_get(1)->path, "/music/plain.ogg");
    playlist_free();
    CHECK_INT(playlist_load(test_path("uris.pls"), NULL), 1);
    CHECK_STR(playlist_get(0)->path, "/music/a b.flac");
    CHECK_STR(playlist_get(0)->title, "A B");
    playlist_free();

    /* A line too long to be a path is skipped whole, not cut in two
     * entries; the lines around it are read as ever. */
    {
        static char longer[3 * 4096];
        size_t n = 0;

        n += (size_t)sprintf(longer + n, "/music/before.mp3\n/");
        memset(longer + n, 'x', 6000);
        n += 6000;
        n += (size_t)sprintf(longer + n, ".mp3\n/music/after.mp3\n");
        test_write(test_path("long.m3u"), longer, n);
    }
    CHECK_INT(playlist_load(test_path("long.m3u"), NULL), 2);
    CHECK_STR(playlist_get(0)->path, "/music/before.mp3");
    CHECK_STR(playlist_get(1)->path, "/music/after.mp3");
    playlist_free();

    /* As Winamp writes it on Windows: the system's code page, not UTF-8
     * (read as Latin-1 here), and attributes before the title's comma. */
    {
        static const char winamp[] = "#EXTM3U\r\n#EXTINF:215,Caf\xE9 Society - \xC0 la carte\r\nMusic\\Caf\xE9.mp3\r\n"
                                     "#EXTINF:-1 tvg-name=\"A, B\",Station\r\nhttp://radio.example/a\r\n";

        test_write(test_path("winamp.m3u"), winamp, sizeof winamp - 1);
    }
    CHECK_INT(playlist_load(test_path("winamp.m3u"), NULL), 2);
    snprintf(expected, sizeof expected, "%s/Music/Caf\xC3\xA9.mp3", test_dir);
    CHECK_STR(playlist_get(0)->path, expected);
    CHECK_STR(playlist_get(0)->title, "Caf\xC3\xA9 Society - \xC3\x80 la carte");
    CHECK_INT(playlist_get(0)->length, 215);
    CHECK_STR(playlist_get(1)->title, "Station");
    CHECK_INT(playlist_get(1)->length, -1);
    playlist_free();

    /* PLS: numbered keys in any letter case, read in the order of the
     * file; a track without a title has its tags read. */
    {
        static const char pls[] = "[playlist]\r\nFile1=sub\\one.mp3\r\nTitle1=One Title\r\nLength1=61\r\n"
                                  "file2=http://radio.example/stream\r\nTITLE2=Radio\r\nLength2=-1\r\n"
                                  "File3=/abs/three.mp3\r\nNumberOfEntries=3\r\nVersion=2\r\n";

        test_write(test_path("list.pls"), pls, sizeof pls - 1);
    }
    CHECK_INT(playlist_load(test_path("list.pls"), NULL), 3);
    snprintf(expected, sizeof expected, "%s/sub/one.mp3", test_dir);
    CHECK_STR(playlist_get(0)->path, expected);
    CHECK_STR(playlist_get(0)->title, "One Title");
    CHECK_INT(playlist_get(0)->length, 61);
    CHECK_STR(playlist_get(1)->path, "http://radio.example/stream");
    CHECK_STR(playlist_get(1)->title, "Radio");
    CHECK_STR(playlist_get(2)->path, "/abs/three.mp3");
    CHECK_STR(playlist_get(2)->title, "three");
    playlist_free();

    /* A title read from a list gives way to the file's own tags when the
     * track is played (an ID3v2.3 tag with TPE1 and TIT2). */
    {
        static const char id3[] = "ID3\3\0\0\0\0\0\x21"
                                  "TPE1\0\0\0\x07\0\0\0Artist"
                                  "TIT2\0\0\0\x06\0\0\0Fresh";
        static const char stale[] = "#EXTINF:10,Old Name\ntagged.mp3\n";

        test_write(test_path("tagged.mp3"), id3, sizeof id3 - 1);
        test_write(test_path("stale.m3u"), stale, sizeof stale - 1);
    }
    CHECK_INT(playlist_load(test_path("stale.m3u"), NULL), 1);
    CHECK_STR(playlist_get(0)->title, "Old Name");          /* the file was not opened */
    CHECK(!playlist_read_tags());                           /* nor is it to be */
    playlist_reread_title(0);
    CHECK_STR(playlist_get(0)->title, "Artist - Fresh");
    playlist_free();

    /* An added file shows its name until its tags are read, later; then
     * they give its title, also in a sort by title, which reads first. */
    CHECK_INT(playlist_add(test_path("tagged.mp3")), 0);
    CHECK_INT(playlist_add(test_path("b.mp3")), 1);
    CHECK_STR(playlist_get(0)->title, "tagged");
    CHECK(playlist_read_tags());
    CHECK_STR(playlist_get(0)->title, "Artist - Fresh");
    CHECK(playlist_read_tags());
    CHECK(!playlist_read_tags());
    CHECK_STR(playlist_get(1)->title, "b");
    playlist_remove(1);
    CHECK_INT(playlist_add(test_path("tagged.mp3")), 1);
    CHECK_INT(playlist_add(test_path("b.mp3")), 2);
    playlist_remove(1);                                     /* an unread one goes */
    CHECK_INT(playlist_sort(PLAYLIST_BY_TITLE, -1), -1);
    CHECK_STR(playlist_get(0)->title, "Artist - Fresh");
    CHECK_STR(playlist_get(1)->title, "b");
    CHECK(!playlist_read_tags());
    playlist_free();

    /* Shuffling reaches every track of a long list (rand() stops at 32767
     * on Windows), and stays within it. */
    {
        int i, value, in_range = 1, high = 0;

        playlist_random_seed(12345);
        for (i = 0; i < 10000; i++) {
            value = playlist_random(100000);
            in_range &= value >= 0 && value < 100000;
            high |= value >= 90000;
        }
        CHECK(in_range && high);
        CHECK_INT(playlist_random(1), 0);
    }
}

static const char *preset_name(const char *genre)
{
    int index = preset_for_genre(genre);

    return index < 0 ? "(none)" : presets[index].name;
}

static void test_presets(void)
{
    int i, band;

    CHECK(preset_count >= 10);
    CHECK_STR(presets[0].name, "Flat");
    for (i = 0; i < preset_count; i++)
        for (band = 0; band < PRESET_BANDS; band++)
            CHECK(presets[i].gain[band] >= -120 && presets[i].gain[band] <= 120);

    CHECK_STR(preset_name("Rock"), "Rock");
    CHECK_STR(preset_name("(17)"), "Rock");
    CHECK_STR(preset_name("32"), "Classical");
    CHECK_STR(preset_name("Soft Rock"), "Soft Rock");
    CHECK_STR(preset_name("Hard Rock;Metal"), "Rock");
    CHECK_STR(preset_name("ELECTRONIC"), "Techno");
    CHECK_STR(preset_name("Drum & Bass"), "(none)");
    CHECK_STR(preset_name(""), "(none)");
    CHECK_STR(preset_name("(255)"), "(none)");
}

static int near(float a, float b)
{
    return a - b < 0.01f && b - a < 0.01f;
}

/* Winamp's .eqf: a file as Winamp writes it, then our own round trip. */
static void test_eqf(void)
{
    static const unsigned char winamp[] = "Winamp EQ library file v1.1\x1A!--";
    const char *path = test_path("winamp.eqf");
    unsigned char block[268], bytes[31 + 2 * 268];
    EqfPreset list[3], back[3];
    FILE *f;
    int i;

    memset(block, 0, sizeof block);
    memcpy(block, "B\xE4sse", 5);              /* Latin-1, as Winamp writes it */
    for (i = 0; i < 10; i++)
        block[257 + i] = (unsigned char)(i == 0 ? 0 : i == 9 ? 63 : 31);
    block[267] = 16;                            /* the preamp */
    f = fopen(path, "wb");
    CHECK(f && fwrite(winamp, 1, 31, f) == 31 && fwrite(block, 1, sizeof block, f) == sizeof block);
    fclose(f);
    CHECK_INT(eqf_load(path, list, 3), 1);
    CHECK_STR(list[0].name, "B\xC3\xA4sse");
    CHECK(near(list[0].gain[0], 12) && near(list[0].gain[1], 0) && near(list[0].gain[9], -12));
    CHECK(near(list[0].preamp, 15 * 12.0f / 31));

    /* Two presets back and forth: what a slider can show survives; 0 dB
     * is written as Winamp's own flat value. */
    memset(list, 0, sizeof list);
    snprintf(list[0].name, sizeof list[0].name, "Flat");
    snprintf(list[1].name, sizeof list[1].name, "Mine \xD0\x96");
    for (i = 0; i < 10; i++)
        list[1].gain[i] = -12 + i * 24 / 9.0f;
    list[1].preamp = 3.7f;
    CHECK(eqf_save(path, list, 2));
    f = fopen(path, "rb");
    CHECK(f && fread(bytes, 1, sizeof bytes, f) == sizeof bytes && fgetc(f) == EOF);
    fclose(f);
    CHECK(memcmp(bytes, winamp, 31) == 0);
    CHECK_INT(bytes[31 + 257], 31);
    CHECK_INT(bytes[31 + 268 + 257], 63);
    CHECK_INT(bytes[31 + 268 + 266], 0);
    CHECK_INT(eqf_load(path, back, 3), 2);
    CHECK_STR(back[1].name, "Mine \xD0\x96");
    for (i = 0; i < 10; i++) {
        CHECK(back[0].gain[i] == 0);
        CHECK(back[1].gain[i] - list[1].gain[i] < 0.2f && list[1].gain[i] - back[1].gain[i] < 0.2f);
    }
    CHECK(back[1].preamp - 3.7f < 0.2f && 3.7f - back[1].preamp < 0.2f);
    CHECK_INT(eqf_load(path, back, 1), 1);      /* no more than asked for */

    CHECK(eqf_save(path, list, 0));             /* an empty library */
    CHECK_INT(eqf_load(path, back, 3), 0);
    CHECK_INT(eqf_load(test_path("missing.eqf"), back, 3), -1);
    CHECK_INT(eqf_load(test_path("amplitude.ini"), back, 3), -1);    /* not one */
}

static unsigned brightness(uint32_t c)
{
    return (c >> 16 & 255) + (c >> 8 & 255) + (c & 255);
}

static void test_theme(void)
{
    const Theme *theme = theme_get();
    int i;

    /* Before anything is chosen, the default colour applies. */
    CHECK(theme->base == THEME_DEFAULT_COLOR);
    CHECK(theme_presets[0].color == THEME_DEFAULT_COLOR);
    CHECK(theme_preset_count >= 4);

    for (i = 0; i < theme_preset_count; i++) {
        theme_set(theme_presets[i].color);
        CHECK(theme->base == theme_presets[i].color);
        /* Shades keep their order of brightness, whatever the colour, so
         * text stays readable on the display and bars stay visible. */
        CHECK(brightness(theme->display) < brightness(theme->grid));
        CHECK(brightness(theme->grid) < brightness(theme->dim));
        CHECK(brightness(theme->dim) < brightness(theme->base));
        CHECK(brightness(theme->base) < brightness(theme->peak));
        CHECK(brightness(theme->display) < 60);
        CHECK(theme->text_on != theme->base);       /* "on" always differs from "off" */
    }
    theme_set(0xFFFFFF);
    CHECK(theme->text_on != 0xFFFFFF);
    theme_set(0x1FFFFFFF);                          /* extra bits are dropped */
    CHECK(theme->base == 0xFFFFFF);
    theme_set(THEME_DEFAULT_COLOR);
}

int main(void)
{
    test_begin("data");
    test_theme();
    test_config_round_trip();
    test_save_is_atomic();
    test_config_tolerates_bad_input();
    test_shuffle_rounds();
    test_move();
    test_playlist();
    test_presets();
    test_eqf();
    return test_end();
}
