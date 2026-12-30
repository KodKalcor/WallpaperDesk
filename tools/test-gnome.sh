#!/bin/sh
# Use a private bus, HOME and nested headless GNOME Shell. Run with a silent MP4.
set -eu
app=$1
photo=${2:-examples/Горное озеро.png}
video=${3:-examples/Закат в пустыне.mp4}
test -x "$app" && test -f "$photo" && test -f "$video"
id=wallpaperdesk@kodkalcor.github.io
base=$(mktemp -d)
test -d "$base" && test "$base" != /
cleanup() {
    # Only the private home made above, including the compositor's caches.
    if [ -f "$base/.wd-gnome-test" ]; then rm -rf -- "$base"; fi
}
touch "$base/.wd-gnome-test"
trap cleanup EXIT
trap 'exit 1' INT TERM
unset DISPLAY WAYLAND_SOCKET DBUS_SESSION_BUS_ADDRESS GNOME_SHELL_SESSION_MODE DCONF_PROFILE
export HOME=$base XDG_RUNTIME_DIR="$base/run" XDG_DATA_HOME="$base/data"
export XDG_CONFIG_HOME="$base/config" XDG_CACHE_HOME="$base/cache" XDG_STATE_HOME="$base/state"
export XDG_CURRENT_DESKTOP=GNOME XDG_SESSION_TYPE=wayland WAYLAND_DISPLAY=wayland-0
export LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=2
mkdir -m 700 "$XDG_RUNTIME_DIR"
if [ "$#" -ge 4 ]; then
    gnome-extensions install "$4"
else
    folder=$XDG_DATA_HOME/gnome-shell/extensions/$id
    mkdir -p "$folder"
    cp platforms/gnome/metadata.json platforms/gnome/extension.js "$folder/"
fi
dbus-run-session -- sh -eu -s -- "$app" "$photo" "$video" "$id" <<'SH'
shell=
player=
cleanup() {
    if [ -n "$player" ]; then kill "$player" 2>/dev/null || true; wait "$player" || true; fi
    if [ -n "$shell" ]; then kill "$shell" 2>/dev/null || true; wait "$shell" || true; fi
}
trap cleanup EXIT
trap 'exit 1' INT TERM
fail() {
    tail -40 "$HOME/shell" "$HOME/player" 2>/dev/null || true
    exit 1
}
expect() {
    i=0
    while ! grep -Fq "$1" "$HOME/player"; do
        i=$((i+1))
        if ! kill -0 "$player" || [ "$i" -gt 150 ]; then fail; fi
        sleep 0.1
    done
}
# The name is not owned yet. A missing extension must not create a normal window.
if "$1" --backend shell -- "$2"; then exit 1; else test "$?" -eq 3; fi
gsettings set org.gnome.shell enabled-extensions "['$4']"
gsettings set org.gnome.shell welcome-dialog-last-shown-version 99.0
gsettings set org.gnome.desktop.interface enable-animations false
gnome-shell --headless --wayland --no-x11 --virtual-monitor 1024x640 \
    --virtual-monitor 800x600 >"$HOME/shell" 2>&1 &
shell=$!
i=0
while ! gdbus call --session --dest org.freedesktop.DBus --object-path /org/freedesktop/DBus \
        --method org.freedesktop.DBus.NameHasOwner io.github.kodkalcor.WallpaperDesk.Gnome | grep -q true; do
    i=$((i+1))
    if ! kill -0 "$shell" || [ "$i" -gt 150 ]; then fail; fi
    sleep 0.1
done
if "$1" --backend shell --output Missing-99 -- "$2"; then fail; else test "$?" -eq 3; fi
"$1" --verbose --seconds 60 -- "$2" "$3" "$2" >"$HOME/player" 2>&1 &
player=$!
expect 'backend=shell'
expect 'ready step=1 type=photo'
kill -USR1 "$player"
expect 'ready step=2 type=video'
kill -HUP "$player"
expect 'paused'
kill -HUP "$player"
expect 'resumed'
kill -USR1 "$player"
expect 'ready step=3 type=photo'
gnome-extensions disable "$4"
expect 'GNOME Shell extension stopped.'
wait "$player"
player=
if grep -E 'runtime check failed|JS ERROR:.*wallpaperdesk' "$HOME/shell"; then fail; fi
cat "$HOME/player"
echo 'GNOME Shell desktop OK'
SH
