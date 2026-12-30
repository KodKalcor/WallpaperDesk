"""Small, deterministic flat archives with a verified set of relative paths."""
from pathlib import Path, PurePosixPath
import re
import stat
import zipfile

root = Path(__file__).resolve().parents[1]
version = re.search(r"project\(WallpaperDesk VERSION ([\d.]+)", (root / "CMakeLists.txt").read_text()).group(1)


def files(*paths):
    return {path: (root / path).read_bytes() for path in paths}


def desktop_guide(name):
    """Keep bundled instructions usable outside a source checkout."""
    guide = (root / "docs" / name).read_text(encoding="utf-8")
    base = f"https://github.com/KodKalcor/WallpaperDesk/blob/v{version}/docs/"
    guide = guide.replace("](../README.md)", f"](https://github.com/KodKalcor/WallpaperDesk/tree/v{version})")
    guide = guide.replace("](README.md)", f"]({base}README.md)")
    guide = re.sub(r"\]\((?=\d+-[\w-]+\.md[)#])", f"]({base}", guide)
    guide = guide.replace("/KodKalcor/WallpaperDesk/main/", f"/KodKalcor/WallpaperDesk/v{version}/")
    guide = guide.replace("/KodKalcor/WallpaperDesk/blob/main/", f"/KodKalcor/WallpaperDesk/blob/v{version}/")
    return guide.encode("utf-8")


def examples():
    paths = sorted(p.relative_to(root).as_posix() for p in (root / "examples").iterdir()
                   if p.suffix in {".png", ".mp4", ".wdlist"})
    data = files(*paths)
    for name in ("Day", "Tour"):
        lines = data[f"examples/{name}.wdlist"].decode("utf-8-sig").splitlines()
        steps = [line.split("\t")[3] for line in lines[1:] if line and not line.startswith("#")]
        if len(steps) != 6 or not all("examples/" + file in data for file in steps):
            raise ValueError(f"{name} must reference six included files")
    return data


def package(label, data):
    dest = root / "dist" / f"WallpaperDesk-{version}-{label}.zip"
    dest.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(dest, "w") as archive:
        for name, content in sorted(data.items()):
            path = PurePosixPath(name)
            if path.is_absolute() or ".." in path.parts or "\\" in name or ":" in name or str(path) != name:
                raise ValueError(f"Bad archive path {name}")
            info = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
            info.create_system = 3
            info.external_attr = (stat.S_IFREG | 0o644) << 16
            archive.writestr(info, content, compress_type=zipfile.ZIP_DEFLATED, compresslevel=7)
    with zipfile.ZipFile(dest) as archive:
        if sorted(data) != sorted(archive.namelist()) or any(archive.read(k) != v for k, v in data.items()):
            raise ValueError(f"Bad archive {dest}")
    print(f"{dest.name}  {len(data)} files  {dest.stat().st_size} bytes")


if __name__ == "__main__":
    data = examples() | files("LICENSE", "examples/README.md", "tools/motion.c", "tools/examples.ps1")
    data["README.md"] = ("""# WallpaperDesk · Примеры

Разработчик — [KodKalcor](https://github.com/KodKalcor)

Издатель — [VARNETH INTERACTIVE](https://varneth.ru/)

Распакуйте архив целиком. Откройте `examples/Tour.wdlist`, чтобы посмотреть
все шесть работ по очереди, или `examples/Day.wdlist` для показа по времени суток.
Оставьте фото и видео в одной папке с плейлистом. Для мобильного импорта сначала
добавьте сами файлы. У роликов из комплекта нет звуковой дорожки.

[Программа](https://github.com/KodKalcor/WallpaperDesk) · [Создание обоев](examples/README.md) · [MIT](LICENSE)
""").encode("utf-8")
    package("examples", data)
