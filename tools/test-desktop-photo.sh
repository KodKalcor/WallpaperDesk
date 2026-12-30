#!/bin/sh
# Test persistent desktop adapters without touching a user's settings.
set -eu
app=$1
photo=${2:-examples/Горное озеро.png}
test -x "$app" && test -f "$photo"
dir=$(mktemp -d /tmp/wallpaperdesk-photo.XXXXXX)
dir=$(cd "$dir" && pwd -P)
file="$dir/L'été \ Lake #1.png"
cleanup() {
    rm -f "$dir/gsettings" "$dir/plasma-apply-wallpaperimage" "$file" \
        "$dir/video.mp4" "$dir/log" "$dir/expected"
    rmdir "$dir"
}
trap cleanup EXIT
trap 'exit 1' INT TERM
cp "$photo" "$file"
cp "$photo" "$dir/video.mp4"
cat >"$dir/gsettings" <<'STUB'
#!/bin/sh
printf '%s\n' "$@" >>"$WD_CAPTURE"
STUB
cp "$dir/gsettings" "$dir/plasma-apply-wallpaperimage"
chmod 700 "$dir/gsettings" "$dir/plasma-apply-wallpaperimage"
export WD_CAPTURE="$dir/log"
run() {
    # Even if the stub is missing, never fall back to the real command.
    PATH="$dir" "$app" "$@"
}
run --backend mate --fit contain -- "$file"
printf '%s\n' set org.mate.background picture-filename "'$dir/L\'été \\\\ Lake #1.png'" \
    set org.mate.background picture-options scaled >"$dir/expected"
cmp "$dir/expected" "$dir/log"
if run --backend mate -- "$file" "$dir/video.mp4"; then exit 1; fi
cmp "$dir/expected" "$dir/log"
: >"$dir/log"
run --backend gnome --fit cover -- "$file"
uri="file://$dir/L%27%C3%A9t%C3%A9%20%5C%20Lake%20%231.png"
printf '%s\n' set org.gnome.desktop.background picture-uri "$uri" \
    set org.gnome.desktop.background picture-uri-dark "$uri" \
    set org.gnome.desktop.background picture-options zoom >"$dir/expected"
cmp "$dir/expected" "$dir/log"
: >"$dir/log"
run --backend kde --fit center -- "$file"
printf '%s\n' --fill-mode pad "$file" >"$dir/expected"
cmp "$dir/expected" "$dir/log"
echo 'Desktop photo commands OK'
