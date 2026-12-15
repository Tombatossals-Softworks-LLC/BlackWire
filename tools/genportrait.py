#!/usr/bin/env python3
"""
genportrait.py - synthesize the portrait bank for BLACK WIRE.

Bitmap-Brothers-school faces at 32x32 in the 16-colour in-game palette:
a hard key light from the LEFT models every head with a FOUR-tone skin ramp
(core shadow / shadow / warm base / cold rim highlight) softened by ordered
dithering, so the flesh reads as twice the tones the palette holds.  Each
face is then dressed like its map sprite - the boss under a fedora whose
brim drops a real shadow across the brow, the derby man behind wire
spectacles, the muscle under a newsboy cap with jowls - and the rookie's
five expressions are built from parametric brows/eyes/mouth so CALM through
PANIC read across the van.  Suspects sit against a police line-up wall.

Portraits (32x32 chunky, 1 byte/pixel, colour 0 = transparent):

    0 CALM      1 FOCUSED   2 TENSE   3 SCARED   4 PANIC      (the rookie)
    5..10       suspect mugshots (the CAM 2 targets, cycled by actor)

On-disk 'PORT' bank: u8 count, u8 pad, then count*1024 bytes (32 rows x 32
cols).  Colours index the 16-colour in-game palette (renderer.c).
"""
import argparse, math, struct

W = H = 32

# in-game palette roles
BLACK, DK1, DK2, TEAL, MID, LGT = 0, 1, 2, 3, 4, 5
GRN_D, GRN, GRN_L = 6, 7, 8
SKIN_SH, SKIN = 9, 10
RED_D, RED, BROWN, SKIN_HI, PALE = 11, 12, 13, 14, 15

# Skin ramp, lit -> dark.  The top step used to be PALE (0xabc) - a COLD
# blue-white sitting directly above warm tan (0xa72): hue reversed, blue +10.
# Ordered dithering cannot blend across a gap like that, so every cheek came
# out as speckled static rather than modelled form.  Slot 14 now carries a
# warm highlight (0xd95) and the ramp runs warm all the way down, so the
# dither actually reads as a lit face.  PALE stays for eyes and collar.
RAMP = [SKIN_HI, SKIN, SKIN_SH, BROWN]
DARKEN = {PALE: SKIN_HI, SKIN_HI: SKIN, SKIN: SKIN_SH,
          SKIN_SH: BROWN, BROWN: BROWN}

CX, CY = 16, 15                  # head centre


def blank():
    return bytearray(W * H)


def px(g, x, y, c):
    if 0 <= x < W and 0 <= y < H:
        g[y * W + x] = c


def get(g, x, y):
    return g[y * W + x] if (0 <= x < W and 0 <= y < H) else 0


def hline(g, x0, x1, y, c):
    for x in range(x0, x1 + 1):
        px(g, x, y, c)


def rect(g, x, y, w, h, c):
    for yy in range(y, y + h):
        hline(g, x, x + w - 1, yy, c)


def dith(x, y):
    return ((x * 3 + y * 5) & 1) == 0


# --- backdrop ---------------------------------------------------------------
def bg(g, lineup):
    rect(g, 2, 1, 28, 31, DK1)                    # near-black vignette
    for (x, y) in ((2, 1), (29, 1), (2, 31), (29, 31)):
        px(g, x, y, 0)                            # soft corners
    if lineup:                                    # mugshot height lines
        for y in (5, 11, 17, 23, 29):
            for x in range(3, 29):
                if (x & 3) != 3:
                    px(g, x, y, DK2)


# --- the head ---------------------------------------------------------------
def face_width(t, rx, jaw):
    """Half-width of the head at normalized height t (-1 top .. +1 chin)."""
    w = rx * math.sqrt(max(0.0, 1.0 - t * t))
    if t > 0.35:                                  # taper toward the jaw
        w *= 1.0 - (t - 0.35) * (1.0 - jaw) / 0.65
    return w


def face(g, heavy=False, pale=False):
    rx = 9.0 if heavy else 8.0
    ry = 10.5
    jaw = 1.0 if heavy else 0.72
    for y in range(CY - int(ry), CY + int(ry) + 2):
        t = (y - CY) / ry
        if t > 1.0:
            break
        w = face_width(t, rx, jaw)
        if w < 1.0:
            continue
        x0, x1 = int(CX - w), int(CX + w)
        for x in range(x0, x1 + 1):
            u = (x - x0) / max(x1 - x0, 1)        # 0 lit .. 1 shadow side
            v = u * 0.55 + 0.34                    # base sits solidly in SKIN
            if t < -0.60:
                v -= 0.10                          # forehead sheen (dith zone)
            if t > 0.55:
                v += 0.14                          # under-jaw falls off
            if u > 0.86:
                v += 0.28                          # core shadow at the rim
            if u < 0.06:
                v = 0.05                           # crisp cold rim light
            s = max(0.0, min(0.999, v)) * (len(RAMP) - 1)
            i = int(s)
            if dith(x, y) and (s - i) > 0.5 and i < len(RAMP) - 1:
                i += 1
            c = RAMP[i]
            if pale and c == SKIN and ((x + y) % 3) == 0:
                c = PALE                           # blood drained from the face
            px(g, x, y, c)
    # cheekbone catch-light on the lit side
    for (x, y) in ((11, 17), (12, 17), (11, 18)):
        if dith(x, y):
            px(g, x, y, PALE)
    if heavy:                                      # jowls swallow the jawline
        hline(g, 10, 21, 25, SKIN)
        hline(g, 11, 20, 26, SKIN_SH)
        px(g, 10, 26, SKIN_SH); px(g, 21, 26, BROWN)


def ears(g, heavy=False):
    off = 1 if heavy else 0
    for y in range(13, 17):
        px(g, 7 - off, y, SKIN_SH); px(g, 8 - off, y, SKIN)
        px(g, 23 + off, y, SKIN_SH); px(g, 24 + off, y, BROWN)
    px(g, 8 - off, 15, BROWN)                     # inner whorl
    px(g, 23 + off, 15, BROWN)


def neck(g, heavy=False):
    x0, x1 = (12, 19) if heavy else (13, 18)
    for y in range(24, 29):
        for x in range(x0, x1 + 1):
            c = SKIN
            if x == x0 and dith(x, y):  c = PALE
            elif x >= x1 - 1:           c = SKIN_SH
            if y <= 25:                 c = DARKEN[c]   # shadow under the jaw
            px(g, x, y, c)


# --- features ----------------------------------------------------------------
def eyes(g, kind):
    for ex in (11, 18):
        if kind == "wide":
            rect(g, ex, 13, 3, 3, PALE)
            px(g, ex + 1, 14, DK1)
        elif kind == "narrow":
            hline(g, ex, ex + 2, 14, PALE)
            px(g, ex + 1, 14, DK1)
            hline(g, ex, ex + 2, 13, SKIN_SH)      # heavy lid
        else:
            rect(g, ex, 13, 3, 2, PALE)
            px(g, ex + 1, 14, DK1)


def brows(g, kind, c):
    L, R = (10, 13), (18, 21)
    if kind == "flat":
        hline(g, L[0], L[1], 11, c); hline(g, R[0], R[1], 11, c)
    elif kind == "low":
        hline(g, L[0], L[1], 12, c); hline(g, R[0], R[1], 12, c)
        px(g, L[1], 13, c); px(g, R[0], 13, c)     # knotted over the nose
    elif kind == "frown":
        px(g, L[0], 11, c); px(g, L[0] + 1, 11, c)
        px(g, L[1] - 1, 12, c); px(g, L[1], 12, c)
        px(g, R[1], 11, c); px(g, R[1] - 1, 11, c)
        px(g, R[0] + 1, 12, c); px(g, R[0], 12, c)
    else:                                          # 'up': inner ends lifted
        px(g, L[0], 12, c); px(g, L[0] + 1, 12, c)
        px(g, L[1] - 1, 11, c); px(g, L[1], 11, c)
        px(g, R[1], 12, c); px(g, R[1] - 1, 12, c)
        px(g, R[0] + 1, 11, c); px(g, R[0], 11, c)


def nose(g):
    for y in range(15, 19):
        if dith(15, y):
            px(g, 15, y, PALE)                     # lit bridge
        px(g, 17, y, SKIN_SH)                      # shaded flank
    px(g, 13, 19, BROWN); px(g, 17, 19, BROWN)     # nostrils
    px(g, 18, 19, SKIN_SH); px(g, 18, 20, SKIN_SH) # cast shadow
    for x in range(14, 18):
        if dith(x, 20):
            px(g, x, 20, SKIN_SH)


def mouth(g, kind):
    if kind == "calm":
        hline(g, 13, 18, 22, BROWN)
        for x in (14, 16):
            px(g, x, 23, PALE)                     # lower-lip catch
    elif kind == "tight":
        hline(g, 14, 17, 22, BROWN)
    elif kind == "grim":
        hline(g, 13, 18, 22, BROWN)
        px(g, 13, 21, BROWN); px(g, 18, 21, BROWN) # corners pulled down... up
        px(g, 12, 21, BROWN)
    elif kind == "down":
        hline(g, 14, 17, 22, BROWN)
        px(g, 13, 23, BROWN); px(g, 18, 23, BROWN) # a hard frown
    elif kind == "smirk":
        hline(g, 13, 17, 22, BROWN)
        px(g, 18, 21, BROWN)                       # one corner up
    elif kind == "ajar":
        rect(g, 14, 21, 4, 2, DK1)
        px(g, 15, 21, PALE); px(g, 16, 21, PALE)   # teeth
    elif kind == "open":
        rect(g, 13, 21, 6, 3, DK1)
        hline(g, 14, 17, 21, PALE)                 # teeth
        px(g, 15, 23, RED_D); px(g, 16, 23, RED_D) # tongue
    if kind not in ("open", "ajar"):
        for x in (14, 16):
            if dith(x, 25):
                px(g, x, 25, SKIN_SH)              # chin crease


# --- hair and hats ------------------------------------------------------------
def brim_shadow(g, y0, y1):
    """The hat brim drops the brow into shadow - the noir tell."""
    for y in range(y0, y1 + 1):
        for x in range(6, 26):
            c = get(g, x, y)
            if c in DARKEN:
                px(g, x, y, DARKEN[c])


def hat_fedora(g, c_base, c_band):
    rect(g, 11, 2, 10, 2, c_base)                  # crown, rounded
    rect(g, 10, 4, 12, 3, c_base)
    for y in range(2, 7):
        px(g, 10 if y >= 4 else 11, y, LGT if dith(0, y) else c_base)
    hline(g, 10, 21, 6, c_band)                    # the band
    hline(g, 10, 21, 7, c_band)
    hline(g, 5, 26, 8, c_base)                     # wide brim
    hline(g, 6, 25, 9, DK1)                        # underbrim dark
    brim_shadow(g, 10, 12)


def hat_derby(g, c_base):
    rect(g, 13, 3, 6, 1, c_base)                   # round crown
    rect(g, 12, 4, 8, 2, c_base)
    rect(g, 11, 6, 10, 1, c_base)
    hline(g, 11, 20, 7, DK1)                       # band
    hline(g, 8, 23, 8, c_base)                     # curled brim
    px(g, 8, 7, c_base); px(g, 23, 7, c_base)
    hline(g, 10, 21, 9, DK1)
    brim_shadow(g, 10, 11)


def hat_cap(g, c_base):
    rect(g, 10, 4, 12, 2, c_base)                  # soft crown
    rect(g, 9, 6, 14, 2, c_base)
    px(g, 9, 4, c_base); px(g, 22, 5, DK1)
    hline(g, 9, 23, 8, DK1)                        # visor
    hline(g, 11, 22, 9, DK1)
    brim_shadow(g, 10, 11)


def hair_rookie(g, c):
    for y in range(5, 9):
        t = (y - CY) / 10.5
        w = face_width(t, 8.0, 0.72)
        hline(g, int(CX - w), int(CX + w), y, c)
    hline(g, 13, 22, 9, c)                         # fringe, side-parted
    for y in range(10, 13):
        px(g, 8, y, c); px(g, 23, y, c)            # sideburns
    px(g, 11, 5, SKIN_SH); px(g, 12, 5, SKIN_SH)   # lit strands


def hair_slick(g, c):
    for y in range(5, 9):
        t = (y - CY) / 10.5
        w = face_width(t, 8.0, 0.72)
        hline(g, int(CX - w), int(CX + w), y, c)
    px(g, 15, 9, c); px(g, 16, 9, c)               # widow's peak
    for y in range(9, 13):
        px(g, 8, y, c); px(g, 23, y, c)
    for x in (10, 13, 17, 20):
        px(g, x, 6, SKIN_HI)                         # pomade sheen


def head_bald(g):
    for x in range(13, 19):
        if dith(x, 6):
            px(g, x, 6, PALE)                      # scalp catch-light
    px(g, 12, 7, PALE)


# --- dressing ------------------------------------------------------------------
def coat(g, L, B, b, tie=None, shirt=PALE):
    for y in range(27, 32):
        half = 6 + (y - 27) * 2
        x0, x1 = CX - half, CX - 1 + half
        opening = max(0, 3 - (y - 27))             # the collar V
        for x in range(max(x0, 2), min(x1, 29) + 1):
            d = abs(2 * x + 1 - (x0 + x1 + 1))     # twice dist from centre
            if d <= opening * 2:
                px(g, x, y, shirt)
            else:
                c = B
                if x <= x0 + 1:            c = L
                elif x >= x1 - 1:          c = b
                elif d <= opening * 2 + 2: c = b    # lapel crease
                px(g, x, y, c)
    if tie is not None:
        for y in range(29, 32):
            px(g, 15, y, tie); px(g, 16, y, tie)
        px(g, 15, 28, tie); px(g, 16, 28, tie)


# --- extras ---------------------------------------------------------------------
def moustache(g, c):
    rect(g, 12, 20, 8, 2, c)
    px(g, 11, 21, c); px(g, 20, 21, c)
    px(g, 11, 22, c); px(g, 20, 22, c)             # drooped ends
    for x in (13, 16, 18):
        px(g, x, 20, SKIN_SH)                      # combed texture


def glasses(g):
    for ex in (10, 17):
        for (dx, dy) in ((1, 0), (2, 0), (3, 0), (0, 1), (4, 1),
                         (0, 2), (4, 2), (1, 3), (2, 3), (3, 3)):
            px(g, ex + dx, 12 + dy, LGT)           # round wire frames
    px(g, 15, 13, LGT); px(g, 16, 13, LGT)         # bridge
    px(g, 9, 13, LGT); px(g, 22, 13, LGT)          # temples to the ears


def scar(g):
    px(g, 20, 15, PALE); px(g, 20, 16, RED)
    px(g, 21, 17, PALE); px(g, 20, 18, RED)
    px(g, 20, 19, PALE)


def cigarette(g):
    px(g, 19, 22, PALE); px(g, 20, 22, PALE); px(g, 21, 22, PALE)
    px(g, 22, 22, RED)                             # the ember
    px(g, 22, 20, LGT); px(g, 23, 18, LGT)         # smoke, rising
    px(g, 22, 16, LGT)


def sweat(g, n):
    if n >= 1:
        px(g, 24, 11, PALE); px(g, 24, 12, PALE); px(g, 24, 13, LGT)
    if n >= 2:
        px(g, 7, 12, PALE); px(g, 7, 13, LGT)
        px(g, 21, 8, PALE)


# --- the roster -------------------------------------------------------------------
def compose(spec):
    g = blank()
    bg(g, spec.get("lineup", False))
    neck(g, spec.get("heavy", False))
    coat(g, *spec["coat"], tie=spec.get("tie"), shirt=spec.get("shirt", PALE))
    face(g, heavy=spec.get("heavy", False), pale=spec.get("pale", False))
    ears(g, spec.get("heavy", False))
    eyes(g, spec.get("eyes", "norm"))
    brows(g, spec.get("brows", "flat"), spec.get("browc", BROWN))
    nose(g)
    if not spec.get("nomouth"):
        mouth(g, spec.get("mouth", "calm"))
    hat = spec.get("hat")
    if hat == "fedora":   hat_fedora(g, spec.get("hatc", BROWN), spec.get("band", DK1))
    elif hat == "derby":  hat_derby(g, spec.get("hatc", BROWN))
    elif hat == "cap":    hat_cap(g, spec.get("hatc", TEAL))
    elif hat == "slick":  hair_slick(g, spec.get("hatc", DK1))
    elif hat == "rookie": hair_rookie(g, spec.get("hatc", BROWN))
    elif hat == "bald":   head_bald(g)
    for ex in spec.get("extras", ()):
        {"moustache": lambda: moustache(g, BROWN),
         "glasses":   lambda: glasses(g),
         "scar":      lambda: scar(g),
         "cig":       lambda: cigarette(g),
         "sweat1":    lambda: sweat(g, 1),
         "sweat2":    lambda: sweat(g, 2)}[ex]()
    return g


ROOKIE_COAT = (GRN_L, GRN, GRN_D)
SPECS = [
    # the rookie's five states (vitals panel)
    dict(hat="rookie", coat=ROOKIE_COAT, tie=BROWN,
         brows="flat", eyes="norm", mouth="calm"),                     # 0 CALM
    dict(hat="rookie", coat=ROOKIE_COAT, tie=BROWN,
         brows="low", eyes="narrow", mouth="tight"),                   # 1 FOCUSED
    dict(hat="rookie", coat=ROOKIE_COAT, tie=BROWN,
         brows="frown", eyes="norm", mouth="tight"),                   # 2 TENSE
    dict(hat="rookie", coat=ROOKIE_COAT, tie=BROWN,
         brows="up", eyes="wide", mouth="ajar", extras=("sweat1",)),   # 3 SCARED
    dict(hat="rookie", coat=ROOKIE_COAT, tie=BROWN, pale=True,
         brows="up", eyes="wide", mouth="open", extras=("sweat2",)),   # 4 PANIC
    # the mob (CAM 2 targets, against the line-up wall)
    dict(lineup=True, hat="fedora", hatc=BROWN, band=RED_D,
         coat=(SKIN, SKIN_SH, BROWN), tie=DK1, brows="low",
         eyes="narrow", mouth="tight", extras=("cig",)),               # 5 the boss
    dict(lineup=True, hat="bald", coat=(SKIN_SH, BROWN, DK1), tie=DK1,
         brows="frown", nomouth=True, extras=("moustache",)),          # 6 bald 'tache
    dict(lineup=True, heavy=True, hat="cap", hatc=TEAL,
         coat=(SKIN_HI, TEAL, DK2), brows="flat", mouth="grim"),         # 7 the muscle
    dict(lineup=True, hat="slick", hatc=DK1,
         coat=(PALE, SKIN_HI, TEAL), tie=RED_D, brows="low",
         eyes="narrow", mouth="smirk", extras=("scar",)),              # 8 slick scar
    dict(lineup=True, hat="derby", hatc=BROWN,
         coat=(SKIN_SH, BROWN, DK1), tie=DK1, brows="flat",
         mouth="calm", extras=("glasses",)),                           # 9 derby specs
    dict(lineup=True, heavy=True, hat="bald",
         coat=(LGT, MID, TEAL), brows="frown", mouth="down"),          # 10 bald heavy
]


def main():
    ap = argparse.ArgumentParser(description="generate the portrait bank")
    ap.add_argument("--out", required=True)
    args = ap.parse_args()
    faces = [compose(s) for s in SPECS]
    out = bytearray(struct.pack(">BB", len(faces), 0))
    for g in faces:
        out += g
    with open(args.out, "wb") as f:
        f.write(out)
    print("wrote %s (%d portraits, %d bytes)" % (args.out, len(faces), len(out)))


if __name__ == "__main__":
    main()
