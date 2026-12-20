#!/usr/bin/env python3
"""Lock in the Y2K desktop UI states from 1280x720 P6 PPM captures.

Usage: check_wg_ppm.py <file.ppm> <shot> [second.ppm]
Shots (calibrated against confirmed captures on the Pi, see
tests/wg_render_smoke.sh):
  desktop    bare desktop (state 0): 3D sunset scene visible
  music      MUSIC panel (state 1) over the dimmed 3D desktop
  panel_q    WireGuard app panel, endpoint query unresolved (state 2)
  panel      WireGuard app panel with the endpoint resolved to a real IP
  panel_spin panel cone band must DIFFER between two --tfix captures
             (needs second.ppm): the EXIT cone is animated
  detail     peer detail view (state 3)
  editor     raw config editor (state 4)
  confirm    panel with the Esc-confirm dialog (injected KEY_ESC)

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


def scene_variety(pixels, w, x0, y0, x1, y1):
    vals = [lum(pixels, w, x, y) for y in range(y0, y1) for x in range(x0, x1)]
    m = sum(vals) / len(vals)
    return (sum((a - m) ** 2 for a in vals) / len(vals)) ** 0.5


def changed_pixels(a, w, b, x0, y0, x1, y1, tol=12):
    n = 0
    for y in range(y0, y1, 2):
        for x in range(x0, x1, 2):
            ia = (y * w + x) * 3
            ib = (y * w + x) * 3
            if (abs(a[ia] - b[ib]) + abs(a[ia + 1] - b[ib + 1])
                    + abs(a[ia + 2] - b[ib + 2])) > tol:
                n += 1
    return n


def check_desktop(w, h, p):
    assert (w, h) == (W, H), "resolution changed"
    # the 3D sunset scene: bright sky top, lit orb card center
    assert lum(p, w, 200, 60) > 60, "desktop sky missing"
    assert lum(p, w, 640, 330) > 30, "WireGuard orb card not visible"


def check_music(w, h, p):
    assert (w, h) == (W, H), "resolution changed"
    # dimmed 3D desktop still visible around the panel (not the navy clear):
    # corner is lit and the top strip is varied (sky gradient, not flat)
    assert lum(p, w, 2, 2) > 20, "MUSIC corner too dark (navy clear?)"
    assert scene_variety(p, w, 40, 20, 300, 90) > 5, "MUSIC backdrop flat"
    # panel ink: title, track list, nav hint
    assert ink_density(p, w, 130, 80, 700, 140) > 0.01, "MUSIC title missing"
    assert ink_density(p, w, 130, 140, 700, 300) > 0.01, "track list missing"
    assert ink_density(p, w, 130, 370, 900, 410) > 0.01, "MUSIC nav hint missing"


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
    # first frame: "(unknown)"/"(querying...)" placeholder - short line
    r = rightmost_ink(p, w, 150, 200)
    assert r < 380, "endpoint line unexpectedly long (x=%d)" % r


def check_panel(w, h, p):
    check_panel_base(w, h, p)
    # resolved: "ENDPOINT <ip>:<port>" is much longer than "(unknown)"
    r = rightmost_ink(p, w, 150, 200)
    assert r > 400, "endpoint not resolved to an IP (x=%d)" % r
    # PUBLIC KEY line under it (dump refresh completed)
    assert ink_density(p, w, 80, 200, 900, 245) > 0.02, "public key line missing"


def check_panel_spin(w, h, a, b):
    # the cone band must differ between the two --tfix captures ...
    d = changed_pixels(a, w, b, 60, 500, 300, 660)
    assert d > 100, "EXIT cone did not animate (changed=%d)" % d
    # ... while the title strip stays put (panel itself is stable)
    d2 = changed_pixels(a, w, b, 80, 30, 1200, 120)
    assert d2 == 0, "panel title strip changed between spins (d=%d)" % d2


def check_detail(w, h, p):
    check_panel_base_nocone(w, h, p)
    # peer detail: label, field rows, back hint
    assert ink_density(p, w, 80, 40, 400, 100) > 0.01, "detail title missing"
    assert ink_density(p, w, 80, 110, 900, 440) > 0.01, "detail rows missing"
    assert ink_density(p, w, 80, 655, 1100, 700) > 0.01, "detail back hint missing"


def check_panel_base_nocone(w, h, p):
    assert (w, h) == (W, H), "resolution changed"
    for x, y in [(2, 2), (w - 3, 2), (2, h - 3), (w - 3, h - 3)]:
        assert lum(p, w, x, y) < 60, "app mode shows scene at (%d,%d)" % (x, y)


def check_editor(w, h, p):
    check_panel_base_nocone(w, h, p)
    # editor: title, config body, hint band
    assert ink_density(p, w, 80, 40, 700, 90) > 0.02, "editor title missing"
    assert ink_density(p, w, 80, 110, 900, 520) > 0.01, "editor body missing"
    assert ink_density(p, w, 80, 660, 900, 700) > 0.01, "editor hint missing"


def check_confirm(w, h, p):
    check_panel_base(w, h, p)
    # dialog replaces the bottom help band: "ENTER EXIT   ESC STAY" is
    # shorter than "UP/DN SELECT ENTER OPEN T TOGGLE E EDIT ESC CLOSE"
    r = rightmost_ink(p, w, 655, 700)
    assert 300 < r < 650, "confirm dialog band unexpected (x=%d)" % r
    # and the "EXIT WIREGUARD?" line above it has ink
    assert ink_density(p, w, 80, 590, 800, 645) > 0.01, "confirm question missing"


def main():
    if len(sys.argv) == 4:
        w, h, p = read_ppm(sys.argv[1])
        w2, h2, p2 = read_ppm(sys.argv[3])
        if (w, h) != (w2, h2):
            raise SystemExit("capture sizes differ")
        fn = {"panel_spin": check_panel_spin}.get(sys.argv[2])
        if not fn:
            raise SystemExit("shot %r takes a second.ppm" % sys.argv[2])
        fn(w, h, p, p2)
        print("ok: %s" % sys.argv[2])
        return
    if len(sys.argv) != 3 or sys.argv[2] not in SHOTS:
        raise SystemExit("usage: check_wg_ppm.py <ppm> <%s> [second.ppm]"
                         % "|".join(SHOTS))
    w, h, p = read_ppm(sys.argv[1])
    SHOTS[sys.argv[2]](w, h, p)
    print("ok: %s" % sys.argv[2])


SHOTS = {
    "desktop": check_desktop,
    "music": check_music,
    "panel_q": check_panel_q,
    "panel": check_panel,
    "detail": check_detail,
    "editor": check_editor,
    "confirm": check_confirm,
}

main()
