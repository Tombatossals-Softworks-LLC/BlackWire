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
NUM = 64                     # tiles 0..63 (map uses a handful; rest are floor)

# In-game palette ($0RGB) for the optional preview render.
PAL = [0x0000,0x0111,0x0222,0x0344,0x0566,0x0788,0x0120,0x0250,
       0x0481,0x0530,0x0a72,0x0700,0x0b20,0x0320,0x0556,0x0abc]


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


def tile_floor():
    # Weathered poured concrete: a fine four-tone mottle with aggregate clumps
    # and a bevelled slab edge (sparse lit top/left, dark bottom/right joint)
    # so every 16px cell reads as a poured slab with depth.  Edge-neutral -
    # no cracks/stains that would print in every cell.
    g = newg(3)
    rnd = _lcg(0x51A7)
    for y in range(H):
        for x in range(W):
            r = rnd() % 100
            g[y][x] = 3 if r < 50 else 4 if r < 82 else 2 if r < 94 else 5
    for _ in range(5):                                    # coarse aggregate
        cx, cy = rnd() % 14 + 1, rnd() % 12 + 1
        g[cy][cx] = 2
        g[cy][cx + 1] = 2
    for _ in range(3):                                    # a bright chip
        g[rnd() % 12 + 2][rnd() % 12 + 2] = 5
    for x in range(W):
        if (x & 1) == 0:
            g[0][x] = 4                                   # sparse lit slab lip
        g[H - 1][x] = 2                                   # dark slab joint
    for y in range(H):
        if (y & 1) == 0:
            g[y][0] = 4
        g[y][W - 1] = 2
    g[H - 1][W - 1] = 1
    return g

def tile_wall():
    # The Chaos Engine wall cue: a wall is a SOLID with a lit TOP FACE (the
    # cap you look down on) over a shaded FRONT FACE, split by a hard drop
    # shadow under the lip.  Cap: light weathered concrete.  Face: running
    # cinderblock courses with warm block-to-block variance and dark mortar.
    g = newg(2)
    rnd = _lcg(0x9C4B)
    for y in range(0, 5):                                 # the cap, seen from above
        for x in range(W):
            r = rnd() % 100
            g[y][x] = 5 if r < 16 else 4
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
        rect(g, bx, by, bx + 1, by + 1, 14)               # steel brackets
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
    rect(g, 4, 9, 7, 12, 14)                              # paper stack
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
    # Institutional carpet tile: two-tone squares with a fine pile noise over
    # them and a dark seam grid, so it reads as woven carpet, not flat blocks.
    g = newg(14)
    rnd = _lcg(0x2D19)
    for y in range(H):
        for x in range(W):
            base = 14 if ((x // 4 + y // 4) & 1) == 0 else 3
            r = rnd() % 100
            g[y][x] = 4 if (base == 14 and r < 22) else 2 if (base == 3 and r < 22) else base
    for y in range(0, H, 4):
        hline(g, y, 2)                                            # seam grid
    for x in range(0, W, 4):
        for y in range(H):
            g[y][x] = 2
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
    return shade_map(office_floor(), {14: 3, 4: 2, 3: 1, 2: 1})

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
    rect(g, 5, 6, 10, 6, 14)                                      # plate bevel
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
        rect(g, 11, yy, 12, yy, 14)                               # label holder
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
    rect(g, 3, 2, 6, 13, 14)                                      # steel doors
    rect(g, 9, 2, 12, 13, 14)
    g[1][7] = 8
    g[1][8] = 8                                                   # call light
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


def build(setname="industrial_a"):
    if setname == "office_a":
        floor = office_floor()
        tiles = [floor for _ in range(NUM)]
        tiles[0]  = tile_void()
        tiles[1]  = office_wall()
        tiles[4]  = floor
        tiles[21] = office_shadow()
        tiles[25] = office_door()
        tiles[33] = office_crate()
        tiles[49] = office_evidence()
        tiles[57] = office_sensor()
        tiles[61] = office_exit()
        return tiles
    floor = tile_floor()
    tiles = [floor for _ in range(NUM)]
    tiles[0]  = tile_void()
    tiles[1]  = tile_wall()
    tiles[4]  = floor
    tiles[21] = tile_shadow()
    tiles[25] = tile_door()
    tiles[33] = tile_crate()
    tiles[49] = tile_evidence()
    tiles[57] = tile_sensor()
    tiles[61] = tile_exit()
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
    show = [0, 1, 4, 21, 25, 33, 49, 57, 61]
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
