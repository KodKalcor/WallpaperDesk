"""Build the offline HTML player and a ChromeOS extension. No npm step or CDN."""
import argparse
from base64 import b64encode
import json
from pathlib import Path
import hashlib
import subprocess as sp

from release_zip import files, package, root, version

parser = argparse.ArgumentParser()
parser.add_argument("--zig", type=Path, default="zig", help="Path to Zig with Clang C23 and wasm32-wasi")
parser.add_argument("--core", action="store_true", help="Only compile and test the C23 WebAssembly module")
parser.add_argument("--reuse", action="store_true", help="Reuse up-to-date media encodings in out/web")
args = parser.parse_args()
source = root / "platforms" / "web"
work = root / "out" / "web"
work.mkdir(parents=True, exist_ok=True)
dist = root / "dist"
dist.mkdir(exist_ok=True)
engine = work / "engine.wasm"


def run(*cmd):
    sp.run(cmd, check=True, cwd=root)


run(args.zig, "cc", "-target", "wasm32-wasi", "-std=c23", "-Oz", "-fno-stack-protector", "-mexec-model=reactor",
    "-DNDEBUG", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-Isrc", "src/playlist.c", "src/deck.c",
    "src/plan.c", "platforms/web/engine.c", "-Wl,--strip-all", "-o", engine)
run("node", "tests/web-core.mjs", engine)
if args.core:
    raise SystemExit(0)


def b64(path):
    return b64encode(path.read_bytes()).decode("ascii")


def encode(path, dest, *command):
    if not (args.reuse and dest.exists() and dest.stat().st_mtime_ns >= path.stat().st_mtime_ns):
        run(*command)
    if not dest.is_file() or dest.stat().st_size < 24:
        raise ValueError(f"Bad asset {dest}")


def samples():
    # Keep logical filenames identical to the full-size portable example pack.
    items = []
    timeline = (root / "examples/Day.wdlist").read_text(encoding="utf-8-sig").splitlines()[1:]
    clock = {parts[3]: parts[1] for parts in (line.split("\t") for line in timeline)}
    for i, line in enumerate((root / "examples/Tour.wdlist").read_text(encoding="utf-8-sig").splitlines()[1:]):
        seconds, _, _, name = line.split("\t")
        path = root / "examples" / name
        video = path.suffix == ".mp4"
        item = {"name": name, "seconds": int(seconds), "time": clock[name], "video": video}
        if video:
            dest = work / f"clip{i}.mp4"
            encode(path, dest, "ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", path, "-an",
                   "-vf", "scale=960:-2", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "medium",
                   "-crf", "24", "-threads", "4", "-movflags", "+faststart", dest)
            thumb = work / f"clip{i}.webp"
            encode(path, thumb, "ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", path,
                   "-frames:v", "1", "-vf", "scale=240:-2", "-c:v", "libwebp", "-quality", "84", thumb)
            item["poster"] = b64(thumb)
            item["local"] = "examples/" + dest.name
        else:
            dest = work / f"photo{i}.webp"
            encode(path, dest, "cwebp", "-quiet", "-mt", "-resize", "1280", "720", "-q", "89", path, "-o", dest)
            thumb = work / f"photo{i}-preview.webp"
            encode(path, thumb, "cwebp", "-quiet", "-resize", "320", "180", "-q", "85", path, "-o", thumb)
            item["poster"] = b64(thumb)
        item["payload"] = b64(dest)
        items.append(item)
    return items


assets = json.dumps({"wasm": b64(engine), "examples": samples()}, ensure_ascii=False, separators=(",", ":"))
(work / "payload.js").write_text("const WD = " + assets + ";\n", encoding="utf-8", newline="\n")

def read(name):
    return (source / name).read_text(encoding="utf-8").strip()


def csp_hash(text):
    return "'sha256-" + b64encode(hashlib.sha256(text.encode()).digest()).decode() + "'"


mark = "data:image/svg+xml;base64," + b64(root / "res" / "mark.svg")
page = read("index.html").replace("@VERSION@", version).replace("@MARK@", mark) + "\n"
style = read("app.css")
script = "\n".join(read(name) for name in ("ui.js", "files.js", "player.js", "app.js")) + "\n"
payload = (work / "payload.js").read_text(encoding="utf-8")
(work / "app.js").write_text(script, encoding="utf-8", newline="\n")
run("node", "--check", work / "app.js")
for content in (script, payload, style):
    if "</script" in content.lower() or "</style" in content.lower():
        raise ValueError("Invalid inline content")
common = "object-src 'none'; base-uri 'none'; connect-src 'none'; img-src data: blob:; media-src blob:;"
policy = (f"default-src 'none'; script-src {csp_hash(payload)} {csp_hash(script)} 'wasm-unsafe-eval'; "
          f"style-src {csp_hash(style)}; {common}")
# Some Windows ports of WebKit support file: MP4 only. These extra local
# resources are tried only for the three supplied clips, never for user paths.
policy = policy.replace("media-src blob:", "media-src blob: file:")
single = page.replace('<meta charset="utf-8">', '<meta charset="utf-8">\n  '
                      f'<meta http-equiv="Content-Security-Policy" content="{policy}">')
single = single.replace('<link rel="stylesheet" href="app.css">', f"<style>{style}</style>")
single = single.replace('<script src="payload.js"></script>', f"<script>{payload}</script>")
single = single.replace('<script src="app.js"></script>', f"<script>{script}</script>")
(work / "WallpaperDesk.html").write_bytes(single.encode())
manual = """# WallpaperDesk

Разработчик — [KodKalcor](https://github.com/KodKalcor)

Издатель — [VARNETH INTERACTIVE](https://varneth.ru/)

Распакуйте архив и откройте WallpaperDesk.html в современном браузере.
Нажмите «Пуск». В комплекте шесть примеров без аудиодорожки. Для звука
откройте своё видео со звуком и установите уровень громкости.
Для переноса выберите файл .wdlist вместе с его фото и видео.

Приложение работает локально. Вкладка приостанавливает показ при скрытии.
Сохраните кадр в PNG и выберите изображение в настройках обоев устройства.

[Документация](https://github.com/KodKalcor/WallpaperDesk/blob/main/docs/21-web.md)
"""
local = {"examples/clip%d.mp4" % i: (work / f"clip{i}.mp4").read_bytes() for i in (1, 3, 5)}
package("web", {"WallpaperDesk.html": single.encode(), "README.md": manual.encode()} | files("LICENSE") | local)
for key, data in local.items():
    (work / key).parent.mkdir(exist_ok=True)
    (work / key).write_bytes(data)
icons = {}
extension = {"WallpaperDesk.html": page.encode(), "payload.js": payload.encode(),
             "app.css": style.encode(), "app.js": script.encode(), "chromeos.js": read("chromeos.js").encode()}
for size in (16, 32, 48, 128):
    name = f"mark{size}.png"
    run("rsvg-convert", "-w", str(size), "-h", str(size), "-o", work / name, root / "res/mark.svg")
    icons[str(size)] = name
    extension[name] = (work / name).read_bytes()
manifest = {
    "manifest_version": 3, "name": "WallpaperDesk", "version": version, "author": "KodKalcor",
    "description": "Плейлисты из локальных фото и видео, установка кадра на рабочий стол ChromeOS. Издатель — VARNETH INTERACTIVE.",
    "homepage_url": "https://github.com/KodKalcor/WallpaperDesk", "icons": icons,
    "action": {"default_title": "WallpaperDesk"}, "background": {"service_worker": "chromeos.js"},
    "permissions": ["wallpaper"], "minimum_chrome_version": "102",
    "content_security_policy": {"extension_pages": "script-src 'self' 'wasm-unsafe-eval'; style-src 'self'; " + common}
}
extension["manifest.json"] = json.dumps(manifest, indent=2, ensure_ascii=False).encode()
manual = manual.replace("Распакуйте архив и откройте WallpaperDesk.html в современном браузере.",
                        "Распакуйте архив. Откройте chrome://extensions в ChromeOS, включите режим разработчика расширений "
                        "и выберите «Загрузить распакованное расширение». Укажите папку с manifest.json. "
                        "Запустите WallpaperDesk с панели расширений. Кнопка «На рабочий стол» меняет системный фон на текущий кадр.")
package("chromeos", extension | files("LICENSE") | {"README.md": manual.encode()})
