# Known issues before 0.2.11 (release candidate)

Found in a review on 10 December 2026 that combined reading the code, GCC's
static analyzer (`-fanalyzer`, nothing found in `src/`) and fuzzing. About
170,000 damaged inputs went through every parser of user files: all audio
formats, `.wsz` skins (also drawn), M3U/PLS, CUE, EQF and `amplitude.ini`.
The project's own parsers held up. Both blockers are in bundled third-party
code.

Status: **nothing below is fixed yet.**

## Blockers: fix before the RC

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

### How to land both

- `third_party/fetch.sh` re-downloads pristine copies, so add each fix as a
  patch file (`stb_vorbis-comments.patch`, `minimp4-eof.patch`) and apply it
  in `fetch.sh` right after the `curl` lines for `stb_vorbis.c` and
  `minimp4.h`, as `alac-denshift.patch` is applied. Mention them in the
  patch paragraph of `docs/DEVELOPMENT.md` §3.
- Regression tests in `tests/test_codecs.c`, made at run time from the
  files in `tests/media` (no new binary files):
  - Vorbis: copy `sfx-vorbis.ogg`, find the comment header (`\x03vorbis`),
    and set the comment count to 2 with a huge length (`0xFFFFFFF0`) for the
    second comment. `codec_open` must return 0 without crashing; the test
    build's address checker catches the bad free. Run that test with
    `ASAN_OPTIONS=allocator_may_return_null=1`, or ASan aborts on the
    allocation size first. Or compare `comment_list_length` handling directly.
  - MP4: copy `sfx-aac.mp4`, find `stsz`, set sample_size to 0 and
    sample_count to `0x03FFFFFF` (just under minimp4's 256 MB allocation
    limit). `codec_open` must return 0 within a second or two (time it with
    `plat_ticks_ms`).

## Worth fixing

- **Saves are not atomic.** `playlist_save` (`src/playlist.c`),
  `config_save` (`src/config.c`) and `eqf_save` (`src/presets.c`) write
  straight over the old file. A full disk or a power cut during exit can wipe
  the playlist or the settings. Write to `<name>.tmp` and rename (on
  Windows 9x, `MoveFileEx` does not exist: delete, then `rename`).
- **Files over 2 GB on Windows.** Offsets go through `fseek`/`ftell` with a
  32-bit `long`: `vfs_seek`, `vfs_tell` and `vfs_info` in `src/audio.c`,
  `mp4_read` in `src/codec_aac.c`, `file_size` in `src/main.c`. Big WAV/FLAC
  files cannot be opened or wound. (`crtdll.dll` has no `_fseeki64`, so the
  32-bit build needs a different route.)
- **Sound device lost during playback.** No `notificationCallback` is set in
  `open_device()` (`src/audio.c`). With a specific device chosen (a USB DAC,
  Bluetooth headphones), unplugging it may leave the player frozen while it
  still shows "playing". The checklist (D3) only tests a missing device at
  startup; add the unplug case.
- **Shuffle.** `next_track()` (`src/main.c`) draws with replacement:
  songs repeat soon in a short list, and with repeat off shuffle never stops.
  Winamp plays each track once and then stops. Change it, or document the
  behaviour in `docs/USAGE.md`.

## Minor

- `queued_index` is not renumbered by `reorder()` or `remove_track()`
  (`src/main.c`). When a sort or a removal falls in the same frame as a
  gapless change of track, `track_started(queued_index)` marks the wrong row as
  playing.
- Previous at the first track does not wrap to the last when the whole list
  repeats (`do_action`, `UI_PREV`).
- Jump to file does not refresh its matches when tracks are removed while it
  is open, so Enter can play the wrong track.
- Starting the player with files replaces the remembered playlist, which is
  then overwritten on exit. That is how Winamp behaves, but some users will not expect it.

## Features for after the RC

- Home, End, Page Up and Page Down in the playlist (the platform layers do not
  report those keys yet; see `src/platform.h`).
- Clicking the time to show remaining time.
- Reconnecting a station automatically after the network drops (now
  playback moves on to the next track, or stops).
- Optionally, resuming at the saved position after a restart.

## Release process

- `docs/testing-checklist.xlsx` is blank for every system.
- `docs/DEVELOPMENT.md` §12 still lists two things for "before a public release":
  testing on real Windows XP and 98, and a trademark check on the name.
- Not covered by the review: the Windows builds (no cross-compiler on that
  machine) and `make test-gui` (it needs a display of its own).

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
