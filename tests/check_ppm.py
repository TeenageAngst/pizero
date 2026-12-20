#!/usr/bin/env python3
"""Check a 1280x720 P6 capture of the terminal frame (tests/render_smoke.sh)."""
import sys


def read_ppm(path):
    data = open(path, "rb").read()
    pos = 0
    tokens = []
    while len(tokens) < 4:
        while pos < len(data) and data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b"#":
            while pos < len(data) and data[pos:pos + 1] not in b"\r\n":
                pos += 1
            continue
        start = pos
        while pos < len(data) and not data[pos:pos + 1].isspace() and data[pos:pos + 1] != b"#":
            pos += 1
        tokens.append(data[start:pos])
    if tokens[0] != b"P6" or tokens[3] != b"255":
        raise SystemExit("not a P6 8-bit ppm")
    w, h = int(tokens[1]), int(tokens[2])
    pos += 1  # single whitespace byte after maxval
    pixels = data[pos:pos + w * h * 3]
    if len(pixels) != w * h * 3:
        raise SystemExit("truncated ppm")
    return w, h, pixels


def lum(pixels, w, x, y):
    i = (y * w + x) * 3
    return 0.2126 * pixels[i] + 0.7152 * pixels[i + 1] + 0.0722 * pixels[i + 2]


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/term.ppm"
    w, h, px = read_ppm(path)
    assert w == 1280 and h == 720, "size %dx%d != 1280x720" % (w, h)

    # Text band: prompt/ink pixels brighter than 120.
    bright = 0
    for y in range(80, 640):
        for x in range(80, 1200):
            if lum(px, w, x, y) > 120:
                bright += 1
    assert bright >= 1500, "text band bright pixels %d < 1500" % bright

    # Chrome rails: the 1.00-wide frame projects to x 96..145 and 1134..1184;
    # outside them are the black crop margins (x 0..95 and 1185..1279).
    for x0, x1 in ((96, 146), (1134, 1185)):
        n = hot = 0
        for y in range(0, 720):
            for x in range(x0, x1):
                n += 1
                if lum(px, w, x, y) > 60:
                    hot += 1
        assert hot * 2 >= n, "rail x %d..%d only %.0f%% lit" % (x0, x1 - 1, 100.0 * hot / n)

    print("ppm OK")


if __name__ == "__main__":
    main()
