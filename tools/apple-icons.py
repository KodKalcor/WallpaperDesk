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
