# Using Amplitude

The command line, keyboard, settings and skins in detail. For building and
for how the code works, see `DEVELOPMENT.md`.

## Running it

    amplitude [--scale N|auto] [--skin file.wsz|default] [--enqueue] [--version] [file|folder...]

By default the windows are drawn at 1.2 times their native 275x116 size,
multiplied by the desktop's display scaling (120% on an unscaled desktop,
150% at 125%, 240% at 200%). To change that, right-click the player and pick
a size from "Size..."; the choice is remembered, and "Automatic" returns to
the default. (`--scale 2` and `--scale auto` do the same from the command
line.)

The built-in skin and all titles are drawn directly at the final resolution,
so they stay sharp at any factor. Classic `.wsz` skins are bitmaps: they are
pixel-perfect at whole factors (1, 2, 3) and slightly softened in between,
with the title and playlist text still sharp. Arguments
can be audio files, playlists (`.m3u`, `.m3u8`, `.pls`) or folders (added
recursively, in name order). Started without files, Amplitude brings back the previous playlist; started
with files, it starts a new playlist with them, as Winamp does, and the old
one is not kept.

`--version` (or `-v`) prints the version (on Linux; on Windows the player
has no console to print to). Any other argument that starts with `-` and is
not a file or folder is refused with the usage line, so that a mistyped
option never starts a playlist of its own.

Only one player runs at a time: starting Amplitude again hands its files to
the running one, which plays the first of them, or with `--enqueue`
puts them in the play queue (see below), to play after the current track.
A file that is already in the playlist is not added again either way.
Starts that come within half a second of each other count as one request, so
opening a selection of files from a file manager that starts the program
once per file plays the first and adds the rest. In KDE's file manager the
package adds "Enqueue in Amplitude" to the right-click menu of audio files
and folders; on Windows the installer adds the same entry.

Files, folders and `.wsz` skins can also be dragged onto the windows.
Dropping on the playlist only adds; dropping elsewhere also starts playing.
Right-click any window, or click the cog button in the main window, for the menu: open files or a folder, show or hide
the equaliser and playlist, keep the player above other windows ("Always
on top", which is remembered), double the size, shuffle, repeat, and choose
a skin, a size or a colour; and "Stop after current" and "Stop with
fade-out", as below.

**Stopping.** Ctrl+V stops playback when the current track ends, at the
track that would have come next, so that Play goes on from there; the
title display says whether it is on, and pressing it again (or Stop)
calls it off. Shift+V fades the sound out over a second and a half and
stops.

The main window's name in the taskbar and the window switcher follows the
track, as Winamp's does: "3. Artist - Title - Amplitude", with
"[Paused]" or "[Stopped]" after it.

The five small letters left of the time (Winamp's
"clutter bar") work as they did there: O opens that menu, A switches
"Always on top", I shows the file info of the current track, D switches
double size, and V opens a menu of visualiser modes. A and D are lit while
their setting is on.

| Key        | Action          |
|------------|-----------------|
| Z          | Previous track  |
| X          | Play            |
| C          | Pause / resume  |
| Space      | Play / pause    |
| V          | Stop            |
| Ctrl+V     | Stop after the current track (again: no longer) |
| Shift+V    | Stop with fade-out |
| B          | Next track      |
| L          | Open files and play them (in the playlist: add them) |
| Shift+L    | Open a folder and play it (in the playlist: add it) |
| S          | Toggle shuffle  |
| R          | Repeat: off, the list, one track |
| J, Ctrl+J  | Jump to file    |
| G          | Show/hide equaliser |
| E          | Show/hide playlist  |
| Ctrl+A     | Always on top (in the playlist: select all) |
| Ctrl+D     | Double size     |
| Ctrl+T     | Time played / time left |
| Alt+3      | File info (in the playlist: of the highlighted track) |
| Ctrl+W     | Windowshade mode for the window in front |
| Left/Right | Seek 5 seconds  |
| Up/Down    | Volume          |
| Number pad | With Num Lock on, as in Winamp: 4 5 6 previous, play, next; 7 and 9 seek; 8 and 2 volume; 1 and 3 ten tracks back or on; 0 open file |

**Time.** A click on the time (or Ctrl+T) switches between the time played and the time
left (shown with a minus sign), in the normal and the shaded window. The
choice is remembered. A station, which has no length, always shows the time
played.

**Repeat.** The repeat button (and R, and the menu entry) steps through
three settings: off, repeat the whole list, and repeat one track, which the
button shows with a "1" in its loop. While one track is repeated, the next and
previous buttons still move through the list.

**Shuffle.** With shuffle on, every track in the list plays once, in a random
order. With repeat off, playback stops after the last of them; with the whole
list repeated, a new random order starts. Next always moves on, starting a new
round when all tracks have played, and Previous steps back through the tracks
that played. Switching shuffle on starts a new round from the current track.

**Media keys.** Play/pause, stop, next and previous keys work whichever
program has the keyboard, and so do the buttons of Bluetooth headphones and
the desktop's own media controls. On Linux this goes through the desktop's
media-player interface (MPRIS), which also lets the panel show what is
playing and switch shuffle and repeat; where there is none, the keys are taken from the X server
directly. On Windows 8.1 and later the player joins the system's media
overlay, which shows the title and the buttons beside the volume when it
changes, on the lock screen and in the taskbar's quick settings; the keys
then go to whichever player the overlay shows. On older Windows they are
registered as system-wide hot keys.

While the volume, balance, seek or an equaliser slider is held, the title
display shows its value ("Volume: 75%", "Balance: 20% left", "Seek: 1:23 /
3:42 (37%)", "EQ: 1 kHz: +4.5 dB") in place of the track name. A volume
step from the arrow keys or the mouse wheel shows the volume there for a
second.

In the playlist window: Up/Down move the selection (Page Up/Down a window's
worth, Home/End to the first and last track), Enter plays it, Delete
removes the selected tracks, a double click plays a track and the mouse
wheel scrolls. Ctrl+click toggles a track, Shift+click selects a range and
Ctrl+A selects everything. Drag the bottom right corner to resize.
Winamp's playlist keys work too: L adds files, Shift+L or Insert a
folder; Ctrl+N starts a new list, Ctrl+O opens one, Ctrl+S saves it;
Ctrl+I inverts the selection and Ctrl+Delete crops to it; Ctrl+R reverses
the list and Ctrl+Shift+R shuffles it; Ctrl+Shift+1, 2 and 3 sort it by
title, by file name, and by folder and file.
To reorder, drag the selected tracks up or down (held past the top or
bottom, the list keeps scrolling, faster the further out), or press
Alt+Up/Alt+Down to move them a row at a time;
they keep their order and the gaps between them, and what is playing
plays on.
The ADD button offers "Add files..." (several can be picked at once) and
"Add folder...", which adds every audio file in the folder and all its
subfolders, in name order.

The other buttons along the bottom each open a menu too:

| Button | Menu |
|--------|------|
| REM    | Remove selected, Crop to selected, Remove missing files, Remove all |
| SEL    | Select all, Select none, Invert selection |
| MISC   | Sort by title, by file name, or by folder and file; Reverse list; Randomize list; Queue selected to play next; Clear queue |
| LIST   | New list, Open list..., Save list... (as `.m3u8`) |

**Streams.** Internet radio stations and audio files on a web server play
like any other entry. Give the address to "Open location..." (Ctrl+L, or in
the menu; the address is edited as in any text box, with the mouse, Shift
and the arrows, Ctrl+Left/Right to move by words, and Ctrl+A, C, X and V), to "Add location..." in the playlist's ADD menu,
or on the command line; or open or drop the `.pls` or `.m3u` file a station
offers. The playlist shows the station's name once it has connected, and
the title display shows the song the station says it is playing. While a
stream connects or refills its buffer the display says "Buffering...".
A stream has no length and cannot be wound; pausing keeps a few seconds
buffered, and Stop followed by Play connects afresh. When the connection
to an MP3 or AAC station drops, the player calls it again by itself, up to
four times over about eight seconds, while it plays out what it has and
then shows "Buffering..."; only then does it give up and move on. (An Ogg
station, or a file on a web server, ends there as before.) Stations sending MP3,
AAC (including AAC+), Ogg Vorbis or Opus work, as do HLS streams (addresses
ending in `.m3u8`) and MP3, FLAC and Ogg files on a web server. Not
supported: encrypted HLS streams, FLAC in Ogg, `.m4a` and WAV files on the web, and
the long-abandoned Windows Media and RealAudio streams. Given the address
of an HLS video, the player plays its sound. Secure
(`https`) addresses use the system's own encryption: OpenSSL on Linux, and
on Windows whatever that version of Windows provides, which on XP and
older is too old for many of today's servers. If a stream cannot be
played, the title display says why; "File info..." in the track's
right-click menu shows the reason in full, with any error number. A reason
starting with "HTTPS:" is about a secure connection, which may have been
used even for an `http` address if the station sent the player on to a
secure one. If it mentions a certificate, first check the computer's date.

**Opening files.** Tracks are opened in the background, so the windows keep
working while a file takes its time: a long MP3 (whose length is found by
reading all of it), a CD spinning up, a network drive waking, a damaged
file. If that takes more than a moment, the title display says
"Opening...". A file that turns out not to play shows "CANNOT PLAY" and,
if the list came to it by itself, is passed over. "File info..." likewise
shows "..." while it looks into a file.

**Audio CDs.** "Play audio CD" in the menu adds the tracks of the disc in
the drive to the playlist and starts the first; "Add audio CD" in the
playlist's ADD menu only adds them. The installed player is also offered
by the system when a disc is put in: in the AutoPlay window of Windows XP
and later ("Play audio CD using Amplitude") and in the right-click menu of
the drive, and on Linux in the desktop's own popup or its settings for
removable media. On Windows 95, 98 and Me it starts by itself when an audio
CD is put in, in place of the Windows CD Player. The tracks are named "CD
Track 01" and so on at first, and they play, seek and follow one another
without gaps like files. A moment later the names of the songs replace those, if they
can be found. Some discs carry them themselves ("CD-Text"), and those are
used first, on every system and without the internet. Otherwise the disc
is looked up in MusicBrainz, a public database on the internet: for that
the player sends it the positions of the tracks on the disc, which is what
identifies an album, and nothing else. "Look up CD names online" in the
playlist's MISC menu turns the asking off. (It needs a secure connection,
so it does not work on Windows XP and older.) The sound is read off the
disc digitally, so the drive needs no cable to the sound card. On Linux
your user must be allowed to read the drive, which desktop systems arrange
by themselves; on Windows 2000 and later it just works, and in Explorer a
track ("Track03.cda") can also be opened, with a double click if the
installer was told to open audio files with Amplitude, or dropped on the
player.
On Windows 95, 98 and Me it goes through ASPI (`wnaspi32.dll`), which
works best with the version that CD writing programs of the time, such as
Nero or Adaptec's, installed; very old drives that cannot deliver sound
digitally will not play. An image of a disc plays too: open
or drop its `.cue` file, provided the image is one raw `.bin` file.

**Play queue.** To hear something next without changing the list, queue
it: select tracks in the playlist and press Q (or MISC, "Queue selected to
play next"), or in jump to file use the ENQUEUE button, Ctrl+Q or Shift+Enter on a match. Queued tracks
show their place as `[1]`, `[2]`, ... and are played in that order as soon
as the current track ends, before shuffle or list order continues. Doing the same again takes a track back out; "Clear queue" empties it. The
queue is not saved when the player closes.

Next to them are a small set of transport controls (previous, play, pause,
stop, next, open), the length of the selected tracks over the length of the
whole list, and the position in the current track.

Jump to file opens a search box over the playlist: type any words from a
title (case and accents do not matter), move with Up/Down (and Page Up/Down,
Home/End), the mouse wheel or the scrollbar, which is there when the matches
do not all fit, and press Enter to play the highlighted track or Esc to cancel.
The search text is edited as the address in "Open location..." is, except that
Home and End move in the list.

Click the visualiser to switch between spectrum analyser, oscilloscope and
off. Tracks follow each other without a gap.

In the equaliser, PRESETS lists the ready-made settings, then your own; a
click loads one. Above them, "Load EQF file..." opens a preset saved by
Winamp or another player. Save has "New preset...", which
asks for a name, then your own presets, to save over one of them, and
"To EQF file..." to write the current setting to a file of its own. Delete
removes one of your own. Loading one of your own or an EQF file sets the
preamp too. Your presets are kept in `amplitude.q1`, next to the settings
(below); it is in the format of Winamp's `winamp.q1`, so a copy of that
file renamed to `amplitude.q1` brings your Winamp presets along. Clicking the
"0" label left of the sliders resets everything to flat; "+12" and "-12" set
all bands to the maximum or minimum. With AUTO on, each track that starts
gets the preset matching its genre tag (Rock, Pop, Classical, Techno, ...);
tracks without a recognisable genre leave the sliders as they are.

**ReplayGain** evens out loudness between tracks and albums, using the
values a ReplayGain scanner (foobar2000, mp3gain, loudgain, Picard, ...)
wrote into the files. It is off at first; "ReplayGain..." in the menu
offers "Track gain", which brings every track to the same loudness, and
"Album gain", which does the same for whole albums and keeps the
difference between quiet and loud tracks on one. A track with only the
other kind of value uses that one; one with none plays as it is. A track
is never made so loud that it would clip: without a peak value in its
tags, it is only ever made quieter. The values are read from ID3v2 and
APEv2 tags (MP3), Vorbis comments (FLAC, Ogg Vorbis, Opus, including
Opus's own `R128_` gains) and MP4 (AAC). Streams and CDs carry none.

**Output device.** "Output device..." in the menu lists the sound devices
the system offers. Picking one moves playback there at once, at the same
place in the track; "System default" (the setting at first) follows
whatever the system uses. The choice is remembered by the device's name;
if that device is missing at the next start, the default plays instead,
and the choice comes back into effect when it is there again. If the device
goes away while playing (USB or Bluetooth headphones unplugged or out of
range), playback moves on to the default device; if there is none at all,
it stops. Without any device nothing plays and the title says "NO AUDIO
DEVICE"; Play looks for one again every time.

Drag a window by its title bar; the main window and the equaliser can also
be dragged by any spot that is not a button or slider, as in Winamp.
Windows snap to each other and to the edges of the screen (of the monitor
they are on, leaving out the taskbar or panels), and windows docked to the
main window move along with it. On Linux with several monitors, panels are
left out on the primary monitor only.

**Double size.** Ctrl+D, the D of the clutter bar, or "Double
size" in the menu draws everything at twice the size chosen under Size (or
the automatic size), up to 400%, and back. It is remembered.

The title bar of the window that has the keyboard is lit; the others are
shown dimmed, as the skin draws them.

**Windowshade mode.** The button left of a window's close button, a double
click on its title bar, or Ctrl+W rolls the window up to a thin bar, and
back. Windows docked below it move up with it. The main window's bar keeps
the transport controls, the time, a small visualiser and a position bar;
the equaliser's keeps volume and balance; the playlist's shows the current
track, and its width can still be changed with the grip left of its
buttons. Each window's mode is remembered.

## Settings

Volume, balance, shuffle, repeat, equaliser, skin, colour, scale, double size, window layout and
the playlist are saved on exit and restored on the next start (your
equaliser presets, in `amplitude.q1`, as soon as you save one):

- Linux: `$XDG_CONFIG_HOME/amplitude/` (normally `~/.config/amplitude/`)
- Windows: `%APPDATA%\Amplitude\`, or next to `amplitude.exe` on systems
  without that folder (Windows 9x).

**Paths in playlists.** A saved playlist names the tracks that lie in its own
folder, or in folders below it, by their path from there
(`Album/01 Song.mp3`), and everything else by its full path. So a list
saved next to the music it is about keeps working when that folder is
moved, renamed or copied to another computer, Windows or Linux. The same
goes for the playlist the player remembers between runs, which matters
for a portable copy with the music beside it on the same stick.

**Playlist files.** Lists saved by Winamp and most other players open as
they are, `.m3u` and `.pls` alike, whether written in UTF-8 or in the old
Windows code page. Amplitude saves `.m3u8`: the same in UTF-8, the
standard for it, so names in any language survive. Lists are saved in
the extended form, with each track's title and length, so a long list
comes back at once without every file being read; when a track starts,
its title is refreshed from the file's own tags.

For a portable install, on either system, create an empty `amplitude.ini`
next to the program and everything stays in that folder. The portable
downloads come with that file already in place. Where the folder cannot
be written to, the player falls back to the usual place. A portable copy
is a player of its own: it runs beside an installed one without the two
handing files to each other.

`--scale` and `--skin` given on the command line are remembered;
`--scale auto` and `--skin default` undo them.

## Colour

The built-in look takes its colour from one setting: text, digits, the
visualiser, slider marks and the logo all follow it, in shades worked out
from the colour you pick. "Color..." in the right-click menu offers light
blue (the default), green, amber, yellow, red, pink, violet and white.

Any other colour can be set by editing `color=#RRGGBB` in `amplitude.ini`
while the player is closed. Classic skins keep their own artwork; the colour
then only affects the parts a skin does not provide. The application icon does
not change.

## Titles

Artist and title come from the file's tags (ID3v1/v2, Vorbis comments in
FLAC/Ogg/Opus, MP4 metadata, module names), falling back to the file name.

Text is Unicode throughout. The font (DejaVu Sans Mono Bold) is built in,
covering Latin (with all European accents), Greek and Cyrillic, so the same
titles display on every system, including ones with no Unicode fonts of their
own. Text is drawn with smooth edges, at exactly the size the magnification
asks for. Scripts the font lacks (Chinese, Japanese, Korean, Arabic, Hebrew,
...) show a placeholder per character. In the main window a classic skin's
own lettering is used when it can spell the title and the magnification is a
whole factor; otherwise the built-in font takes over in the skin's text
colour.

The font data in `src/outline_data.c` is generated by `make fonts`.

## Skins

Amplitude loads classic 2.x skins (`.wsz` archives). Pick one with "Load
skin..." under "Skins..." in the menu, pass one with `--skin`,
list a `.wsz` file among the arguments, drop one on the player, or pick one
from the right-click menu. Each skin loaded is copied to the `skins` folder
inside the settings directory, and the menu lists the skins there: one
stays in it after switching to another, and even if the original file is
gone. Skins can also be put into that folder by hand; to take one out of
the menu, delete its file there.
Jump to file, open location, save preset, file info and About use the skin
too, if it has the pictures for such windows (`gen.bmp` and
`genex.bmp`); many older skins do not. The menus take the colours of the
skin's lists.
Parts a skin does not provide fall back to the built-in look. A skin
that shapes its windows (rounded or cut-away corners, in its
`region.txt`) gets those shapes for the main window and the equaliser,
normal and shaded, as in Winamp; clicks on the cut-away parts go to what
is behind. No third-party skins are bundled.
