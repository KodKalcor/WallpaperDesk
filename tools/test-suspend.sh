#!/bin/sh
# Usage: sh tools/test-suspend.sh ./build/wallpaperdesk [photo.png [6s-video.ogv [mpv|gstreamer]]]
# Requires Xvfb, xdotool and xwd. All window operations use an isolated X server.
set -eu
app=$1
image=${2:-examples/Горное озеро.png}
test -x "$app" && test -f "$image"
dir=$(mktemp -d /tmp/wallpaperdesk-hold.XXXXXX)
pid= cover= xserver=
uncover() {
    if [ -n "$cover" ]; then kill "$cover" 2>/dev/null || true; wait "$cover" || true; cover=; fi
}
stop() {
    uncover
    if [ -n "$pid" ]; then kill "$pid" 2>/dev/null || true; wait "$pid" || true; pid=; fi
}
cleanup() {
    stop
    if [ -n "$xserver" ]; then kill "$xserver" 2>/dev/null || true; wait "$xserver" || true; fi
    rm -f "$dir/display" "$dir/log" "$dir/top" "$dir/server" "$dir/registry" "$dir/clip.ogv" "$dir/grab"
    rmdir "$dir"
}
trap cleanup EXIT
trap 'exit 1' INT TERM
fail() {
    cat "$dir/log" >&2
    exit 1
}
expect() {
    i=0
    until grep -Fq "$1" "$dir/log"; do
        i=$((i+1))
        if ! kill -0 "$pid" || [ "$i" -gt "${2:-150}" ]; then fail; fi
        sleep 0.1
    done
}
frame() {
    xwd -root -silent >"$dir/grab"
    cksum "$dir/grab"
}
cover_screen() {
    "$app" --backend x11 --verbose -- "$image" >"$dir/top" 2>&1 &
    cover=$!
    i=0
    until grep -q 'ready step=1' "$dir/top"; do
        i=$((i+1))
        if ! kill -0 "$cover" || [ "$i" -gt 100 ]; then cat "$dir/top" >&2; fail; fi
        sleep 0.1
    done
    id=$(xdotool search --all --pid "$cover" --name '^WallpaperDesk$' | head -n1)
    test -n "$id" || fail
    xdotool windowraise "$id"
}
if [ "$#" -gt 2 ]; then
    cp "$3" "$dir/clip.ogv"
else
    ffmpeg -loglevel error -f lavfi -i testsrc2=size=640x360:rate=24 -t 6 -an -c:v libtheora "$dir/clip.ogv"
fi
for bad in 0 3601 -1 no; do
    if "$app" --check --unload-after "$bad" -- "$image" 2>/dev/null; then exit 1; fi
done
"$app" --check --unload-after never -- "$image" >/dev/null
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
for player in ${4:-mpv gstreamer}; do
    echo "Testing $player"
    "$app" --backend x11 --player "$player" --sync-hidden off --fade-ms 0 --unload-after 1 --software --verbose \
        --seconds 8 -- "$dir/clip.ogv" "$image" >"$dir/log" 2>&1 &
    pid=$!
    expect 'ready step=1 type=video'
    old=$(sed -n 's/^ready step=1 .* pid=//p' "$dir/log" | head -n1)
    test "$old" -gt 1 && kill -0 "$old" || fail
    sleep 2.5
    cover_screen
    expect 'paused'
    expect 'released step=1'
    if kill -0 "$old" 2>/dev/null; then fail; fi
    saved=$(sed -n 's/^released step=1 position_ms=//p' "$dir/log")
    test "$saved" -gt 1000 && test "$saved" -lt 5500 || fail
    sleep 1
    if grep -Eq 'restored|ready step=2' "$dir/log"; then fail; fi
    uncover
    expect "restored step=1 start_ms=$saved"
    expect 'resumed'
    new=$(sed -n 's/^ready step=1 .* pid=//p' "$dir/log" | tail -n1)
    test "$new" -gt 1 && test "$new" != "$old" && kill -0 "$new" || fail
    sleep .4
    first=$(frame)
    sleep .7
    test "$(frame)" != "$first" || fail
    # The first 2.5 s still count. Starting another full 8 s would fail.
    expect 'ready step=2 type=photo' 55
    if kill -0 "$new" 2>/dev/null; then fail; fi
    cat "$dir/log"
    stop

    # A user-requested pause remains pinned even while fully covered.
    "$app" --backend x11 --player "$player" --sync-hidden off --fade-ms 0 --unload-after 1 --software --verbose \
        -- "$dir/clip.ogv" >"$dir/log" 2>&1 &
    pid=$!
    expect 'ready step=1 type=video'
    kill -HUP "$pid"
    expect 'paused'
    cover_screen
    sleep 2
    uncover
    if grep -Eq 'released|resumed' "$dir/log"; then fail; fi
    kill -HUP "$pid"
    expect resumed
    stop
done
echo 'Automatic unloading, timed resume and manual pause OK'
