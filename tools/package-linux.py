"""Package a native Linux or FreeBSD build without privileges or installation scripts."""
from argparse import ArgumentParser
import gzip
import io
import os
from pathlib import Path
import re
import struct
import tarfile

root = Path(__file__).resolve().parents[1]
version = re.search(r"project\(WallpaperDesk VERSION ([\d.]+)", (root / "CMakeLists.txt").read_text()).group(1)
epoch = int(os.environ.get("SOURCE_DATE_EPOCH", "0"))
targets = {
    # Release name, Debian architecture, ELF machine, word size.
    "x64": ("amd64", 62, 64),
    "x86": ("i386", 3, 32),
    "arm64": ("arm64", 183, 64),
    "armv7": ("armhf", 40, 32),
    "riscv64": ("riscv64", 243, 64),
    "loongarch64": ("loong64", 258, 64),
    "ppc64le": ("ppc64el", 21, 64),
    "ppc64": (None, 21, 64),
    "s390x": ("s390x", 22, 64),
}


def tar(entries):
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w", format=tarfile.GNU_FORMAT) as stream:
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
    debian, machine, bits = targets[arch]
    code = binary.read_bytes()
    if code[:4] != b"\x7fELF" or code[4] != bits // 32:
        raise ValueError(f"{binary} is not a {bits}-bit ELF")
    endian = ">" if code[5] == 2 else "<"
    if struct.unpack_from(endian + "H", code, 18)[0] != machine or (endian == ">") != (arch in ("s390x", "ppc64")):
        raise ValueError(f"Unexpected ELF architecture for {arch}")
    musl = b"/ld-musl-" in code
    bsd = b"/libexec/ld-elf.so.1" in code and b"libc.so.7" in code
    if not bsd and not musl and b"GLIBC_" not in code:
        raise ValueError("Expected a FreeBSD binary or a glibc or musl build")
    if version.encode() not in code or b"VARNETH INTERACTIVE" not in code or b"KodKalcor" not in code:
        raise ValueError("Build version, developer or publisher missing")
    if b"gtk_builder_new_from_string" not in code:
        raise ValueError("Build with the GTK editor enabled before packaging")
    if deb and (musl or bsd or not debian):
        raise ValueError("Debian packages require a glibc build")
    dest.mkdir(parents=True, exist_ok=True)
    system = "freebsd" if bsd else "linux"
    name = f"WallpaperDesk-{version}-{system}-{arch}" + ("-musl" if musl else "")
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
        payload = tar([("./usr/" + path, data, mode) for path, data, mode in files + assets])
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
Recommends: libx11-6, libxext6, libxinerama1, mpv, libwayland-client0, libwayland-egl1, libegl1, libmpv2 | libmpv1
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
    parser.add_argument("arch", choices=targets)
    parser.add_argument("--dest", type=Path, default=root / "dist")
    parser.add_argument("--deb", action="store_true")
    args = parser.parse_args()
    package(args.binary, args.arch, args.dest, args.deb)
