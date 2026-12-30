#!/bin/sh
# Run with the path to the native Linux or macOS command. All media and the
# generated cache live inside the scratch directory printed below.
set -eu
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
scratch=$(mktemp -d)
echo "Offline rendering tests in $scratch"
cd "$scratch"
export HOME="$scratch" XDG_DATA_HOME="$scratch/user data"
mkdir 'clips #1'
source='clips #1/кадры и пробелы [1].mp4'
ffmpeg -v error -f lavfi -i testsrc2=size=320x180:rate=24 -f lavfi -i anullsrc=r=48000:cl=stereo \
  -t 2 -c:v libx264 -preset ultrafast -pix_fmt yuv420p -g 24 -bf 0 -threads 2 -c:a aac "$source"
cp "$source" original.mp4
audio() { ffmpeg -v error -i "$1" -map 0:a:0 -codec copy -f hash -; }
dimensions() { ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0:s=x "$1" | head -n 1; }
timing() { ffprobe -v error -select_streams v -show_entries frame=pts_time -of csv=p=0 "$1" | cut -d, -f1 | grep '[0-9]'; }
reject() { if "$@"; then echo 'Unexpected success' >&2; exit 1; fi; }
first=$("$bin" --upscale 2x balanced "$source")
echo "$first"
case "$first" in created*640x360*) ;; *) exit 1;; esac
file=$(printf '%s\n' "$first" | cut -f3)
test "$(dimensions "$file")" = 640x360
test "$(audio "$source")" = "$(audio "$file")"
test "$(timing "$source")" = "$(timing "$file")"
second=$("$bin" --upscale 2x balanced "$source")
test "$second" = "cached$(printf '%s\n' "$first" | cut -c8-)"
reject "$bin" --upscale 2x sharp "$source" "$source"
reject "$bin" --upscale 720 soft "$source" invalid.mkv
reject "$bin" --upscale 1080 bad "$source"
reject "$bin" --upscale 1000 soft "$source"
test ! -f invalid.mkv
if PATH=/empty "$bin" --upscale 2x balanced "$source"; then exit 1; fi
# Use a lossless remux to exercise rotation metadata.
if ffmpeg -h full 2>&1 | grep -q display_rotation; then
    ffmpeg -v error -display_rotation:v:0 90 -i "$source" -c copy upright.mp4
else
    ffmpeg -v error -i "$source" -c copy -metadata:s:v:0 rotate=90 upright.mp4
fi
ffprobe -v error -show_entries stream_side_data=rotation upright.mp4 | grep -Eq 'rotation=-?90'
"$bin" --upscale 720 sharp upright.mp4 turned.mp4
test "$(dimensions turned.mp4)" = 720x1280
test "$(audio turned.mp4)" = "$(audio "$source")"
reject "$bin" --upscale 720 soft turned.mp4 smaller.mp4
test ! -f smaller.mp4
# A VFR source plus a non-AAC track. Every video presentation time must survive.
ffmpeg -v error -i "$source" -vf "select='lt(n,20)+gt(n,30)'" -fps_mode passthrough \
  -c:v libx264 -threads 2 -preset ultrafast -c:a libopus varying.mkv
"$bin" --upscale 2x soft varying.mkv vfr.mp4
timing varying.mkv > expected
timing vfr.mp4 > actual
awk 'NR==FNR {t[FNR]=$1; n=FNR; next}
     FNR==1 {start=$1}
     (($1-start)-(t[FNR]-t[1]))^2 > 0.000004 {exit 1}
     END {if (n!=37 || FNR!=n || (start-t[1])^2>0.0004) exit 1}' expected actual
test "$(ffprobe -v error -select_streams a:0 -show_entries stream=codec_name -of csv=p=0 vfr.mp4)" = aac
# A video without an audio stream must remain silent.
ffmpeg -v error -i "$source" -c copy -an silent.mp4
"$bin" --upscale 2x balanced silent.mp4 'copy.mp4'
test -z "$(ffprobe -v error -select_streams a -show_entries stream=codec_name -of csv=p=0 copy.mp4)"
"$bin" --upscale 2160 balanced "$source" cancelled.mp4 &
encoder=$!
for x in $(seq 1 200); do
    if test -n "$(find . -name render.mp4 -print)"; then break; fi
    sleep 0.02
done
kill -TERM "$encoder"
rc=0
wait "$encoder" || rc=$?
test "$rc" -eq 130
test ! -e cancelled.mp4
test -z "$(find . -name '.wallpaperdesk-*' -print)"
cmp original.mp4 "$source"
# Changed file at the original path invalidates the reuse key.
cp silent.mp4 "$source"
third=$("$bin" --upscale 2x balanced "$source")
case "$third" in created*640x360*) ;; *) exit 1;; esac
test "$first" != "$third"
test -s "$file"
echo WD_UPSCALE_PASS
