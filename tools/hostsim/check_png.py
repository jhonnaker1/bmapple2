#!/usr/bin/env python3
#
# check_png.py - checks a BMApple2 screen capture for run_tests.sh.
#
#   check_png.py FILE.png [SHOT.ppm]
#
# Reads the PNG strictly (signature, chunk order, lengths and CRCs, the
# compressed data's size and checksum), and compares it with a screenshot of
# the same picture from the simulator, if given: all but the top 50 lines,
# where make_test_rom.py's ROM counts frames.
#

import struct
import sys
import zlib


def read_png(name):
    data = open(name, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    pos, chunks = 8, []
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        crc = struct.unpack(">I", data[pos + 8 + length:pos + 12 + length])[0]
        assert len(body) == length and zlib.crc32(kind + body) == crc, "bad %s chunk" % kind
        chunks.append((kind, body))
        pos += 12 + length
    kinds = [k for k, _ in chunks]
    assert kinds[:2] == [b"IHDR", b"pHYs"] and kinds[-1] == b"IEND", "chunks: %s" % kinds
    w, h, depth, colour, comp, filt, lace = struct.unpack(">IIBBBBB", chunks[0][1])
    assert colour in (2, 3) and (depth, comp, filt, lace) == (8, 0, 0, 0), "format"
    assert kinds[2:-1] == ([b"PLTE", b"IDAT"] if colour == 3 else [b"IDAT"]), "chunks: %s" % kinds
    size = 1 if colour == 3 else 3
    raw = zlib.decompress(chunks[-2][1])
    stride = 1 + w * size
    assert len(raw) == stride * h, "%d bytes of picture, not %d" % (len(raw), stride * h)
    rows = [raw[y * stride:(y + 1) * stride] for y in range(h)]
    assert all(r[0] == 0 for r in rows), "row filters"
    if colour == 3:
        palette = chunks[2][1]
        rows = [b"\0" + b"".join(palette[i * 3:i * 3 + 3] for i in r[1:]) for r in rows]
    return w, h, b"".join(r[1:] for r in rows)


def read_ppm(name):
    data = open(name, "rb").read()
    magic, w, h, depth = data.split(None, 4)[:4]
    assert magic == b"P6" and depth == b"255"
    w, h = int(w), int(h)
    return w, h, data[len(data) - w * h * 3:]


def main():
    w, h, pixels = read_png(sys.argv[1])
    print("%dx%d, %d colours" % (w, h, len({pixels[i:i + 3] for i in range(0, len(pixels), 3)})))
    if len(sys.argv) > 2:
        sw, sh, shot = read_ppm(sys.argv[2])
        # The simulator's screenshots have each line twice.
        line = sw * 3
        shot = b"".join(shot[y * line:(y + 1) * line] for y in range(0, sh, 2))
        assert (w, h * 2) == (sw, sh), "the screenshot is %dx%d" % (sw, sh)
        # The display has 5, 6 and 5 bits of each colour, cut off or rounded.
        worst = max(abs(a - b) for a, b in zip(pixels[50 * line:], shot[50 * line:]))
        assert worst <= 8, "a colour is %d off" % worst


try:
    main()
except (AssertionError, OSError, zlib.error, struct.error) as e:
    print("%s: %s" % (sys.argv[1], e))
    sys.exit(1)
