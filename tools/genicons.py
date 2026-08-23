#!/usr/bin/env python3
# =============================================================================
# genicons - the BLACK WIRE HUD icon bank (drawn in the game's own noir style).
#
# The status strip used cryptic two-letter tags (HT / SU / EV).  This bakes a
# set of 8x8 chunky icons - a clock, a tape reel, a heat flame, a watching eye,
# an evidence folder - so the readouts are legible at a glance instead of
# decoded.  Drawn to match the 16-colour in-game palette (no external art: a
# Kenney/modern icon set would clash hard with the 1968 noir and lose its
# polish at 8px/16 colours - so these are hand-pixelled in-style).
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

# 0 CLOCK (time) - a rimmed face with two hands meeting at the centre
CLOCK = ["..gggg..",
         ".gwwwwg.",
         "gwwowwg.",
         "gwwoowwg",
         "gwwwowwg",
         "gwwwwwwg",
         ".gwwwwg.",
         "..gggg.."]
# 1 REEL (tape) - two hubs on a deck, tape spanning
REEL = [".dddddd.",
        "dg.gg.gd",
        "dwgwwgwd",
        "dg.gg.gd",
        "dwgwwgwd",
        "dg.gg.gd",
        "dddddddd",
        "..o..o.."]
# 2 FLAME (heat) - a rising flame, hot core
FLAME = ["...r....",
         "...rr...",
         "..rar...",
         "..raar..",
         ".rawar..",
         ".rawwar.",
         ".raaaar.",
         "..rrrr.."]
# 3 EYE (suspicion) - an open eye, watching
EYE = ["........",
       "..oooo..",
       ".owwwwo.",
       "owwoowwo",
       "owwoowwo",
       ".owwwwo.",
       "..oooo..",
       "........"]
# 4 FOLDER (evidence) - a manila dossier with a tab and paper edges
FOLDER = [".aa.....",
          "aaaaaaa.",
          "awwwwwaa",
          "awggggwa",
          "awwwwwwa",
          "awggggwa",
          "awwwwwwa",
          ".aaaaaa."]
# 5 EAR (the wire) - a listening ear, for the WIRE panel
EAR = ["..ooo...",
       ".owwwo..",
       "owwoowo.",
       "owwoowo.",
       "owwwwo..",
       ".owwo...",
       "..owo...",
       "...o...."]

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
