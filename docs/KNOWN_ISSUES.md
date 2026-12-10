# Known issues in 0.2.11

What is still open in this version. Missing features and the lasting limits
of the design (formats, platforms, fonts) are listed in
`docs/DEVELOPMENT.md` §12. The issues found in the review before 0.2.11 are
all fixed; see `packaging/changelog` and the commits of 10 December 2026.

## Not yet tested on real Windows

These were built with the cross-compiler and checked by reading, but have
not run on Windows. Each one has a row in `docs/testing-checklist.xlsx`.

- **Safe saving** (`plat_replace_file()` in `src/platform_win32.c`):
  `MoveFileExW` on NT; on 9x, which has no `MoveFileEx`, the old file is
  deleted and then the new one renamed. Checklist I9.
- **Files over 2 GB** (`plat_fseek()`/`plat_ftell()`): with `crtdll.dll`
  (the 32-bit build, for Windows 95) the file handle is moved with
  `SetFilePointer` and the stream's buffer emptied by hand. This is the
  riskiest new code for the test round. Checklist F14.
- **Home, End, Page Up and Page Down** (`VK_HOME` and the others).
  Checklist L12.
- **A lost sound device** with WASAPI, DirectSound and WinMM: playback
  should move to the default device. Checklist D5.

## Limitations

- **Ogg Vorbis files over 2 GB do not play on Windows.** stb_vorbis keeps
  its own 32-bit file offsets. Other formats are not affected. CD images
  and skins also use 32-bit offsets, but they are never that large.
- **No resuming at the saved position** after a restart: the player comes
  back paused at the start of the track. Left out on purpose for 0.2.11.
- **Starting the player with files replaces the remembered playlist**, as
  in Winamp. This is by design and described in `docs/USAGE.md`.

## Tests

- `make test-gui` runs on the normal desktop (KDE, GNOME and others; CI
  uses Xvfb with openbox). It needs a window manager: on a bare X server
  without one, the checks for focus, minimising and always-on-top fail. It
  only sends events to the player it starts, but it moves the keyboard
  focus while it checks focus, so do not type during the run.
- The main window taking the keyboard at start-up was a race with the
  window manager, seen once in CI. The fix (asking again once every
  window is on the screen) held in 88 runs with openbox paused during
  start-up, against one failure in 88 without it. The race is rare, so
  that is weak evidence; if "window 0's title bar changed" fails again,
  this is the place to look.

## Fuzzing

Two rounds on 10 December 2026, about 330,000 damaged inputs in all, no
crash left. The harness was not kept; to repeat it, write a program that
takes one file and calls every reader of user files on it:

- `tags_read`, `tags_read_genre`, `tags_read_replaygain`, `tags_audio_bytes`,
  `codec_format_name`, `audio_probe`;
- `codec_open`, then a few hundred `read` calls, a `seek` and another `read`;
- by extension: `playlist_load` (M3U, PLS, CUE), `eqf_load`, `config_load`,
  `skin_load` (and `ui_draw`/`eq_draw`/`pl_draw` with the skin).

Link it with the sanitized objects in `build/test/core` (from `make test`)
and the third-party objects in `build/linux/tp`. Set
`allocator_may_return_null=1` (in `__asan_default_options()` or
`ASAN_OPTIONS`): a release build gets NULL from a huge `malloc`, while ASan
aborts on it by default and hides real bugs. A small script then mutates the
files in `tests/media` (flipped bits, random bytes, 32-bit values such as
`0x7FFFFFFF`, truncation, repeated chunks) and runs the program on each,
one process per file with a time limit. Address-checker warnings about
allocations it refused are not crashes. Time slow files with a release build:
the sanitizers make everything several times slower.
