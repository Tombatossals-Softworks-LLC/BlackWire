#!/usr/bin/env python3
# ppm2png - convert a binary PPM (P6) to PNG using only the standard library.
# Used to view renderer screenshots (build/van.ppm) produced by the host build.
#   python3 tools/ppm2png.py build/van.ppm build/van.png
import sys, zlib, struct


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    assert data[:2] == b'P6', "not a P6 PPM"
    # parse header: magic, width, height, maxval (whitespace separated)
    idx, fields = 2, []
    while len(fields) < 3:
        while idx < len(data) and data[idx] in b' \t\r\n':
            idx += 1
        if data[idx:idx + 1] == b'#':
            while idx < len(data) and data[idx] not in b'\r\n':
                idx += 1
            continue
        start = idx
        while idx < len(data) and data[idx] not in b' \t\r\n':
            idx += 1
        fields.append(int(data[start:idx]))
    idx += 1  # single whitespace after maxval
    w, h, _ = fields
    return w, h, data[idx:idx + w * h * 3]


def write_png(path, w, h, rgb):
    def chunk(tag, payload):
        c = tag + payload
        return struct.pack(">I", len(payload)) + c + struct.pack(">I", zlib.crc32(c) & 0xffffffff)
    raw = bytearray()
    for y in range(h):
        raw.append(0)                     # filter: none
        raw += rgb[y * w * 3:(y + 1) * w * 3]
    with open(path, 'wb') as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
        f.write(chunk(b"IEND", b""))


def main(argv):
    if len(argv) < 2:
        print("usage: ppm2png.py in.ppm out.png")
        return 2
    w, h, rgb = read_ppm(argv[0])
    write_png(argv[1], w, h, rgb)
    print(f"{argv[0]} -> {argv[1]} ({w}x{h})")
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
