"""Package the optional Plasma 6 wallpaper. No shell process or network access in the plug-in."""
import json
from release_zip import files, package, root, version

src = root / "platforms" / "plasma"
meta = json.loads((src / "metadata.json").read_text(encoding="utf-8"))
if meta["KPackageStructure"] != "Plasma/Wallpaper" or meta["KPlugin"]["Id"] != "io.github.kodkalcor.wallpaperdesk":
    raise ValueError("Unexpected Plasma package identifier")
if meta["KPlugin"]["Version"] != version:
    raise ValueError("Update the Plasma package version in metadata.json")
data = files("LICENSE")
data["metadata.json"] = (src / "metadata.json").read_bytes()
for name in ("main", "DesktopView", "PhotoLayer", "VideoLayer"):
    path = f"contents/ui/{name}.qml"
    data[path] = (src / path).read_bytes()
data["contents/images/idle.png"] = (root / "examples" / "Горное озеро.png").read_bytes()
data["README.md"] = (root / "docs" / "26-plasma.md").read_bytes()
package("plasma6", data)
