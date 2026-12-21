#!/usr/bin/env python3
"""Lock in the desktop exit-confirm dialog (ui_state 5) from 1280x720 P6 PPMs.

Usage: check_exit_ppm.py <file.ppm> <shot>
Shots (calibrated against confirmed captures, tests/exit_enter_smoke.sh):
  exitdlg   exit-confirm dialog over the dimmed desktop (state 5)
  exitnone  no dialog: bare desktop or any panel (states 0-4)
  wgconfirm WireGuard panel with the OLD Esc-confirm (wg_exit_ask), state 2

The dialog text is the exact amber of ui.h's 1.0/0.85/0.55 title/hint lines
(255,217,140); no panel title uses it and the animated sky gradient never
hits it exactly (ledger ruling, Task 2: absolute warm-color thresholds are
unusable against the sky; exact triplets are).
No external deps."""
import sys

W, H = 1280, 720
TITLE = (150, 90, 500, 150)   # dialog title band, screen coords
HINT = (150, 160, 500, 200)   # dialog hint band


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


def exact_amber(p, w, box, tol=4):
    x0, y0, x1, y1 = box
    n = 0
    for y in range(y0, y1):
        i = y * w * 3
        for x in range(x0, x1):
            o = i + x * 3
            if (abs(p[o] - 255) <= tol and abs(p[o + 1] - 217) <= tol
                    and abs(p[o + 2] - 140) <= tol):
                n += 1
    return n


def lum_at(p, w, x, y):
    i = (y * w + x) * 3
    return 0.2126 * p[i] + 0.7152 * p[i + 1] + 0.0722 * p[i + 2]


def ink_density(p, w, x0, y0, x1, y1, thr=150):
    n = t = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            t += 1
            if lum_at(p, w, x, y) > thr:
                n += 1
    return n / max(1, t)


def rightmost_ink(p, w, y0, y1, x1=1100, thr=150):
    mx = 0
    for x in range(80, x1):
        for y in range(y0, y1):
            if lum_at(p, w, x, y) > thr:
                if x > mx:
                    mx = x
                break
    return mx


def check_exitdlg(w, h, p):
    assert (w, h) == (W, H), "resolution changed"
    assert exact_amber(p, w, TITLE) > 500, "dialog title ink missing"
    assert exact_amber(p, w, HINT) > 200, "dialog hint ink missing"
    assert lum_at(p, w, 2, 2) < 100, "backdrop not dimmed"


def check_exitnone(w, h, p):
    assert (w, h) == (W, H), "resolution changed"
    assert exact_amber(p, w, TITLE) < 100, "exit dialog unexpectedly present"


def check_wgconfirm(w, h, p):
    assert (w, h) == (W, H), "resolution changed"
    assert exact_amber(p, w, TITLE) < 100, "new exit dialog leaked into WG panel"
    assert ink_density(p, w, 80, 590, 800, 645) > 0.01, "WG confirm question missing"
    r = rightmost_ink(p, w, 655, 700)
    assert 300 < r < 650, "WG confirm band unexpected (x=%d)" % r


SHOTS = {
    "exitdlg": check_exitdlg,
    "exitnone": check_exitnone,
    "wgconfirm": check_wgconfirm,
}

if len(sys.argv) != 3 or sys.argv[2] not in SHOTS:
    raise SystemExit("usage: check_exit_ppm.py <ppm> <%s>" % "|".join(SHOTS))
w, h, p = read_ppm(sys.argv[1])
SHOTS[sys.argv[2]](w, h, p)
print("ok: %s" % sys.argv[2])
