#!/usr/bin/env python3
# =============================================================================
# gensplash - paint the BLACK WIRE boot splash and bake it to a .bwimg.
#
# A demonstration of the hero-art pipeline (tools/genimage.py): a full 320x256
# noir illustration - a reel-to-reel wiretap deck in the pool of a bare bulb -
# composed offline at leisure and baked to the native 5-bitplane format the
# static screens display.  Swap this generator for a hand-drawn PNG through
# genimage and the boot screen becomes real painted art, no code change.
#
#   python3 tools/gensplash.py --out build/splash.bwimg
# =============================================================================
import sys, os, re, math

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import genimage

W, H = 320, 256


# --- font (parsed from the C header, so the splash matches the UI type) ------
def load_font():
    txt = open(os.path.join(os.path.dirname(__file__), "..", "include",
                            "font8x8.h")).read()
    rows = re.findall(r"\{([0-9a-fx,]+)\},\s*/\*\s*0x([0-9A-Fa-f]{2})", txt)
    font = {}
    for body, code in rows:
        vals = [int(v, 16) for v in body.split(",") if v]
        font[int(code, 16)] = vals
    return font

FONT = load_font()


# --- framebuffer ------------------------------------------------------------
class FB:
    def __init__(self):
        self.p = [(0, 0, 0)] * (W * H)

    def put(self, x, y, c):
        if 0 <= x < W and 0 <= y < H:
            self.p[y * W + x] = c

    def get(self, x, y):
        if 0 <= x < W and 0 <= y < H:
            return self.p[y * W + x]
        return (0, 0, 0)

    def rect(self, x, y, w, h, c):
        for yy in range(y, y + h):
            for xx in range(x, x + w):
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

    def text(self, x, y, s, c, sc=1, shadow=None):
        cx = x
        for ch in s:
            gly = FONT.get(ord(ch), FONT.get(ord('?')))
            for row in range(8):
                for bit in range(8):
                    if gly[row] & (0x80 >> bit):
                        if shadow is not None:
                            self.rect(cx + bit * sc + sc, y + row * sc + sc, sc, sc, shadow)
            for row in range(8):
                for bit in range(8):
                    if gly[row] & (0x80 >> bit):
                        self.rect(cx + bit * sc, y + row * sc, sc, sc, c)
            cx += 8 * sc

    def text_c(self, y, s, c, sc=1, shadow=None):
        self.text((W - len(s) * 8 * sc) // 2, y, s, c, sc, shadow)


# noir palette (kept well under 32 so the bake is exact)
BLK   = (0, 0, 0)
G1    = (17, 17, 17)
G2    = (34, 34, 34)
G3    = (51, 68, 68)
G4    = (85, 102, 102)
G5    = (119, 136, 136)
G6    = (170, 187, 204)
WHITE = (204, 221, 238)
BULB  = (255, 221, 136)
AMBER = (170, 119, 34)
GLOW  = (85, 51, 0)
REDD  = (119, 0, 0)
RED   = (187, 34, 0)
STEEL = (68, 85, 102)


def draw():
    fb = FB()
    # bulb high on the left of centre; a soft cone of light falls to the desk
    bx, by = 150, 34
    for y in range(by, 210):                       # dithered light cone
        half = int((y - by) * 0.62) + 6
        for x in range(bx - half, bx + half):
            edge = abs(x - bx) / max(half, 1)
            n = ((x * 7 + y * 13) & 3)
            if edge < 0.5 and n == 0:   fb.put(x, y, G3)
            elif edge < 0.8 and n < 1:  fb.put(x, y, G2)
            elif n == 0:                fb.put(x, y, G1)
    # the flex and socket, then the bulb
    fb.rect(bx, 0, 1, by - 6, G2)
    fb.rect(bx - 2, by - 8, 5, 4, G3)
    fb.disc(bx, by, 7, AMBER)
    fb.disc(bx, by, 5, BULB)
    fb.disc(bx - 1, by - 1, 2, WHITE)
    fb.ring(bx, by, 8, 12, GLOW)

    # the interrogation desk, lit along its front lip
    fb.rect(0, 196, W, H - 196, G1)
    fb.rect(0, 196, W, 2, G3)
    for x in range(0, W, 3):
        fb.put(x, 197, G4 if (x // 3) & 1 else G3)

    # the reel-to-reel wiretap deck sitting in the pool of light
    dx, dy, dw, dh = 96, 150, 132, 46
    fb.rect(dx, dy, dw, dh, G2)                     # chassis
    fb.rect(dx, dy, dw, 2, G4)                      # lit top edge
    fb.rect(dx, dy, 2, dh, G3)
    fb.rect(dx, dy + dh - 2, dw, 2, BLK)            # shadow lip
    fb.rect(dx + dw - 2, dy, 2, dh, BLK)
    # two reels with hubs, spokes and a lit rim; tape spanning between them
    for (rcx, spin) in ((dx + 30, 0), (dx + dw - 30, 3)):
        fb.disc(rcx, dy + 20, 15, G3)
        fb.ring(rcx, dy + 20, 12, 15, G1)          # tape pack
        fb.ring(rcx, dy + 20, 14, 15, G4)          # lit rim
        fb.disc(rcx, dy + 20, 5, G4)               # hub
        fb.disc(rcx, dy + 20, 2, G2)
        for k in range(3):                         # spokes
            a = spin + k * math.pi / 3
            fb.rect(rcx + int(9 * math.cos(a)), dy + 20 + int(9 * math.sin(a)), 1, 1, G5)
    fb.rect(dx + 30, dy + 6, dw - 60, 1, G4)       # tape across the heads
    fb.rect(dx + 30, dy + 34, dw - 60, 1, G3)
    # centre head stack + a red REC lamp, a little VU needle
    fb.rect(dx + dw // 2 - 3, dy + 14, 6, 12, G3)
    fb.rect(dx + dw // 2 - 3, dy + 14, 6, 1, G5)
    fb.disc(dx + dw // 2, dy + 40, 2, REDD)
    fb.put(dx + dw // 2, dy + 40, RED)
    fb.rect(dx + 8, dy + 38, 18, 5, BLK)           # VU meter
    fb.rect(dx + 8, dy + 38, 18, 1, G3)
    for i in range(6):
        fb.put(dx + 10 + i * 3, dy + 41, G4 if i < 4 else RED)
    fb.rect(dx + 10 + 15, dy + 39, 1, 3, G6)       # the needle

    # a hanging surveillance wire crossing the top - the motif
    for x in range(W):
        yy = 78 - ((x - 160) ** 2) // 2600
        fb.put(x, yy, G4)
        fb.put(x, yy + 1, G1)

    # title lockup in the light
    fb.text_c(96, "BLACK WIRE", WHITE, 3, shadow=BLK)
    # recolour WIRE red by overpainting
    fb.text((W - 10 * 8 * 3) // 2 + 6 * 8 * 3, 96, "WIRE", RED, 3, shadow=BLK)
    fb.text_c(124, "THE CICERO TAPES", AMBER, 1)
    fb.text_c(232, "A DAVE ABELLAN GAME", G5, 1, shadow=BLK)
    return fb.p


def main(argv):
    out = "build/splash.bwimg"
    if "--out" in argv:
        out = argv[argv.index("--out") + 1]
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    px = draw()
    palette, idx = genimage.quantise(px)
    n = genimage.write_bwimg(out, W, H, palette, idx)
    print("wrote %s (%dx%d, %d colours, %d bytes)"
          % (out, W, H, len({i for i in idx}), n))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
