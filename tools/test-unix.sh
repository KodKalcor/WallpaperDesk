#!/bin/sh
# Usage: sh tools/test-unix.sh ./build/wallpaperdesk [photo.png video.mp4]
# Runs the desktop check in a private Xvfb display. Never changes the host wallpaper.
set -eu
app=$1
photo=${2:-examples/Горное озеро.png}
video=${3:-examples/Закат в пустыне.mp4}
test -x "$app" && test -f "$photo" && test -f "$video"
dir=$(mktemp -d)
pid=
xserver=
cleanup() {
    if [ -n "$pid" ]; then kill "$pid" 2>/dev/null || true; wait "$pid" || true; fi
    if [ -n "$xserver" ]; then kill "$xserver" 2>/dev/null || true; wait "$xserver" || true; fi
    rm -f "$dir/display" "$dir/program" "$dir/server" "$dir/image.png" "$dir/video.mp4" \
        "$dir/round.wdlist" "$dir/state" "$dir/shot"
    rmdir "$dir"
}
trap cleanup EXIT
trap 'exit 1' INT TERM
cp "$photo" "$dir/image.png"
cp "$video" "$dir/video.mp4"
printf 'WallpaperDesk/1\tonce\n3\t00:00\tcover\timage.png\n3\t01:10\tcontain\tvideo.mp4\n0\t00:00\tcenter\timage.png\n' >"$dir/round.wdlist"
"$app" --check --playlist "$dir/round.wdlist"
if "$app" --check --volume 101 -- "$photo" 2>/dev/null; then exit 1; fi
if "$app" --check --playlist "$dir/round.wdlist" --seconds 12 2>/dev/null; then exit 1; fi
Xvfb -displayfd 3 -screen 0 640x360x24 -nolisten tcp -ac 3>"$dir/display" >"$dir/server" 2>&1 &
xserver=$!
i=0
while [ ! -s "$dir/display" ]; do
    i=$((i+1))
    if [ "$i" -gt 100 ]; then cat "$dir/server"; exit 1; fi
    sleep 0.1
done
DISPLAY=":$(cat "$dir/display")"
export DISPLAY
"$app" --backend x11 --screen 1 --software --verbose --playlist "$dir/round.wdlist" >"$dir/program" 2>&1 &
pid=$!
expect() {
    attempts=0
    until grep -Fq "$1" "$dir/program"; do
        attempts=$((attempts+1))
        if ! kill -0 "$pid" || [ "$attempts" -gt 300 ]; then cat "$dir/program"; exit 1; fi
        sleep 0.1
    done
}
expect 'ready step=1 type=photo duration_ms=0 pid=0'
kill -HUP "$pid"
expect paused
xprop -name WallpaperDesk _NET_WM_WINDOW_TYPE _NET_WM_STATE >"$dir/state"
grep -q '_NET_WM_WINDOW_TYPE_DESKTOP' "$dir/state"
grep -q '_NET_WM_STATE_BELOW' "$dir/state"
xwd -root -silent | gzip -c >"$dir/shot"
test "$(wc -c <"$dir/shot")" -gt 4096
sleep 4
if grep -q 'preparing step=2' "$dir/program"; then exit 1; fi
kill -HUP "$pid"
expect resumed
kill -USR1 "$pid"
expect 'ready step=2 type=video'
expect 'ready step=3 type=photo'
kill -USR2 "$pid"
i=0
while [ "$(grep -c 'ready step=2 type=video' "$dir/program")" -lt 2 ]; do
    i=$((i+1))
    if [ "$i" -gt 300 ]; then cat "$dir/program"; exit 1; fi
    sleep 0.1
done
kill -TERM "$pid"
wait "$pid"
pid=
cat "$dir/program"

# Without a portal, an explicit dark GTK theme selects step 2. A nominal
# duration of one second must not start a timer in this mode.
DBUS_SESSION_BUS_ADDRESS= GTK_THEME=Adwaita:dark "$app" --backend x11 --screen 1 --software \
    --verbose --seconds 1 --order theme -- "$dir/image.png" "$dir/image.png" >"$dir/program" 2>&1 &
pid=$!
expect 'theme=dark monitor=none'
expect 'ready step=2 type=photo'
sleep 2
if grep -q 'preparing step=1' "$dir/program"; then exit 1; fi
kill -USR1 "$pid"
expect 'ready step=1 type=photo'
kill -TERM "$pid"
wait "$pid"
pid=
cat "$dir/program"
