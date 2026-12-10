# Known issues before 0.2.11 (release candidate)

Found in a review on 10 December 2026 that combined reading the code, GCC's
static analyzer (`-fanalyzer`, nothing found in `src/`) and fuzzing. About
170,000 damaged inputs went through every parser of user files: all audio
formats, `.wsz` skins (also drawn), M3U/PLS, CUE, EQF and `amplitude.ini`.
The project's own parsers held up. Both blockers are in bundled third-party
code.

## Plan: everything before the big test round

Decided on 10 December 2026: rather than a release candidate soon, finish
everything below first, so that the full test on every system is done
once, on a version whose core no longer changes. Each item is committed
and pushed to `main` on its own.

- [x] Blockers: damaged Ogg crash, damaged MP4 freeze (below)
- [x] Atomic saves
- [x] Shuffle the Winamp way: each track once in a random order; with
      repeat off it stops after the last, with repeat on a new order starts
- [x] Minor bugs: stale queued track, Previous not wrapping, stale jump
      matches, slow rejection of damaged Vorbis files
- [x] Remaining time: a click on the time switches, and it is remembered
- [x] Playlist keys: Home, End, Page Up, Page Down
- [x] Stations reconnect by themselves after a drop, a few times
- [x] Lost sound device: go on with the system's default
- [x] Files over 2 GB on Windows
- [x] Tracks opened in the background, not on the main thread (the
      Windows 95 points: open at full speed, the newest choice wins, quitting
      does not wait for a slow open)
- [x] Docs, checklist rows for what is new, a last fuzzing run (below)

Not changed, by decision: starting the player with files replaces the
playlist, as in Winamp (now documented). Resuming at the saved position
is left out.

## Blockers (fixed)

### 1. A damaged Ogg Vorbis file crashes the player

`third_party/stb_vorbis.c`, in the comment header (`start_decoder`, lines
3664 and 3670). `comment_list` comes from `malloc` and is not zeroed. When the
allocation of a later comment fails (the file claims a comment of about
4 GB), the error path `vorbis_deinit` frees every entry up to
`comment_list_length`, including pointers that were never set. When the
allocation of the list itself fails, `vorbis_deinit` reads through a NULL
`comment_list`. In a release build that is a segfault whenever the file is
opened: on play, in the gapless pre-open of the next track, or from File
info. 11 of 20 fuzzed files crashed the optimised Linux build.

Fix (tested: all 11 files now fail to open cleanly, and `sfx-vorbis.ogg`
still plays):

```diff
-      if (f->comment_list == NULL)                  return error(f, VORBIS_outofmem);
+      if (f->comment_list == NULL)                  { f->comment_list_length = 0; return error(f, VORBIS_outofmem); }
 ...
-      if (f->comment_list[i] == NULL)               return error(f, VORBIS_outofmem);
+      if (f->comment_list[i] == NULL)               { f->comment_list_length = i; return error(f, VORBIS_outofmem); }
```

Follow-up, not a blocker: even with the fix, some damaged files take 5 to
10 s to be rejected, because the loop `for (j=0; j < len; ++j)
get8_packet(f)` trusts the length in the file. Stopping when `get8_packet`
returns `EOP` would end that.

### 2. A damaged M4A/MP4 file freezes the player for minutes

`third_party/minimp4.h`, `read_payload()` (about line 2560). The sample table
loops (`stsz`, `stsc`, `stts`, `stco`) run as many times as the count read from
the file. Once the box is used up, `READ()` asks for 0 bytes, but
`minimp4_read()` treats `nb == 0` like `nb == 1` and still calls the read
callback. A false count therefore means tens of millions of
`fseek`+`fread` calls past the end of the file. Two fuzzed files of about
2.7 KB took 186 s and 219 s in `codec_open` on a modern PC (optimised
build). It runs on the UI thread when a track starts or File info opens. On
the gapless pre-open thread it also blocks quitting, because
`audio_shutdown()` waits for that thread.

Fix (tested: 0.4 s instead of minutes; `sfx-aac.mp4`, `sfx-alac.m4a` and
`sfx-alac24.m4a` still open):

```diff
     if (*payload_bytes < nb)
     {
         *eof_flag = 1;
         nb = (int)*payload_bytes;
     }
+    if (!nb)
+        return 0;   /* the box is used up: nothing to read (minimp4_read would read a byte) */
     *payload_bytes -= nb;
```

### How they were landed

- The fixes are applied to the tree and kept as
  `third_party/stb_vorbis-comments.patch` and `third_party/minimp4-eof.patch`,
  which `fetch.sh` applies after downloading the two files. They are listed
  in `docs/DEVELOPMENT.md` §3.
- `check_damaged_headers()` in `tests/test_codecs.c` makes the damaged files
  at run time from `tests/media`, so there are no new binary files:
  - `sfx-vorbis.ogg` claiming 100 comments: the second comment's length is
    read past the packet and cannot be allocated, and the 98 entries after
    it were never set. Old code: the address checker stops on the bad free.
    (Claiming only 2 does not show the bug: the failed allocation writes
    NULL into the last entry, so nothing unset is freed.)
  - `sfx-vorbis.ogg` claiming `0x7FFFFFFF` comments: the list itself cannot be
    allocated. Old code: NULL dereference.
  - `sfx-aac.mp4` with `stsz` claiming 4,194,304 samples: `codec_open` must
    return within 3 s. Old code: about 36 s under the test build (about 13 s
    in a release build); fixed: well under a second.
  - The test program sets `allocator_may_return_null=1` through
    `__asan_default_options()`, so a huge `malloc` returns NULL as it does
    in a release build instead of aborting the test.
- Makefile: `minimp4.o` did not depend on `minimp4.h`, where all of
  minimp4's code is, so an existing build kept the old code after the
  header changed. The template now lists the header. (Clean builds, such
  as the release workflow's, were not affected.)
- All three cases fail with the old libraries and pass with the fixes;
  `make test` passes.

## Worth fixing

- **Saves are not atomic. Fixed.** `playlist_save` (`src/playlist.c`),
  `config_save` (`src/config.c`) and `eqf_save` (`src/presets.c`) wrote
  straight over the old file. A full disk or a power cut during exit could wipe
  the playlist or the settings. Now `src/save.h` writes `<name>.tmp` and
  then `plat_replace_file()` puts it in place: `rename()` after `fsync()`
  on Linux, `MoveFileExW` on NT, delete then `MoveFileA` on 9x. Both
  Windows calls that 95 may lack are looked up at run time. Tested by
  `test_save_is_atomic()` in `tests/test_data.c`. The Windows side is not
  compiled or tested yet.
- **Files over 2 GB on Windows. Fixed.** Offsets went through `fseek`/`ftell`
  with a 32-bit `long` (also in the 64-bit Windows build). Now
  `plat_fseek()`/`plat_ftell()` take 64-bit offsets: `fseeko` on Linux,
  MinGW's `fseeko64` with msvcrt (built on `fsetpos`, which XP has), and
  for `crtdll.dll` the file's handle moved with `SetFilePointer` and the
  stream's buffer emptied. Used by the file layer in `src/audio.c`, the
  AAC, ALAC and Opus codecs, `src/tags.c` and the file size in File info;
  MP4 boxes with 64-bit sizes are now followed. Tested on Linux by
  `test_mp4_over_4gb()` (a sparse 5 GB file). **Not tested on Windows**:
  belongs in the test round (checklist). Left out: Ogg Vorbis over 2 GB
  (stb_vorbis keeps 32-bit offsets itself) and CD images and skins, which
  are never that big.
- **Sound device lost during playback. Fixed:** `device_notification()` and
  `check_device()` in `src/audio.c` reopen the device (or the default) and
  play on; tested in `test_devices()` with `audio_test_lose_device()`. Was:
  no `notificationCallback` was set in `open_device()` (`src/audio.c`). With a specific device chosen (a USB DAC,
  Bluetooth headphones), unplugging it may leave the player frozen while it
  still shows "playing". The checklist (D3) only tests a missing device at
  startup; add the unplug case.
- **Shuffle. Fixed.** `next_track()` (`src/main.c`) drew with replacement:
  songs repeated soon in a short list, and with repeat off shuffle never
  stopped. Now each track carries a `played` mark (`playlist_unplayed()`
  and friends in `src/playlist.c`): every track plays once per round; at
  the end of a round playback stops, or with repeat a new round starts.
  Described in `docs/USAGE.md`, tested by `test_shuffle_rounds()`.

## Minor

All fixed (in `src/main.c` unless said otherwise):

- `queued_index` was not renumbered by `reorder()` or `remove_track()`. When
  a sort or a removal fell in the same frame as a gapless change of track,
  `track_started(queued_index)` marked the wrong row as playing. Now
  `forget_queued()` notes such a hand-over at once, before any numbers
  change, and always clears `queued_index`.
- Previous at the first track did not wrap to the last when the list
  repeats (`do_action`, `UI_PREV`). Now it does, as Next wraps.
- Jump to file did not refresh its matches when tracks were removed while it
  was open, so Enter could play the wrong track. Now
  `jump_follow_playlist()` finds them again when
  `playlist_order_revision()` (new) changes, keeping the highlight on the
  same track.
- Some damaged Ogg Vorbis files took 5 to 10 seconds to be rejected, and
  some were even accepted: stb_vorbis read lengths and bytes past the end
  of the comment packet. `third_party/stb_vorbis-comments.patch` now stops
  there too; tested in `check_damaged_headers()`.
- Starting the player with files replaces the remembered playlist, which is
  then overwritten on exit. Kept, as in Winamp; now said in `docs/USAGE.md`.

## Features for after the RC

- Home, End, Page Up and Page Down in the playlist. Done (and in jump to
  file): `PK_HOME` and the others in `src/platform.h` and both platform layers.
- Clicking the time to show remaining time. Done: `UI_TIME`, the
  `time_remaining` setting, tested by `test_remaining_time()`.
- Reconnecting a station automatically after the network drops. Done in the
  stream thread (`reader()` in `src/stream.c`): MP3 and AAC stations without a
  length, four tries; tested by `test_reconnect()` and the dropping-station
  playback check in `tests/test_stream.c`.
- Optionally, resuming at the saved position after a restart.

## The last fuzzing run (10 December 2026, after everything above)

About 157,000 damaged inputs in 15 minutes, built from `tests/media` and
small M3U, PLS, CUE, EQF and `amplitude.ini` seeds, with the code of
0.2.11. No crash or sanitizer error. The 22 cases it reported were the
address checker's warnings about the very large allocations it refuses,
which the player survives.

Two damaged M4A files took about a second to be turned down, the windows
not frozen (opening is in the background now) but the CPU busy for
nothing; several seconds on an old PC. The count of a sample table
("stts", "stsc", "stco") claimed millions of entries that the box did not
hold, and each was read as zeros past its end. These loops now end where
the box does, as the composition offset loop ("ctts") already did; the
change is part of `third_party/minimp4-eof.patch` and is tested at the
largest counts minimp4 allows in `check_damaged_headers()` in
`tests/test_codecs.c` (the old code takes 3 to 8 times as long as the
limit there).

Skins were not fuzzed again: their code has not changed since the
first round.

## Release process

- `docs/testing-checklist.xlsx` is blank for every system; it has rows for
  everything new in 0.2.11.
- `docs/DEVELOPMENT.md` §12 still lists two things for "before a public release":
  testing on real Windows XP and 98, and a trademark check on the name.
- Not run yet: `make test-gui` (it needs a display of its own) and anything
  on real Windows. Windows code that only the test round will check: the
  safe saving (replacing a file; Windows 9x has no MoveFileEx), seeking in
  files over 2 GB on Windows 95's crtdll.dll, the new keys, and recovering
  from a lost sound device with WASAPI, DirectSound and WinMM.

## Reproducing the fuzzing

The fuzzer was a mutation loop over `tests/media` plus small generated
seeds (a skin with stored and RLE BMPs, M3U, PLS, CUE with a BIN, EQF, an
`amplitude.ini`, a 4-channel MOD). For each file it called `tags_read*`,
`tags_audio_bytes`, `codec_format_name`, `audio_probe`, then `codec_open` with
reading and seeking (audio), `skin_load` with `ui_draw`/`eq_draw`/`pl_draw`,
`playlist_load`, `cd_open`/`cd_read`, `eqf_load` or `config_load`. It linked
the sanitized objects in `build/test/core` (built by `make test`) and the
third-party objects in `build/linux/tp`. Run it with
`ASAN_OPTIONS=allocator_may_return_null=1`: release builds see NULL from a
huge `malloc`, and ASan aborts on it by default, which hides blocker 1.
