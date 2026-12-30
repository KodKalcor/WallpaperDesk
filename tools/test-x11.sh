#!/bin/sh
# Usage: sh tools/test-x11.sh /path/to/Xvfb ./build/wd_x11_test
set -eu
dir=$(mktemp -d)
server=
cleanup() {
    if [ -n "$server" ]; then kill "$server" 2>/dev/null || true; wait "$server" || true; fi
    rm -f "$dir/display" "$dir/log"
    rmdir "$dir"
}
trap cleanup EXIT
trap 'exit 1' INT TERM
"$1" -displayfd 3 -screen 0 640x480x24 -nolisten tcp -ac 3>"$dir/display" >"$dir/log" 2>&1 &
server=$!
i=0
while [ ! -s "$dir/display" ]; do
    i=$((i+1))
    if [ "$i" -gt 100 ] || ! kill -0 "$server"; then cat "$dir/log"; exit 1; fi
    sleep 0.1
done
display=$(cat "$dir/display")
case "$display" in ''|*[!0-9]*) exit 1;; esac
export DISPLAY=":$display"
"$2" "$DISPLAY"
