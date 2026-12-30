#!/bin/sh
# Usage: sh tools/test-gstreamer.sh ./build/wallpaperdesk [image.png [6s-640x360.ogv]]
# No user desktop, audio output or application profile is required.
set -eu
app=$1
image=${2:-examples/Горное озеро.png}
test -x "$app" && test -f "$image"
dir=$(mktemp -d /tmp/wallpaperdesk-gst.XXXXXX)
pid= xserver=
stop() {
    if [ -n "$pid" ]; then kill "$pid" 2>/dev/null || true; wait "$pid" || true; pid=; fi
}
cleanup() {
    stop
    if [ -n "$xserver" ]; then kill "$xserver" 2>/dev/null || true; wait "$xserver" || true; fi
    rm -f "$dir"/display "$dir"/out "$dir"/server "$dir"/registry "$dir"/test.ogv \
        "$dir/broken.ogv" "$dir/show.wdlist" "$dir/picture.png" "$dir/video #1.ogv" "$dir/shot"
    rmdir "$dir"
}
trap cleanup EXIT
trap 'exit 1' INT TERM
fail() {
    cat "$dir/out" >&2
    exit 1
}
expect() {
    i=0
    until grep -Fq "$1" "$dir/out"; do
        i=$((i+1))
        if ! kill -0 "$pid" || [ "$i" -gt 220 ]; then fail; fi
        sleep 0.1
    done
}
frame() {
    xwd -root -silent >"$dir/shot"
    cksum "$dir/shot"
}
if [ "$#" -gt 2 ]; then
    cp "$3" "$dir/test.ogv"
else
    ffmpeg -loglevel error -f lavfi -i testsrc2=size=640x360:rate=24 -t 6 -an -c:v libtheora "$dir/test.ogv"
fi
cp "$image" "$dir/picture.png"
cp "$dir/test.ogv" "$dir/video #1.ogv"
printf 'broken' >"$dir/broken.ogv"
printf 'WallpaperDesk/1\tonce\n2\t00:00\tcover\tpicture.png\n0\t00:10\tcontain\tvideo #1.ogv\n2\t00:20\tcenter\tbroken.ogv\n0\t00:30\tcenter\tpicture.png\n' >"$dir/show.wdlist"
Xvfb -displayfd 3 -screen 0 640x480x24 -nolisten tcp -ac 3>"$dir/display" >"$dir/server" 2>&1 &
xserver=$!
i=0
while [ ! -s "$dir/display" ]; do
    i=$((i+1))
    if [ "$i" -gt 100 ]; then cat "$dir/server"; exit 1; fi
    sleep 0.1
done
DISPLAY=":$(cat "$dir/display")"
export DISPLAY GST_REGISTRY="$dir/registry"
"$app" --backend x11 --player gstreamer --software --verbose --playlist "$dir/show.wdlist" >"$dir/out" 2>&1 &
pid=$!
expect 'ready step=1 type=photo'
expect 'ready step=2 type=video duration_ms=6000 pid=0'
xwininfo -root -tree | grep -Fq '640x360+0+60' || fail
kill -HUP "$pid"
expect paused
sleep .35
first=$(frame)
sleep .8
test "$(frame)" = "$first" || fail
kill -HUP "$pid"
expect resumed
sleep .8
test "$(frame)" != "$first" || fail
expect 'Step 3: failed to load'
expect 'ready step=4 type=photo'
cat "$dir/out"
stop

# An empty binary search path simulates an X11-only system without mpv.
PATH="$dir" "$app" --backend x11 --software --verbose --fit cover -- "$dir/test.ogv" >"$dir/out" 2>&1 &
pid=$!
expect 'ready step=1 type=video duration_ms=6000 pid=0'
xwininfo -root -tree | grep -Fq '853x480+-106+0' || xwininfo -root -tree | grep -Fq '853x480-106+0' || fail
expect 'GStreamer loop'
cat "$dir/out"
stop
if "$app" --backend x11 --player gstreamer --hwdec vaapi -- "$dir/test.ogv" 2>"$dir/out"; then exit 1; fi
grep -Fq 'Use --hwdec' "$dir/out"
echo 'GStreamer geometry, pause, transition, recovery and repeat OK'
