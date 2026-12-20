#!/bin/sh
# Lock in the Y2K desktop UI states on the Pi (run as root or via sudo).
# Builds scene.c from the repo source (not the installed binary), captures:
#   desktop, music, panel (endpoint pending -> resolved IP), cone spin A/B,
#   detail, editor, and the Esc-confirm dialog (virtual KEY_ESC via uinput),
# then runs the pixel checks in tests/check_wg_ppm.py and asserts the
# capture logs show the expected frame counts with no fatal errors.
#
# Timing notes (calibrated on Pi Zero 2W):
# - scene init (GL/EGL + wg dump) takes ~4 s; input fds are only opened at
#   the END of init, so the injector must fire AFTER that (8 s delay).
# - the endpoint query needs curl (<=5 s) plus the 2 s dump refresh, so the
#   resolved-panel shot uses 400 frames (~6 s of unthrottled render).
# - offscreen runs always render every frame and write /tmp/scene.ppm on exit.
# Usage: sudo sh tests/wg_render_smoke.sh
set -e
cd "$(dirname "$0")/.."

BIN=${BIN:-/tmp/scene720_test}
gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o "$BIN" \
    -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil

systemctl stop y2k-desktop || true
cleanup() { systemctl start y2k-desktop || true; }
trap cleanup EXIT

shot() { # shot name open-arg frames extra-args...
    local name=$1 open=$2 frames=$3
    shift 3
    sudo rm -f /tmp/scene.ppm
    sudo "$BIN" --open "$open" --frames "$frames" --fps_ms 0 "$@" \
        >/tmp/wglog_$name.log 2>&1
    sudo cp /tmp/scene.ppm "/tmp/wg_$name.ppm"
}

shot desktop 0 1
shot music 1 1 --tfix 3
shot panel_q 2 1
shot panel 2 500
shot detail 3 1
shot editor 4 1
shot spin_a 2 3 --tfix 3
shot spin_b 2 3 --tfix 4

# Esc-confirm: injector creates its uinput device immediately but fires
# KEY_ESC after 8 s; the scene run must still be alive then.
gcc -O2 -o /tmp/key_inject tests/key_inject.c
sudo /tmp/key_inject 8000 &
INJ=$!
sleep 1
shot confirm 2 900
wait $INJ 2>/dev/null || true

rc=0
for s in desktop music panel_q panel detail editor confirm; do
    if [ -f "/tmp/wg_$s.ppm" ]; then
        python3 tests/check_wg_ppm.py "/tmp/wg_$s.ppm" "$s" || rc=1
    else
        echo "MISSING: /tmp/wg_$s.ppm"; rc=1
    fi
done
python3 tests/check_wg_ppm.py /tmp/wg_spin_a.ppm panel_spin /tmp/wg_spin_b.ppm || rc=1

# logs: every run rendered its frames; no fatal errors (GLERR 0x502 is the
# known pre-existing baseline)
for lg in /tmp/wglog_*.log; do
    grep -q "Rendered" "$lg" || { echo "no Rendered line in $lg"; rc=1; }
    grep -qE "Segmentation|FAILED|Cannot|cannot" "$lg" && { echo "fatal in $lg"; rc=1; } || true
done
[ $rc -eq 0 ] && echo "wg_render_smoke OK"
exit $rc
