"""Check both Linux packages and reject broken DEB layouts before publishing."""
from argparse import ArgumentParser
import io
from pathlib import Path
import runpy
import tarfile

from release_targets import linux, validate_linux
from release_zip import root, version

verify = runpy.run_path(str(Path(__file__).with_name("verify-release.py")))
binary, deb_binary = verify["binary"], verify["deb_binary"]
exe = "./usr/bin/wallpaperdesk"
docdir = "./usr/share/doc/wallpaperdesk"


def reject(reason, func, *args):
    try:
        func(*args)
    except ValueError:
        return
    raise AssertionError(f"Accepted {reason}")


def damaged(archive, problem):
    """Produce a well-formed tar with one specific installation defect."""
    data = io.BytesIO()
    with tarfile.open(fileobj=io.BytesIO(archive), mode="r:gz") as src, \
            tarfile.open(fileobj=data, mode="w:gz") as dst:
        members = src.getmembers()
        if problem == "late parent":
            members.sort(key=lambda member: member.name == docdir)
        for item in members:
            if problem == "missing parent" and item.name == docdir:
                continue
            if problem == "missing license" and item.name == docdir + "/copyright":
                continue
            if item.name == exe:
                if problem == "wrong owner":
                    item.uid = 1
                elif problem == "wrong permissions":
                    item.mode = 0o644
                elif problem == "symlink":
                    item.type, item.linkname, item.size = tarfile.SYMTYPE, "../missing", 0
            dst.addfile(item, src.extractfile(item) if item.isfile() else None)
    return data.getvalue()


def check(folder, arch):
    prefix = f"WallpaperDesk-{version}-linux-{arch}."
    deb = (folder / (prefix + "deb")).read_bytes()
    code = deb_binary(deb, arch)
    validate_linux(arch, code)
    if code != binary((folder / (prefix + "tar.gz")).read_bytes(), "WallpaperDesk/wallpaperdesk"):
        raise ValueError(f"{arch} executables differ")
    other = next(target for target in linux if target != arch)
    reject("wrong architecture", deb_binary, deb, other)
    reject("wrong ELF", validate_linux, other, code)
    reject("truncated DEB", deb_binary, deb[:-2], arch)
    # Retain data.tar.gz only to test precisely the filesystem payload.
    pos = 8
    for _ in range(3):
        size = int(deb[pos+48:pos+58])
        payload = deb[pos+60:pos+60+size]
        pos += 60 + size + size % 2
    for problem in ("missing parent", "late parent", "missing license",
                    "wrong owner", "wrong permissions", "symlink"):
        reject(problem, binary, damaged(payload, problem), exe)
    print(f"{arch} validated, 9 invalid packages or binaries rejected")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--dist", type=Path, default=root / "dist")
    args = parser.parse_args()
    for target in linux:
        check(args.dist, target)
