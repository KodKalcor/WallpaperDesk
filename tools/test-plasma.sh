#!/bin/sh
# Two virtual surfaces, a private bus, no interaction with Plasma or its settings.
# Run with a SILENT MP4, e.g. one of the bundled examples.
set -eu
app=$1
photo=${2:-examples/Горное озеро.png}
video=${3:-examples/Закат в пустыне.mp4}
test -x "$app" && test -f "$photo" && test -f "$video"
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QT_MEDIA_BACKEND=ffmpeg
dbus-run-session -- sh -eu -s -- "$app" "$photo" "$video" <<'SH'
dir=$(mktemp -d)
viewer=
player=
cleanup() {
    if [ -n "$viewer" ]; then kill "$viewer" 2>/dev/null || true; wait "$viewer" || true; fi
    if [ -n "$player" ]; then kill "$player" 2>/dev/null || true; wait "$player" || true; fi
    rm -f "$dir/screen" "$dir/player" "$dir/sample.wdlist" "$dir/Кадр 1.png" "$dir/movie.mp4"
    rmdir "$dir"
}
trap cleanup EXIT
trap 'exit 1' INT TERM
cp "$2" "$dir/Кадр 1.png"
cp "$3" "$dir/movie.mp4"
printf 'WallpaperDesk/1\tonce\n2\t00:00\tcover\tКадр 1.png\n5\t00:00\tcontain\tmovie.mp4\n2\t00:00\tcenter\tКадр 1.png\n5\t00:00\tcontain\tmovie.mp4\n0\t00:00\tcover\tКадр 1.png\n' >"$dir/sample.wdlist"
qmlscene ./tests/plasma/Surface.qml >"$dir/screen" 2>&1 &
viewer=$!
expect() {
    i=0
    while ! grep -Fq "$1" "$dir/screen"; do
        i=$((i+1))
        if ! kill -0 "$viewer" || [ "$i" -gt 350 ]; then
            cat "$dir/screen" "$dir/player"
            exit 1
        fi
        sleep 0.2
    done
}
expect WD_QML_LISTENER
"$1" --backend plasma --verbose --volume 31 --sync-hidden off --fade-ms 0 --unload-after 2 \
    --playlist "$dir/sample.wdlist" >"$dir/player" 2>&1 &
player=$!
expect WD_PLASMA_BOTH_PAUSED
kill -HUP "$player"
expect WD_PLASMA_MANUAL
sleep 3
kill -HUP "$player"
expect WD_PLASMA_PINNED
expect WD_PLASMA_DUAL_PASS
expect WD_PLASMA_SKIPPED_VIDEO
kill -TERM "$player"
wait "$player"
player=
expect WD_PLASMA_CLEARED
wait "$viewer"
viewer=
for name in SINGLE_SPEAKER BOTH_PAUSED DECODERS_RELEASED RESUMED; do grep -q "WD_PLASMA_$name" "$dir/screen"; done
grep -q 'ready step=2 type=video' "$dir/player"
grep -q 'ready step=3 type=photo' "$dir/player"
grep -q 'Step 4: failed to load' "$dir/player"
grep -q 'ready step=5 type=photo' "$dir/player"
cat "$dir/player" "$dir/screen"
SH
