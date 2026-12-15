"""Pack the final OCS indexed masters, preserving the UI colour registers."""
import argparse
from pathlib import Path
import struct

from genimage import read_png, encode
from bwmission import PALETTE

SIZES = {"splash": (320, 214), "brief": (320, 84), "ending": (320, 74),
         "defeat": (320, 114), "cast": (352, 32),
         "street": (320, 124), "disk": (320, 106), "recorder": (320, 84)}
# Second cuts live below the main cut. A 4-byte marker and 32 OCS words
# occupy the last 68 bytes of plane 4, safely below both pictures.
SECOND = {"brief": "street", "defeat": "disk", "ending": "recorder"}
OVERLAY = {0: 0, 1: 0x112, 2: 0x124, 3: 0x347, 10: 0xfd6, 19: 0xf34,
           20: 0xfdb, 26: 0x6ec, 29: 0x9bd, 31: 0xfff}


def master(name):
    path = Path(__file__).resolve().parents[1] / "data" / "art" / (name + ".png")
    w, h, pixels = read_png(path)
    if (w, h) != SIZES[name]:
        raise ValueError(f"{name}: expected {SIZES[name]}")
    raw = path.read_bytes()
    start = raw.index(b"PLTE")
    size = int.from_bytes(raw[start-4:start], "big")
    colors = list(struct.iter_unpack("BBB", raw[start+4:start+4+size]))
    if any(c % 17 for rgb in colors for c in rgb):
        raise ValueError("Master must be in the OCS 12-bit colour space")
    palette = [256*(r//17) + 16*(g//17) + b//17 for r, g, b in colors]
    lookup = {rgb: i for i, rgb in enumerate(colors)}
    indices = bytes(lookup[p] for p in pixels)
    if name == "cast":
        if palette != PALETTE:
            raise ValueError("Portrait palette does not match mission palette")
        return bytes([w//32, 0]) + b"".join(
            indices[y*w+x:y*w+x+32] for x in range(0, w, 32) for y in range(h))
    if len(palette) != 32 or any(palette[i] != c for i, c in OVERLAY.items()):
        raise ValueError("Reserved text registers changed")
    return palette, indices


def pack(name):
    if name == "cast":
        return master(name)
    w, h = SIZES[name]
    palette, indices = master(name)
    extra = name in SECOND
    if extra:
        colors, lower = master(SECOND[name])
        indices += lower
        if len(indices) > w*254:
            raise ValueError("Art exceeds the two-cut bank")
    header = struct.pack(">4sHHBBH32H", b"BWIM", w, 256, 5, 32, 0, *palette)
    planes = encode(w, 256, indices.ljust(w*256, bytes(1)))
    if extra:
        planes = planes[:-68] + struct.pack(">4s32H", b"BW17", *colors)
    return header + planes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("name", choices=SIZES)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    args.out.write_bytes(pack(args.name))
