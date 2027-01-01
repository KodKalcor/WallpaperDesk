#!/bin/sh
# Run in a private Xvfb screen, with a six-second, silent Ogg video.
# sh tools/test-transitions.sh ./build/wallpaperdesk [photo.png [6s-video.ogv [mpv|gstreamer]]]
set -eu
app=$1
image=${2:-examples/Горное озеро.png}
test -x "$app" && test -f "$image"
dir=$(mktemp -d /tmp/wallpaperdesk-fade.XXXXXX)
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
    rm -f "$dir/display" "$dir/log" "$dir/top" "$dir/server" "$dir/registry" "$dir/clip.ogv" "$dir/grab" "$dir/show.wdlist"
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
        if ! kill -0 "$pid" || [ "$i" -gt "${2:-150}" ]; then
            echo "Missing $1" >&2
            fail
        fi
        sleep 0.1
    done
}
frame() {
    xwd -root -silent >"$dir/grab"
    cksum "$dir/grab"
}
cover_screen() {
    : >"$dir/top"
    "$app" --backend x11 --verbose -- "$image" >"$dir/top" 2>&1 &
    cover=$!
    i=0
    until grep -q 'ready step=1' "$dir/top"; do
        i=$((i+1))
        if ! kill -0 "$cover" || [ "$i" -gt 100 ]; then cat "$dir/top" >&2; fail; fi
        sleep 0.1
    done
    i=0
    while :; do
        id=$(xdotool search --all --pid "$cover" --name '^WallpaperDesk$' | head -n1)
        if [ -n "$id" ]; then break; fi
        i=$((i+1))
        if ! kill -0 "$cover" || [ "$i" -gt 20 ]; then cat "$dir/top" >&2; fail; fi
        sleep .05
    done
    xdotool windowraise "$id"
}
if [ "$#" -gt 2 ]; then
    ffmpeg -loglevel error -nostdin -i "$3" -map 0:v:0 -an -c:v copy "$dir/clip.ogv"
else
    ffmpeg -loglevel error -f lavfi -i testsrc2=size=640x360:rate=24 -t 6 -an -c:v libtheora "$dir/clip.ogv"
fi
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

printf 'WallpaperDesk/1\tloop\n12\t00:00\tcover\tclip.ogv\n12\t00:00\tcontain\tclip.ogv\n6\t00:00\tcover\t%s\n6\t00:00\tstretch\t%s\n' \
    "$(realpath "$image")" "$(realpath "$image")" >"$dir/show.wdlist"

for player in ${4:-mpv gstreamer}; do
    echo "Testing transitions with $player"
    : >"$dir/log"
    "$app" --backend x11 --player "$player" --unload-after 1 --software --verbose --volume 60 \
        --playlist "$dir/show.wdlist" >"$dir/log" 2>&1 &
    pid=$!
    expect 'ready step=1 type=video'
    expect 'blend from=1 to=2 '
    sleep .5
    a=$(frame)
    sleep .4
    test "$(frame)" != "$a" || fail
    kill -HUP "$pid"
    expect paused
    sleep .3
    a=$(frame)
    sleep 1.1
    test "$(frame)" = "$a" || fail
    if grep -Fq 'released step=' "$dir/log"; then fail; fi
    kill -HUP "$pid"
    expect resumed
    expect 'ready step=2 type=video' 65
    awk '/blend from=1 to=2/ {
        split($4,n,"=")
        if (n[2]<4750 || n[2]>5000) bad=1
        split($6,g,/[,=]/)
        split($7,p,/[,=]/)
        if (g[2]+g[3]>=59 && g[2]+g[3]<=61 && g[2]>24 && g[3]>24 && p[2]>0 && p[3]>0 && p[2]!=p[3]) ok=1
    } END { exit bad || !ok }' "$dir/log" || fail
    expect 'blend from=2 to=3 ' 60
    expect 'ready step=3 type=photo' 45
    expect 'blend from=3 to=4 ' 30
    expect 'ready step=4 type=photo' 45
    expect 'blend from=4 to=1 ' 30
    i=0
    until [ "$(grep -c 'ready step=1 type=video' "$dir/log")" -ge 2 ]; do
        i=$((i+1))
        if [ "$i" -gt 50 ]; then fail; fi
        sleep .1
    done
    awk '/blend from=[234]/ {
        split($4,n,"=")
        if (n[2]<2750 || n[2]>3000) exit 1
    }' "$dir/log" || fail
    grep -E '^(ready|preparing|paused|resumed|restored|follow|released|blend) ' "$dir/log"
    stop

    # Release the decoder and cross a 6 s file loop while the desktop is
    # fully covered. At about 9 s the next video should already be visible.
    : >"$dir/log"
    "$app" --backend x11 --player "$player" --unload-after 1 --software --verbose \
        --playlist "$dir/show.wdlist" >"$dir/log" 2>&1 &
    pid=$!
    expect 'ready step=1 type=video'
    sleep .8
    cover_screen
    expect 'released step=1'
    sleep 6.7
    if grep -q 'preparing step=2' "$dir/log"; then fail; fi
    uncover
    expect 'blend from=1 to=2 '
    awk '/^follow / {
        split($4,x,"=")
        split($6,y,"=")
        if ($3=="step=1" && $5=="incoming=2" && y[2]>400 && y[2]<4100 && x[2]-y[2]>650 && x[2]-y[2]<1350) ok=1
    } END { exit !ok }' "$dir/log" || fail
    sleep .25
    cover_screen
    expect paused
    sleep 4.7
    uncover
    expect 'ready step=2 type=video'
    grep -Eq '^follow .* step=2 position_ms=[0-9]+ ' "$dir/log" || fail
    grep -E '^(ready|preparing|paused|resumed|restored|follow|released|blend) ' "$dir/log"
    stop

    : >"$dir/log"
    "$app" --backend x11 --player "$player" --unload-after never --software --verbose \
        -- "$dir/clip.ogv" >"$dir/log" 2>&1 &
    pid=$!
    expect 'ready step=1 type=video'
    sleep .7
    cover_screen
    expect 'paused'
    sleep 1.1
    uncover
    expect 'restored step=1'
    awk '/^follow / {
        split($2,x,"=")
        split($4,y,"=")
        if (x[2]>=1000 && y[2]>x[2]+350 && y[2]<x[2]+2000 && $5=="incoming=0") ok=1
    } END { exit !ok }' "$dir/log" || fail
    ids=$(sed -n 's/^ready step=1 .* pid=//p' "$dir/log")
    test "$(printf '%s\n' "$ids" | wc -l)" -ge 2 || fail
    test "$(printf '%s\n' "$ids" | sort -u | wc -l)" -eq 1 || fail
    grep -E '^(ready|preparing|paused|resumed|restored|follow|released|blend) ' "$dir/log"
    stop
done
echo 'Live X11 overlap, two-stream pause and hidden clock OK'
