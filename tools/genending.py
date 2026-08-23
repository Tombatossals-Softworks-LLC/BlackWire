#!/usr/bin/env python3
# =============================================================================
# genending - paint the BLACK WIRE epilogue backdrop and bake it to a .bwimg.
#
# The campaign epilogue is a dynamic screen (the case's final verdict, the
# chosen ending's narration, the rookie who carried it), so this bakes only the
# BACKDROP - dawn breaking over the city after the Cicero case - and the engine
# composites the live text over it (renderer.c ending_overlay).  As with the
# briefing it paints in INDEX space locked to the engine's 32-colour s_pal32, so
# the overlay's text colours land exactly right.
#
#   python3 tools/genending.py --out build/ending.bwimg
# =============================================================================
import sys, os, math

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import genimage

W, H = 320, 256

# The engine palette (renderer.c s_pal32), $0RGB - painting against this exact
# table is what keeps the overlaid verdict/narration text correct.
PAL = [
    0x000, 0x001, 0x012, 0x023, 0x134, 0x245, 0x357, 0x468,
    0x022, 0x044, 0x066, 0x354, 0x223, 0x334, 0x445, 0x556,
    0x667, 0x778, 0x900, 0xb20, 0xd40, 0x630, 0xa60, 0xda2,
    0xfd8, 0x352, 0x8b6, 0x120, 0x678, 0x9ab, 0xcde, 0xfff,
]

BLACK, IND0, IND1 = 0, 1, 2          # night indigo, deepening down
SKY = [1, 2, 3, 4, 5, 6, 7]           # blue ramp, dark -> steel
BROWN, AMBER, GOLD, CREAM = 21, 22, 23, 24
DKBLD, BLD, RIM = 12, 13, 14          # building body / near edge
COLDWHT, WHITE = 30, 31
HORIZON = 86
CAP, TANK = 1, 2          # tower features (shared with the title's kit)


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

    def hgrad(self, y0, y1, tones):
        # a top->bottom band gradient with an ordered dither at the seams
        n = len(tones)
        span = max(y1 - y0, 1)
        for y in range(y0, y1):
            f = (y - y0) / span * (n - 1)
            i = int(f)
            for x in range(W):
                if i >= n - 1:
                    self.put(x, y, tones[-1])
                else:
                    hsh = ((x * 7 + y * 13) & 7) / 8.0
                    self.put(x, y, tones[i + 1] if hsh < (f - i) else tones[i])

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

    # --- the dawn sky: deep indigo up top, warming to gold at the horizon -----
    fb.hgrad(0, 64, [IND0, IND1] + SKY[2:6])          # night -> steel blue
    fb.hgrad(64, HORIZON, [SKY[4], BROWN, AMBER, GOLD])  # the warm horizon band
    # a scatter of cold stars high up, kept clear of the sun
    sx = [14, 40, 70, 96, 120, 150, 176, 206, 230, 262, 288, 300, 54, 112, 250]
    sy = [8, 18, 6, 24, 12, 20, 9, 26, 15, 22, 10, 30, 33, 4, 28]
    for i in range(len(sx)):
        if 130 < sx[i] < 190 and sy[i] > 40:
            continue
        fb.put(sx[i], sy[i], WHITE if (i & 3) == 0 else COLDWHT)

    # --- the rising sun, cresting a gap in the skyline -----------------------
    cx, cy = 160, HORIZON - 8
    fb.ring(cx, cy, 26, 36, BROWN)                    # outermost warmth
    fb.ring(cx, cy, 20, 26, AMBER)                    # broad halo
    fb.ring(cx, cy, 15, 20, GOLD)
    fb.disc(cx, cy, 15, CREAM)                        # the disc
    fb.disc(cx - 4, cy - 4, 6, WHITE)                 # a hotter core
    for x in range(70, 250):                          # glow smeared along horizon
        d = abs(x - cx)
        if ((x * 5 + cy * 3) % max(2, d // 12 + 2)) == 0:
            fb.put(x, HORIZON - 2, GOLD)
        if ((x * 3) & 1) == 0 and d < 90:
            fb.put(x, HORIZON - 1, AMBER)

    # --- the skyline silhouette, backlit, GAP left for the sun ---------------
    # The same tower kit as the title (cornice teeth, deco setback caps, water
    # tanks, ledge courses) so the two cinematic bookends share one city -
    # rendered as dawn silhouette: dark mass, rim light on the sun side.
    bld = [(0, 40, 24, 0), (26, 62, 30, CAP), (58, 32, 24, 0),
           (86, 80, 26, TANK), (114, 52, 22, 0),   # ... x136-184 is sky gap
           (184, 66, 26, CAP), (212, 46, 22, 0), (236, 92, 30, TANK),
           (268, 40, 22, 0), (292, 70, 24, CAP)]
    for (bxp, bh, bw, feat) in bld:
        top = HORIZON - bh
        fb.rect(bxp, top, bw, bh, DKBLD)              # dark body
        # rim light falls on the side FACING the sun (cx=160)
        if bxp + bw // 2 < 160:
            fb.rect(bxp + bw - 1, top, 1, bh, RIM)
        else:
            fb.rect(bxp, top, 1, bh, RIM)
        fb.rect(bxp, top, bw, 1, BLD)                 # lit roofline
        for px_ in range(bxp + 2, bxp + bw - 2, 5):
            fb.put(px_, top - 1, BLD)                 # parapet teeth
        for wy in range(top + 12, HORIZON - 4, 14):
            fb.rect(bxp + 1, wy, bw - 2, 1, IND0)     # ledge courses
        if feat == CAP:                               # deco setback cap
            fb.rect(bxp + 5, top - 8, bw - 10, 8, DKBLD)
            fb.rect(bxp + 5, top - 8, bw - 10, 1, BLD)
            if bxp + bw // 2 < 160:
                fb.rect(bxp + bw - 6, top - 8, 1, 8, RIM)
            else:
                fb.rect(bxp + 5, top - 8, 1, 8, RIM)
        if feat == TANK:                              # rooftop water tank
            fb.rect(bxp + bw - 12, top - 7, 8, 6, DKBLD)
            fb.rect(bxp + bw - 12, top - 7, 8, 1, BLD)
            fb.put(bxp + bw - 11, top - 1, IND0)      # legs
            fb.put(bxp + bw - 6, top - 1, IND0)
        for wy in range(top + 5, HORIZON - 2, 7):     # a few warm windows
            for wx in range(bxp + 3, bxp + bw - 2, 6):
                if ((wx * 13 + wy * 7) % 5) == 0:
                    fb.put(wx, wy, AMBER)
                    fb.put(wx, wy + 1, BROWN)
    # an antenna mast with a beacon on the tallest tower
    fb.rect(99, HORIZON - 80 - 10, 1, 10, DKBLD)
    fb.disc(99, HORIZON - 80 - 11, 1, RIM)

    # --- below the horizon: a dark, calm field (the text sits here) ----------
    fb.rect(0, HORIZON, W, H - HORIZON, IND0)
    fb.rect(0, HORIZON, W, 1, DKBLD)                  # the horizon line
    # a faint reflected sheen just under the sun, then it settles to black
    for y in range(HORIZON + 1, HORIZON + 14):
        for x in range(120, 200):
            if ((x * 5 + y * 11) % ((y - HORIZON) + 3)) == 0:
                fb.put(x, y, BROWN)
    for y in range(H - 40, H):                        # deepen to black at the base
        for x in range(W):
            if ((x * 3 + y * 7) & 3) == 0:
                fb.put(x, y, BLACK)
    return fb.p


def main(argv):
    out = "build/ending.bwimg"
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
