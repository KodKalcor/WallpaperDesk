"""Verify the complete release in dist and optionally write SHA256SUMS.txt."""
from argparse import ArgumentParser
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import stat
import tarfile
from zipfile import ZipFile

from release_zip import examples, root, version

prefix = f"WallpaperDesk-{version}-"
systems = {
    "linux": "x64 x86 arm64 armv7 riscv64 loongarch64 ppc64le s390x",
    "freebsd": "x64 x86 arm64 armv7 riscv64 ppc64 ppc64le",
    "netbsd": "x64 x86 arm64 armv7 riscv64 ppc mips mipsel sparc64",
    "openbsd": "x64 x86 arm64 armv7 riscv64 ppc ppc64 mips64 mips64el sparc64",
    "dragonfly": "x64",
    "illumos": "x64",
}
required = {
    "android.apk": {"classes.dex", "AndroidManifest.xml"} |
                   {f"lib/{abi}/libwallpaperdesk.so" for abi in ("arm64-v8a", "armeabi-v7a", "x86", "x86_64")},
    "ios-source.zip": {"WallpaperDesk.xcodeproj/project.pbxproj", "LICENSE"},
    "macos-universal.zip": {"WallpaperDesk.app/Contents/MacOS/WallpaperDesk",
                            "WallpaperDesk.app/Contents/_CodeSignature/CodeResources"},
    "chromeos.zip": {"manifest.json", "WallpaperDesk.html", "chromeos.js", "LICENSE"},
    "web.zip": {"WallpaperDesk.html", "LICENSE"},
    "gnome-shell.zip": {"metadata.json", "extension.js", "README.md", "LICENSE"},
    "plasma6.zip": {"metadata.json", "contents/ui/main.qml", "contents/ui/DesktopView.qml",
                    "contents/ui/VideoLayer.qml", "contents/ui/PhotoLayer.qml", "contents/images/idle.png",
                    "README.md", "LICENSE"},
    "examples.zip": {"LICENSE", "README.md"},
}
for target in ("x64", "x86", "arm64"):
    required[f"windows-{target}.zip"] = {"WallpaperDesk.exe", "wdctl.exe", "DeskLibrary.exe",
                                        "DeskVideo.exe", "DeskPhoto.exe", "LICENSE", "START.txt"}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def verify_zip(file, names, samples):
    with ZipFile(file) as z:
        items = z.namelist()
        require(len(items) == len(set(items)) and names.issubset(items), f"{file.name}: missing or duplicate files")
        for entry in z.infolist():
            name = entry.filename
            p = PurePosixPath(name)
            require(not (p.is_absolute() or ".." in p.parts or "\\" in name or ":" in name or
                         stat.S_ISLNK(entry.external_attr >> 16) or
                         p.suffix.lower() in {".pfx", ".p12", ".pem", ".key", ".jks", ".keystore", ".pdb"}),
                    f"{file.name}: unexpected file {name}")
        require(z.testzip() is None, f"{file.name}: CRC failure")
        if file.name.endswith("-gnome-shell.zip"):
            manifest = json.loads(z.read("metadata.json"))
            require(manifest["uuid"] == "wallpaperdesk@kodkalcor.github.io" and
                    manifest["shell-version"] == ["49", "50", "51"] and
                    manifest["version-name"] == version, "Incorrect GNOME Shell metadata")
            require(set(items) == names, "Unexpected GNOME extension payload")
            for name in ("metadata.json", "extension.js"):
                require(z.read(name) == (root / "platforms" / "gnome" / name).read_bytes(),
                        f"Outdated GNOME component {name}")
        if file.name.endswith("-plasma6.zip"):
            manifest = json.loads(z.read("metadata.json"))
            require(manifest["KPackageStructure"] == "Plasma/Wallpaper" and
                    manifest["KPlugin"]["Id"] == "io.github.kodkalcor.wallpaperdesk" and
                    manifest["KPlugin"]["Version"] == version, "Incorrect Plasma package metadata")
            require(z.read("contents/images/idle.png") == samples["examples/Горное озеро.png"],
                    "Incorrect Plasma fallback image")
            for name in names:
                if name.endswith(".qml"):
                    require(z.read(name) == (root / "platforms" / "plasma" / name).read_bytes(),
                            f"Outdated Plasma component {name}")
        if file.name.endswith("-chromeos.zip"):
            manifest = json.loads(z.read("manifest.json"))
            require(manifest["version"] == version and manifest["permissions"] == ["wallpaper"] and
                    not manifest.get("host_permissions"), "Check ChromeOS version or permissions")
        if file.name.endswith(("examples.zip", "ios-source.zip", "macos-universal.zip")) or "-windows-" in file.name:
            base = "WallpaperDesk.app/Contents/Resources/" if "-macos-" in file.name else ""
            for name, data in samples.items():
                require(z.read(base + name) == data, f"{file.name}: sample mismatch in {name}")


def binary(data, filename):
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as archive:
        files = archive.getmembers()
        require(len(files) == len({p.name for p in files}) and
                all(p.isfile() and not p.name.startswith("/") and ".." not in p.name.split("/") for p in files),
                "Invalid tar member")
        item = archive.getmember(filename)
        require(item.mode & 0o111 == 0o111, f"Missing executable bit in {filename}")
        return archive.extractfile(item).read()


def deb_binary(data):
    require(data.startswith(b"!<arch>\n"), "Invalid ar signature")
    i = 8
    for part in ("debian-binary", "control.tar.gz", "data.tar.gz"):
        require(data[i:i+16].strip() == part.encode() + b"/" and data[i+58:i+60] == b"`\n", "Invalid ar member")
        size = int(data[i+48:i+58])
        i += 60
        content = data[i:i+size]
        i += size + (size & 1)
    require(i == len(data), "Inconsistent .deb length")
    return binary(content, "./usr/bin/wallpaperdesk")


def verify(folder):
    expected = set(required) | {f"windows-{cpu}.msi" for cpu in ("x64", "x86", "arm64")}
    for system, archs in systems.items():
        for arch in archs.split():
            expected.add(f"{system}-{arch}.tar.gz")
            if system == "linux":
                expected.update({f"linux-{arch}-musl.tar.gz", f"linux-{arch}.deb"})
    found = {f.name[len(prefix):] for f in folder.glob(prefix + "*") if f.is_file()}
    require(found == expected, f"Missing: {sorted(expected-found)}. Unexpected: {sorted(found-expected)}.")
    samples, sums, seen = examples(), [], set()
    for label in sorted(found):
        path = folder / (prefix + label)
        require(not path.is_symlink() and path.is_file(), f"Unexpected path {path.name}")
        raw = path.read_bytes()
        digest = hashlib.sha256(raw).hexdigest()
        require(raw and digest not in seen, f"Empty or duplicate artifact {path.name}")
        seen.add(digest)
        if label in required:
            verify_zip(path, required[label], samples)
        elif label.endswith(".tar.gz"):
            code = binary(raw, "WallpaperDesk/wallpaperdesk")
            require(code.startswith(b"\x7fELF") and version.encode() in code, f"Wrong executable in {label}")
            if label == "illumos-x64.tar.gz":
                require(b"/lib/amd64/ld.so.1\0" in code and b"libsocket.so.1\0" in code and
                        b"gst_video_overlay_set_window_handle" in code, "Wrong illumos dependencies")
                with tarfile.open(fileobj=io.BytesIO(raw), mode="r:gz") as archive:
                    base = "WallpaperDesk/examples/"
                    clip = archive.extractfile(base + "Aurora.ogv").read()
                    show = archive.extractfile(base + "Show.wdlist").read()
                    require(clip.startswith(b"OggS") and b"theora" in clip[:128] and
                            archive.extractfile(base + "Lake.png").read() == samples["examples/Горное озеро.png"] and
                            b"\tLake.png\n" in show and b"\tAurora.ogv\n" in show, "Wrong illumos samples")
        elif label.endswith(".deb"):
            archive = folder / (prefix + label.removesuffix(".deb") + ".tar.gz")
            require(deb_binary(raw) == binary(archive.read_bytes(), "WallpaperDesk/wallpaperdesk"),
                    f"Binary mismatch for {label}")
        elif label.endswith(".msi"):
            require(raw.startswith(bytes.fromhex("D0CF11E0A1B11AE1")), f"Invalid MSI header in {label}")
        sums.append(f"{digest}  {path.name}\n")
    return "".join(sums).encode("ascii")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--dist", type=Path, default=root / "dist")
    parser.add_argument("--write-checksums", action="store_true")
    args = parser.parse_args()
    checksums = verify(args.dist)
    manifest = args.dist / "SHA256SUMS.txt"
    if args.write_checksums:
        manifest.write_bytes(checksums)
    require(checksums == manifest.read_bytes().replace(b"\r\n", b"\n"), "Checksum file differs")
    print(f"Verified {len(checksums.splitlines())} packages for WallpaperDesk {version}.")
