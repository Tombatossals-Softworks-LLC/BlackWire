#!/usr/bin/env python3
# =============================================================================
# gendefeat - paint the BLACK WIRE defeat backdrop and bake it to a .bwimg.
#
# The op collapsed.  A rain-soaked dark field, the severed "black wire" drooping
# to a sparking gap, a red danger band bleeding down from the top.  As with the
# briefing and epilogue this bakes only the BACKDROP and the engine composites
# the live failure verdict over it (renderer.c defeat_overlay), painting in
# INDEX space locked to the engine's 32-colour s_pal32.
#
#   python3 tools/gendefeat.py --out build/defeat.bwimg
# =============================================================================
import sys, os, math

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import genimage

W, H = 320, 256

PAL = [
    0x000, 0x001, 0x012, 0x023, 0x134, 0x245, 0x357, 0x468,
    0x022, 0x044, 0x066, 0x354, 0x223, 0x334, 0x445, 0x556,
    0x667, 0x778, 0x900, 0xb20, 0xd40, 0x630, 0xa60, 0xda2,
    0xfd8, 0x352, 0x8b6, 0x120, 0x678, 0x9ab, 0xcde, 0xfff,
]

BLACK, IND, SLATE = 0, 1, 12
GREY, RAIN, RAIN2, WIRE = 14, 15, 30, 17
DKRED, RED, ORANGE, GOLD, CREAM, WHITE = 18, 19, 20, 23, 24, 31


class FB:
    def __init__(self):
        self.p = [BLACK] * (W * H)

    def put(self, x, y, c):
        if 0 <= x < W and 0 <= y < H:
            self.p[y * W + x] = c

    def rect(self, x, y, w, h, c):
        for yy in range(y, y + h):
            if 0 <= yy < H:
                b = yy * W
                for xx in range(x, x + w):
                    if 0 <= xx < W:
                        self.p[b + xx] = c

    def disc(self, cx, cy, r, c):
        for dy in range(-r, r + 1):
            for dx in range(-r, r + 1):
                if dx * dx + dy * dy <= r * r:
                    self.put(cx + dx, cy + dy, c)

    def ring(self, cx, cy, r0, r1, c):
        for dy in range(-r1, r1 + 1):
            for dx in range(-r1, r1 + 1):
                d = dx * dx + dy * dy
                if r0 * r0 < d <= r1 * r1:
                    self.put(cx + dx, cy + dy, c)


def draw():
    fb = FB()
    seed = [0x1F3B]

    def rnd():
        seed[0] = (seed[0] * 1103515245 + 12345) & 0x7fffffff
        return seed[0]

    # --- the dark field, with red seeping in around the wire gap -------------
    fb.rect(0, 0, W, H, IND)
    for y in range(0, H):                          # deepen to black toward base
        if y > 120:
            for x in range(W):
                if ((x * 3 + y * 7) % (3 if y > 200 else 6)) == 0:
                    fb.put(x, y, BLACK)
    # the blood-red seep high around the severed wire (the copper-band beat)
    for y in range(10, 64):
        t = 1.0 - abs(y - 40) / 30.0
        for x in range(W):
            d = abs(x - 160)
            if t > 0 and d < 150:
                h = (x * 5 + y * 11) % 13
                if h == 0 and d < 90 - int(t * 20):
                    fb.put(x, y, DKRED)
    fb.rect(0, 0, W, 3, DKRED)                      # the danger band
    fb.rect(0, 3, W, 1, RED)

    # --- cold rain, sparse up top and heavier low, wind-slanted -------------
    for _ in range(340):
        px = rnd() % W
        py = 6 + (rnd() >> 3) % (H - 12)
        ln = 2 + (py >> 5)
        col = RAIN if (py & 1) else RAIN2
        for k in range(ln):
            fb.put(px + k // 3, py + k, col)        # slight slant

    # --- the severed black wire, drooping to the sparking gap ---------------
    for x in range(0, 138):
        y = 40 + x // 46
        fb.put(x, y - 1, GREY); fb.put(x, y, WIRE); fb.put(x, y + 1, BLACK)
    for x in range(182, W):
        y = 43 - (x - 182) // 46
        fb.put(x, y - 1, GREY); fb.put(x, y, WIRE); fb.put(x, y + 1, BLACK)
    # frayed strands at each cut end
    for k in range(5):
        a = k * 0.5
        fb.put(137 + int(3 * math.cos(a)), 43 + int(3 * math.sin(a)), ORANGE)
        fb.put(183 - int(3 * math.cos(a)), 43 + int(3 * math.sin(a)), ORANGE)

    # --- the electric arc across the gap: the one violent light -------------
    gx0, gx1, gy = 138, 182, 43
    px, py = gx0, gy
    for s in range(0, 44):                          # a jagged lightning arc
        nx = gx0 + s
        ny = gy + int(6 * math.sin(s * 0.9)) + ((rnd() % 3) - 1)
        # draw a segment px,py -> nx,ny
        steps = max(abs(nx - px), abs(ny - py), 1)
        for t in range(steps + 1):
            xx = px + (nx - px) * t // steps
            yy = py + (ny - py) * t // steps
            fb.put(xx, yy, WHITE)
            fb.put(xx, yy + 1, GOLD)
        px, py = nx, ny
    fb.disc(160, gy, 3, WHITE)                      # the flash core
    fb.ring(160, gy, 4, 8, GOLD)
    fb.ring(160, gy, 8, 13, ORANGE)
    for k in range(10):                             # sparks flung from the gap
        a = k * math.pi / 5
        r = 10 + (rnd() % 8)
        fb.put(160 + int(r * math.cos(a)), gy + int(r * math.sin(a)),
               CREAM if k & 1 else GOLD)

    # --- the grey newsprint column at the foot (text overlays here) ---------
    fb.rect(40, 178, W - 80, 30, IND)
    fb.rect(40, 178, W - 80, 1, SLATE)
    fb.rect(40, 207, W - 80, 1, BLACK)
    for y in range(179, 207):                       # faint columned newsprint
        for x in range(44, W - 44):
            if ((x * 7 + y * 3) % 9) == 0:
                fb.put(x, y, SLATE)
    return fb.p


def main(argv):
    out = "build/defeat.bwimg"
    if "--out" in argv:
        out = argv[argv.index("--out") + 1]
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    idx = draw()
    n = genimage.write_bwimg(out, W, H, PAL, idx)
    print("wrote %s (%dx%d, %d colours, %d bytes)"
          % (out, W, H, len(set(idx)), n))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
