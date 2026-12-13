#!/bin/sh
# End-to-end test of the real player: starts it with scratch settings,
# drives it with synthetic input (tests/drive.c) and checks its windows and
# the settings it saves on exit.
#
#   tests/gui_test.sh <amplitude> <drive> <mkwav>      (or: make test-gui)
#
# Needs an X display. The test player uses its own settings directory, which
# also makes it a separate instance from any player already running, and the
# driver only touches windows of the process started here. It plays digital
# silence, so nothing is heard.
set -u
PLAYER=$(realpath "$1"); DRIVE=$(realpath "$2"); MKWAV=$(realpath "$3")

WORK=$(mktemp -d /tmp/amplitude-gui-XXXXXX)
export XDG_CONFIG_HOME="$WORK/config"
export AMPLITUDE_NULL_AUDIO=1       # with no sound device (a build server), play to nowhere
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
M3U="$XDG_CONFIG_HOME/amplitude/amplitude.m3u8"
failed=0
DRIVE_PID=

cleanup() {
    [ -n "$DRIVE_PID" ] && kill "$DRIVE_PID" 2>/dev/null
    rm -rf "$WORK"
}
trap cleanup EXIT

# ok <description> <command...>: runs the command and reports
ok() {
    what=$1; shift
    if "$@" >/dev/null 2>&1; then echo "ok    $what"; else echo "FAIL  $what"; failed=1; fi
}
setting() { grep -qx "$1" "$INI"; }
tracks() { [ "$(grep -vc '^#' "$M3U")" -eq "$1" ]; }     # the lines that are not #EXTM3U, #EXTINF

start() {       # start <player arguments...>
    "$PLAYER" "$@" 2>"$WORK/stderr" &
    DRIVE_PID=$!
    export DRIVE_PID
    sleep 1.2
}
# Waits for the player to exit, for at most 20 seconds: one that does not
# (a click that missed the close button, say) is a failure, not a test run
# that hangs until CI gives up on it.
wait_player() {
    tries=0
    while kill -0 "$DRIVE_PID" 2>/dev/null && [ $tries -lt 200 ]; do
        sleep 0.1
        tries=$((tries + 1))
    done
    if kill -0 "$DRIVE_PID" 2>/dev/null; then
        echo "FAIL  the player did not exit; stopped"
        failed=1
        kill -KILL "$DRIVE_PID" 2>/dev/null
    fi
    wait "$DRIVE_PID" 2>/dev/null
    DRIVE_PID=
}
quit() {        # clicks the close button (main window at 100%: 268,7) and waits
    "$DRIVE" click 0 268 7 0 >/dev/null
    wait_player
}
drive() { "$DRIVE" "$@" || failed=1; }

# A small library: two albums, a nested folder, a Unicode name, non-audio files.
mkdir -p "$WORK/music/Album A" "$WORK/music/Album B/CD2" "$WORK/more" "$WORK/bin"
"$MKWAV" "$WORK/music/Album A/01 alpha.wav" 30 440 0
"$MKWAV" "$WORK/music/Album A/02 Šećer.wav" 30 440 0
"$MKWAV" "$WORK/music/Album B/01 gamma.wav" 30 440 0
"$MKWAV" "$WORK/music/Album B/CD2/01 delta.wav" 30 440 0
"$MKWAV" "$WORK/more/extra one.wav" 30 440 0
"$MKWAV" "$WORK/more/extra two.wav" 30 440 0
echo notes > "$WORK/music/Album A/notes.txt"
echo cover > "$WORK/music/cover.jpg"

# Stands in for the desktop's file dialogs with fixed answers, and notes
# what it was asked.
cat > "$WORK/bin/zenity" <<FAKE
#!/bin/sh
echo "\$*" | tr "\n" " " >> "$WORK/dialogs"; echo >> "$WORK/dialogs"
case "\$*" in *--directory*) echo "$WORK/more" ;; *) echo "$WORK/more/extra one.wav" ;; esac
FAKE
chmod +x "$WORK/bin/zenity"
PATH="$WORK/bin:$PATH"

echo "--- start with a folder: recursive add, layout, docking"
start --scale 1 "$WORK/music"
# The main window starts with the keyboard, though the playlist appeared
# last: its title bar turns inactive only when another window takes it.
drive title 0  focus 2  sametitle 0 no  focus 0
# A first run shows all three windows, docked; G and E hide and show two of them.
drive size 0 275 116  size 1 275 116  below 0 1  size 2 275 232  below 1 2  hidden 3
drive key 0 g 0  hidden 1  key 0 e 0  hidden 2
drive key 0 g 0  size 1 275 116  below 0 1
drive key 0 e 0  size 2 275 232  below 1 2
drive mark 0  mark 2  drag 0 100 5 60 40  moved 0 60 40  moved 2 60 40  below 0 1  below 1 2
# Brought within a few pixels of the screen's left edge, the windows snap to
# it, docked ones along; a drag further than the snap distance leaves it.
drive nearleft 0 6  atleft 0  below 0 1  below 1 2
drive mark 0  drag 0 100 5 40 0  moved 0 40 0  below 0 1

echo "--- playlist: resize, selection, removal"
drive drag 2 268 225 50 58  size 2 325 290
# Playlist rows are 10 high below the 14-high title bar (2 of padding):
# row n (from 0) is centred at y = 21 + 10 * n.
drive click 2 100 31 0  click 2 100 41 1  key 2 Delete 0         # rows 2 and 3 (shift-click), delete

echo "--- menus: right click, outside click closes, ADD > folder"
drive rclick 0 50 50 500 300  popup yes  menu 400 5  popup no
drive click 0 225 97 0  popup yes  menu 400 5  popup no           # the cog opens the same menu
# Turning to another program closes the menu: under Wayland the click there
# is never reported to the player, only the loss of focus is.
drive focus 0  rclick 0 50 50 500 300  popup yes  unfocus  popup no
# Minimised, the player stops painting; it must come back whole and alive.
drive click 0 248 7 0  hidden 0  wait 700  restore 0  size 0 275 116  rclick 0 50 50 500 300  popup yes  menu 400 5  popup no

echo "--- about: a click on the logo opens it, Escape closes it"
drive hidden 4  click 0 255 96 0  size 4 250 138  key 4 Escape 0  hidden 4
drive click 2 24 268 0  popup yes  menu 30 21  wait 600  popup no
# REM, SEL, MISC and LIST each open a menu; a click outside closes it again
drive click 2 53 268 0  popup yes  menu 400 5  popup no
drive click 2 82 268 0  popup yes  menu 400 5  popup no
drive click 2 111 268 0  popup yes  menu 400 5  popup no
drive click 2 289 268 0  popup yes  menu 400 5  popup no

echo "--- equaliser: preset, then reset with the 0 label"
# PRESETS, then Rock (the 14th, after "Save...", "Load EQF file..." and a separator)
drive click 1 230 24 0  popup yes  menu 30 208  popup no  click 1 50 68 0

echo "--- drag and drop onto the playlist, jump to file"
drive drop 2 "file://$WORK/music/Album%20A/01%20alpha.wav"
drive key 0 j 4  size 3 275 232  key 3 d 0  key 3 e 0  key 3 l 0  key 3 Return 0  hidden 3
drive key 0 v 0

echo "--- a second start hands its file to the running player"
"$PLAYER" --enqueue "$WORK/more/extra two.wav"
ok "the second instance exited at once" test $? -eq 0
echo "--- options: the version, and one unknown that must not become a track"
ok "--version prints the version" sh -c "'$PLAYER' --version | grep -q '^Amplitude [0-9]'"
"$PLAYER" --bogus 2>/dev/null
ok "an unknown option is refused" test $? -eq 2
sleep 0.5
quit

echo "--- what was saved"
# 4 from the folder - 2 deleted + 2 from ADD folder + 1 dropped (the one
# enqueued was there already)
ok "playlist has 5 tracks" tracks 5
ok "nested folders were searched" grep -q "CD2/01 delta.wav" "$M3U"
ok "non-audio files were skipped" sh -c "! grep -q -e notes.txt -e cover.jpg '$M3U'"
ok "jump to file chose 'delta'" setting "track=1"
ok "playlist size saved" sh -c "grep -qx pl_w=325 '$INI' && grep -qx pl_h=290 '$INI'"
ok "equaliser was reset to flat" setting "eq=0,0,0,0,0,0,0,0,0,0,0"
ok "window layout saved" sh -c "grep -qx eq_visible=1 '$INI' && grep -qx pl_visible=1 '$INI' && grep -qx eq_y=116 '$INI'"
# Every message of the player's own starts with "amplitude:". Anything else
# on stderr comes from the system's sound libraries, which complain there
# when the machine has no sound device (a build server); it is shown, for
# the record, but is not a failure.
ok "the player reported no errors" sh -c "! grep -q '^amplitude:' '$WORK/stderr'"
if [ -s "$WORK/stderr" ]; then echo "      (stderr had:)"; sed 's/^/      /' "$WORK/stderr" | head -20; fi

echo "--- a file dialog starts in the folder of the last choice"
export XDG_CONFIG_HOME="$WORK/config-dialog"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
rm -f "$WORK/dialogs"
start --scale 1
drive key 0 l 0  wait 500  key 0 l 0  wait 500
quit
ok "the first has no folder to start in" sh -c "sed -n 1p '$WORK/dialogs' | grep -qv -e --filename"
ok "the second starts in the first one's" sh -c "sed -n 2p '$WORK/dialogs' | grep -q -e '--filename=$WORK/more/ '"
ok "the folder was saved" setting "dialog_dir=$WORK/more"
start
drive key 0 l 0  wait 500
quit
ok "it is where the first starts after a restart" sh -c "sed -n 3p '$WORK/dialogs' | grep -q -e '--filename=$WORK/more/ '"
sed -i "s|^dialog_dir=.*|dialog_dir=$WORK/away|" "$INI"
start
drive key 0 j 4  key 3 Escape 0
quit
ok "a folder that is away is kept" setting "dialog_dir=$WORK/away"
start
drive key 0 l 0  wait 500
quit
ok "but not started in" sh -c "sed -n 4p '$WORK/dialogs' | grep -q title && ! sed -n 4p '$WORK/dialogs' | grep -q -e --filename"

echo "--- opening plays the first new track, adding in the playlist does not"
export XDG_CONFIG_HOME="$WORK/config-open"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
M3U="$XDG_CONFIG_HOME/amplitude/amplitude.m3u8"
start --scale 1 "$WORK/music/Album A/01 alpha.wav"
drive key 0 l 1  wait 500                   # Shift+L: the folder's two
quit
ok "Shift+L added the folder" tracks 3
ok "and played it" setting "track=1"
start
drive key 2 l 1  wait 500                   # in the playlist
quit
ok "Shift+L in the playlist added the folder" tracks 5
ok "and left the track alone" setting "track=1"
start
drive rclick 0 50 50 500 300  menu 30 21  wait 500      # Open folder...
quit
ok "the menu's Open folder added it" tracks 7
ok "and played it" setting "track=5"
start
drive rclick 0 50 50 500 300  menu 30 8  wait 500       # Open files...
quit
ok "the menu's Open files added the file" tracks 8
ok "and played it" setting "track=7"

echo "--- enqueueing: into the play queue, and into the list only if new"
export XDG_CONFIG_HOME="$WORK/config-enqueue"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
M3U="$XDG_CONFIG_HOME/amplitude/amplitude.m3u8"
mkdir -p "$WORK/enqueue"
for n in 1 2 3 4 5; do "$MKWAV" "$WORK/enqueue/$n.wav" 60 440 0; done
start --scale 1 "$WORK/enqueue/1.wav" "$WORK/enqueue/2.wav" "$WORK/enqueue/3.wav"
"$PLAYER" --enqueue "$WORK/enqueue/3.wav"
"$PLAYER" --enqueue "$WORK/enqueue/5.wav" "$WORK/enqueue/3.wav"     # (3 keeps its place)
sleep 0.5
drive key 0 b 0                     # next: the first in the queue
quit
ok "a file in the list is not added again" tracks 4
ok "it was first in the queue" setting "track=2"
start --enqueue "$WORK/enqueue/2.wav" "$WORK/enqueue/4.wav"
drive key 0 b 0  key 0 b 0          # the same when that starts the player
quit
ok "the same when it starts the player: list" tracks 5
ok "the same when it starts the player: queue" setting "track=4"
export XDG_CONFIG_HOME="$WORK/config"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
M3U="$XDG_CONFIG_HOME/amplitude/amplitude.m3u8"

echo "--- restart: settings, playlist and layout come back"
start
drive size 0 275 116  size 1 275 116  size 2 325 290  below 0 1  below 1 2
quit
ok "playlist kept across the restart" tracks 5

echo "--- colour change from the menu"
start
drive rclick 0 50 50 500 300  menu 30 244  popup yes  menu 30 52  popup no     # Color... > Amber
quit
ok "colour saved" setting "color=#FFB347"

echo "--- size change while running"
start
drive rclick 0 50 50 500 300  menu 30 230  popup yes  menu 30 91  wait 500     # Size... > 200%
drive size 0 550 232  size 1 550 232  below 0 1
"$DRIVE" click 0 536 14 0 >/dev/null; wait_player
ok "size saved" setting "scale_percent=200"

echo "--- a size too large for the stack: the playlist moves beside the main window"
# First run, so all three windows are stacked. At 300% the stack is 1392
# pixels tall, more than a 1080-line screen has.
export XDG_CONFIG_HOME="$WORK/config-large"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
start --scale 1
drive rclick 0 50 50 500 300  menu 30 230  popup yes  menu 30 117  wait 800     # Size... > 300%
drive size 0 825 348  onscreen 0  onscreen 1  onscreen 2
"$DRIVE" click 0 804 21 0 >/dev/null; wait_player

echo "--- a file that cannot be played is passed over"
# Fresh settings; three files of which the middle one is recognised as Ogg
# Vorbis but is broken. Playback must reach the third and end there.
export XDG_CONFIG_HOME="$WORK/config-skip"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
mkdir -p "$WORK/skip"
"$MKWAV" "$WORK/skip/1 first.wav" 1 440 0
printf 'OggS\000\002\000\000\000\000\000\000\000\000\001\000\000\000\000\000\000\000\000\000\000\000\001\036\001vorbis and no more than this, sadly' > "$WORK/skip/2 broken.ogg"
"$MKWAV" "$WORK/skip/3 third.wav" 1 440 0
start --scale 1 "$WORK/skip"
sleep 3.5
quit
ok "playback moved past the broken file to the last track" setting "track=2"
ok "all three are still in the list" sh -c "[ \$(grep -vc '^#' '$XDG_CONFIG_HOME/amplitude/amplitude.m3u8') -eq 3 ]"

echo "--- moving tracks: Alt+Up/Down, and dragging a selection"
# Fresh settings; four tracks, the first one playing. Rows as above (row n
# at y = 21 + 10 * n); Alt is the X modifier 8, Shift 1.
export XDG_CONFIG_HOME="$WORK/config-move"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
mkdir -p "$WORK/move"
for name in 1 2 3 4; do "$MKWAV" "$WORK/move/$name.wav" 30 440 0; done
start --scale 1 "$WORK/move"
drive click 2 100 21 0  key 2 Down 8  key 2 Down 8          # 1 down twice: 2 3 1 4
drive click 2 100 21 0  click 2 100 31 1                    # select 2 and 3
drive drag 2 100 31 0 20                                    # held by 3, two rows down: 1 4 2 3
drive click 2 100 51 0  key 2 Up 8                          # a click in the selection takes 3 alone: 1 4 3 2
drive click 2 100 21 0  key 2 Down 8                        # 1, playing, down: 4 1 3 2
quit
ok "the tracks are in the order they were moved to" \
    sh -c "[ \"\$(grep -v '^#' '$XDG_CONFIG_HOME/amplitude/amplitude.m3u8' | sed 's|.*/||' | tr '\n' ' ')\" = '4.wav 1.wav 3.wav 2.wav ' ]"
ok "the playing track was followed" setting "track=1"

echo "--- dragging past the bottom of a long list scrolls it"
# 40 tracks, more than the window shows. The first (playing) is held below
# the window, without moving: only the scrolling takes it to the end.
export XDG_CONFIG_HOME="$WORK/config-scroll"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
mkdir -p "$WORK/long"
for n in $(seq -w 1 40); do "$MKWAV" "$WORK/long/$n.wav" 10 440 0; done     # longer than the test
start --scale 1 "$WORK/long"
drive click 2 100 21 0  hold 2 100 21 0 240 1500
quit
ok "the held track was carried to the end" \
    sh -c "[ \"\$(grep -v '^#' '$XDG_CONFIG_HOME/amplitude/amplitude.m3u8' | tail -1 | sed 's|.*/||')\" = 01.wav ]"
ok "and is still the one playing" setting "track=39"

echo "--- the session ends with the player open: everything is saved"
# SIGTERM, as at logout or shutdown: the playlist window is hidden first.
export XDG_CONFIG_HOME="$WORK/config-end"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
M3U="$XDG_CONFIG_HOME/amplitude/amplitude.m3u8"
start --scale 1 "$WORK/move"
drive key 0 e 0  hidden 2
kill -TERM "$DRIVE_PID"; wait_player
ok "SIGTERM: the hidden playlist was saved" setting "pl_visible=0"
ok "SIGTERM: and so was the playlist" tracks 4
# The display connection is lost (the session's display server gone).
start
drive key 0 g 0  hidden 1  killclient 0
wait_player
ok "display lost: the hidden equaliser was saved" setting "eq_visible=0"
ok "display lost: and so was the playlist" tracks 4

echo "--- a queued track plays next, ahead of list order"
export XDG_CONFIG_HOME="$WORK/config-queue"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
mkdir -p "$WORK/queue"
"$MKWAV" "$WORK/queue/1 first.wav" 5 440 0
"$MKWAV" "$WORK/queue/2 second.wav" 5 440 0
"$MKWAV" "$WORK/queue/3 third.wav" 5 440 0
start --scale 1 "$WORK/queue"
drive click 2 100 41 0  key 2 q 0  wait 4500                # third row of the playlist, Q; then let the first end
quit
ok "the third track followed the first" setting "track=2"

echo "--- several starts in one moment are a single request"
# What a file manager does when asked to open a selection: one start per
# file. The first of the burst plays; the others are added behind it. A
# start that comes later is a new request and plays.
export XDG_CONFIG_HOME="$WORK/config-burst"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
M3U="$XDG_CONFIG_HOME/amplitude/amplitude.m3u8"
start --scale 1 "$WORK/queue/1 first.wav"
# The start-up's own file counts as a start (MULTI_OPEN_MS, 0.5 s from when
# the player is up, not from when it was launched): wait well past it.
sleep 1.5
"$PLAYER" "$WORK/queue/2 second.wav"; "$PLAYER" "$WORK/queue/3 third.wav"; "$PLAYER" "$WORK/music/Album A/01 alpha.wav"
sleep 0.5
quit
ok "the first file of the burst plays, not the last" setting "track=1"
ok "all of them were added" tracks 4
start
sleep 0.3
"$PLAYER" "$WORK/music/Album B/01 gamma.wav"
sleep 0.5
quit
ok "a later start plays its file" setting "track=4"

echo "--- with shuffle on, previous returns to the track played before"
# First plays; third is queued, so Next goes there whatever shuffle would
# pick; Previous must then return to the first, not to the second (the one
# above the third in the list).
export XDG_CONFIG_HOME="$WORK/config-back"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
start --scale 1 "$WORK/queue"
drive key 0 s 0  click 2 100 41 0  key 2 q 0  key 0 b 0  wait 300  key 0 z 0  wait 300
quit
ok "previous went back to the first track" setting "track=0"
ok "shuffle was on" setting "shuffle=1"

echo "--- with shuffle on, Play after the last track starts a new round"
# Two tracks, long enough that the first still plays when shuffle goes on:
# the round ends on the second. Play repeats that one, and the first must
# then follow.
export XDG_CONFIG_HOME="$WORK/config-round"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
mkdir "$WORK/round"
for name in 1 2; do "$MKWAV" "$WORK/round/$name.wav" 3 440 0; done
start --scale 1 "$WORK/round"
drive key 0 s 0  wait 6500  key 0 x 0  wait 4500
quit
ok "the other track followed" setting "track=0"

echo "--- Space pauses, plays when stopped, and resumes"
# The same two tracks of three seconds. Paused in the first, it stays
# there; played (the restored list starts out stopped), paused and resumed,
# the second follows.
export XDG_CONFIG_HOME="$WORK/config-space"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
start --scale 1 "$WORK/round"
drive key 0 space 0  wait 4000
quit
ok "Space paused the first track" setting "track=0"
start
drive key 0 space 0  wait 500  key 0 space 0  wait 300  key 0 space 0  wait 4000
quit
ok "Space played and resumed it, and the second followed" setting "track=1"

echo "--- jump to file: the ENQUEUE button and Ctrl+Q"
# Highlight the third track; queue it with the button, take it back out
# with Ctrl+Q and queue it again the same way. It must then follow the first.
export XDG_CONFIG_HOME="$WORK/config-jumpqueue"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
start --scale 1 "$WORK/queue"
drive click 2 264 210 0  size 3 275 232  key 3 Down 0  key 3 Down 0  click 3 70 215 0  key 3 q 4  key 3 q 4  size 3 275 232
drive click 3 250 215 0  hidden 3  wait 4000                      # the CLOSE button
quit
ok "the track queued from the jump window played next" setting "track=2"

echo "--- jump to file: the cursor, with the arrows and the mouse"
# "qhird" with its first letter replaced by "t", then "first" put before it
# and taken away again by words: Ctrl+Left, and Shift with Ctrl+Right.
export XDG_CONFIG_HOME="$WORK/config-jumpcursor"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
start --scale 1 "$WORK/queue"
drive key 0 j 4  size 3 275 232
for key in q h i r d; do drive key 3 "$key" 0; done
drive click 3 13 27 0  key 3 Delete 0  key 3 t 0  key 3 Left 0
for key in f i r s t space; do drive key 3 "$key" 0; done
drive key 3 Left 4  key 3 Right 5  key 3 Delete 0  key 3 Return 0  hidden 3
quit
ok "the edited search found the third track" setting "track=2"

echo "--- jump to file: the scrollbar"
# Forty tracks, of which sixteen fit. A click at the foot of the scrollbar
# shows the last ones, and the bottom row is then the fortieth; the handle
# dragged up again, the top row is the first.
mkdir "$WORK/forty"
for name in $(seq -w 1 40); do ln "$WORK/more/extra one.wav" "$WORK/forty/$name.wav"; done
for way in down up; do
    export XDG_CONFIG_HOME="$WORK/config-jumpscroll-$way"
    INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
    start --scale 1 "$WORK/forty"
    drive key 0 j 0  size 3 275 232  click 3 262 198 0
    if [ $way = down ]; then
        drive dclick 3 100 194
    else
        drive drag 3 262 190 0 -150  dclick 3 100 44
    fi
    drive hidden 3
    quit
done
ok "dragged up, the top row is the first track" setting "track=0"
INI="$WORK/config-jumpscroll-down/amplitude/amplitude.ini"
ok "at the foot, the bottom row is the last track" setting "track=39"

echo "--- skins: one that was loaded is kept"
# The smallest skin there is: one picture, two pixels. Its copy must be
# what the settings name, still there with the original gone and the default
# skin back; another skin of the same name is kept beside it.
export XDG_CONFIG_HOME="$WORK/config-skin"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
SKINS="$XDG_CONFIG_HOME/amplitude/skins"
make_skin() {       # make_skin <file> <a byte of colour>
    python3 -c 'import sys, struct, zipfile
bmp = b"BM" + struct.pack("<IHHIIiiHHIIiiII", 62, 0, 0, 54, 40, 2, 1, 1, 24, 0, 8, 0, 0, 0, 0) + bytes([int(sys.argv[2])]) * 8
zipfile.ZipFile(sys.argv[1], "w").writestr("main.bmp", bmp)' "$1" "$2"
}
make_skin "$WORK/Some Skin.wsz" 10
start --scale 1 --skin "$WORK/Some Skin.wsz"
quit
ok "the skin in use is the copy" setting "skin=$SKINS/Some Skin.wsz"
rm "$WORK/Some Skin.wsz"
start
quit
ok "it loads without the original" setting "skin=$SKINS/Some Skin.wsz"
start --skin default
quit
ok "the copy stays with the default skin back" test -f "$SKINS/Some Skin.wsz"
make_skin "$WORK/Some Skin.wsz" 20
start --skin "$WORK/Some Skin.wsz"
quit
ok "another of the same name gets a number" setting "skin=$SKINS/Some Skin 2.wsz"

echo "--- streams: a station file given at start, and the Open location window"
# The address in the .pls is added as it is and played from a local test
# station (see tests/stream_server.py); Ctrl+L opens the window for typing one.
export XDG_CONFIG_HOME="$WORK/config-stream"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
M3U="$XDG_CONFIG_HOME/amplitude/amplitude.m3u8"
mkdir -p "$XDG_CONFIG_HOME/amplitude"
printf 'volume=0\n' > "$INI"      # the station plays a real sound, unlike the silent files above
STREAM_PORT=$((21000 + $$ % 10000))
python3 tests/stream_server.py "$STREAM_PORT" tests/media/sfx.mp3 >/dev/null 2>&1 &
SERVER_PID=$!
sleep 0.5
printf '[playlist]\nNumberOfEntries=1\nFile1=http://127.0.0.1:%d/radio\nTitle1=Test\n' "$STREAM_PORT" > "$WORK/station.pls"
start --scale 1 "$WORK/station.pls"
sleep 1.5
drive hidden 5  key 0 l 4  size 5 275 76  key 5 Escape 0  hidden 5
quit
ok "the station's address is in the playlist" grep -qx "http://127.0.0.1:$STREAM_PORT/radio" "$M3U"
ok "the player reported no errors" sh -c "! grep -q '^amplitude:' '$WORK/stderr'"

echo "--- Open location: the cursor moves, and typing and deleting follow it"
export XDG_CONFIG_HOME="$WORK/config-cursor"
M3U="$XDG_CONFIG_HOME/amplitude/amplitude.m3u8"
start --scale 1
drive key 0 l 4  size 5 275 76
for key in o c a x l o s z t y Home l End BackSpace Left Left Delete Left Left Left BackSpace Right h; do
    drive key 5 "$key" 0
done
drive key 5 Return 0  hidden 5
quit
ok "the edited address is in the playlist" grep -qx "http://localhost" "$M3U"
# Selecting: with Shift, cut and pasted elsewhere, typed over; a double click
# takes the word, a drag to the left of the field all before it, a click none.
start --scale 1
drive key 0 l 4  size 5 275 76
for key in q w l o c a l Home; do drive key 5 "$key" 0; done
drive key 5 Right 1  key 5 Right 1  key 5 x 4  key 5 End 0  key 5 v 4  key 5 Left 1  key 5 Left 1  key 5 2 0
drive key 5 slash 0  key 5 q 0  key 5 w 0  dclick 5 60 37  key 5 a 0
drive key 5 Return 0  hidden 5
drive key 0 l 4  size 5 275 76
for key in q w e; do drive key 5 "$key" 0; done
drive drag 5 100 37 -98 0  key 5 l 0  key 5 2 0  click 5 13 37 0  key 5 Delete 0  key 5 a 4  key 5 c 4  key 5 End 0  key 5 v 4
drive key 5 Return 0  hidden 5
quit
ok "cut, pasted and typed over" grep -qx "http://local2/a" "$M3U"
ok "selected with the mouse" grep -qx "http://22" "$M3U"
# By words: "one/two.six", Ctrl+Left twice and Ctrl+Right once, a letter at each stop.
start --scale 1
drive key 0 l 4  size 5 275 76
for key in o n e slash t w o period s i x; do drive key 5 "$key" 0; done
drive key 5 Left 4  key 5 a 0  key 5 Left 4  key 5 Left 4  key 5 b 0  key 5 Home 0  key 5 Right 4  key 5 c 0  key 5 Right 5  key 5 d 0
drive key 5 Return 0  hidden 5
quit
ok "moved and selected by words" grep -qx "http://one/cdasix" "$M3U"

echo "--- a stream that cannot be opened is passed over"
# Like the broken file further up, but the failure only shows a moment after
# the list has moved on to it.
export XDG_CONFIG_HOME="$WORK/config-deadstream"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
mkdir -p "$XDG_CONFIG_HOME/amplitude"
printf 'volume=0\n' > "$INI"
start --scale 1 "$WORK/skip/1 first.wav" "http://127.0.0.1:$STREAM_PORT/nothing-here" "$WORK/skip/3 third.wav"
sleep 4
quit
kill "$SERVER_PID" 2>/dev/null
ok "playback moved past the dead address to the last track" setting "track=2"

echo "--- audio CD: an image of a disc given at start"
# A CUE sheet with a raw file of silence stands in for a disc in a drive:
# two audio tracks of two seconds each.
export XDG_CONFIG_HOME="$WORK/config-cd"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
M3U="$XDG_CONFIG_HOME/amplitude/amplitude.m3u8"
mkdir -p "$WORK/cd" "$XDG_CONFIG_HOME/amplitude"
printf 'cd_names=0\n' > "$INI"     # no asking the internet what this disc is
head -c $((2352 * 300)) /dev/zero > "$WORK/cd/disc.bin"
printf 'PERFORMER "Band"\nFILE "disc.bin" BINARY\n TRACK 01 AUDIO\n  TITLE "Named on the Disc"\n  INDEX 01 00:00:00\n TRACK 02 AUDIO\n  INDEX 01 00:02:00\n' > "$WORK/cd/disc.cue"
start --scale 1 "$WORK/cd/disc.cue"
sleep 1
quit
ok "both tracks of the disc are in the playlist" test "$(grep -c "^cdda://$WORK/cd/disc.cue/[12]\$" "$M3U")" = 2
ok "the player reported no errors" sh -c "! grep -q '^amplitude:' '$WORK/stderr'"

echo "--- audio CD: a whole disc named the way a desktop does when one is put in"
# "cdda://<drive>" with no track, as the desktop's "play audio CD" action
# passes it; the image stands in for the drive.
rm -f "$M3U"
start --scale 1 "cdda://$WORK/cd/disc.cue"
sleep 1
quit
ok "both tracks of the disc are in the playlist" test "$(grep -c "^cdda://$WORK/cd/disc.cue/[12]\$" "$M3U")" = 2
rm -f "$M3U"
start --scale 1 "cdda://$WORK/cd/disc.cue/"
sleep 1
quit
ok "and with a slash after the drive" test "$(grep -c "^cdda://$WORK/cd/disc.cue/[12]\$" "$M3U")" = 2
# A drive that does not exist, and none that holds a disc: nothing is added,
# and the address itself is not taken for a track.
rm -f "$M3U"
start --scale 1 "cdda://nosuchdrive/"
sleep 1
quit
ok "a drive without a disc adds nothing" sh -c "! grep -q cdda '$M3U' 2>/dev/null"

echo "--- equaliser presets of the user's own"
export XDG_CONFIG_HOME="$WORK/config-presets"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
Q1="$XDG_CONFIG_HOME/amplitude/amplitude.q1"
mkdir -p "$XDG_CONFIG_HOME/amplitude"
printf 'eq_visible=1\n' > "$INI"
start --scale 1
# Rock, then Save..., New preset..., named "mine"
drive click 1 230 24 0  menu 30 208  popup no
drive click 1 230 24 0  menu 30 8  menu 30 26  size 5 275 76
drive key 5 m 0  key 5 i 0  key 5 n 0  key 5 e 0  key 5 Return 0  hidden 5
ok "the preset was saved in Winamp's format" sh -c "[ \$(wc -c < '$Q1') -eq 299 ] && head -c 31 '$Q1' | grep -q 'Winamp EQ library file v1.1' && grep -q mine '$Q1'"
# flat with the 0 label, then "mine", below Save..., Delete..., Load EQF file..., the 18 built-ins and two separators
drive click 1 50 68 0  click 1 230 24 0  menu 30 291  popup no
quit
ok "loading it brought back Rock's +8 dB at 60 Hz" grep -Eq '^eq=0,6[5-9][0-9],' "$INI"
start --scale 1
# Delete..., then "mine"
drive click 1 230 24 0  menu 30 21  menu 30 26  popup no
quit
ok "deleting it left an empty library" sh -c "[ \$(wc -c < '$Q1') -eq 31 ]"

echo "--- always on top"
# Ctrl+A in the main window, the menu entry, and the setting at the next start
export XDG_CONFIG_HOME="$WORK/config-ontop"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
mkdir -p "$XDG_CONFIG_HOME/amplitude"
printf 'eq_visible=1\npl_visible=1\n' > "$INI"
start --scale 1
drive above 0 no  key 0 a 4  above 0 yes  above 1 yes
drive rclick 0 100 50 100 50  menu 30 104  above 0 no
drive key 0 a 4  above 0 yes
quit
ok "always on top was saved" setting "always_on_top=1"
start --scale 1
drive above 0 yes  key 2 a 4  above 0 yes
quit
ok "Ctrl+A in the playlist selected rather than toggled" setting "always_on_top=1"

echo "--- windowshade"
# The main window rolls up to a bar and back (double click on the title bar,
# Ctrl+W, its button), taking the equaliser docked below it along.
export XDG_CONFIG_HOME="$WORK/config-shade"
INI="$XDG_CONFIG_HOME/amplitude/amplitude.ini"
mkdir -p "$XDG_CONFIG_HOME/amplitude"
printf 'eq_visible=1\npl_visible=1\n' > "$INI"
start --scale 1
drive below 0 1  below 1 2  dclick 0 100 7  size 0 275 14  below 0 1  below 1 2
drive key 0 w 4  size 0 275 116  below 0 1  below 1 2
# The equaliser and the playlist the same way, each with what is below it
drive dclick 1 100 7  size 1 275 14  below 1 2  key 1 w 4  size 1 275 116  below 1 2
drive click 2 258 7 0  size 2 275 14
# shaded, the playlist's width changes and its height stays
drive drag 2 250 7 50 40  size 2 325 14  click 2 308 7 0  size 2 325 232
drive click 1 258 7 0  click 0 258 7 0  size 0 275 14  size 1 275 14  below 0 1  below 1 2
quit
ok "windowshade was saved" sh -c "grep -qx main_shade=1 '$INI' && grep -qx eq_shade=1 '$INI' && grep -qx pl_shade=0 '$INI'"
ok "with the playlist's size" sh -c "grep -qx pl_w=325 '$INI' && grep -qx pl_h=232 '$INI'"
start --scale 1
drive size 0 275 14  size 1 275 14  below 0 1  below 1 2  click 0 258 7 0  size 0 275 116  below 0 1  below 1 2
quit
ok "and turned off again" setting "main_shade=0"

echo "--- ReplayGain"
# Main menu > ReplayGain... > Track gain, then > Album gain; saved
start --scale 1
drive rclick 0 50 50 500 300  menu 30 187  popup yes  menu 30 39  popup no
quit
ok "track gain was saved" setting "replaygain=1"
start --scale 1
drive rclick 0 50 50 500 300  menu 30 187  popup yes  menu 30 52  popup no
quit
ok "album gain was saved" setting "replaygain=2"

echo "--- output device"
# Main menu > Output device... > the first device listed, then > System default
start --scale 1
drive rclick 0 50 50 500 300  menu 30 200  popup yes  menu 30 44  popup no
quit
ok "a device was chosen and saved" sh -c "grep -q '^output_device=..*' '$INI'"
start --scale 1
drive rclick 0 50 50 500 300  menu 30 200  popup yes  menu 30 26  popup no
quit
ok "the default was saved" setting "output_device="

echo "--- inactive title bars"
# The window with the keyboard shows its title bar active, the others not.
# (Focus moves between the player's windows: some window managers give it
# straight back when it is set to the root window, as "unfocus" does.)
start --scale 1
drive focus 0  title 0  focus 1  sametitle 0 no  focus 0  sametitle 0 yes
drive title 1  focus 1  sametitle 1 no  focus 2  sametitle 1 yes
drive focus 0  title 2  focus 2  sametitle 2 no  focus 0  sametitle 2 yes
quit

if [ $failed -eq 0 ]; then echo "gui test passed"; else echo "gui test FAILED"; fi
exit $failed
