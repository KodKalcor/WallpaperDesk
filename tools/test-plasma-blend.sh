#!/bin/sh
# Use two ten-second silent video files and a private D-Bus session.
set -eu
app=$1
one=${2:-examples/Северное сияние.mp4}
two=${3:-examples/Закат в пустыне.mp4}
test -x "$app" && test -f "$one" && test -f "$two"
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QT_MEDIA_BACKEND=ffmpeg
dbus-run-session -- sh -eu -s -- "$app" "$one" "$two" <<'SH'
dir=$(mktemp -d)
viewer= player=
cleanup() {
    if [ -n "$viewer" ]; then kill "$viewer" 2>/dev/null || true; wait "$viewer" || true; fi
    if [ -n "$player" ]; then kill "$player" 2>/dev/null || true; wait "$player" || true; fi
    rm -f "$dir/screen" "$dir/player"
    rmdir "$dir"
}
trap cleanup EXIT
trap 'exit 1' INT TERM
qmlscene ./tests/plasma/Blend.qml >"$dir/screen" 2>&1 &
viewer=$!
expect() {
    i=0
    until grep -Fq "$1" "$dir/screen"; do
        i=$((i+1))
        if ! kill -0 "$viewer" || [ "$i" -gt 300 ]; then
            cat "$dir/screen" "$dir/player"
            exit 1
        fi
        sleep 0.05
    done
}
expect WD_BLEND_LISTENER
"$1" --backend plasma --verbose --volume 60 --sync-hidden on --seconds 10 \
    --fade-ms 4000 --unload-after 1 -- "$2" "$3" >"$dir/player" 2>&1 &
player=$!
expect WD_BLEND_RESTORED
kill -HUP "$player"
expect WD_BLEND_HELD
kill -HUP "$player"
expect WD_BLEND_PROMOTED
kill "$player"
wait "$player"
player=
expect WD_BLEND_STOPPED
wait "$viewer"
viewer=
cat "$dir/player" "$dir/screen"
grep -q '^follow .* step=1 .* incoming=2 intro_ms=[1-9]' "$dir/player"
grep -q '^ready step=2' "$dir/player"
SH
