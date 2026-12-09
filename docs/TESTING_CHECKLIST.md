# Testing checklist

A by-hand pass over everything the player does, for each system it is
released for. Make a copy of this file per system and per version (say
`checklist-0.2.11-xp.md`), tick what works, and write down what does not,
with what you did and what you saw.

The sample files come from the test samples folder (see its `SOURCES.md`;
it is kept outside the repository). Copy the whole folder to the machine
under test: the playlists in it use relative paths.

`docs/WINDOWS_TESTING.md` has more detailed Windows steps (P8, P9 and so
on); the ones marked with such a number here are described there in full.

```
Version:
System (and 32/64-bit):
Desktop / window manager (Linux):
Sound device:
Installed from (installer, zip, .deb, .rpm, tar.gz):
Date:
```

## 1. Installing and starting

- [ ] It installs from the download for this system (installer, `.deb`,
      `.rpm`), or unpacks (zip, tar.gz) and runs from there.
- [ ] It starts from the Start menu or desktop menu, with its icon.
- [ ] First start: main window, equaliser and playlist, docked, and the
      **main window has the keyboard** (its title bar lit, the others dimmed).
- [ ] The About window (click the logo) shows the right version.
- [ ] Closing it with the close button ends the program within a second.
- [ ] Started again, everything comes back as it was left: window
      positions, which windows are shown, volume, equaliser, playlist.
- [ ] Portable copy (zip or tar.gz, with its empty `amplitude.ini`): it
      keeps its settings in its own folder and leaves the installed
      player's settings alone.

## 2. Formats

Open each one (L, drag onto the window, or as a command-line argument).
For each: it plays and sounds right, the time runs, the length is right, a
click on the seek bar jumps there, and the title shows (from the tags, or
the file name).

- [ ] MP3: `mp3/figaro-overture.mp3`
- [ ] FLAC, 24-bit: `flac/figaro-overture.flac`, `flac/borodin-scherzo.flac`
- [ ] Ogg Vorbis: `ogg-vorbis/figaro-overture.ogg`
- [ ] Opus: `opus/filesamples-sample1.opus`, and the 12-minute
      `opus/filesamples-symphony6.opus` (seek near its end)
- [ ] AAC in M4A: `aac-m4a/samplelib-15s.m4a`
- [ ] AAC as raw ADTS: `aac-adts/samplelib-15s.aac`
- [ ] Apple Lossless: `alac/borodin-16bit-44khz.m4a` and
      `alac/figaro-60s-24bit-48khz.m4a`; file info says "MPEG-4 audio
      (Apple Lossless)" (P10)
- [ ] WAV: all five in `wav/`: 16-bit, 24-bit, 32-bit float, 8-bit mono
      22 kHz, 16-bit 96 kHz. All at the right speed and pitch.
- [ ] Modules: `modules/space_debris.mod`, `radix_-_yuki_satellites.xm`,
      `aryx.s3m`, `beyond_the_network.it`
- [ ] "File info..." in a track's right-click menu shows its format,
      sample rate, channels and bitrate, for a few of the above.
- [ ] The bitrate in the main window is plausible (about 64 for the MP3,
      far higher for FLAC and WAV).

## 3. Broken and odd files

Each must leave the player running and usable; "CANNOT PLAY: ..." in the
title is fine.

- [ ] `broken/empty.mp3`
- [ ] `broken/not-audio.ogg`
- [ ] `broken/truncated.ogg`: plays its first part, then goes on to the
      next track.
- [ ] `broken/damaged.mp3`: plays through, with glitches at most.
- [ ] `broken/flac-named.mp3`: plays (it is FLAC inside).
- [ ] The whole `broken/` folder at once, with a good file after it: the
      good file plays.

## 4. Playback

- [ ] Play, pause, stop, next and previous, by the buttons and by the keys
      Z X C V B.
- [ ] Left/Right seek 5 seconds; Up/Down change the volume; the mouse
      wheel changes the volume.
- [ ] Volume and balance sliders work, and are audible.
- [ ] Shuffle (S) and repeat (R: off, list, one track) work and show their
      lights.
- [ ] Gapless: `gapless/` (three parts of one recording, cut mid-note)
      plays with no gap or click at 0:40 and 1:20.
- [ ] Track changes between different formats are clean.
- [ ] The last track of a list plays to its very end.
- [ ] Visualiser: click it for spectrum, oscilloscope, off.
- [ ] Sound is clean with nothing else running, and while the system is
      busy (moving windows, opening programs).

## 5. Playlist

- [ ] Add files, add a folder (with subfolders), drag files and folders in.
- [ ] `playlists/mixed.m3u` opens with every entry playable.
- [ ] `playlists/extended-unicode.m3u8`: titles from the list show; the
      missing last entry does not stop playback; REM, "Remove missing
      files" removes it.
- [ ] `playlists/three.pls` opens.
- [ ] Select (click, Ctrl+click, Shift+click, Ctrl+A), remove (Delete),
      crop; SEL and REM menus.
- [ ] Reorder by dragging; holding past the top or bottom scrolls;
      Alt+Up/Alt+Down move the selection.
- [ ] MISC: sort three ways, reverse, randomise.
- [ ] Queue: Q on a selection shows [1], [2]; they play next, in order.
- [ ] LIST: save as `.m3u8`, new list, open the saved list again.
- [ ] Jump to file (J): type part of a title, Enter plays it; ENQUEUE.
- [ ] A long list (a few thousand files) loads and scrolls smoothly.

## 6. Names in other languages

- [ ] The files in `unicode/` play and their names show correctly in the
      playlist and the title (Croatian, Cyrillic, Greek; Japanese as boxes).
- [ ] The same files, with the folder itself renamed to something
      non-English.
- [ ] Jump to file: typing Cyrillic or Greek finds them (Windows NT-based
      systems and Linux; on 9x only letters of the system code page).

## 7. Equaliser

- [ ] ON turns it on and off, audibly.
- [ ] Moving sliders changes the sound; the preamp works.
- [ ] PRESETS, Load: a ready-made preset (Rock, Classical, ...) sets the
      sliders.
- [ ] Save, "New preset...": save one under a name; it appears under
      Load; Delete removes it.
- [ ] "To EQF file..." writes a file, and "From EQF file..." reads it back.
- [ ] AUTO: with tracks tagged with a genre, the preset follows the genre.
- [ ] "0", "+12", "-12" labels: flat, all up, all down.

## 8. ReplayGain

- [ ] Off (the default): `replaygain/borodin-track-12dB-album-3dB.flac`
      and `replaygain/borodin-no-tags.flac` are equally loud.
- [ ] Menu, ReplayGain..., Track gain: the tagged one is much quieter
      (12 dB) than the untagged one.
- [ ] Album gain: the tagged one is only a little quieter (3 dB).
- [ ] The choice is kept after a restart (P8).

## 9. Sound devices

- [ ] Menu, Output device... lists the system's devices, names readable.
- [ ] Picking another device moves the sound there at once, at the same
      place in the track; "System default" goes back (P9).
- [ ] The choice is kept after a restart; with that device unplugged, the
      default plays.
- [ ] With no working sound device the player still starts and can be
      closed (P7); note what it shows.

## 10. Windows

- [ ] G and E hide and show the equaliser and playlist; they dock below
      the main window and move with it.
- [ ] Windows snap to each other when dragged close.
- [ ] The window with the keyboard has the lit title bar; clicking another
      moves it.
- [ ] Windowshade (Ctrl+W, the button, double click on the title) for all
      three windows; docked windows move up; the playlist bar can still be
      resized; the mode is kept after a restart.
- [ ] Always on top (Ctrl+A in the main window, or the menu): all windows
      stay above others; kept after a restart.
- [ ] Minimise, restore: everything comes back whole.
- [ ] Resize the playlist by its corner.
- [ ] Size... in the menu (100%, 200%, ...): all windows redraw sharply,
      positions stay sensible, and the main window still has the keyboard.
- [ ] Color... in the menu: every window follows.
- [ ] With two monitors: windows can live on the second one and come back
      there after a restart.

## 11. Skins

- [ ] Load a classic Winamp `.wsz` skin (Skins..., Load skin...); every
      window uses it, including windowshade bars and inactive title bars.
- [ ] Back to the default skin.
- [ ] Start with `--skin file.wsz`, and by opening a `.wsz` as a file.

## 12. Streams *(needs the network)*

- [ ] Open location (Ctrl+L): `http://ice1.somafm.com/groovesalad-128-mp3`
      plays, and the song title shows and changes.
- [ ] The same at `https://` (on XP and older this is expected to fail).
- [ ] AAC: `http://ice1.somafm.com/groovesalad-128-aac`
- [ ] Opus: `https://radio.plaza.one/opus`; Ogg Vorbis: `https://radio.plaza.one/ogg`
- [ ] HLS: `https://stream.radiofrance.fr/fip/fip.m3u8`
- [ ] A station's `.pls`: `playlists/radio-somafm.pls`
- [ ] Pause for ten seconds and resume; Stop and Play again.
- [ ] Unplug the network while playing: an error, no hang; plug back in,
      Play works.

## 13. Audio CDs *(needs a drive and a disc)*

- [ ] "Play audio CD" adds and plays the disc's tracks, with names if the
      disc is known online.
- [ ] Seeking, next and previous on a CD.
- [ ] The disc image `cd-image/borodin.cue` plays as three tracks named
      "Scherzo, part one/two/three", with no gap between them.

## 14. Single instance and the desktop

- [ ] With the player running, opening a file from the file manager plays
      it in the same player (no second one).
- [ ] "Enqueue" (`--enqueue`, or the right-click menu entry) adds without
      interrupting what plays.
- [ ] Several files selected and opened at once all arrive in one player.
- [ ] Media keys (play/pause, next, previous, stop) work with another
      program in front; Bluetooth headphone buttons too.
- [ ] Linux: the desktop's media controls (MPRIS) show the track and work.
      Windows 10/11: the media overlay shows the track and works.
- [ ] Logging out or shutting down with the player open: on the next start
      the playlist and settings are as they were.

## 15. Endurance

- [ ] An hour or more of playback (a long list, or `beyond_the_network.it`
      on repeat): no glitches, memory stays level.
- [ ] CPU use while playing with all windows open is low; near zero when
      stopped.

## 16. Removing it

- [ ] Uninstall (Windows: Settings or Control Panel; Linux: the package
      manager): the program, shortcuts and file associations go; the
      settings folder stays (expected).

## Per system

**Windows 95/98/Me:** the 32-bit build. Stream addresses with `https://` are
not expected to work. CDs go through ASPI (`wnaspi32.dll`). Typing in jump
to file covers the system code page only.

**Windows XP:** the 32-bit build; `https://` streams are not expected to work.

**Windows 10/11:** both builds; the 64-bit installer refuses 32-bit Windows.
Check the media overlay (section 14) and WASAPI device names (section 9).

**Linux:** check under X11 and, if available, a Wayland desktop (it runs
through XWayland there); `.deb` on Debian/Ubuntu, `.rpm` on Fedora, and the
portable tar.gz anywhere. On Wayland, clicking a native Wayland window does
not close an open popup menu (a known limitation).
