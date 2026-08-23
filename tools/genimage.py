#!/usr/bin/env python3
# =============================================================================
# genimage - bake a hand-drawn picture into BLACK WIRE's native screen format.
#
# This is the "hero art" pipeline: draw a 320x256 image in any pixel editor,
# export PNG (indexed or truecolor) or PPM, and this bakes it into a .bwimg
# blob the game displays natively - a 5-bitplane (<=32 colour) planar bitmap
# plus its 12-bit Amiga palette.  That is exactly the Speedball-2 route: real
# hand-painted art, shown on the real chipset, no procedural generator in the
# way.
#
#   python3 tools/genimage.py title.png --out build/title.bwimg
#   python3 tools/genimage.py --selftest         # round-trip the format
#   python3 tools/genimage.py in.bwimg --decode out.ppm   # inspect a blob
#
# .bwimg layout (big-endian, matches docs/FILE_FORMATS.md):
#     'BWIM'                     4  magic
#     width  u16                    pixels (<= 320)
#     height u16                    pixels (<= 256)
#     planes u8                     bitplane count (5 => up to 32 colours)
#     ncol   u8                     palette entries actually used
#     pad    u16                    0
#     palette[32] u16               $0RGB each (12-bit Amiga colour)
#     planes: for each row, for each plane, ceil(width/16)*2 bytes, MSB first
# =============================================================================
import sys, struct, zlib

SCREEN_W, SCREEN_H, PLANES = 320, 256, 5
MAXCOL = 1 << PLANES            # 32


# --- input decoders ---------------------------------------------------------

def _paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def read_png(path):
    """Return (w, h, pixels) with pixels a flat list of (r,g,b) tuples."""
    data = open(path, 'rb').read()
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError("not a PNG")
    pos = 8
    w = h = bitdepth = colortype = None
    idat = bytearray()
    palette = None
    while pos < len(data):
        (length,) = struct.unpack('>I', data[pos:pos + 4])
        ctype = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if ctype == b'IHDR':
            w, h, bitdepth, colortype = struct.unpack('>IIBB', body[:10])
        elif ctype == b'PLTE':
            palette = [(body[i], body[i + 1], body[i + 2])
                       for i in range(0, len(body), 3)]
        elif ctype == b'IDAT':
            idat += body
        elif ctype == b'IEND':
            break
    if bitdepth != 8:
        raise ValueError("only 8-bit PNGs supported (got depth %d)" % bitdepth)
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[colortype]
    raw = zlib.decompress(bytes(idat))
    stride = w * channels
    prev = bytearray(stride)
    out = []
    p = 0
    for _ in range(h):
        f = raw[p]; p += 1
        line = bytearray(raw[p:p + stride]); p += stride
        for i in range(stride):
            a = line[i - channels] if i >= channels else 0
            b = prev[i]
            c = prev[i - channels] if i >= channels else 0
            if f == 1:   line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4: line[i] = (line[i] + _paeth(a, b, c)) & 255
        prev = line
        for x in range(w):
            o = x * channels
            if colortype == 3:      out.append(palette[line[o]])
            elif colortype == 0:    out.append((line[o],) * 3)
            elif colortype == 4:    out.append((line[o],) * 3)
            else:                   out.append((line[o], line[o + 1], line[o + 2]))
    return w, h, out


def read_ppm(path):
    d = open(path, 'rb').read()
    assert d[:2] == b'P6', "only binary PPM (P6)"
    idx = 2
    vals = []
    while len(vals) < 3:
        while idx < len(d) and d[idx] in b' \t\r\n':
            idx += 1
        if d[idx:idx + 1] == b'#':
            while d[idx] not in b'\r\n':
                idx += 1
            continue
        s = idx
        while d[idx] not in b' \t\r\n':
            idx += 1
        vals.append(int(d[s:idx]))
    w, h, _ = vals
    idx += 1
    px = [(d[idx + i * 3], d[idx + i * 3 + 1], d[idx + i * 3 + 2])
          for i in range(w * h)]
    return w, h, px


# --- quantisation -----------------------------------------------------------

def to_amiga(rgb):
    """24-bit RGB -> 12-bit $0RGB (round each nibble)."""
    r, g, b = rgb
    return (((r + 8) // 17) << 8) | (((g + 8) // 17) << 4) | ((b + 8) // 17)


def quantise(pixels):
    """Reduce to <= 32 Amiga colours.  Exact if the art already uses few
    colours (the pixel-art case); otherwise a simple most-frequent pick with
    nearest-match mapping."""
    counts = {}
    for p in pixels:
        c = to_amiga(p)
        counts[c] = counts.get(c, 0) + 1
    palette = sorted(counts, key=lambda c: -counts[c])
    if len(palette) <= MAXCOL:
        palette = palette + [0] * (MAXCOL - len(palette))
        index = {c: i for i, c in enumerate(palette[:len(counts)])}
        idx = [index[to_amiga(p)] for p in pixels]
        return palette, idx
    # too many: keep the 32 most common, map the rest to the nearest kept one
    keep = palette[:MAXCOL]

    def nearest(c):
        cr, cg, cb = (c >> 8) & 15, (c >> 4) & 15, c & 15
        best, bd = 0, 1 << 30
        for i, k in enumerate(keep):
            kr, kg, kb = (k >> 8) & 15, (k >> 4) & 15, k & 15
            d = (cr - kr) ** 2 + (cg - kg) ** 2 + (cb - kb) ** 2
            if d < bd:
                bd, best = d, i
        return best

    cache = {}
    idx = []
    for p in pixels:
        c = to_amiga(p)
        if c not in cache:
            cache[c] = nearest(c)
        idx.append(cache[c])
    return keep, idx


# --- planar encode / decode -------------------------------------------------
# PLANE-MAJOR: plane 0's whole bitmap, then plane 1's, ...  This matches the
# engine's static-screen buffer (s_static_chip: plane p at p*BPL_SIZE), so a
# full-screen .bwimg loads with a single copy - no de-interleave on the 68000.

def encode(w, h, idx):
    words = (w + 15) // 16
    out = bytearray()
    for pl in range(PLANES):
        for y in range(h):
            row = idx[y * w:(y + 1) * w]
            for wd in range(words):
                v = 0
                for bit in range(16):
                    x = wd * 16 + bit
                    if x < w and ((row[x] >> pl) & 1):
                        v |= 0x8000 >> bit
                out += struct.pack('>H', v)
    return out


def decode(blob):
    (magic, w, h, planes, ncol, _pad) = struct.unpack('>4sHHBBH', blob[:12])
    assert magic == b'BWIM', "bad magic"
    pal = list(struct.unpack('>32H', blob[12:12 + 64]))
    body = blob[76:]
    words = (w + 15) // 16
    planebytes = words * 2 * h
    px = []
    for y in range(h):
        for x in range(w):
            wd, bit = x >> 4, x & 15
            ci = 0
            for pl in range(planes):
                off = pl * planebytes + (y * words + wd) * 2
                (word,) = struct.unpack('>H', body[off:off + 2])
                if word & (0x8000 >> bit):
                    ci |= 1 << pl
            v = pal[ci]
            r = ((v >> 8) & 15) * 17
            g = ((v >> 4) & 15) * 17
            b = (v & 15) * 17
            px.append((r, g, b))
    return w, h, px, ncol


def write_bwimg(path, w, h, palette, idx):
    used = sum(1 for c in palette if c) or len(palette)
    hdr = struct.pack('>4sHHBBH', b'BWIM', w, h, PLANES, min(used, MAXCOL), 0)
    palbytes = struct.pack('>32H', *(palette[:MAXCOL] + [0] * (MAXCOL - len(palette)))[:MAXCOL])
    body = encode(w, h, idx)
    with open(path, 'wb') as f:
        f.write(hdr); f.write(palbytes); f.write(body)
    return len(hdr) + len(palbytes) + len(body)


def write_ppm(path, w, h, px):
    with open(path, 'wb') as f:
        f.write(b'P6\n%d %d\n255\n' % (w, h))
        f.write(bytes(b for p in px for b in p))


# --- driver -----------------------------------------------------------------

def convert(inp, out):
    if inp.lower().endswith('.ppm'):
        w, h, px = read_ppm(inp)
    else:
        w, h, px = read_png(inp)
    if w > SCREEN_W or h > SCREEN_H:
        raise ValueError("image %dx%d exceeds %dx%d" % (w, h, SCREEN_W, SCREEN_H))
    palette, idx = quantise(px)
    n = write_bwimg(out, w, h, palette, idx)
    used = len({i for i in idx})
    print("wrote %s (%dx%d, %d colours, %d bytes)" % (out, w, h, used, n))


def selftest():
    # A synthetic 64x48 image built from a fixed 8-colour ramp, so the format
    # must round-trip EXACTLY (no quantisation loss) - that is what this checks.
    ramp = [(0, 0, 0), (34, 0, 0), (0, 34, 68), (255, 0, 0),
            (255, 221, 136), (136, 187, 102), (255, 255, 255), (68, 68, 68)]
    w, h = 64, 48
    px = []
    for y in range(h):
        for x in range(w):
            px.append(ramp[((x >> 3) + (y >> 3)) % len(ramp)])
    palette, idx = quantise(px)
    blob = bytearray()
    n = write_bwimg('/tmp/_bwimg_test.bwimg', w, h, palette, idx)
    blob = open('/tmp/_bwimg_test.bwimg', 'rb').read()
    dw, dh, dpx, _ = decode(blob)
    # round-trip: decoding must reproduce the quantised colours exactly.
    want = [tuple(((to_amiga(p) >> s) & 15) * 17 for s in (8, 4, 0)) for p in px]
    ok = (dw == w and dh == h and dpx == want)
    print("selftest:", "OK" if ok else "FAIL", "(%d bytes, %d colours)" %
          (n, len({i for i in idx})))
    return 0 if ok else 1


def main(argv):
    if '--selftest' in argv:
        return selftest()
    if '--decode' in argv:
        i = argv.index('--decode')
        blob = open(argv[0], 'rb').read()
        w, h, px, _ = decode(blob)
        write_ppm(argv[i + 1], w, h, px)
        print("decoded %s -> %s (%dx%d)" % (argv[0], argv[i + 1], w, h))
        return 0
    if not argv:
        print(__doc__ if __doc__ else "usage: genimage IN.png --out OUT.bwimg")
        return 1
    inp = argv[0]
    out = "build/image.bwimg"
    if '--out' in argv:
        out = argv[argv.index('--out') + 1]
    convert(inp, out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
