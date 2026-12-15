#!/usr/bin/env python3
# =============================================================================
# gentiles - generate the BLACK WIRE "industrial_a" tileset.
#
# Produces 16x16 4-bitplane (16-colour) noir tiles in Amiga planar order and
# writes them as a TILE payload body (count, pad, count*128 bytes) that
# bwmission embeds into the BWAD.  Tile indices match the glyph->tile map in
# tools/bwmission.py so the compiled map references the right art.
#
#   python3 tools/gentiles.py --out build/industrial_a.bwtiles [--preview P.png]
#
# Palette indices follow docs/04_ASSETS.md section 1 (mirrored in renderer.c).
# =============================================================================
import sys

W = H = 16
NUM = 65                     # 65th tile identifies the V16 light / shadow bank

# In-game palette ($0RGB) for the optional preview render.
PAL = [0x0000, 0x0112, 0x0124, 0x0246, 0x0579, 0x0abc, 0x0143, 0x03a9,
    0x07fc, 0x0a54, 0x0fd6, 0x0a23, 0x0f54, 0x0522, 0x0fa7, 0x0eff]


# NOTE ON SLOT 14.  It used to be 0x556, one green step from slot 4's 0x566:
# two near-identical cool greys in a sixteen-colour palette.  Slot 14 now
# carries a WARM skin highlight (0xfa7) so faces can be modelled instead of
# dithered from tan into cold blue-white, which means no TILE may use it -
# every former use here is now slot 4 and looks the same as it always did.

def newg(c=0):
    return [[c] * W for _ in range(H)]

def rect(g, x0, y0, x1, y1, c):
    for y in range(max(0, y0), min(H, y1 + 1)):
        for x in range(max(0, x0), min(W, x1 + 1)):
            g[y][x] = c

def border(g, c):
    for x in range(W):
        g[0][x] = g[H - 1][x] = c
    for y in range(H):
        g[y][0] = g[y][W - 1] = c

def hline(g, y, c):
    for x in range(W):
        g[y][x] = c


def _lcg(seed):
    """Deterministic per-tile noise so the art is reproducible."""
    s = [seed & 0x7fffffff]
    def nxt():
        s[0] = (s[0] * 1103515245 + 12345) & 0x7fffffff
        return (s[0] >> 15) & 0x7fff
    return nxt

def shade_map(g, m):
    """Remap a grid's colours (used to derive the in-shadow floor variants)."""
    return [[m.get(c, c) for c in row] for row in g]


def concrete_base(seed):
    """Poured concrete, with dragged aggregate and occasional exposed chips."""
    g = newg(3)
    rnd = _lcg(seed)
    for j in range(8):
        x, y = rnd() % 14, rnd() % 16
        rect(g, x, y, x + (rnd() % 3), y, 4 if j < 4 else 2)
    return g

def tile_floor():
    return concrete_base(0x51A7)

def wall_body(seed):
    # The Chaos Engine wall cue: a wall is a SOLID with a lit TOP FACE (the
    # cap you look down on) over a shaded FRONT FACE, split by a hard drop
    # shadow under the lip.  Cap: light weathered concrete.  Face: running
    # cinderblock courses with warm block-to-block variance and dark mortar.
    #
    # Shared with wall_variant, which used to hold a byte-for-byte copy of all
    # of this - so any change to the wall silhouette had to be made twice, and
    # the fixture variants would have quietly stopped matching the plain wall
    # the first time somebody forgot.
    g = newg(2)
    rnd = _lcg(seed)
    for y in range(0, 5):                                 # the cap, seen from above
        for x in range(0, W, 2):                          # weathering in 2px runs
            c = 5 if (rnd() % 100) < 14 else 4
            g[y][x] = c
            g[y][x + 1] = c
    hline(g, 0, 5)                                        # far lit rim
    hline(g, 4, 3)                                        # cap turning down
    hline(g, 5, 1)                                        # drop shadow under the lip
    for course, y0 in enumerate((6, 11)):                 # the face: block courses
        off = 0 if (course & 1) == 0 else 4               # offset the joins
        for bx in range(-off, W, 8):
            shade = (3, 13, 2)[rnd() % 3]                 # warm/cool block variance
            rect(g, bx + 1, y0 + 1, bx + 6, y0 + 3, shade)
            rect(g, bx + 1, y0 + 1, bx + 6, y0 + 1,
                 4 if shade != 2 else 3)                  # lit block top
            rect(g, bx + 1, y0 + 4, bx + 6, y0 + 4, 1)    # shadow under the course
    return g

def tile_wall():
    return wall_body(0x9C4B)

def tile_shadow():
    # Unlit floor = the SAME concrete one stop darker, not a checker dither -
    # the texture carries through, so shadowed rooms read as the same place.
    return shade_map(tile_floor(), {5: 3, 4: 2, 3: 1, 2: 1})

def tile_door():
    # Steel slider: brushed twin leaves, a centre seam, an amber hazard strip
    # across the header and a handle per leaf.
    g = newg(2)
    for y in range(1, 15):
        for x in range(1, 15):
            g[y][x] = 3 if (x & 3) != 3 else 2            # brushed panels
    border(g, 1)
    for x in range(1, 15):
        g[1][x] = 10 if ((x >> 1) & 1) == 0 else 1        # hazard header
    for y in range(2, 14):
        g[y][7] = 1                                       # centre seam
        g[y][8] = 2
    for y in (8, 9):
        g[y][5] = 10                                      # a handle per leaf
        g[y][10] = 10
    hline(g, 0, 4)                                        # lit frame top
    return g

def tile_crate():
    # Planked shipping crate: horizontal boards with per-plank shade, a lit
    # top edge, dark board gaps, steel corner brackets and a stencilled mark.
    g = newg(9)
    rnd = _lcg(0xC4A7)
    for y0 in (1, 5, 9, 13):
        sh = (9, 13, 10)[rnd() % 3]                       # plank variance
        rect(g, 1, y0, 14, min(y0 + 2, 14), sh)
        rect(g, 1, y0, 14, y0, 10 if sh != 10 else 5)     # lit board top
        if y0 + 3 <= 14:
            rect(g, 1, y0 + 3, 14, y0 + 3, 13)            # board gap
    border(g, 1)
    for (bx, by) in ((1, 1), (13, 1), (1, 13), (13, 13)):
        rect(g, bx, by, bx + 1, by + 1, 4)                # steel brackets
    rect(g, 6, 6, 9, 8, 13)                               # stencil stamp
    g[7][7] = 1
    g[7][8] = 1
    return g

def tile_evidence():
    g = tile_floor()
    rect(g, 2, 4, 13, 13, 3)                              # desk body
    rect(g, 2, 13, 13, 13, 1)                             # cast shadow at the base
    rect(g, 3, 5, 12, 8, 4)                               # desk top
    rect(g, 3, 5, 12, 5, 5)                               # lit top edge
    rect(g, 4, 9, 7, 12, 4)                               # paper stack
    g[9][4] = 15                                          # top sheet catches light
    rect(g, 9, 9, 12, 11, 10)                             # amber folder
    rect(g, 9, 11, 12, 11, 9)                             # folder underside
    g[6][10] = 5
    g[6][5] = 14
    return g

def tile_sensor():
    g = tile_floor()
    rect(g, 4, 3, 11, 10, 1)                              # housing outline
    rect(g, 5, 4, 10, 9, 2)                               # housing
    rect(g, 5, 4, 10, 4, 4)                               # lit top
    rect(g, 6, 5, 9, 8, 3)                                # face plate
    g[6][8] = 12
    g[7][7] = 12                                          # red lens
    g[6][7] = 11                                          # lens shadow ring
    for x in (5, 10):
        g[11][x] = 1                                      # feet
    return g

def tile_exit():
    # Extraction: hazard-striped surround, a dark threshold, and green chevrons
    # pointing the way out - reads at a glance without flooding the cell.
    g = newg(2)
    for y in range(H):
        for x in range(W):
            if x < 3 or x > 12 or y < 3 or y > 12:
                g[y][x] = 10 if (((x + y) >> 1) & 1) == 0 else 1
    rect(g, 3, 3, 12, 12, 1)                              # dark threshold
    for i, cy in enumerate((5, 9)):                       # green chevrons (down)
        for dx in range(3):
            g[cy + dx][5 + dx] = 8
            g[cy + dx][10 - dx] = 8
    border(g, 8)                                          # green frame
    hline(g, 0, 7)                                        # lit frame top
    return g

def tile_void():
    return newg(0)


# --- office_a: the downtown set (same tile roles, cleaner geometry) ----------

def office_floor():
    # Muted broadloom with short strokes of wool catching the light.
    g = newg(3)
    rnd = _lcg(0x2D19)
    for j in range(10):
        x, y = rnd() % 15, rnd() % 15
        g[y][x] = g[y + 1][x + 1] = 2 if j < 6 else 4
    return g

def office_wall():
    # Same solid-with-a-cap construction as the industrial wall: a light
    # plastered top face over a shaded panelled front with a walnut chair rail.
    g = newg(3)
    rnd = _lcg(0x77E1)
    for y in range(0, 5):                                         # the cap
        for x in range(W):
            g[y][x] = 5 if (rnd() % 100) < 12 else 4
    hline(g, 0, 5)                                                # far lit rim
    hline(g, 4, 3)                                                # cap turning down
    hline(g, 5, 1)                                                # drop shadow
    for y in range(6, H):                                         # panelled face
        for x in range(W):
            g[y][x] = 3 if (y & 3) != 1 else 2                    # panel courses
    for x in (2, 7, 12):
        for y in range(6, H):
            g[y][x] = 2                                           # panel joins
    hline(g, 11, 13)                                              # walnut rail
    hline(g, 12, 9)                                               # rail highlight
    hline(g, 15, 1)                                               # skirting shadow
    return g

def office_shadow():
    # Unlit carpet: the same weave one stop darker, seams intact.
    return shade_map(office_floor(), {5: 3, 4: 2, 3: 1, 2: 1})

def office_door():
    g = newg(13)                                                  # walnut slab
    rnd = _lcg(0x0D0C)
    for y in range(1, 15):
        for x in range(1, 15):
            if (rnd() % 100) < 18:
                g[y][x] = 9                                       # figured grain
    border(g, 1)
    hline(g, 0, 10)                                               # lit header
    for y in range(1, 15):
        g[y][1] = 9                                               # lit stile
        g[y][14] = 1                                              # shadowed stile
    rect(g, 5, 5, 10, 6, 15)                                      # name plate
    rect(g, 5, 6, 10, 6, 4)                                       # plate bevel
    g[9][11] = 10
    g[10][11] = 10                                                # brass handle
    g[10][10] = 9                                                 # handle shadow
    return g

def office_crate():                                               # filing cabinet
    g = newg(3)
    border(g, 1)
    hline(g, 0, 5)                                                # lit steel top
    for y in range(1, 15):
        g[y][1] = 4                                               # lit near side
        g[y][14] = 2                                              # shaded far side
    for yy in (4, 8, 12):
        hline(g, yy, 1)                                           # drawer seams
        rect(g, 2, yy - 1, 13, yy - 1, 2)                         # recess shadow
    for yy in (2, 6, 10):
        rect(g, 6, yy, 9, yy, 15)                                 # drawer pulls
        rect(g, 11, yy, 12, yy, 4)                                # label holder
    return g

def office_evidence():
    g = office_floor()
    rect(g, 2, 4, 13, 12, 13)                                     # walnut desk
    rect(g, 3, 5, 12, 7, 9)                                       # leather top
    rect(g, 4, 8, 7, 11, 15)                                      # white ledger
    rect(g, 9, 8, 12, 10, 11)                                     # red dossier
    g[5][11] = 10                                                 # brass lamp
    return g

def office_sensor():                                              # ceiling camera
    g = office_floor()
    rect(g, 5, 3, 10, 5, 2)                                       # mount arm
    rect(g, 5, 5, 10, 10, 3)                                      # housing
    rect(g, 6, 6, 9, 9, 1)
    g[7][8] = 12                                                  # red eye
    g[8][7] = 12
    return g

def office_exit():                                                # elevator
    g = newg(3)
    border(g, 8)                                                  # green frame
    for y in range(2, 14):
        g[y][7] = 1
        g[y][8] = 1                                               # door split
    rect(g, 3, 2, 6, 13, 4)                                       # steel doors
    rect(g, 9, 2, 12, 13, 4)
    g[1][7] = 8
    g[1][8] = 8                                                   # call light
    return g


# --- Surface variants ------------------------------------------------------
# The bank held 64 slots and put the SAME floor bitmap in 56 of them, so every
# room in the game - warehouse, club, records office, courthouse - was one grey
# checker repeated across the viewport, and the repetition read as a grid.
# These build a handful of genuinely different floors and walls; the renderer
# picks one per cell from a coordinate hash, so the floor stops tiling visibly
# without costing the map a single extra byte.

def floor_variant(seed, kind):
    """A poured slab with its own mottle, plus one piece of wear.

    This used to build its own field of PER-PIXEL noise - the precise defect
    concrete_base exists to avoid - so five of the eight floor tiles the
    renderer picks from were static while tile_floor alone was clean.  It now
    starts from the shared base and adds only the wear feature."""
    g = concrete_base(seed)
    rnd = _lcg(seed ^ 0x5EED)
    if kind == 1:                                         # a hairline crack
        x, y = rnd() % 6 + 3, 2
        while y < H - 2:
            g[y][x] = 2
            if rnd() % 3 == 0 and 1 < x < W - 2:
                g[y][x + 1] = 2
                x += 1 if rnd() % 2 else -1
            y += 1
    elif kind == 2:                                       # an oil stain
        cx, cy, r0 = rnd() % 6 + 5, rnd() % 6 + 5, 3
        for y in range(cy - r0, cy + r0 + 1):
            for x in range(cx - r0, cx + r0 + 1):
                if 0 <= x < W and 0 <= y < H:
                    d = (x - cx) ** 2 + (y - cy) ** 2
                    if d <= r0 * r0 and (x + y) & 1:
                        g[y][x] = 1
                    elif d <= r0 * r0:
                        g[y][x] = 2
    elif kind == 3:                                       # scuffed drag marks
        y0 = rnd() % 8 + 4
        for x in range(2, W - 2):
            if (x + y0) % 3:
                g[y0][x] = 2
                g[y0 + 1][x] = 4 if (x & 1) else 3
    elif kind == 4:                                       # a floor drain
        cx, cy = 7, 8
        rect(g, cx - 2, cy - 2, cx + 2, cy + 2, 2)
        rect(g, cx - 1, cy - 1, cx + 1, cy + 1, 1)
        for x in range(cx - 1, cx + 2):
            g[cy][x] = 0
        g[cy - 2][cx - 2] = g[cy - 2][cx + 2] = 4         # lit rim
    return g

def wall_variant(seed, kind):
    """A wall solid with its own block variance, plus fixtures."""
    g = wall_body(seed)
    if kind == 1:                                         # a vent grille
        rect(g, 4, 8, 11, 13, 1)
        rect(g, 5, 9, 10, 12, 2)
        for y in range(9, 13):
            if (y & 1) == 0:
                rect(g, 5, y, 10, y, 4)
    elif kind == 2:                                       # a conduit run
        rect(g, 2, 7, 3, H - 1, 1)
        rect(g, 2, 7, 2, H - 1, 4)                        # lit pipe edge
        rect(g, 1, 9, 4, 9, 2)                            # bracket
        rect(g, 1, 14, 4, 14, 2)
    return g



def office_floor_variant(seed, kind):
    """Carpet tile with its own pile noise, plus one piece of office wear."""
    g = office_floor()
    rnd = _lcg(seed)
    if kind == 1:                                         # a worn traffic path
        x0 = rnd() % 5 + 5
        for y in range(H):
            for x in range(x0 - 2, x0 + 3):
                if 0 <= x < W and g[y][x] not in (2,):
                    g[y][x] = 3
    elif kind == 2:                                       # a coffee ring
        cx, cy, r0 = rnd() % 6 + 5, rnd() % 6 + 5, 3
        for y in range(cy - r0, cy + r0 + 1):
            for x in range(cx - r0, cx + r0 + 1):
                if 0 <= x < W and 0 <= y < H:
                    d = (x - cx) ** 2 + (y - cy) ** 2
                    if r0 * r0 - 4 <= d <= r0 * r0:
                        g[y][x] = 9                       # a brown stain ring
    elif kind == 3:                                       # chair-caster scuffs
        y0 = rnd() % 8 + 4
        for x in range(3, W - 3, 3):
            g[y0][x] = 2
            g[y0 + 1][x + 1 if x + 1 < W else x] = 2
    elif kind == 4:                                       # a floor socket plate
        cx, cy = 7, 8
        rect(g, cx - 1, cy - 1, cx + 2, cy + 2, 2)
        rect(g, cx, cy, cx + 1, cy + 1, 4)
    return g

def office_wall_variant(seed, kind):
    """Panelled wall with its own grain, plus a fixture."""
    g = office_wall()
    rnd = _lcg(seed)
    if kind == 1:                                         # a wall clock
        cx, cy = 8, 9
        for y in range(cy - 2, cy + 3):
            for x in range(cx - 2, cx + 3):
                if 0 <= x < W and 0 <= y < H:
                    d = (x - cx) ** 2 + (y - cy) ** 2
                    g[y][x] = 4 if d <= 4 else g[y][x]
        g[cy][cx] = 0
    elif kind == 2:                                       # a light switch + trunk
        rect(g, 3, 8, 4, 10, 4)
        rect(g, 3, 8, 4, 8, 5)
        rect(g, 12, 6, 12, H - 1, 3)
    else:
        for _ in range(3):                                # extra panel grain
            y = rnd() % (H - 2) + 1
            hline(g, y, 3)
    return g


def to_planar(g):
    # Row-interleaved planar (row-major, plane-minor): row0.p0 row0.p1 ..
    # row0.p3 row1.p0 .. - matches the renderer's interleaved screen layout,
    # so one 16x16 tile is a SINGLE 64-line blit on the Amiga.
    out = bytearray()
    for y in range(H):
        for p in range(4):
            word = 0
            for x in range(W):
                word = (word << 1) | ((g[y][x] >> p) & 1)
            out += bytes([(word >> 8) & 0xFF, word & 0xFF])
    return bytes(out)                                     # 16*4*2 = 128 bytes


def lighting(tiles, office):
    """Re-use spare slots. The 68000 only chooses a 16x16 blit at reveal."""
    floor, wall = tiles[4], tiles[1]
    # Recessed brass sconce or a caged sodium tube.
    lamp = [row[:] for row in wall]
    rect(lamp, 2, 6, 13, 13, 1)
    rect(lamp, 3, 7, 12, 12, 9)
    rect(lamp, 4, 8, 11, 11, 10)
    rect(lamp, 5, 9, 10, 10, 15)
    if office:
        rect(lamp, 3, 7, 12, 8, 13)
        rect(lamp, 5, 6, 10, 7, 9)
        rect(lamp, 6, 12, 9, 14, 14)
    else:
        for x in (5, 10):
            rect(lamp, x, 7, x, 12, 2)
    tiles[9] = lamp
    # Two vertical courses: continuous steel spine, occasional rivets.
    side = newg(2)
    for x, c in ((0, 1), (1, 4), (2, 5), (3, 4), (4, 3), (9, 1),
                 (10, 4), (11, 3), (13, 1), (15, 0)):
        rect(side, x, 0, x, 15, c)
    rect(side, 5, 0, 8, 15, 13 if office else 3)
    rect(side, 2, 7, 12, 9, 1)
    rect(side, 3, 7, 11, 8, 9 if office else 4)
    side[7][4] = side[7][10] = 5
    tiles[10] = side
    # Unvisited rooms on the survey print. Only permanent structure.
    tiles[11] = newg(1)
    tiles[12] = shade_map(wall, {i: (3 if i == 5 else 2 if i >= 3 else 1)
                                for i in range(16)})
    tiles[13] = shade_map(side, {i: (3 if i == 5 else 2 if i >= 3 else 1)
                                for i in range(16)})
    tiles[14] = shade_map(tiles[25], {i: (4 if i >= 5 else 2 if i >= 3 else 1)
                                     for i in range(16)})
    # Occlusion along a wall foot and pools of light below mounted lamps.
    for flags in range(1, 8):
        tile = [row[:] for row in floor]
        for y in range(16):
            for x in range(16):
                gap = min(y if flags & 1 else 16, x if flags & 2 else 16,
                          15-x if flags & 4 else 16)
                if gap < 4:
                    tile[y][x] = 1 if gap == 0 else 2 if gap < 3 else 3
        tiles[33 + flags] = tile
    spot = [row[:] for row in floor]
    for y in range(15):
        for x in range(16):
            d = (x-8)**2 + y*y // 2
            if d < 10: spot[y][x] = 10 if y < 2 else 9
            elif d < 62 + (x*13+y*5) % 15: spot[y][x] = 4
    tiles[41] = spot
    # A used desk, opened folder, folded corner, red exhibit tab.
    desk = [row[:] for row in floor]
    rect(desk, 1, 3, 14, 14, 1)
    rect(desk, 1, 2, 13, 12, 13 if office else 2)
    rect(desk, 2, 2, 12, 2, 5)
    rect(desk, 3, 5, 11, 11, 10)
    rect(desk, 4, 4, 8, 4, 10)
    rect(desk, 5, 5, 10, 10, 15)
    rect(desk, 6, 7, 9, 7, 4)
    rect(desk, 6, 9, 8, 9, 4)
    rect(desk, 9, 4, 11, 5, 12)
    tiles[49] = desk
    # Tall cover. A green-screen terminal with a keyboard in the offices,
    # a pair of strapped shipping cases on a pallet in the warehouse.
    cover = [row[:] for row in floor]
    rect(cover, 1, 4, 15, 15, 1)
    if office:
        rect(cover, 0, 3, 13, 13, 13)
        rect(cover, 1, 4, 12, 12, 9)
        rect(cover, 3, 0, 11, 8, 5)
        rect(cover, 4, 1, 10, 6, 1)
        rect(cover, 5, 2, 9, 2, 7)
        rect(cover, 5, 4, 7, 4, 8)
        rect(cover, 4, 8, 10, 8, 2)
        rect(cover, 3, 10, 11, 11, 4)
        rect(cover, 4, 10, 10, 10, 5)
        cover[11][7] = 15
    else:
        for y in (1, 7):
            rect(cover, 0, y, 13, y + 6, 1)
            rect(cover, 1, y, 12, y + 4, 9)
            rect(cover, 1, y, 12, y, 10)
            rect(cover, 6, y + 2, 9, y + 3, 5)
            for x in (3, 10):
                rect(cover, x, y, x, y + 5, 2)
                cover[y][x] = 4
        rect(cover, 0, 13, 13, 13, 4)
    tiles[42] = cover
    # Walkable landmarks. Stage carpet in a hotel, faded safety paint at a dock.
    strip = [row[:] for row in floor]
    if office:
        rect(strip, 0, 2, 15, 13, 13)
        for y in (2, 4, 11, 13):
            rect(strip, 0, y, 15, y, 9)
    else:
        for x in range(16):
            for y in range(5, 10):
                if (x + y) % 8 < 4 and (x * 19 + y * 7) % 11:
                    strip[y][x] = 9 if y > 5 else 10
    tiles[43] = strip
    # Remembered ground is a single blitter copy, even on a busy scroll.
    # The colours preserve door, cover and exit silhouettes without a
    # high-frequency checkerboard over the rooms the player already knows.
    muted = dict(enumerate((0, 1, 1, 2, 2, 3, 3, 4, 7, 3, 4, 4, 4, 2, 4, 5)))
    for src, dest in ((1,44), (4,45), (21,46), (25,47), (33,48), (42,50),
                      (43,51), (49,52), (57,53), (61,54), (10,64)):
        tiles[dest] = shade_map(tiles[src], muted)
    return tiles


def _base_tiles(setname):
    if setname == "office_a":
        floor = office_floor()
        tiles = [floor for _ in range(NUM)]
        tiles[0]  = tile_void()
        tiles[1]  = office_wall()
        tiles[4]  = floor
        tiles[21] = office_shadow()
        tiles[2]  = office_wall_variant(0x2E33, 1)
        tiles[3]  = office_wall_variant(0x3F44, 2)
        tiles[5]  = office_floor_variant(0x9155, 1)
        tiles[6]  = office_floor_variant(0xA266, 2)
        tiles[7]  = office_floor_variant(0xB377, 3)
        tiles[8]  = office_floor_variant(0xC488, 4)
        tiles[22] = shade_map(tiles[5], {5: 3, 4: 2, 3: 1, 2: 1})
        tiles[23] = shade_map(tiles[6], {5: 3, 4: 2, 3: 1, 2: 1})
        tiles[25] = office_door()
        tiles[33] = office_crate()
        tiles[49] = office_evidence()
        tiles[57] = office_sensor()
        tiles[61] = office_exit()
        return lighting(tiles, True)
    floor = tile_floor()
    tiles = [floor for _ in range(NUM)]
    tiles[0]  = tile_void()
    tiles[1]  = tile_wall()
    tiles[4]  = floor
    tiles[21] = tile_shadow()
    # Surface variants the renderer picks per cell (see tile_variant in
    # renderer.c): walls 1-3, floors 4-8, shadowed floors 21-23.
    tiles[2]  = wall_variant(0x2C11, 1)
    tiles[3]  = wall_variant(0x3D22, 2)
    tiles[5]  = floor_variant(0x51A8, 1)
    tiles[6]  = floor_variant(0x62B9, 2)
    tiles[7]  = floor_variant(0x73CA, 3)
    tiles[8]  = floor_variant(0x84DB, 4)
    tiles[22] = shade_map(tiles[5], {5: 3, 4: 2, 3: 1, 2: 1})
    tiles[23] = shade_map(tiles[6], {5: 3, 4: 2, 3: 1, 2: 1})
    tiles[25] = tile_door()
    tiles[33] = tile_crate()
    tiles[49] = tile_evidence()
    tiles[57] = tile_sensor()
    tiles[61] = tile_exit()
    return lighting(tiles, False)


# Scenery for each location. The bank stays at 65 tiles: only the mission
# in memory supplies scenery. 11-20 are survey art, never objectives/people.
LOCATIONS = {
    #                     interior, metal, trim, reflected light, fixture
    "industrial_a":      (False, 3, 4, 10, "freight"),
    "club":              (True, 13, 9, 12, "bottles"),
    "office_a":          (True, 3, 5,  8, "files"),
    "hall":              (True, 13, 9, 10, "posters"),
    "exchange":          (False, 2, 4,  8, "relays"),
    "basement":          (True, 2, 3, 14, "pipes"),
    "packing":           (False, 3, 5, 15, "cooler"),
    "hotel":             (True, 13, 9, 14, "drape"),
    "wacker":            (False, 2, 4, 12, "tunnel"),
    "rooms":             (True, 3, 4, 15, "blinds"),
}


def build(setname="industrial_a"):
    inside, body, edge, glow, kind = LOCATIONS[setname]
    tiles = _base_tiles("office_a" if inside else "industrial_a")
    rim = 14 if edge == 9 else 5
    def copy(tile):
        return [row[:] for row in tile]

    # Horizontal courses: sill, recessed face, footing and contact shadow.
    wall = newg(body)
    for y, c in ((0, 0), (1, rim), (2, edge), (3, 1), (4, 2),
                 (11, 1), (12, edge), (13, body), (14, 1), (15, 0)):
        hline(wall, y, c)
    rect(wall, 1, 4, 1, 11, 1)
    rect(wall, 2, 4, 2, 10, edge)
    rect(wall, 3, 5, 14, 5, edge)
    rect(wall, 3, 10, 14, 10, 2 if inside else 1)
    wall[2][1] = wall[12][2] = 15 if inside else 5
    tiles[1] = wall

    panel = copy(wall)
    rect(panel, 1, 3, 14, 11, 1)
    if kind == "freight":
        for x in range(3, 14, 4):
            rect(panel, x, 4, x+2, 10, 3)
            rect(panel, x, 4, x+2, 5, 4)
            rect(panel, x, 7, x+2, 7, 2)
            panel[9][x] = 10
        rect(panel, 2, 11, 13, 11, 5)
    elif kind == "bottles":
        for x, c in ((2, 7), (5, 12), (9, 10), (12, 8)):
            rect(panel, x, 7, x+1, 10, c)
            rect(panel, x, 5 if x != 5 else 6, x, 7, c)
            panel[8][x] = 15
        rect(panel, 1, 11, 14, 11, 14)
        rect(panel, 1, 3, 14, 3, 11)
    elif kind == "files":
        for x in range(2, 14, 3):
            rect(panel, x, 4, x+1, 10, 6 if x < 8 else 4)
            rect(panel, x, 5, x+1, 6, 5)
            panel[9][x] = 14
    elif kind == "posters":
        rect(panel, 3, 3, 12, 11, 14)
        rect(panel, 4, 4, 11, 5, 11)
        rect(panel, 5, 7, 10, 7, 3)
        rect(panel, 5, 9, 8, 9, 3)
    elif kind == "relays":
        for y in (4, 7, 10):
            rect(panel, 2, y, 13, y, 3)
            panel[y][3] = panel[y][4] = 7
            panel[y][6] = panel[y][10] = 10 if y == 7 else 8
    elif kind in ("pipes", "cooler"):
        for y in (4, 8):
            rect(panel, 0, y, 15, y+2, edge)
            rect(panel, 0, y, 15, y, rim)
            rect(panel, 10, y, 12, y+2, 2)
            panel[y][11] = glow
        if kind == "cooler":
            for x in (1, 3, 8, 9, 13):
                rect(panel, x, 3, x, 4+x%4, 15)
    elif kind == "drape":
        for x in (1, 4, 10, 13):
            rect(panel, x, 4, x+1, 11, 11)
            rect(panel, x, 4, x, 8, 12)
            panel[10][x] = 10
        rect(panel, 6, 4, 9, 8, 4)
        rect(panel, 6, 9, 9, 10, 14)
    elif kind == "tunnel":
        for x in range(3, 13):
            y = abs(x-8)
            panel[4+y][x] = panel[5+y][x] = 10 if x < 8 else 9
    else:
        for y in range(4, 11, 2):
            rect(panel, 2, y, 13, y, 5)
            rect(panel, 9, y, 12, y, 4)
        rect(panel, 11, 3, 11, 9, 3)
    tiles[2] = panel
    tiles[3] = copy(wall)
    rect(tiles[3], 5, 2, 10, 13, 1)
    rect(tiles[3], 6, 2, 9, 12, edge)
    rect(tiles[3], 6, 2, 6, 12, rim)
    rect(tiles[3], 7, 5, 9, 8, body)

    lamp = copy(wall)
    rect(lamp, 2, 4, 13, 12, 1)
    rect(lamp, 3, 5, 12, 6, 5)
    rect(lamp, 3, 7, 12, 10, glow)
    rect(lamp, 4, 8, 11, 9, 15)
    rect(lamp, 5, 12, 10, 13, glow)
    tiles[9] = lamp
    side = copy(tiles[10])
    rect(side, 2, 0, 3, 15, edge)
    rect(side, 5, 0, 8, 15, body)
    rect(side, 4, 2, 10, 3, 1)
    rect(side, 4, 3, 10, 3, rim)
    side[3][5] = side[3][9] = 15
    tiles[10] = side

    # Pools of reflected light and irregular patches of worn floor. No
    # repeating tile outlines, including on office carpets.
    floor = newg(3)
    floor[6][8] = floor[11][3] = 2
    if kind in ("drape", "bottles", "posters"):
        floor = newg(13)
        floor[3][5] = floor[8][14] = 9
    tiles[4] = floor
    for i in (5, 6, 7, 8):
        tile = copy(floor)
        if i == 5:
            for x, y, w in ((1,10,6),(4,11,9),(7,13,5),(2,8,3)):
                rect(tile,x,y,x+w,y,2 if body != 13 else 1)
            rect(tile,6,11,10,11,edge)
            tile[10][5] = rim
        elif i == 6:
            rect(tile, 4, 4, 9, 8, 2)
            rect(tile, 3, 3, 8, 7, 5)
            rect(tile, 4, 5, 7, 5, 4)
            tile[3][3] = tile[7][8] = floor[7][8]
            tile[9][11] = 5
        elif i == 7:
            for x in range(11):
                tile[3+x//3][12-x] = 2
                tile[4+x//3][12-x] = edge
        else:
            rect(tile, 2, 4, 12, 10, 2)
            rect(tile, 2, 4, 12, 4, 1)
            for x in range(3, 12, 2):
                rect(tile, x, 5, x, 9, 3)
            rect(tile, 2, 10, 12, 10, edge)
        tiles[i] = tile
    for i in range(3):
        tiles[21+i] = shade_map(tiles[4+i], {1:0, 2:1, 3:2, 4:3, 5:4, 13:2, 9:3})
    for flags in range(1,8):
        tile = copy(floor)
        for y in range(16):
            for x in range(16):
                d = min(y if flags & 1 else 16, x if flags & 2 else 16,
                        15-x if flags & 4 else 16)
                if d < 4:
                    tile[y][x] = 1 if d < 2 else 2
        tiles[33+flags] = tile
    spot = copy(floor)
    for y in range(14):
        for x in range(16):
            d = abs(x-8)
            if d < 4+y//3 and (y < 9 or (x+2*y)%3 == 0):
                spot[y][x] = glow if y < 2 else edge
    tiles[41] = spot

    # A survey shows masonry, lights and vents at reduced exposure. Locations
    # of portable evidence, people and cover stay hidden until the reveal.
    dusk = dict(enumerate((0,1,1,2,3,4,2,3,4,3,4,2,4,1,4,5)))
    for dst, src in [(11,4),(12,1),(13,10),(14,25),(15,2),(16,9),(17,41),
                     (18,5),(19,7),(20,8),(24,3),(44,1),(45,4),(46,21),(64,10)]:
        tiles[dst] = shade_map(tiles[src], dusk)
    for i in (11,18,19,20):
        tiles[i] = shade_map(tiles[i], {2:1, 3:2, 4:3})
    # A lit lintel and stepped threshold make even the exit readable at 1x.
    leave = newg(1)
    rect(leave, 1, 0, 14, 14, 4)
    rect(leave, 2, 1, 13, 14, 6)
    rect(leave, 3, 1, 12, 2, 8)
    rect(leave, 4, 8, 11, 9, 15)
    for i in range(4):
        rect(leave, 8+i, 5+i, 9+i, 5+i, 15)
        rect(leave, 8+i, 12-i, 9+i, 12-i, 15)
    hline(leave, 14, 7)
    tiles[61] = leave
    tiles[54] = shade_map(leave, dusk)
    return tiles


def write_payload(path, tiles):
    body = bytearray([len(tiles) & 0xFF, 0])
    for g in tiles:
        body += to_planar(g)
    with open(path, "wb") as f:
        f.write(body)
    return len(body)


def write_preview(path, tiles):
    import zlib, struct
    show = [1, 2, 9, 41, 21, 25, 33, 42, 43, 49, 57, 61]
    cols, sc = len(show), 12
    Wp, Hp = cols * (W + 1) * sc, (H + 1) * sc
    img = bytearray([16, 16, 24] * (Wp * Hp))
    def px(x, y, rgb):
        if 0 <= x < Wp and 0 <= y < Hp:
            i = (y * Wp + x) * 3
            img[i], img[i + 1], img[i + 2] = rgb
    for col, idx in enumerate(show):
        g = tiles[idx]
        ox = col * (W + 1) * sc
        for y in range(H):
            for x in range(W):
                c = PAL[g[y][x]]
                rgb = (((c >> 8) & 0xF) * 17, ((c >> 4) & 0xF) * 17, (c & 0xF) * 17)
                for sy in range(sc):
                    for sx in range(sc):
                        px(ox + x * sc + sx, y * sc + sy, rgb)
    def chunk(t, d):
        c = t + d
        return struct.pack(">I", len(d)) + c + struct.pack(">I", zlib.crc32(c) & 0xffffffff)
    raw = bytearray()
    for y in range(Hp):
        raw.append(0)
        raw += img[y * Wp * 3:(y + 1) * Wp * 3]
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", Wp, Hp, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
        f.write(chunk(b"IEND", b""))


def main(argv):
    out = "build/industrial_a.bwtiles"
    preview = None
    setname = "industrial_a"
    i = 0
    while i < len(argv):
        if argv[i] == "--out":
            out = argv[i + 1]; i += 2
        elif argv[i] == "--preview":
            preview = argv[i + 1]; i += 2
        elif argv[i] == "--set":
            setname = argv[i + 1]; i += 2
        else:
            i += 1
    import os
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    tiles = build(setname)
    n = write_payload(out, tiles)
    print(f"wrote {out} ({len(tiles)} tiles, {n} bytes)")
    if preview:
        write_preview(preview, tiles)
        print(f"wrote preview {preview}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
