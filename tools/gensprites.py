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
# STAND, WALK1, WALK2, WORK1, WORK2, DOWN.
#
# The three walk frames were the WHOLE bank, which meant the five verbs the
# game is actually about - PHOTO, PLANT BUG, SEARCH, ARREST, INTERROGATE - had
# no animation at all: the figure stood at attention while a line of log text
# did the acting.  And ST_DEAD actors were simply skipped by the renderer, so
# bodies popped out of existence.  WORK1/WORK2 are a shared two-frame working
# pose (crouch into the job, hands out) and DOWN is a body on the floor.
FRAMES = 6
F_STAND, F_WALK1, F_WALK2, F_WORK1, F_WORK2, F_DOWN = range(6)

# Cell legend ('.' and ' ' transparent):
#   C hat/hair   c hat shade   K hatband     H skin       h skin shade
#   E eye (dark) n collar seam L coat lit    B coat base  b coat shade
#   A accent (tie/badge/shirt) G leg         g leg shade  S shoe
#   O is never written here - the packer grows the outline automatically.

# --- hats / hair (rows 0-2), one per style --------------------------------
HATS = {
    "fedora": [
        ".....DCCCCC.....",
        ".....KKKKKc.....",
        "...cCCCCCCCCc...",
    ],
    "cap": [                       # peaked service cap, badge on the band
        "................",
        ".....DDACCC.....",
        "....CCCCCCCc....",
    ],
    "derby": [                     # round-crowned bowler, curled brim
        "......CCCC......",
        ".....DCCCCc.....",
        "....cCCCCCCc....",
    ],
    "hair": [
        "......CCC.......",
        ".....DDCCCC.....",
        "....CCCCCcCc....",
    ],
    "bald": [                      # shaved crown (C maps to a skin shade)
        "................",
        "......HHHH......",
        ".....HPHHHc.....",
    ],
}

# --- heads (rows 3-5), one per facing --------------------------------------
HEADS = {
    "S": [
        ".....HPHHHh.....",
        ".....HEHHEh.....",
        "......HHHh......",
    ],
    "N": [                          # the back of the head: hat/hair + neck
        ".....CCCCCc.....",
        ".....hHHHHh.....",
        "......hhhh......",
    ],
    "E": [                          # profile right: shaded back, lit brow
        ".....cHHHPH.....",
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
    [   # WALK2 - the PASSING pose: legs come together under the hips and the
        # rear foot lifts clear.  The first attempt at this frame swapped the
        # G/g colours inside the SAME mask as WALK1, so the silhouette never
        # changed - the legs "walked" by flickering 3% in luminance and not
        # moving at all.  A walk needs the OUTLINE to change: open stride,
        # then passing, then open stride.
        "......GGgg......",
        "......GGgg......",
        ".....GGgg.......",
        "....SSS..S......",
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
    [   # WALK2 - the passing pose (see the note on the slim profile: the
        # first version only recoloured WALK1's mask, so nothing moved)
        ".....GGGggg.....",
        ".....GGGggg.....",
        "....GGGggg......",
        "...SSSS..SS.....",
    ],
]

# --- archetypes -------------------------------------------------------------
# (name, build, hat, overrides).  Everyone shares real skin (10 tan / 9 shade),
# dark eyes and a dark collar seam; the coat ramp L/B/b, legs and accent are
# the identity.  Colour identities match the old bank (rookie green, guard dark
# red + badge, civilian steel, suspect amber/brown, corrupt-cop red, witness
# grey) so the map reads the same - just modelled now instead of flat.
BASE = {"H": 14, "P": 15, "D": 4, "h": 9, "E": 1, "n": 1, "K": 1, "S": 1, "c": 1}
SPRITES = [
    ("NONE",        "slim",  "hair",   {"C": 4,  "L": 5,  "B": 4,  "b": 3,  "A": 4,  "G": 3,  "g": 2}),
    ("ROOKIE",      "slim",  "hair",   {"C": 13, "L": 8,  "B": 7,  "b": 6,  "A": 15, "G": 6,  "g": 2}),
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

    # A tight, two-tone cast shadow anchors the stride to the floor.
    # The mirrored bank keeps the same overhead light direction.
    if any(grid[6][x] is not None for x in range(4, 12)):
        for y, start, end in ((14, 5, 13), (15, 4, 12)):
            for x in range(start, end):
                if grid[y][x] is None:
                    grid[y][x] = 1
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


def arm_swing(rows, facing, frame):
    """Swing the visible hand with the stride.

    At 16x16 the arm is a single 'H' pixel, but moving it one column per
    frame is the difference between a figure that walks and a figure that
    slides: the eye reads limb phase long before it reads detail.  Frontal
    poses swing both hands in opposition; profile poses swing the near hand
    fore and aft.  Frame 0 (STAND) is left exactly as authored.
    """
    if frame == 0:
        return rows
    out = []
    for r in rows:
        if "H" not in r:
            out.append(r)
            continue
        cells = list(r)
        idx = [i for i, ch in enumerate(cells) if ch == "H"]
        for i in idx:
            cells[i] = "."
        for n, i in enumerate(idx):
            if facing in ("S", "N"):
                # both arms, in opposition: one forward, one back
                d = 1 if (n == 0) == (frame == 1) else -1
            else:
                d = 1 if frame == 1 else -1          # near hand fore / aft
            j = i + d
            if 0 <= j < len(cells) and cells[j] == ".":
                cells[j] = "H"
            else:
                cells[i] = "H"                        # no room: leave it put
        out.append("".join(cells))
    return out


# --- the body on the floor (rows 12-15; everything above is transparent) ----
# One pose for every facing: at 16x16 a prone figure reads as a silhouette,
# and which way it fell is not information the player needs - that it is down,
# and still there, is.
DOWN_POSE = [
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "....CCCc........",
    "...cCHHhBBBb....",
    "...CHhLBBBBBBb..",
    "....bLBBBBGgSS..",
]


def work_reach(rows, facing, phase):
    """The working pose: hands out, doing the job.

    phase 1 reaches, phase 2 is at full extension, so the two alternate into a
    visible working motion rather than a single held frame.  In profile the
    near hand goes forward along the facing; head-on both hands come together
    in front of the chest, which is what holding a camera or a bug looks like
    from the front.  A forearm ('h', skin shade) trails the hand so the limb
    reads as an arm rather than a floating dot.
    """
    reach = 1 + phase
    out = [list(r) for r in rows]
    for r in out:
        idx = [i for i, ch in enumerate(r) if ch == "H"]
        if not idx:
            continue
        if facing in ("E", "W"):
            i = max(idx) if facing == "E" else min(idx)
            step = 1 if facing == "E" else -1
            for k in range(1, reach + 1):
                j = i + step * k
                if 0 <= j < 16:
                    r[j] = "H" if k == reach else "h"
        else:
            # Head-on: bring both hands in toward the centre line.  They cross
            # the coat, so this is a colour change rather than an outline one -
            # the crouch below is what moves the silhouette.
            for n, i in enumerate(idx):
                step = 1 if n == 0 else -1
                for k in range(1, reach + 1):
                    j = i + step * k
                    if 0 <= j < 16:
                        r[j] = "H" if k == reach else "h"
    return ["".join(r) for r in out]


def compose(build, hat, facing, frame):
    """Assemble the 16-row template for one (facing, frame)."""
    torsos = SLIM_TORSO if build == "slim" else BULKY_TORSO
    fronts = SLIM_LEGS_FRONT if build == "slim" else BULKY_LEGS_FRONT
    profs = SLIM_LEGS_PROFILE if build == "slim" else BULKY_LEGS_PROFILE
    if frame == F_DOWN:
        return list(DOWN_POSE)
    # The action frames stand on both feet - the STAND leg pose - and do their
    # moving with the upper body.
    legframe = frame if frame <= F_WALK2 else F_STAND
    if facing in ("S", "N"):
        torso = torsos[facing]
        legs = fronts[legframe]
    elif facing == "E":
        torso = torsos["E"]
        legs = profs[legframe]
    else:                               # W: mirrored profile, light kept left
        torso = [mirror_lit(r) for r in torsos["E"]]
        legs = [r[::-1] for r in profs[legframe]]
    if frame >= F_WORK1:
        torso = work_reach(torso, facing, frame - F_WORK1 + 1)
    else:
        torso = arm_swing(torso, facing, frame)
    upper = HATS[hat] + HEADS[facing] + torso
    # THE BOB.  Only the four leg rows used to differ between STAND/WALK1/
    # WALK2 - 3 of 16 rows - so the walk cycle was invisible at 16x16 on a
    # dark floor.  On the open-stride frame the whole upper body drops one
    # pixel (the body sinks as the legs part) and on the passing frame it
    # rides at rest: the figure now visibly bounces as it walks, which is the
    # cue the eye actually reads at this size.
    if frame == F_WALK1:
        upper = ["." * 16] + upper[:-1]
    # Working is a CROUCH: the whole upper body sinks one pixel to reach, two
    # at full extension.  Head-on the hands only recolour the coat, so without
    # this the front-facing work frames would be an outline that never moved -
    # exactly the failure the walk cycle already shipped twice.
    if frame == F_WORK1:
        upper = ["." * 16] + upper[:-1]
    elif frame == F_WORK2:
        upper = ["." * 16, "." * 16] + upper[:-2]
    return upper + legs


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


def verify_bank(data):
    """Build-time guard: the frames the renderer actually PLAYS must differ in
    SILHOUETTE, not merely in colour.

    This exists because the profile walk shipped twice in a broken state - once
    with WALK2 a byte-identical copy of STAND, and once with WALK2 a pure
    colour swap inside WALK1's own mask.  Both times the legs did not move and
    both times it took an outside audit to notice, because the frames "differ"
    at the byte level.  Compare the MASKS.
    """
    SB = 2 + 16 * 4 * 2 + 16 * 2          # 160 bytes per image
    def mask(idx):
        o = 2 + idx * (16 * 4 * 2 + 16 * 2)
        return [(data[o + 128 + r * 2] << 8) | data[o + 128 + r * 2 + 1]
                for r in range(16)]
    def popdiff(a, b):
        # LEG ROWS ONLY (12-15).  Comparing the whole silhouette hides exactly
        # the defect this guard exists for: arm_swing() moves a hand pixel on
        # every frame, so two frames with identical legs still differ by ~20
        # mask pixels and sail through.  The legs are the walk.
        return sum(bin((a[r] ^ b[r]) & 0xFFFF).count("1") for r in range(12, 16))
    def popdiff_all(a, b):
        return sum(bin((a[r] ^ b[r]) & 0xFFFF).count("1") for r in range(16))
    bad = []
    for si, (name, _b, _h, _o) in enumerate(SPRITES):
        for di, d in enumerate(DIR_ORDER):
            base = (si * DIRS + di) * FRAMES
            n = popdiff(mask(base + F_WALK1), mask(base + F_WALK2))
            if n < 4:
                bad.append("%s %s: WALK1 vs WALK2 differ by only %d LEG px" %
                           (name, d, n))
            # The action frames move the UPPER body, so they are judged on the
            # whole silhouette - but judged they are.  A working pose that is a
            # recoloured STAND is the same bug the walk shipped twice, and the
            # front-facing poses are where it would land: head-on, the hands
            # only repaint coat pixels.
            for f, label in ((F_WORK1, "WORK1"), (F_WORK2, "WORK2")):
                n = popdiff_all(mask(base + F_STAND), mask(base + f))
                if n < 6:
                    bad.append("%s %s: %s vs STAND differ by only %d px" %
                               (name, d, label, n))
            n = popdiff_all(mask(base + F_WORK1), mask(base + F_WORK2))
            if n < 4:
                bad.append("%s %s: WORK1 vs WORK2 differ by only %d px" %
                           (name, d, n))
            n = popdiff_all(mask(base + F_STAND), mask(base + F_DOWN))
            if n < 20:
                bad.append("%s %s: DOWN is not a fallen figure (%d px)" %
                           (name, d, n))
    if bad:
        raise SystemExit("gensprites: a frame the renderer plays does not "
                         "animate:\n  " + "\n  ".join(bad))


def main():
    ap = argparse.ArgumentParser(description="generate the actor BOB sprite bank")
    ap.add_argument("--out", required=True, help="output .bwsprites path")
    args = ap.parse_args()
    data = build_bank()
    verify_bank(data)
    with open(args.out, "wb") as f:
        f.write(data)
    print("wrote %s (%d types x %d dirs x %d frames = %d sprites, %d bytes)"
          % (args.out, len(SPRITES), DIRS, FRAMES,
             len(SPRITES) * DIRS * FRAMES, len(data)))


if __name__ == "__main__":
    main()
