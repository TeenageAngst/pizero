#!/bin/sh
set -e
gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o /tmp/scene720 -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil
sudo systemctl stop y2k-desktop || true
/tmp/scene720 --term --frames 400 --fps_ms 5 >/tmp/render_smoke.log 2>&1
cp /tmp/scene.ppm /tmp/term.ppm
python3 tests/check_ppm.py /tmp/term.ppm
sudo systemctl start y2k-desktop || true
echo "render_smoke OK"
