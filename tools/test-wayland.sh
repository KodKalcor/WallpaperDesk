#!/bin/sh
# Usage: sh tools/test-wayland.sh /path/to/wallpaperdesk
# An isolated, headless Sway session with wp_alpha_modifier_v1. Requires
# grim, ffmpeg with libx264 and libmpv. The generated test clips are silent.
set -eu
app=$(realpath "$1")
test -x "$app"
dir=$(mktemp -d /tmp/wallpaperdesk-sway.XXXXXX)
pid= wpid=
cleanup() {
    if [ -n "$pid" ]; then kill "$pid" 2>/dev/null || true; wait "$pid" || true; fi
    if [ -n "$wpid" ]; then kill "$wpid" 2>/dev/null || true; wait "$wpid" || true; fi
    case "$dir" in /tmp/wallpaperdesk-sway.??????) rm -rf -- "$dir";; esac
}
trap cleanup EXIT
trap 'exit 1' INT TERM
cd "$dir"
unset DISPLAY WAYLAND_DISPLAY SWAYSOCK
export HOME="$dir" XDG_RUNTIME_DIR="$dir" WLR_BACKENDS=headless WLR_RENDERER=pixman
export WLR_LIBINPUT_NO_DEVICES=1 WLR_HEADLESS_OUTPUTS=1
cat >config <<'EOF'
output * mode 640x360
font monospace 8
xwayland disable
swaybg_command -
EOF
sway -c "$dir/config" >sway.log 2>&1 &
wpid=$!
i=0
while true; do
    set -- "$dir"/wayland-*
    if [ -S "$1" ]; then WAYLAND_DISPLAY=$(basename "$1"); break; fi
    i=$((i+1))
    if [ "$i" -gt 100 ] || ! kill -0 "$wpid"; then cat sway.log; exit 1; fi
    sleep .1
done
export WAYLAND_DISPLAY
ffmpeg -hide_banner -loglevel error -nostdin -f lavfi -i color=c=red:size=160x90 -frames:v 1 -threads 1 red.png
ffmpeg -hide_banner -loglevel error -nostdin -f lavfi -i color=c=blue:size=160x90 -frames:v 1 -threads 1 blue.png
ffmpeg -hide_banner -loglevel error -nostdin -f lavfi -i color=c=red:size=160x90:rate=24 -t 10 -an -c:v libx264 -preset ultrafast red.mp4
ffmpeg -hide_banner -loglevel error -nostdin -f lavfi -i color=c=blue:size=160x90:rate=24 -t 10 -an -c:v libx264 -preset ultrafast blue.mp4
shot() {
    pixel=$(grim -g "320,180 1x1" -t ppm - | tail -c3 | od -An -tu1)
    echo "$1 $pixel" |tee -a samples
}
expect() {
    i=0
    until grep -Fq "$1" log; do
      i=$((i+1))
      if [ "$i" -gt 140 ] || ! kill -0 "$pid";then cat log;exit 1;fi
      sleep 0.05
    done
}
testmix() {
    echo "SWAY BLEND $*"
    : >samples
    "$app" --backend wayland --output HEADLESS-1 --software --verbose --seconds 6 --fade-ms 3000 -- "$@" >log 2>&1 &
    pid=$!
    expect 'ready step=1'
    sleep .5
    shot before
    expect 'blend from=1 to=2'
    sleep 1.33
    kill -HUP "$pid"
    expect 'paused'
    sleep .15
    shot middle
    sleep .4
    shot frozen
    kill -HUP "$pid"
    expect 'ready step=2'
    sleep .15
    shot after
    kill "$pid"
    wait "$pid"
    pid=
    cat log
    awk '/before/ { a=($2>240 && $4<10) }
         /middle/ { b=($2>85 && $4>85 && $2+$4>240); f=$2 }
         /frozen/ { c=(f==$2) }
         /after/  { d=($2<40 && $4>210) }
         END { if (!a || !b || !c || !d) { print "BAD_MIX";exit 1 } }' samples
}
testmix red.png blue.png
testmix red.mp4 blue.mp4
testmix red.png blue.mp4
testmix red.mp4 blue.png
echo WD_ALPHA_MODIFIER_OK
