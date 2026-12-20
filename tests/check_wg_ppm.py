#!/usr/bin/env python3
"""Lock in the WireGuard app-mode panel from a 1280x720 P6 capture.

Usage: check_wg_ppm.py <file.ppm> <shot>
Shots (calibrated against real captures, tests/wg_render_smoke.sh):
  desktop  bare desktop (state 0): 3D scene visible
  panel_q  full-screen panel, endpoint query not resolved yet (state 2)
  panel    full-screen panel with the endpoint resolved to a real IP
  confirm  panel with the Esc-confirm dialog (injected KEY_ESC)

Text is verified via ink density in label boxes (glyph coverage is stable
even though the panel draws textured glyphs); geometry via the flat dark
background; the cone via mint pixels; resolved vs unknown endpoint via the
rightmost inked pixel (the IP version is longer than "(unknown)").
No external deps.
"""
import sys

W, H = 1280, 720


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
    pos += 1
    pixels = data[pos:pos + w * h * 3]
    if len(pixels) != w * h * 3:
        raise SystemExit("truncated ppm")
    return w, h, pixels


def lum(pixels, w, x, y):
    i = (y * w + x) * 3
    return 0.2126 * pixels[i] + 0.7152 * pixels[i + 1] + 0.0722 * pixels[i + 2]


def ink_density(pixels, w, x0, y0, x1, y1, thr=150):
    n = t = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            t += 1
            if lum(pixels, w, x, y) > thr:
                n += 1
    return n / max(1, t)


def mint_fraction(pixels, w, x0, y0, x1, y1):
    n = t = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            i = (y * w + x) * 3
            r, g, b = pixels[i], pixels[i + 1], pixels[i + 2]
            t += 1
            if g > 120 and g > r + 30 and g > b + 10:
                n += 1
    return n / max(1, t)


def rightmost_ink(pixels, w, y0, y1, x1=1100, thr=150):
    mx = 0
    for x in range(80, x1):
        for y in range(y0, y1):
            if lum(pixels, w, x, y) > thr:
                if x > mx:
                    mx = x
                break
    return mx


def check_desktop(w, h, p):
    assert (w, h) == (W, H), "resolution changed"
    # the 3D sunset scene: bright sky top, lit orb card center
    assert lum(p, w, 200, 60) > 60, "desktop sky missing"
    assert lum(p, w, 640, 330) > 30, "WireGuard orb card not visible"


def check_panel_base(w, h, p):
    assert (w, h) == (W, H), "resolution changed"
    # full-screen app mode: flat dark navy at the corners, no 3D scene
    for x, y in [(2, 2), (w - 3, 2), (2, h - 3), (w - 3, h - 3)]:
        assert lum(p, w, x, y) < 60, "app mode shows scene at (%d,%d)" % (x, y)
    # title + status band have ink
    assert ink_density(p, w, 130, 40, 700, 100) > 0.01, "title missing"
    assert ink_density(p, w, 130, 100, 700, 160) > 0.005, "status line missing"
    # spinning EXIT cone (mint) bottom-left
    assert mint_fraction(p, w, 60, 520, 260, 650) > 0.01, "EXIT cone missing"
    # endpoint line present
    assert ink_density(p, w, 80, 150, 800, 200) > 0.01, "endpoint line missing"


def check_panel_q(w, h, p):
    check_panel_base(w, h, p)
    # first frame: "(unknown)" placeholder - short line
    r = rightmost_ink(p, w, 150, 200)
    assert r < 380, "endpoint line unexpectedly long (x=%d)" % r


def check_panel(w, h, p):
    check_panel_base(w, h, p)
    # resolved: "ENDPOINT <ip>:<port>" is much longer than "(unknown)"
    r = rightmost_ink(p, w, 150, 200)
    assert r > 400, "endpoint not resolved to an IP (x=%d)" % r
    # PUBLIC KEY line under it (dump refresh completed)
    assert ink_density(p, w, 80, 200, 900, 245) > 0.02, "public key line missing"


def check_confirm(w, h, p):
    check_panel_base(w, h, p)
    # dialog replaces the bottom help band: "ENTER EXIT   ESC STAY" is
    # shorter than "UP/DN SELECT ENTER OPEN T TOGGLE E EDIT ESC CLOSE"
    r = rightmost_ink(p, w, 655, 700)
    assert 300 < r < 650, "confirm dialog band unexpected (x=%d)" % r
    # and the "EXIT WIREGUARD?" line above it has ink
    assert ink_density(p, w, 80, 590, 800, 645) > 0.01, "confirm question missing"


SHOTS = {
    "desktop": check_desktop,
    "panel_q": check_panel_q,
    "panel": check_panel,
    "confirm": check_confirm,
}


def main():
    if len(sys.argv) != 3 or sys.argv[2] not in SHOTS:
        raise SystemExit("usage: check_wg_ppm.py <ppm> <%s>" % "|".join(SHOTS))
    w, h, p = read_ppm(sys.argv[1])
    SHOTS[sys.argv[2]](w, h, p)
    print("ok: %s" % sys.argv[2])


main()