"""Build the optional GNOME Shell extension for the native Wayland player."""
import json
from release_zip import files, package, root, version

src = root / "platforms" / "gnome"
meta = json.loads((src / "metadata.json").read_text(encoding="utf-8"))
if meta["uuid"] != "wallpaperdesk@kodkalcor.github.io" or meta["shell-version"] != ["49", "50", "51"]:
    raise ValueError("Check GNOME Shell extension metadata")
if meta["version-name"] != version:
    raise ValueError("Update the GNOME extension version in metadata.json")
data = files("LICENSE")
for name in ("metadata.json", "extension.js"):
    data[name] = (src / name).read_bytes()
data["README.md"] = (root / "docs" / "27-gnome.md").read_bytes()
package("gnome-shell", data)
