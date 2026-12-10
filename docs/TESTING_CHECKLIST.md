# Testing checklist

A by-hand pass over everything the player does, on every system it is
released for. Make a copy per version (say `checklist-0.2.11.md`) and fill
in one column per system:

- `✓` works
- `✗` does not: add a line under "Problems" with the item number
- `–` does not apply there (pre-filled where it never does), or not tested

The sample files come from the test samples folder (see its `SOURCES.md`;
it is kept outside the repository). Copy the whole folder to the machine
under test: the playlists in it use relative paths. On Windows 95 and
98 leave out `unicode/`: those systems see file names only through their
code page, so names in other scripts cannot be copied there; `unicode-9x/`
stands in for it (item U4). Items marked P7 to P10
are described in full in `docs/WINDOWS_TESTING.md`.

| System | Details (version, 32/64-bit, desktop, X11 or Wayland, sound device, download used) |
|---|---|
| 95 | |
| 98 | |
| XP | |
| 11 | |
| Debian | |
| Ubuntu | |
| Fedora | |
| Mint | |

Linux columns: Debian 13, Ubuntu 26.04 LTS, Fedora (current), Linux Mint (current). See "Per system" at the end.

## 1. Installing and starting

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| I1 | Installs from its download (installer, `.deb`, `.rpm`), or unpacks (zip, tar.gz) and runs |   |   |   |   |   |   |   |   |
| I2 | Starts from the Start menu or desktop menu, with its icon |   |   |   |   |   |   |   |   |
| I3 | First start: all three windows, docked; the **main window has the keyboard** (its title bar lit) |   |   |   |   |   |   |   |   |
| I4 | About (click the logo) shows the right version |   |   |   |   |   |   |   |   |
| I5 | The close button ends the program within a second |   |   |   |   |   |   |   |   |
| I6 | A restart brings back positions, shown windows, volume, equaliser, playlist |   |   |   |   |   |   |   |   |
| I7 | Portable copy (zip/tar.gz with its empty `amplitude.ini`) keeps settings in its own folder |   |   |   |   |   |   |   |   |
| I8 | The 64-bit installer refuses this 32-bit Windows with a message |   |   |   | – | – | – | – | – |

## 2. Formats

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| F1 | MP3: `mp3/figaro-overture.mp3` |   |   |   |   |   |   |   |   |
| F2 | FLAC 24-bit: `flac/figaro-overture.flac`, `flac/borodin-scherzo.flac` |   |   |   |   |   |   |   |   |
| F3 | Ogg Vorbis: `ogg-vorbis/figaro-overture.ogg` |   |   |   |   |   |   |   |   |
| F4 | Opus: both in `opus/`; seek near the end of the 12-minute one |   |   |   |   |   |   |   |   |
| F5 | AAC in M4A: `aac-m4a/samplelib-15s.m4a` |   |   |   |   |   |   |   |   |
| F6 | AAC as raw ADTS: `aac-adts/samplelib-15s.aac` |   |   |   |   |   |   |   |   |
| F7 | Apple Lossless: both in `alac/`; file info says "MPEG-4 audio (Apple Lossless)" (P10) |   |   |   |   |   |   |   |   |
| F8 | WAV: all five in `wav/` at the right speed and pitch (16/24-bit, float, 8-bit mono, 96 kHz) |   |   |   |   |   |   |   |   |
| F9 | Modules: the MOD, XM, S3M and IT in `modules/` |   |   |   |   |   |   |   |   |
| F10 | For each above: sounds right, time runs, length right, seeking works, title shows |   |   |   |   |   |   |   |   |
| F11 | "File info..." (a track's right-click menu) shows format, rate, channels, bitrate |   |   |   |   |   |   |   |   |
| F12 | Bitrate in the main window plausible (about 64 for the MP3, far higher for FLAC/WAV) |   |   |   |   |   |   |   |   |

## 3. Broken and odd files (the player must stay usable; "CANNOT PLAY" is fine)

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| B1 | `broken/empty.mp3` and `broken/not-audio.ogg` |   |   |   |   |   |   |   |   |
| B2 | `broken/truncated.ogg` plays its first part, then goes on to the next track |   |   |   |   |   |   |   |   |
| B3 | `broken/damaged.mp3` plays through, with glitches at most |   |   |   |   |   |   |   |   |
| B4 | `broken/flac-named.mp3` plays (it is FLAC inside) |   |   |   |   |   |   |   |   |
| B5 | The whole `broken/` folder with a good file after it: the good file plays |   |   |   |   |   |   |   |   |

## 4. Playback

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| P1 | Play, pause, stop, next, previous: buttons and keys Z X C V B |   |   |   |   |   |   |   |   |
| P2 | Left/Right seek 5 s; Up/Down and the mouse wheel change the volume |   |   |   |   |   |   |   |   |
| P3 | Volume and balance sliders, audibly |   |   |   |   |   |   |   |   |
| P4 | Shuffle (S) and repeat (R: off, list, one) work and show their lights |   |   |   |   |   |   |   |   |
| P5 | Gapless: `gapless/` plays with no gap or click at 0:40 and 1:20 |   |   |   |   |   |   |   |   |
| P6 | Changes between different formats are clean; the last track plays to its very end |   |   |   |   |   |   |   |   |
| P7 | Visualiser: a click cycles spectrum, oscilloscope, off |   |   |   |   |   |   |   |   |
| P8 | Sound clean when idle and while the system is busy (moving windows, opening programs) |   |   |   |   |   |   |   |   |

## 5. Playlist

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| L1 | Add files, add a folder (with subfolders), drag files and folders in |   |   |   |   |   |   |   |   |
| L2 | `playlists/mixed.m3u` opens; every entry plays |   |   |   |   |   |   |   |   |
| L3 | `playlists/extended-unicode.m3u8`: titles show; the missing entry does not stop playback; REM, "Remove missing files" removes it |   |   |   |   |   |   |   |   |
| L4 | `playlists/three.pls` opens |   |   |   |   |   |   |   |   |
| L5 | Select (click, Ctrl+click, Shift+click, Ctrl+A), Delete, crop; SEL and REM menus |   |   |   |   |   |   |   |   |
| L6 | Reorder by dragging (scrolls past the edges); Alt+Up/Alt+Down |   |   |   |   |   |   |   |   |
| L7 | MISC: sort three ways, reverse, randomise |   |   |   |   |   |   |   |   |
| L8 | Queue: Q shows [1], [2]; they play next, in order |   |   |   |   |   |   |   |   |
| L9 | LIST: save as `.m3u8`, new list, open the saved list again |   |   |   |   |   |   |   |   |
| L10 | Jump to file (J): typing finds a track, Enter plays it; ENQUEUE |   |   |   |   |   |   |   |   |
| L11 | A list of a few thousand files loads and scrolls smoothly |   |   |   |   |   |   |   |   |

## 6. Names in other languages

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| U1 | `unicode/`: the Serbian Latin and Serbian Cyrillic titles (from their tags) and the Greek file name show in the playlist and title; the Japanese name as boxes | – | – |   |   |   |   |   |   |
| U2 | The same with the folder renamed to something non-English | – | – |   |   |   |   |   |   |
| U3 | Jump to file finds them by typing "Đurđ" and "Ђурђ" (Latin and Cyrillic), and by typing Greek | – | – |   |   |   |   |   |   |
| U4 | 95 and 98: `unicode-9x/` (ASCII names) shows the Serbian Latin and Cyrillic titles from the tags, and jump to file finds the Latin one by typing "latinica" |   |   | – | – | – | – | – | – |

## 7. Equaliser

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| E1 | ON turns it on and off, audibly; sliders and preamp change the sound |   |   |   |   |   |   |   |   |
| E2 | PRESETS, Load: a ready-made preset sets the sliders |   |   |   |   |   |   |   |   |
| E3 | Save, "New preset...": appears under Load; Delete removes it |   |   |   |   |   |   |   |   |
| E4 | "To EQF file..." writes a file; "From EQF file..." reads it back |   |   |   |   |   |   |   |   |
| E5 | AUTO: the preset follows the genre tag of a track |   |   |   |   |   |   |   |   |
| E6 | Labels "0", "+12", "-12": flat, all up, all down |   |   |   |   |   |   |   |   |

## 8. ReplayGain (`replaygain/`)

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| R1 | Off (the default): the tagged and untagged files are equally loud |   |   |   |   |   |   |   |   |
| R2 | Track gain: the tagged file is much quieter (12 dB) |   |   |   |   |   |   |   |   |
| R3 | Album gain: the tagged file is a little quieter (3 dB) |   |   |   |   |   |   |   |   |
| R4 | The choice is kept after a restart (P8) |   |   |   |   |   |   |   |   |

## 9. Sound devices

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| D1 | Output device... lists the devices, names readable |   |   |   |   |   |   |   |   |
| D2 | Picking another moves the sound at once, same place in the track; System default goes back (P9) |   |   |   |   |   |   |   |   |
| D3 | The choice is kept after a restart; with that device unplugged, the default plays |   |   |   |   |   |   |   |   |
| D4 | With no working sound device it starts and closes; note what it shows (P7) |   |   |   |   |   |   |   |   |

## 10. Windows

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| W1 | G and E hide and show the equaliser and playlist; they dock and move with the main window |   |   |   |   |   |   |   |   |
| W2 | Windows snap to each other when dragged close |   |   |   |   |   |   |   |   |
| W3 | The window with the keyboard has the lit title bar; clicking another moves it |   |   |   |   |   |   |   |   |
| W4 | Windowshade (Ctrl+W, button, double click) for all three; docked windows follow; kept after a restart |   |   |   |   |   |   |   |   |
| W5 | Always on top (Ctrl+A in the main window, or the menu); kept after a restart |   |   |   |   |   |   |   |   |
| W6 | Minimise and restore: everything comes back whole |   |   |   |   |   |   |   |   |
| W7 | Resize the playlist by its corner |   |   |   |   |   |   |   |   |
| W8 | Size... (100%, 200%, ...): sharp, sensible positions, main window keeps the keyboard |   |   |   |   |   |   |   |   |
| W9 | Color...: every window follows |   |   |   |   |   |   |   |   |
| W10 | Two monitors: windows on the second one come back there after a restart |   |   |   |   |   |   |   |   |

## 11. Skins

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| K1 | A classic `.wsz` skin: every window uses it, including windowshade bars and inactive title bars |   |   |   |   |   |   |   |   |
| K2 | Back to the default skin |   |   |   |   |   |   |   |   |
| K3 | `--skin file.wsz`, and opening a `.wsz` as a file |   |   |   |   |   |   |   |   |

## 12. Streams (network)

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| T1 | Ctrl+L, `http://ice1.somafm.com/groovesalad-128-mp3`: plays; the song title shows and changes |   |   |   |   |   |   |   |   |
| T2 | The same at `https://` (expected to fail on 95, 98 and XP) |   |   |   |   |   |   |   |   |
| T3 | AAC: `http://ice1.somafm.com/groovesalad-128-aac` |   |   |   |   |   |   |   |   |
| T4 | Opus and Ogg: `https://radio.plaza.one/opus`, `https://radio.plaza.one/ogg` |   |   |   |   |   |   |   |   |
| T5 | HLS: `https://stream.radiofrance.fr/fip/fip.m3u8` |   |   |   |   |   |   |   |   |
| T6 | A station's `.pls`: `playlists/radio-somafm.pls` |   |   |   |   |   |   |   |   |
| T7 | Pause 10 s and resume; Stop and Play again |   |   |   |   |   |   |   |   |
| T8 | Network unplugged while playing: an error, no hang; plugged back, Play works |   |   |   |   |   |   |   |   |

## 13. Audio CDs (a drive and a disc)

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| C1 | "Play audio CD" adds and plays the tracks, with names if the disc is known online |   |   |   |   |   |   |   |   |
| C2 | Seeking, next and previous on a CD |   |   |   |   |   |   |   |   |
| C3 | `cd-image/borodin.cue` plays as three named tracks, with no gap between them |   |   |   |   |   |   |   |   |

## 14. Desktop

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| H1 | Opening a file from the file manager plays it in the running player (no second one) |   |   |   |   |   |   |   |   |
| H2 | Enqueue (right-click entry or `--enqueue`) adds without interrupting |   |   |   |   |   |   |   |   |
| H3 | Several files opened at once all arrive in one player |   |   |   |   |   |   |   |   |
| H4 | Media keys work with another program in front; Bluetooth headphone buttons too |   |   |   |   |   |   |   |   |
| H5 | The media overlay (Windows 10/11) shows the track and works | – | – | – |   | – | – | – | – |
| H6 | The desktop's media controls (MPRIS) show the track and work | – | – | – | – |   |   |   |   |
| H7 | Logging out or shutting down with it open: the next start has the playlist and settings |   |   |   |   |   |   |   |   |

## 15. Endurance

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| N1 | An hour of playback (a long list, or the IT module on repeat): no glitches, memory level |   |   |   |   |   |   |   |   |
| N2 | CPU low while playing with all windows; near zero when stopped |   |   |   |   |   |   |   |   |

## 16. Removing it

| # | Check | 95 | 98 | XP | 11 | Debian | Ubuntu | Fedora | Mint |
|---|---|---|---|---|---|---|---|---|---|
| X1 | Uninstall (Windows: Control Panel or Settings; Linux: package manager): program, shortcuts, associations go; settings stay |   |   |   |   |   |   |   |   |

## Problems

| # | System | What I did, what I saw |
|---|---|---|
| | | |

## Per system

**Windows 95, 98:** the 32-bit build. `https://` streams are not expected to
work. File names outside the system code page are out of reach (U1 to U3);
U4 checks that titles in any script still show. CDs go through ASPI (`wnaspi32.dll`). Typing in jump to file covers
the system code page only. On 95, check the plain system without updates
too, since the build is meant to start there.

**Windows XP:** the 32-bit build; `https://` streams are not expected to
work; the CD drive is used directly.

**Windows 11:** both builds; the 64-bit installer is the main one. WASAPI
device names (section 9) and the media overlay (section 14).

**Debian 13:** the `.deb`, and the portable tar.gz. Whichever desktop you
use; note it above.

**Ubuntu 26.04 LTS:** the `.deb`. The newest Ubuntu, and GNOME there has
no X11 session any more, so the player runs through XWayland: check
windows, focus, snapping and menus there with particular care.
(On Wayland, a click into a native Wayland window does not close an open
popup menu: a known limitation, not a failure.)

**Fedora:** the `.rpm`, the only check of that package. GNOME on Wayland,
and the newest libraries of the set.

**Linux Mint:** the `.deb`, on Cinnamon, a plain X11 desktop. One of the
most popular desktop distributions, and the one closest to what people
coming from Windows use. Note which Ubuntu it is built on: Mint 22.x uses
Ubuntu 24.04, which then covers that release's older libraries.
