#!/bin/sh
# sh tools/test-clock.sh ./build/wallpaperdesk ./build/wd_frames_x11 [clock directory or -] [./build/wd_compare_posix]
# Set WD_CLOCK_INTERRUPTS=1 to cover the screen again while decoders are restarting.
# Set WD_CLOCK_LOOPS=1 to repeat the second movie every second in a ten-second step.
set -eu
app=$1
probe=$2
test -x "$app" && test -x "$probe"
dir=$(mktemp -d /tmp/wallpaperdesk-clock.XXXXXX)
pid= xserver=
stop() {
    if [ -n "$pid" ]; then kill "$pid" 2>/dev/null || true; wait "$pid" || true; pid=; fi
}
cleanup() {
    stop
    if [ -n "$xserver" ]; then kill "$xserver" 2>/dev/null || true; wait "$xserver" || true; fi
    rm -f "$dir/display" "$dir/log" "$dir/server" "$dir/registry" "$dir/clock0.ogv" "$dir/clock1.ogv"
    rmdir "$dir"
}
trap cleanup EXIT
trap 'exit 1' INT TERM
media=$dir
fade=2000
cold=4
if [ -n "${WD_CLOCK_LOOPS:-}" ]; then
    fade=4000
    cold=3
else
    unset WD_CLOCK_LOOPS
fi
if [ "$#" -gt 2 ] && [ "$3" != - ]; then
    media=$3
else
    for row in 0 1; do
        seconds=10
        if [ "$row" = 1 ] && [ "$fade" = 4000 ]; then seconds=1; fi
        filter=$(sed "s/ROW/$row/g" "$(dirname "$0")/../tests/clock-filter.txt" | tr -d '\r')
        ffmpeg -loglevel error -nostdin -n -f lavfi -i "nullsrc=size=320x180:rate=25:duration=$seconds" \
            -vf "$filter" -pix_fmt yuv420p -an -c:v libtheora -q:v 9 -g 50 "$dir/clock$row.ogv"
    done
fi
test -s "$media/clock0.ogv" && test -s "$media/clock1.ogv"
if [ "$#" -gt 3 ] && [ "$fade" = 2000 ]; then
    test -x "$4"
    HOME="$dir" XDG_DATA_HOME="$dir" XDG_STATE_HOME="$dir" XDG_CACHE_HOME="$dir" \
        "$4" "$media/clock0.ogv" "$media/clock1.ogv"
fi
Xvfb -displayfd 3 -screen 0 320x180x24 -nolisten tcp -noreset -ac 3>"$dir/display" >"$dir/server" 2>&1 &
xserver=$!
i=0
while [ ! -s "$dir/display" ]; do
    i=$((i+1))
    if [ "$i" -gt 100 ]; then cat "$dir/server"; exit 1; fi
    sleep .1
done
DISPLAY=":$(cat "$dir/display")"
export DISPLAY WD_TEST_XVFB="$DISPLAY" GST_REGISTRY="$dir/registry"
for player in mpv gstreamer; do
    echo "Reading visible frames from $player"
    "$app" --backend x11 --player "$player" --unload-after 1 --software --verbose \
        --fade-ms "$fade" --sync-hidden on --seconds 10 --fit stretch -- \
        "$media/clock0.ogv" "$media/clock1.ogv" >"$dir/log" 2>&1 &
    pid=$!
    if ! "$probe"; then cat "$dir/log"; exit 1; fi
    stop
    sed -n '/^timeline_ms=/p; /^ready /p; /^follow /p; /^recheck /p; /^released /p; /^boundary /p; /^resync /p; /^reuse pending /p' "$dir/log"
    ids=$(sed -n 's/^ready step=1 .* pid=//p' "$dir/log" | head -n 2)
    test "$(printf '%s\n' "$ids" | wc -l)" -eq 2
    test "$(printf '%s\n' "$ids" | sort -u | wc -l)" -eq 1
    test "$(grep -c '^released step=' "$dir/log")" -ge "$cold"
done
echo 'X11: both rows, all returns, opacity and retained decoders OK'
