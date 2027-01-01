"""Verify the complete release in dist and optionally write SHA256SUMS.txt."""
from argparse import ArgumentParser
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import re
import stat
import tarfile
from zipfile import ZipFile

from release_zip import desktop_guide, examples, root, version
from release_targets import linux, validate_linux, windows

prefix = f"WallpaperDesk-{version}-"
required = {
    "android.apk": {"classes.dex", "AndroidManifest.xml"} |
                   {f"lib/{abi}/libwallpaperdesk.so" for abi in ("arm64-v8a", "armeabi-v7a", "x86", "x86_64")},
    "ios-source.zip": {"WallpaperDesk.xcodeproj/project.pbxproj", "LICENSE", "README.md",
                       "src/update_public.h", "src/update.c", "src/upscale.c", "src/upscale_x86.h",
                       "platforms/apple/avexport.c",
                       "src/compare.c", "src/compare.h", "platforms/apple/proof.c", "platforms/apple/proof.h",
                       "platforms/apple/stage.c", "platforms/apple/updates.c", "platforms/ios/enlarge.c"},
    "macos-universal.zip": {"WallpaperDesk.app/Contents/MacOS/WallpaperDesk",
                            "WallpaperDesk.app/Contents/_CodeSignature/CodeResources"},
    "gnome-shell.zip": {"metadata.json", "extension.js", "README.md", "LICENSE"},
    "plasma6.zip": {"metadata.json", "contents/ui/main.qml", "contents/ui/DesktopView.qml",
                    "contents/ui/VideoLayer.qml", "contents/ui/PhotoLayer.qml", "contents/images/idle.png",
                    "README.md", "LICENSE"},
    "examples.zip": {"LICENSE", "README.md"},
}
for target in windows:
    required[f"windows-{target}.zip"] = {"WallpaperDesk.exe", "wdctl.exe", "DeskLibrary.exe",
                                        "DeskVideo.exe", "DeskPhoto.exe", "LICENSE", "START.txt"}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def updater(code, name, *, key=True, url=True, wide=False, count=1):
    """Catch missing update support and stale QA binaries before signing."""
    if key:
        public = (root / "src/update_public.h").read_bytes()
        match = re.search(rb'#define WD_PUBLIC_KEY_HEX "([0-9a-f]{844})"', public)
        require(match and code.count(match[1]) >= count, f"{name}: wrong or missing update key")
    if url:
        target = "https://github.com/KodKalcor/WallpaperDesk/releases/latest/download/WallpaperDesk.files"
        require(code.count(target.encode("utf-16le" if wide else "ascii")) >= count,
                f"{name}: missing release catalog URL")


def verify_zip(file, names, samples):
    with ZipFile(file) as z:
        items = z.namelist()
        require(len(items) == len(set(items)) and names.issubset(items), f"{file.name}: missing or duplicate files")
        for entry in z.infolist():
            name = entry.filename
            p = PurePosixPath(name)
            require(not (p.is_absolute() or ".." in p.parts or "\\" in name or ":" in name or
                         stat.S_ISLNK(entry.external_attr >> 16) or
                         p.suffix.lower() in {".pfx", ".p12", ".pem", ".key", ".jks", ".keystore", ".pdb",
                                              ".dpapi", ".pkcs8", ".p8"}),
                    f"{file.name}: unexpected file {name}")
        require(z.testzip() is None, f"{file.name}: CRC failure")
        for suffix, guide in (("-gnome-shell.zip", "27-gnome.md"), ("-plasma6.zip", "26-plasma.md"),
                              ("-ios-source.zip", "20-ios.md")):
            if file.name.endswith(suffix):
                require(z.read("README.md") == desktop_guide(guide), f"Outdated guide in {file.name}")
                require(z.read("LICENSE") == (root / "LICENSE").read_bytes(), f"Outdated license in {file.name}")
        if "-windows-" in file.name:
            updater(z.read("DeskLibrary.exe"), file.name, wide=True)
            require(z.read("START.txt") == (root / "packaging/START.txt").read_bytes(),
                    f"Outdated quick start in {file.name}")
        if file.name.endswith("-macos-universal.zip"):
            updater(z.read("WallpaperDesk.app/Contents/MacOS/WallpaperDesk"), file.name, count=2)
        if file.name.endswith("-android.apk"):
            updater(z.read("classes.dex"), file.name, key=False)
            for name in names:
                if name.endswith(".so"):
                    updater(z.read(name), name, url=False)
        if file.name.endswith("-ios-source.zip"):
            for name in items:
                if name.endswith((".c", ".h")) and name != "platforms/ios/Build.h":
                    require(z.read(name) == (root / name).read_bytes(), f"Outdated Xcode file {name}")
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
        if file.name.endswith(("examples.zip", "ios-source.zip", "macos-universal.zip")) or "-windows-" in file.name:
            base = "WallpaperDesk.app/Contents/Resources/" if "-macos-" in file.name else ""
            for name, data in samples.items():
                require(z.read(base + name) == data, f"{file.name}: sample mismatch in {name}")


def binary(data, filename):
    deb = filename.startswith("./usr/")
    executable = PurePosixPath(filename)
    if deb:
        assets = {
            PurePosixPath("usr/share/doc/wallpaperdesk/copyright"): root / "LICENSE",
            PurePosixPath("usr/share/doc/wallpaperdesk/README.md"): root / "platforms/unix/START.md",
            PurePosixPath("usr/share/applications/wallpaperdesk.desktop"): root / "platforms/unix/wallpaperdesk.desktop",
            PurePosixPath("usr/share/icons/hicolor/scalable/apps/wallpaperdesk.svg"): root / "res/mark.svg",
        }
        expected = set(assets) | {executable}
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as archive:
        seen, dirs = set(), set()
        for item in archive:
            path = PurePosixPath(item.name)
            require(path not in seen and not path.is_absolute() and ".." not in path.parts and
                    (item.isfile() or (deb and item.isdir())), f"Invalid tar member {item.name}")
            if deb:
                require(item.uid == item.gid == 0, f"Wrong owner for {item.name}")
                if path.parts:
                    require(path.parts[0] == "usr" and path.parent in dirs,
                            f"Missing or misplaced Debian directory for {item.name}")
                if item.isdir():
                    require(item.mode == 0o755, f"Invalid directory permissions for {item.name}")
                    dirs.add(path)
                elif path != executable:
                    require(path in assets and item.mode == 0o644, f"Unexpected Debian asset {item.name}")
                    require(archive.extractfile(item).read() == assets[path].read_bytes(),
                            f"Outdated Debian asset {item.name}")
            seen.add(path)
        if deb:
            require(seen - dirs == expected and dirs == {p for f in expected for p in f.parents},
                    "Unexpected Debian package contents")
        require(executable in seen, f"Missing executable in {filename}")
        item = archive.getmember(filename)
        require(item.isfile() and item.mode == 0o755, f"Invalid executable permissions in {filename}")
        return archive.extractfile(item).read()


def deb_binary(data, arch=None):
    require(data.startswith(b"!<arch>\n"), "Invalid ar signature")
    i = 8
    for part in ("debian-binary", "control.tar.gz", "data.tar.gz"):
        require(data[i:i+16].strip() == part.encode() + b"/" and data[i+58:i+60] == b"`\n", "Invalid ar member")
        size = int(data[i+48:i+58])
        i += 60
        content = data[i:i+size]
        require(size > 0 and len(content) == size, f"Truncated {part}")
        if part == "debian-binary":
            require(content == b"2.0\n", "Incorrect Debian package format")
        elif part == "control.tar.gz":
            with tarfile.open(fileobj=io.BytesIO(content), mode="r:gz") as control:
                require(control.getnames() == ["./control"] and control.getmember("./control").isfile(),
                        "Unexpected Debian control files")
                lines = control.extractfile("./control").read().decode().splitlines()
                require("Package: wallpaperdesk" in lines and f"Version: {version}" in lines and
                        (arch is None or f"Architecture: {linux[arch][0]}" in lines),
                        "Incorrect Debian package metadata")
        i += size + (size & 1)
    require(i == len(data), "Inconsistent .deb length")
    return binary(content, "./usr/bin/wallpaperdesk")


def verify(folder):
    expected = set(required) | {f"windows-{cpu}.msi" for cpu in windows}
    expected.update(f"linux-{arch}.{ext}" for arch in linux for ext in ("tar.gz", "deb"))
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
            validate_linux(label.removeprefix("linux-").removesuffix(".tar.gz"), code)
            require(version.encode() in code, f"Wrong executable in {label}")
            updater(code, label)
        elif label.endswith(".deb"):
            archive = folder / (prefix + label.removesuffix(".deb") + ".tar.gz")
            arch = label.removeprefix("linux-").removesuffix(".deb")
            require(deb_binary(raw, arch) == binary(archive.read_bytes(), "WallpaperDesk/wallpaperdesk"),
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
