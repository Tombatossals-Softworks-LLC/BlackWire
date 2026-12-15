#!/usr/bin/env python3
# =============================================================================
# genbrief - paint the BLACK WIRE briefing backdrop and bake it to a .bwimg.
#
# The briefing is a DYNAMIC screen: the engine stamps the live mission text
# (operation title, case number, field agent, objective checklist) over it
# every time.  So this bakes only the BACKDROP - a lamp-lit aged surveillance
# dossier on a detective's desk - and the engine composites the text on top
# (renderer.c brief_overlay), exactly the Speedball-2 / Cannon-Fodder pattern:
# painted art behind, live type in front.
#
# The catch a baked screen usually has - it carries its own palette, which
# would fight the text colours - is sidestepped here by painting in INDEX
# space locked to the engine's own 32-colour `s_pal32`.  The image palette IS
# the engine palette, so `spl_text(..., 24, ...)` in the overlay lands the
# same cream it always did.  Geometry matches static_brief so the text falls
# in the folder's fields.
#
#   python3 tools/genbrief.py --out build/brief.bwimg
# =============================================================================
import sys, os, math

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import genimage

W, H = 320, 256

# The engine's 32-colour noir palette (renderer.c s_pal32), $0RGB.  Painting in
# index space against this exact table is what keeps the overlaid text correct.
PAL = [
    0x000, 0x001, 0x012, 0x023, 0x134, 0x245, 0x357, 0x468,
    0x022, 0x044, 0x066, 0x354, 0x223, 0x334, 0x445, 0x556,
    0x667, 0x778, 0x900, 0xb20, 0xd40, 0x630, 0xa60, 0xda2,
    0xfd8, 0x352, 0x8b6, 0x120, 0x678, 0x9ab, 0xcde, 0xfff,
]

# named indices used by the paint (meanings from s_pal32)
BLACK, NEARBLK, SLATE = 0, 1, 12
FOLD, GRAIN1, GRAIN2 = 11, 12, 13     # folder charcoal + paper grain
BEVEL, BEVEL2 = 14, 15                # lit top-left edge
GREY, GREY2, STEEL = 16, 17, 30       # metal / cold light
HDR_DK, RED, ORANGE = 18, 19, 20      # header band + wax seal
BROWN, AMBER, GOLD, CREAM = 21, 22, 23, 24   # coffee, sodium lamp, warm paper


class FB:
    def __init__(self):
        self.p = [BLACK] * (W * H)

    def put(self, x, y, c):
        if 0 <= x < W and 0 <= y < H:
            self.p[y * W + x] = c

    def get(self, x, y):
        return self.p[y * W + x] if 0 <= x < W and 0 <= y < H else BLACK

    def rect(self, x, y, w, h, c):
        for yy in range(y, y + h):
            if 0 <= yy < H:
                base = yy * W
                for xx in range(x, x + w):
                    if 0 <= xx < W:
                        self.p[base + xx] = c

    def frame(self, x, y, w, h, c):
        self.rect(x, y, w, 1, c); self.rect(x, y + h - 1, w, 1, c)
        self.rect(x, y, 1, h, c); self.rect(x + w - 1, y, 1, h, c)

    def dither(self, x, y, w, h, c, period):
        # sprinkle colour c on a coprime lattice, like the engine's spl_dither
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                if ((xx * 7 + yy * 13) % period) == 0:
                    self.put(xx, yy, c)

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


# the folder's lamp gradient, light -> dark by luminance (all text-legible)
RAMP = [BEVEL2, BEVEL, FOLD, GRAIN2, SLATE]   # 0x556,0x445,0x354,0x334,0x223


def draw():
    fb = FB()
    X, TOP = 18, 26
    FW, FH = W - 36, H - 40          # folder body 18,26 .. 302,242
    lx, ly = 60, 20                  # the desk lamp, up and to the left

    # --- the desk (the margins the folder doesn't cover) ---------------------
    fb.rect(0, 0, W, H, NEARBLK)
    for y in range(0, H, 3):                       # faint horizontal wood grain
        fb.rect(0, y, W, 1, BLACK if (y // 3) & 1 else SLATE)
    # a warm desk-lamp pool spilling from the top-left
    for y in range(0, 130):
        half = int((y - 0) * 0.7) + 12
        for x in range(lx - half, lx + half):
            edge = abs(x - lx) / max(half, 1)
            n = (x * 5 + y * 11) & 7
            if edge < 0.4 and n < 3:    fb.put(x, y, BROWN)
            elif edge < 0.7 and n < 1:  fb.put(x, y, SLATE)

    # --- the folder: a diagonal lamp gradient across aged paper --------------
    fb.rect(X + 4, TOP + 4, FW, FH, BLACK)         # cast shadow
    for y in range(TOP, TOP + FH):
        for x in range(X, X + FW):
            d = math.hypot(x - lx, y - ly)
            b = 1.0 - min(d / 300.0, 1.0)          # 1 near the lamp
            f = (1.0 - b) * (len(RAMP) - 1)
            i = int(f)
            if i >= len(RAMP) - 1:
                tone = RAMP[-1]
            else:
                hsh = ((x * 7 + y * 13) & 7) / 8.0  # ordered-ish dither
                tone = RAMP[i + 1] if hsh < (f - i) else RAMP[i]
            fb.put(x, y, tone)
    # warmth + sparse aged specks where the lamp actually falls
    for y in range(TOP, TOP + FH):
        for x in range(X, X + FW):
            b = 1.0 - min(math.hypot(x - lx, y - ly) / 300.0, 1.0)
            h = (x * 3 + y * 5) % 23
            if b > 0.62 and h == 0:   fb.put(x, y, BROWN)     # warm cast
            elif h == 7:              fb.put(x, y, GRAIN1)    # dark fleck
    # a few coffee stains soaked into the fibres
    for (sx, sy, sr) in ((X + 60, TOP + 150, 7), (X + 150, TOP + 60, 5),
                         (X + 210, TOP + 176, 6)):
        fb.dither(sx - sr, sy - sr, sr * 2, sr * 2, BROWN, 3)

    fb.rect(X, TOP, FW, 1, BEVEL2)                 # lit top bevel
    fb.rect(X, TOP, 1, FH, BEVEL)                  # lit left bevel
    fb.rect(X, TOP + FH - 1, FW, 1, BLACK)         # dark bottom edge
    fb.rect(X + FW - 1, TOP, 1, FH, BLACK)         # dark right edge
    # a torn, ragged right margin so it reads as real paper
    for y in range(TOP, TOP + FH):
        j = ((y * 13) % 5)
        fb.rect(X + FW - 1 - j, y, j + 1, 1, BLACK)

    # --- the classified header band -----------------------------------------
    fb.rect(X, TOP, FW, 20, HDR_DK)
    fb.rect(X, TOP, FW, 2, RED)                   # lit top of the band
    fb.rect(X, TOP + 20, FW, 1, BLACK)            # shadow under it
    for cx in range(X + 6, X + FW - 4, 12):       # rivets
        fb.disc(cx, TOP + 4, 1, GREY)
        fb.put(cx - 1, TOP + 3, STEEL)

    # --- left-margin punch-hole reinforcements ------------------------------
    for hy in (TOP + 74, TOP + 130, TOP + 186):
        fb.ring(X + 9, hy, 3, 5, GRAIN2)          # embossed ring
        fb.disc(X + 9, hy, 2, BLACK)              # the hole

    # --- a paperclip slid over the top-right corner of the page -------------
    px, py = X + FW - 26, TOP + 22
    for t in range(0, 34):                        # outer loop of the clip
        yy = py + t
        fb.put(px, yy, STEEL); fb.put(px + 8, yy, GREY2)
    fb.ring(px + 4, py, 3, 4, STEEL)              # rounded top bend
    fb.ring(px + 4, py + 33, 3, 4, GREY2)         # rounded bottom bend
    for t in range(6, 28):                        # inner return of the wire
        fb.put(px + 5, py + t, GREY)

    # --- a faint departmental watermark behind the objectives ---------------
    wx, wy = W // 2, 166
    fb.ring(wx, wy, 33, 35, GREY)
    fb.ring(wx, wy, 23, 24, GREY)
    for k in range(24):                           # radial ticks
        a = k * math.pi / 12
        fb.put(wx + int(29 * math.cos(a)), wy + int(29 * math.sin(a)), GREY)
    for k in range(5):                            # a five-point star, embossed
        a0 = -math.pi / 2 + k * 2 * math.pi / 5
        a1 = -math.pi / 2 + (k + 2) * 2 * math.pi / 5   # skip a point -> star
        x0, y0 = wx + 18 * math.cos(a0), wy + 18 * math.sin(a0)
        x1, y1 = wx + 18 * math.cos(a1), wy + 18 * math.sin(a1)
        for s in range(0, 21):
            fb.put(int(x0 + (x1 - x0) * s / 20), int(y0 + (y1 - y0) * s / 20), GREY2)

    # --- coffee ring, bottom-right (someone's had this a while) -------------
    cxr, cyr = X + FW - 34, H - 26
    fb.ring(cxr, cyr, 10, 12, BROWN)
    fb.ring(cxr, cyr, 11, 12, HDR_DK)

    # The typed insert has a continuous dark stock, free of the watermark.
    fb.rect(X + 6, 91, FW - 12, 127, SLATE)
    fb.rect(X + 6, 134, FW - 12, 1, BEVEL)
    fb.rect(X + 6, 217, FW - 12, 1, BEVEL)
    # --- a red wax seal, bottom-right corner --------------------------------
    sx, sy = X + FW - 22, H - 52
    fb.disc(sx, sy, 9, HDR_DK)
    fb.disc(sx, sy, 8, RED)
    fb.disc(sx - 2, sy - 2, 3, ORANGE)            # highlight
    fb.ring(sx, sy, 5, 6, HDR_DK)                 # pressed rim
    for k in range(6):                            # a pressed emblem
        a = k * math.pi / 3
        fb.put(sx + int(4 * math.cos(a)), sy + int(4 * math.sin(a)), HDR_DK)

    return fb.p


def main(argv):
    out = "build/brief.bwimg"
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
