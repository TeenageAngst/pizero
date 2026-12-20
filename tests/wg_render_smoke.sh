#!/bin/sh
# Lock in the WireGuard app mode on the Pi (run as root or via sudo).
# Captures: desktop, panel (query pending -> resolved IP), and the
# Esc-confirm dialog (virtual KEY_ESC via uinput).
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

BIN=${BIN:-/usr/local/bin/scene720}
[ -x "$BIN" ] || { echo "no $BIN"; exit 1; }

systemctl stop y2k-desktop || true
cleanup() { systemctl start y2k-desktop || true; }
trap cleanup EXIT

shot() { # shot name open-arg frames
    sudo rm -f /tmp/scene.ppm
    sudo "$BIN" --open "$2" --frames "$3" --fps_ms 0 >/dev/null 2>&1
    sudo cp /tmp/scene.ppm "/tmp/wg_$1.ppm"
}

shot desktop 0 1
shot panel_q 2 1
shot panel 2 400

# Esc-confirm: injector creates its uinput device immediately but fires
# KEY_ESC after 8 s; the scene run must still be alive then.
gcc -O2 -o /tmp/key_inject tests/key_inject.c
sudo /tmp/key_inject 8000 &
INJ=$!
sleep 1
shot confirm 2 900
wait $INJ 2>/dev/null || true

rc=0
for s in desktop panel_q panel confirm; do
    if [ -f "/tmp/wg_$s.ppm" ]; then
        python3 tests/check_wg_ppm.py "/tmp/wg_$s.ppm" "$s" || rc=1
    else
        echo "MISSING: /tmp/wg_$s.ppm"; rc=1
    fi
done
exit $rc