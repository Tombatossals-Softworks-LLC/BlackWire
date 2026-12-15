#!/usr/bin/env python3
# =============================================================================
# genicons - the BLACK WIRE HUD icon bank (drawn in the game's own noir style).
#
# The status strip used cryptic two-letter tags (HT / SU / EV).  This bakes a
# set of 8x8 chunky icons - a clock, a tape reel, a heat flame, a watching eye,
# an evidence folder - so the readouts are legible at a glance instead of
# decoded. Each icon uses the 16-colour in-game palette.
#
# On-disk 'ICON' bank (mirrors the portrait bank): u8 count, u8 pad, then
# count*64 chunky bytes (8 rows x 8 cols, colour 0 = transparent, indices into
# the in-game palette).  render_icon composites it colour-0-keyed.
#
#   python3 tools/genicons.py --out build/icons.bank
# =============================================================================
import argparse, struct

W = H = 8

# cell -> in-game palette index (renderer.c s_palette_ingame); '.' transparent.
CELL = {'.': 0, 'o': 1, 'd': 2, 's': 3, 'g': 5, 'w': 15, 'a': 10, 'y': 14,
        'r': 12, 'e': 8, 'b': 6}

# Small, distinct silhouettes with highlights on their upper-left edges.
CLOCK = ["..gggg..", ".gwwwwg.", "gwwoowwg", "gwwowwwg",
         "gwwwoowg", "gwwwwwwg", ".sgwwgs.", "..ssss.."]
REEL = [".gggggg.", "gwggggwg", "gwoooowg", "ggwoowgg",
        "gwoooowg", "gggggggg", "sowwwgos", ".ssssss."]
FLAME = ["....r...", "...rr...", "...ra.r.", ".rryaar.",
         ".raawar.", "rryawyar", ".rawwar.", "..ryyr.."]
EYE = ["........", "...gg...", ".gwwwwg.", "wwboobww",
       "wweooeww", ".gweewg.", "...ss...", "........"]
FOLDER = [".aa.....", "awwa....", "awwwwwwy", "aaaaaaaa",
          "ayyyyyyy", "ayyywwwy", "ayyyyyyy", ".yyyyyy."]
EAR = ["..ggg...", ".gwowg..", ".goeow..", "..oeog..",
       "...oeg..", "..geg...", "..eg....", "...g...."]

ICONS = [CLOCK, REEL, FLAME, EYE, FOLDER, EAR]


def pack(grid):
    assert len(grid) == 8, grid
    out = bytearray()
    for row in grid:
        assert len(row) == 8, "row %r not 8 wide" % row
        for ch in row:
            out.append(CELL[ch])
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description="generate the HUD icon bank")
    ap.add_argument("--out", required=True)
    args = ap.parse_args()
    out = bytearray(struct.pack(">BB", len(ICONS), 0))
    for g in ICONS:
        out += pack(g)
    with open(args.out, "wb") as f:
        f.write(out)
    print("wrote %s (%d icons, %d bytes)" % (args.out, len(ICONS), len(out)))


if __name__ == "__main__":
    main()
