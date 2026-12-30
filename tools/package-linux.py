"""Package a native Linux build without installation scripts."""
from argparse import ArgumentParser
import gzip
import io
import os
from pathlib import Path, PurePosixPath
import re
import tarfile

from release_zip import root, version
from release_targets import linux, validate_linux

epoch = int(os.environ.get("SOURCE_DATE_EPOCH", "0"))


def tar(entries, *, directories=False):
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w", format=tarfile.GNU_FORMAT) as stream:
        if directories:
            # dpkg creates directories from tar members. Extracting a single
            # file with tar or dpkg-deb can hide a missing parent directory.
            parents = {parent for path, _, _ in entries for parent in PurePosixPath(path).parents}
            for parent in sorted(parents, key=lambda p: (len(p.parts), p.as_posix())):
                item = tarfile.TarInfo("./" + parent.as_posix() if parent.parts else ".")
                item.type, item.mode, item.mtime = tarfile.DIRTYPE, 0o755, epoch
                item.uname = item.gname = "root"
                stream.addfile(item)
        for path, content, mode in sorted(entries):
            item = tarfile.TarInfo(path)
            item.size, item.mode, item.mtime = len(content), mode, epoch
            item.uname = item.gname = "root"
            stream.addfile(item, io.BytesIO(content))
    return gzip.compress(data.getvalue(), compresslevel=9, mtime=epoch)


def ar(name, payload):
    header = f"{name+'/':16}{epoch:<12}{0:<6}{0:<6}{100644:<8}{len(payload):<10}`\n"
    if len(header) != 60:
        raise ValueError("Invalid archive header")
    return header.encode("ascii") + payload + (b"\n" if len(payload) % 2 else b"")


def package(binary, arch, dest, deb):
    debian = linux[arch][0]
    code = binary.read_bytes()
    validate_linux(arch, code)
    if version.encode() not in code or b"VARNETH INTERACTIVE" not in code or b"KodKalcor" not in code:
        raise ValueError("Build version, developer or publisher missing")
    if b"gtk_builder_new_from_string" not in code:
        raise ValueError("Build with the GTK editor enabled before packaging")
    dest.mkdir(parents=True, exist_ok=True)
    name = f"WallpaperDesk-{version}-linux-{arch}"
    assets = [
        ("share/applications/wallpaperdesk.desktop", (root / "platforms/unix/wallpaperdesk.desktop").read_bytes(), 0o644),
        ("share/icons/hicolor/scalable/apps/wallpaperdesk.svg", (root / "res/mark.svg").read_bytes(), 0o644),
    ]
    license_text = (root / "LICENSE").read_bytes()
    help_text = (root / "platforms/unix/START.md").read_bytes()
    files = [("wallpaperdesk", code, 0o755), ("LICENSE", license_text, 0o644), ("START.md", help_text, 0o644)]
    archive = tar([(f"WallpaperDesk/{path}", data, mode) for path, data, mode in files + assets])
    with tarfile.open(fileobj=io.BytesIO(archive)) as check:
        if check.extractfile("WallpaperDesk/wallpaperdesk").read() != code:
            raise ValueError("Archive verification failed")
    (dest / (name + ".tar.gz")).write_bytes(archive)
    if deb:
        files = [("bin/wallpaperdesk", code, 0o755), ("share/doc/wallpaperdesk/copyright", license_text, 0o644),
                 ("share/doc/wallpaperdesk/README.md", help_text, 0o644)]
        payload = tar([("./usr/" + path, data, mode) for path, data, mode in files + assets], directories=True)
        glibc = max(tuple(map(int, tag.split(b"."))) for tag in re.findall(rb"GLIBC_([\d.]+)", code))
        minimum = ".".join(map(str, glibc))
        installed = sum((len(data) + 1023) // 1024 for _, data, _ in files + assets)
        control = f"""Package: wallpaperdesk
Version: {version}
Architecture: {debian}
Section: graphics
Priority: optional
Installed-Size: {installed}
Maintainer: KodKalcor <47865536+KodKalcor@users.noreply.github.com>
Homepage: https://github.com/KodKalcor/WallpaperDesk
Depends: libc6 (>= {minimum}), libgtk-3-0t64 | libgtk-3-0 (>= 3.24), libimlib2t64 | libimlib2
Recommends: libdbus-1-3, libx11-6, libxext6, libxinerama1, libxcomposite1, libxrender1, ca-certificates, libcurl4t64 | libcurl4, libssl3t64 | libssl3 | libssl1.1, mpv, libwayland-client0, libwayland-egl1, libegl1, libmpv2 | libmpv1
Suggests: ffmpeg, qml6-module-qtmultimedia, plasma-workspace, xdg-desktop-portal, gstreamer1.0-x, gstreamer1.0-plugins-base, gstreamer1.0-plugins-good, gstreamer1.0-libav
Description: Local photo and video wallpapers with scheduled playlists
 Set images or play a local media collection on X11 and supported Wayland
 desktops. Includes a GTK editor, command-line controls and per-step timing.
 Developed by KodKalcor and published by VARNETH INTERACTIVE.
"""
        metadata = tar([("./control", control.encode(), 0o644)])
        data = b"!<arch>\n" + ar("debian-binary", b"2.0\n") + ar("control.tar.gz", metadata) + ar("data.tar.gz", payload)
        (dest / (name + ".deb")).write_bytes(data)
    print(name)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("arch", choices=linux)
    parser.add_argument("--dest", type=Path, default=root / "dist")
    parser.add_argument("--deb", action="store_true")
    args = parser.parse_args()
    package(args.binary, args.arch, args.dest, args.deb)
