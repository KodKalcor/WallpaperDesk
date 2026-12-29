"""Build app icon resources from WallpaperDesk's vector mark with librsvg."""
from pathlib import Path
import struct
import subprocess

root = Path(__file__).resolve().parents[1]
resources = root / "res"
chunks = []
for tag, size in {"icp4": 16, "icp5": 32, "icp6": 64, "ic07": 128, "ic08": 256, "ic09": 512,
                  "ic10": 1024, "ic11": 32, "ic12": 64, "ic13": 256, "ic14": 512}.items():
    png = subprocess.check_output(["rsvg-convert", "-w", str(size), "-h", str(size), resources / "mark.svg"])
    if png[:8] != b"\x89PNG\r\n\x1a\n" or struct.unpack_from(">II", png, 16) != (size, size):
        raise ValueError(f"Bad image data at {size}px")
    chunks.append(tag.encode("ascii") + struct.pack(">I", 8 + len(png)) + png)
data = b"".join(chunks)
(resources / "WallpaperDesk.icns").write_bytes(b"icns" + struct.pack(">I", 8 + len(data)) + data)

ios = root / "platforms" / "ios" / "Assets.xcassets" / "AppIcon.appiconset"
icon = subprocess.check_output(["rsvg-convert", "-w", "1024", "-h", "1024", "-b", "#e7f2ff", resources / "mark.svg"])
if icon[25] != 2 or struct.unpack_from(">II", icon, 16) != (1024, 1024):
    raise ValueError("The iOS app icon must be a 1024px RGB image without transparency")
(ios / "AppIcon.png").write_bytes(icon)
