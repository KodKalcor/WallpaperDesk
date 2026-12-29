"""Package an Intel + Apple Silicon executable as a development app bundle."""
import argparse
import hashlib
from pathlib import Path
import plistlib
import re
import shutil
import stat
import struct
import subprocess
import tempfile
import zipfile

root = Path(__file__).resolve().parents[1]
version = re.search(r"project\(WallpaperDesk VERSION ([\d.]+)", (root / "CMakeLists.txt").read_text()).group(1)


def verify_adhoc(section, start, length, contents):
    """Check page and resource digests for a local ad-hoc signature, without a CMS identity."""
    blob = section[start:start+length]
    magic, size, count = struct.unpack_from(">3I", blob)
    if magic != 0xFADE0CC0 or size > len(blob):
        raise ValueError("Invalid embedded signature")
    entries = dict(struct.unpack_from(">II", blob, 12 + i * 8) for i in range(count))
    if 0 not in entries:
        raise ValueError("No CodeDirectory")
    directory = blob[entries[0]:]
    kind, length, _, flags, offset, _, specials, pages, limit = struct.unpack_from(">9I", directory)
    n, algorithm, _, page = struct.unpack_from(">4B", directory, 36)
    if kind != 0xFADE0C02 or not flags & 2 or n != 32 or algorithm != 2 or not 1 <= page <= 20:
        raise ValueError("Expected an ad-hoc SHA-256 CodeDirectory")
    width = 1 << page
    if limit != start or pages != (limit + width - 1) // width or offset + pages * n > length:
        raise ValueError("Invalid signed page range")
    for number in range(pages):
        chunk = section[width*number:min(limit, width*(number+1))]
        pos = offset + number*n
        if directory[pos:pos+n] != hashlib.sha256(chunk).digest():
            raise ValueError(f"Code page {number} failed verification")
    for slot, path in [(1, "Info.plist"), (3, "_CodeSignature/CodeResources")]:
        pos = offset - slot*n
        if specials < slot or directory[pos:pos+n] != hashlib.sha256((contents / path).read_bytes()).digest():
            raise ValueError(f"{path} failed verification")
    print(f"Verified {pages} signed code pages plus Info.plist and CodeResources")


def verify_binary(binary):
    data = binary.read_bytes()
    magic, count = struct.unpack_from(">II", data)
    if magic != 0xCAFEBABE or count != 2:
        raise ValueError("A two-architecture universal Mach-O executable is required")
    cpu_types = set()
    for i in range(count):
        cpu, sub, offset, length, alignment = struct.unpack_from(">5I", data, 8 + 20 * i)
        section = data[offset:offset + length]
        header, arch, subtype, kind, commands = struct.unpack_from("<5I", section)
        if (len(section) != length or alignment > 30 or offset % (1 << alignment) or
                header != 0xFEEDFACF or arch != cpu or subtype != sub or kind != 2):
            raise ValueError("Bad architecture header")
        pos, signed, supported = 32, False, False
        for _ in range(commands):
            cmd, size = struct.unpack_from("<II", section, pos)
            if size < 8 or pos + size > length:
                raise ValueError("Bad load command")
            if cmd == 0x32:
                platform, start = struct.unpack_from("<II", section, pos + 8)
                supported = platform == 1 and start <= 0x0B0000
            if cmd == 0x1D:
                at, n = struct.unpack_from("<II", section, pos + 8)
                signed = at + n <= length and section[at:at+4] == b"\xfa\xde\x0c\xc0"
                if signed:
                    verify_adhoc(section, at, n, binary.parent.parent)
            pos += size
        if not (signed and supported and b"VARNETH INTERACTIVE" in section and
                version.encode() in section and b"KodKalcor" in section):
            raise ValueError("Invalid version, platform, credits or missing signature")
        cpu_types.add(cpu)
    if cpu_types != {0x01000007, 0x0100000C}:
        raise ValueError("Expected arm64 and x86_64")


def bundle(binary, rcodesign, destination):
    destination.mkdir(parents=True, exist_ok=True)
    name = f"WallpaperDesk-{version}-macos-universal.zip"
    work = root / "out" / "mac"
    work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=work) as temporary:
        stage = Path(temporary)
        app = stage / "WallpaperDesk.app"
        contents = app / "Contents"
        resources = contents / "Resources"
        examples = resources / "examples"
        executable = contents / "MacOS" / "WallpaperDesk"
        examples.mkdir(parents=True)
        executable.parent.mkdir()
        shutil.copyfile(binary, executable)
        executable.chmod(0o755)
        source = (root / "platforms/mac/Info.plist.in").read_bytes()
        manifest = source.replace(b"@PROJECT_VERSION@", version.encode())
        if plistlib.loads(manifest)["CFBundleExecutable"] != executable.name:
            raise ValueError("Bundle executable mismatch")
        (contents / "Info.plist").write_bytes(manifest)
        shutil.copy(root / "res/WallpaperDesk.icns", resources)
        shutil.copy(root / "LICENSE", resources)
        for file in (root / "examples").iterdir():
            if file.suffix in (".png", ".mp4", ".wdlist"):
                shutil.copyfile(file, examples / file.name)
        if len(list(examples.iterdir())) != 8:
            raise ValueError("Incomplete example library")
        if rcodesign:
            subprocess.run([rcodesign, "sign", app], check=True)
            # rcodesign verify expects a CMS certificate, which is absent in an ad-hoc build.
            # Verify both executable slices and the resource envelope below.
        else:
            subprocess.run(["codesign", "--force", "--sign", "-", app], check=True)
            subprocess.run(["codesign", "--verify", "--strict", app], check=True)
        verify_binary(executable)
        records = plistlib.loads((contents / "_CodeSignature/CodeResources").read_bytes())
        if "Resources/WallpaperDesk.icns" not in records["files2"]:
            raise ValueError("Bundle resource envelope missing")
        for file in resources.rglob("*"):
            if file.is_file():
                relative = file.relative_to(contents).as_posix()
                record = records["files2"].get(relative)
                if not record or record["hash2"] != hashlib.sha256(file.read_bytes()).digest():
                    raise ValueError(f"Invalid resource digest for {relative}")
        package = stage / name
        with zipfile.ZipFile(package, "w") as archive:
            for file in sorted(app.rglob("*")):
                if file.is_file():
                    entry = zipfile.ZipInfo(file.relative_to(stage).as_posix())
                    entry.create_system = 3
                    entry.external_attr = (stat.S_IFREG | (0o755 if file == executable else 0o644)) << 16
                    archive.writestr(entry, file.read_bytes(), compress_type=zipfile.ZIP_DEFLATED)
        with zipfile.ZipFile(package) as archive:
            exe_name = "WallpaperDesk.app/Contents/MacOS/WallpaperDesk"
            if archive.testzip() or not (archive.getinfo(exe_name).external_attr >> 16) & 0o111:
                raise ValueError("Broken ZIP or lost execute permission")
            if archive.read(exe_name) != executable.read_bytes():
                raise ValueError("Packaged executable differs from the signed binary")
        shutil.copyfile(package, destination / name)
        print(destination / name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--rcodesign", type=Path, help="Optional path to the cross-platform signing tool")
    parser.add_argument("--dest", type=Path, default=root / "dist")
    args = parser.parse_args()
    bundle(args.binary, args.rcodesign, args.dest)
