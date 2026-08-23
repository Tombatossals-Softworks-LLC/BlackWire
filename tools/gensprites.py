#!/usr/bin/env python3
"""
gensprites.py - synthesize the actor BOB sprite bank for BLACK WIRE.

Bitmap-Brothers-school figures (the Speedball 2 / Chaos Engine cues, folded
down to 16x16x16-colour): a hard key light from the LEFT gives every coat a
three-tone ramp (lit edge / base / core shadow), heads get real skin over a
dark collar seam, each archetype wears its own hat (fedora, peaked cap, derby,
bare hair), the tailoring changes with the facing (tie from the front, coat
seam from the back, near arm + front hand in profile), and the walk cycle is
a real stride with shaded trailing leg and shoes.  The packer then grows a
near-black outline ring around the whole figure so it reads over the busy
weathered-concrete floor.

Per actor archetype (ActorType order: NONE, ROOKIE, GUARD, CIVILIAN, SUSPECT,
CORRUPT_COP, WITNESS, then SUSPECT variants) the bank holds **four facings x
three walk frames** of a 16x16 4-bitplane sprite plus a 1-bit cookie-cut mask.

On-disk 'SPGR' payload (big-endian; mirrors the TILE format + a mask):

    u8  count                       (archetypes)
    u8  dirs*frames                 (== DIRS*FRAMES per type)
    per sprite: 128 bytes colour (16 rows x 4 planes x 2 bytes, row-major,
    plane-minor) then 32 bytes mask (16 rows x 2 bytes), MSB = leftmost.

Facing order S, N, E, W; frame order STAND, WALK1, WALK2.
"""
import argparse, struct

DIRS = 4        # facing order: S, N, E, W
FRAMES = 3      # STAND, WALK1, WALK2

# Cell legend ('.' and ' ' transparent):
#   C hat/hair   c hat shade   K hatband     H skin       h skin shade
#   E eye (dark) n collar seam L coat lit    B coat base  b coat shade
#   A accent (tie/badge/shirt) G leg         g leg shade  S shoe
#   O is never written here - the packer grows the outline automatically.

# --- hats / hair (rows 0-2), one per style --------------------------------
HATS = {
    "fedora": [
        ".....CCCCCC.....",
        ".....KKKKKc.....",
        "...cCCCCCCCCc...",
    ],
    "cap": [                       # peaked service cap, badge on the band
        "................",
        ".....CCACCC.....",
        "....CCCCCCCc....",
    ],
    "derby": [                     # round-crowned bowler, curled brim
        "......CCCC......",
        ".....CCCCCc.....",
        "....cCCCCCCc....",
    ],
    "hair": [                      # bare head, short side-swept hair
        "................",
        ".....CCCCCC.....",
        "....CCCCCCCc....",
    ],
    "bald": [                      # shaved crown (C maps to a skin shade)
        "................",
        "......HHHH......",
        ".....HHHHHh.....",
    ],
}

# --- heads (rows 3-5), one per facing --------------------------------------
HEADS = {
    "S": [
        ".....HHHHHh.....",
        ".....HEHHEh.....",
        "......HHHh......",
    ],
    "N": [                          # the back of the head: hat/hair + neck
        ".....CCCCCc.....",
        ".....hHHHHh.....",
        "......hhhh......",
    ],
    "E": [                          # profile right: shaded back, lit brow
        ".....hHHHHH.....",
        ".....hHHHEH.....",
        "......hHHH......",
    ],
    "W": [                          # profile left
        ".....HHHHHh.....",
        ".....HEHHHh.....",
        "......HHHh......",
    ],
}

# --- torsos (rows 6-11), per build & facing --------------------------------
# Front: lapels + tie (A) and a dark collar seam under the chin; hands (H)
# hang at the hips with a natural gap the outline turns into separation.
SLIM_TORSO = {
    "S": [
        "...LBBBnnBBBb...",
        "...LBBBAABBBb...",
        "...LBBBAABBBb...",
        "...LBBBAABBBb...",
        "...H.BBBBBB.H...",
        "....bBBBBBBb....",
    ],
    "N": [
        "...LBBBBBBBBb...",
        "...LBBBbbBBBb...",
        "...LBBBbbBBBb...",
        "...LBBBbbBBBb...",
        "...H.BBBBBB.H...",
        "....bBBBBBBb....",
    ],
    "E": [
        "....LBBBBBBBb...",
        "....LBBBBBbb....",
        "....LBBBBBbb....",
        "....LBBBBBbb....",
        "....LBBBBB.H....",
        "....bBBBBBb.....",
    ],
}
BULKY_TORSO = {
    "S": [
        "..LBBBBnnBBBBb..",
        "..LBBBBAABBBBb..",
        "..LBBBBAABBBBb..",
        "..LBBBBAABBBBb..",
        "..H.BBBBBBBB.H..",
        "...bBBBBBBBBb...",
    ],
    "N": [
        "..LBBBBBBBBBBb..",
        "..LBBBBbbBBBBb..",
        "..LBBBBbbBBBBb..",
        "..LBBBBbbBBBBb..",
        "..H.BBBBBBBB.H..",
        "...bBBBBBBBBb...",
    ],
    "E": [
        "...LBBBBBBBBb...",
        "...LBBBBBBbb....",
        "...LBBBBBBbb....",
        "...LBBBBBBbb....",
        "...LBBBBBB.H....",
        "...bBBBBBBBb....",
    ],
}

# --- legs (rows 12-15), per build, FRONTAL (S/N) and PROFILE (E/W) ----------
SLIM_LEGS_FRONT = [
    [   # STAND
        ".....GG..gg.....",
        ".....GG..gg.....",
        ".....GG..gg.....",
        "....SSS..SSS....",
    ],
    [   # WALK1 - stride open
        ".....GG..gg.....",
        "....GG....gg....",
        "....GG....gg....",
        "...SSS....SSS...",
    ],
    [   # WALK2 - legs passing
        ".....GG..gg.....",
        "......GGgg......",
        "......GGgg......",
        ".....SSSSS......",
    ],
]
SLIM_LEGS_PROFILE = [
    [
        "......GGgg......",
        "......GGgg......",
        "......GGgg......",
        "......SSSS......",
    ],
    [
        "......GGgg......",
        ".....GG..gg.....",
        ".....GG..gg.....",
        "....SS....SS....",
    ],
    [
        "......GGgg......",
        "......GGgg......",
        "......GGgg......",
        "......SSSS......",
    ],
]
BULKY_LEGS_FRONT = [
    [
        "....GGG..ggg....",
        "....GGG..ggg....",
        "....GGG..ggg....",
        "...SSSS..SSSS...",
    ],
    [
        "....GGG..ggg....",
        "...GGG....ggg...",
        "...GGG....ggg...",
        "..SSSS....SSSS..",
    ],
    [
        "....GGG..ggg....",
        ".....GGGggg.....",
        ".....GGGggg.....",
        "....SSSSSS......",
    ],
]
BULKY_LEGS_PROFILE = [
    [
        ".....GGGggg.....",
        ".....GGGggg.....",
        ".....GGGggg.....",
        ".....SSSSS......",
    ],
    [
        ".....GGGggg.....",
        "....GGG...ggg...",
        "....GGG...ggg...",
        "...SSS.....SSS..",
    ],
    [
        ".....GGGggg.....",
        ".....GGGggg.....",
        ".....GGGggg.....",
        ".....SSSSS......",
    ],
]

# --- archetypes -------------------------------------------------------------
# (name, build, hat, overrides).  Everyone shares real skin (10 tan / 9 shade),
# dark eyes and a dark collar seam; the coat ramp L/B/b, legs and accent are
# the identity.  Colour identities match the old bank (rookie green, guard dark
# red + badge, civilian steel, suspect amber/brown, corrupt-cop red, witness
# grey) so the map reads the same - just modelled now instead of flat.
BASE = {"H": 10, "h": 9, "E": 1, "n": 1, "K": 1, "S": 1, "c": 1}
SPRITES = [
    ("NONE",        "slim",  "hair",   {"C": 4,  "L": 5,  "B": 4,  "b": 3,  "A": 4,  "G": 3,  "g": 2}),
    ("ROOKIE",      "slim",  "hair",   {"C": 13, "L": 8,  "B": 7,  "b": 6,  "A": 15, "G": 2,  "g": 1}),
    ("GUARD",       "bulky", "cap",    {"C": 1,  "c": 0,  "L": 12, "B": 11, "b": 13, "A": 10, "G": 13, "g": 1}),
    ("CIVILIAN",    "slim",  "fedora", {"C": 3,  "L": 15, "B": 14, "b": 3,  "A": 5,  "G": 2,  "g": 1}),
    ("SUSPECT",     "slim",  "fedora", {"C": 13, "L": 10, "B": 9,  "b": 13, "A": 1,  "G": 13, "g": 1}),
    ("CORRUPT_COP", "bulky", "fedora", {"C": 1,  "c": 0,  "K": 2,  "L": 12, "B": 11, "b": 1,  "A": 15, "G": 1,  "g": 1}),
    ("WITNESS",     "slim",  "bald",   {"C": 9,  "L": 5,  "B": 4,  "b": 3,  "A": 4,  "G": 2,  "g": 1}),
    # SUSPECT variants (indices 7+): render_bobs cycles suspects onto these by
    # actor slot, so a meet reads as different men - distinct hat + build + coat.
    ("SUSPECT_B",   "bulky", "derby",  {"C": 13, "L": 9,  "B": 13, "b": 1,  "A": 10, "G": 1,  "g": 1}),
    ("SUSPECT_C",   "slim",  "cap",    {"C": 3,  "c": 1,  "L": 14, "B": 3,  "b": 2,  "A": 1,  "G": 2,  "g": 1}),
]

# Colour index of the outline ring drawn around every figure.
OUTLINE = 0

# Mirror a torso row for the W facing and keep the key light on the LEFT
# (a plain mirror would flip the lit edge to the right).
_SWAP = {"L": "b", "b": "L"}


def mirror_lit(row):
    return "".join(_SWAP.get(ch, ch) for ch in reversed(row))


def pack_sprite(template, colmap):
    """Return 160 bytes: 128 planar colour + 32 mask, for one 16x16 sprite.

    Before packing, a near-black OUTLINE ring is grown into the transparent
    cells that touch the figure (4-neighbour), so the small BOB reads over the
    busy weathered-concrete floor instead of dissolving into it.  The outline
    is opaque, so it joins the mask."""
    assert len(template) == 16
    # colour grid: palette index per cell, or None where transparent
    grid = [[None] * 16 for _ in range(16)]
    for r in range(16):
        line = template[r]
        assert len(line) == 16, "row %d not 16 wide: %r" % (r, line)
        for c in range(16):
            if line[c] not in " .":
                grid[r][c] = colmap[line[c]]
    # grow the outline into transparent 4-neighbours of any opaque cell
    ring = []
    for r in range(16):
        for c in range(16):
            if grid[r][c] is not None:
                continue
            for dr, dc in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                rr, cc = r + dr, c + dc
                if 0 <= rr < 16 and 0 <= cc < 16 and grid[rr][cc] is not None:
                    ring.append((r, c))
                    break
    for (r, c) in ring:
        grid[r][c] = OUTLINE

    body = bytearray()
    mask = bytearray()
    # Colour data is row-interleaved (row-major, plane-minor) to match the
    # renderer's interleaved screen layout; the mask stays one plane.
    for row in range(16):
        for plane in range(4):
            word = 0
            for col in range(16):
                ci = grid[row][col]
                if ci is not None and ((ci >> plane) & 1):
                    word |= 0x8000 >> col
            body += struct.pack(">H", word)
    for row in range(16):
        word = 0
        for col in range(16):
            if grid[row][col] is not None:
                word |= 0x8000 >> col
        mask += struct.pack(">H", word)
    return bytes(body) + bytes(mask)


def compose(build, hat, facing, frame):
    """Assemble the 16-row template for one (facing, frame)."""
    torsos = SLIM_TORSO if build == "slim" else BULKY_TORSO
    fronts = SLIM_LEGS_FRONT if build == "slim" else BULKY_LEGS_FRONT
    profs = SLIM_LEGS_PROFILE if build == "slim" else BULKY_LEGS_PROFILE
    if facing in ("S", "N"):
        torso = torsos[facing]
        legs = fronts[frame]
    elif facing == "E":
        torso = torsos["E"]
        legs = profs[frame]
    else:                               # W: mirrored profile, light kept left
        torso = [mirror_lit(r) for r in torsos["E"]]
        legs = [r[::-1] for r in profs[frame]]
    return HATS[hat] + HEADS[facing] + torso + legs


DIR_ORDER = ["S", "N", "E", "W"]


def build_bank():
    out = bytearray(struct.pack(">BB", len(SPRITES), DIRS * FRAMES))
    for _name, build, hat, over in SPRITES:
        colmap = dict(BASE)
        colmap.update(over)
        for d in DIR_ORDER:
            for f in range(FRAMES):
                out += pack_sprite(compose(build, hat, d, f), colmap)
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description="generate the actor BOB sprite bank")
    ap.add_argument("--out", required=True, help="output .bwsprites path")
    args = ap.parse_args()
    data = build_bank()
    with open(args.out, "wb") as f:
        f.write(data)
    print("wrote %s (%d types x %d dirs x %d frames = %d sprites, %d bytes)"
          % (args.out, len(SPRITES), DIRS, FRAMES,
             len(SPRITES) * DIRS * FRAMES, len(data)))


if __name__ == "__main__":
    main()
