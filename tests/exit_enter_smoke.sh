#!/bin/sh
# Lock in the desktop exit-confirm dialog (ui_state 5) and the quit path on
# the Pi. Builds scene.c from the repo source (not the installed binary),
# plays uinput key sequences against standalone offscreen runs, captures
# /tmp/scene.ppm per scenario, then runs tests/check_exit_ppm.py.
#
# Timing (same calibration as tests/wg_render_smoke.sh): scene init ~4 s and
# input fds open at the END of init, so the injector fires at 8 s; 900 frames
# (~13 s unthrottled) keep the run alive past the injection.
# Usage: sudo sh tests/exit_enter_smoke.sh
set -e
cd "$(dirname "$0")/.."

BIN=${BIN:-/tmp/scene720_exit_test}
gcc -O2 -ffast-math -I/usr/include/libdrm -DW=1280 -DH=720 scene.c -o "$BIN" \
    -lEGL -lGLESv2 -lgbm -lm -ldrm -lvterm -lutil
gcc -O2 -o /tmp/key_seq_inject tests/key_seq_inject.c

systemctl stop y2k-desktop || true
cleanup() { systemctl start y2k-desktop || true; }
trap cleanup EXIT

rc=0
: > /tmp/exit_rc.txt

scen() { # scen name open-arg frames spec shot
    name=$1 open=$2 frames=$3 spec=$4 shot=$5
    sudo rm -f /tmp/scene.ppm
    if [ -n "$spec" ]; then
        sudo /tmp/key_seq_inject 8000 "$spec" &
        INJ=$!
        sleep 1
    fi
    sudo "$BIN" --open "$open" --frames "$frames" --fps_ms 0 \
        >/tmp/exitlog_$name.log 2>&1
    erc=$?
    sudo cp /tmp/scene.ppm "/tmp/exit_$name.ppm" 2>/dev/null || true
    if [ -n "$spec" ]; then wait $INJ 2>/dev/null || true; fi
    if [ -n "$shot" ]; then
        python3 tests/check_exit_ppm.py "/tmp/exit_$name.ppm" "$shot" || {
            echo "CHECK FAIL: $name"; rc=1; }
    fi
    echo "$name $erc" >> /tmp/exit_rc.txt
    echo "scenario $name: exit=$erc"
}

scen esc_open    0 900 esc                          exitdlg
scen esc_cancel  0 900 esc,esc                      exitnone
scen esc_rep     0 900 escrep,escrep,escrep         exitnone
scen enter_quit  0 900 esc,enter                    exitdlg
scen enter_rep   0 900 esc,enter,enterrep,enterrep  exitdlg
scen enter_music 1 900 enter                        exitnone
scen wg_esc      2 900 esc                          wgconfirm
scen open6       6 1 ""                             exitnone

# deterministic visual pair: dialog vs --no-ui (no dialog ink) vs bare desktop
sudo rm -f /tmp/scene.ppm
sudo "$BIN" --open 5 --frames 1 --fps_ms 0 --tfix 3 >/dev/null 2>&1
sudo cp /tmp/scene.ppm /tmp/exitvis_dlg.ppm
sudo rm -f /tmp/scene.ppm
sudo "$BIN" --open 5 --frames 1 --fps_ms 0 --tfix 3 --no-ui >/dev/null 2>&1
sudo cp /tmp/scene.ppm /tmp/exitvis_noui.ppm
sudo rm -f /tmp/scene.ppm
sudo "$BIN" --open 0 --frames 1 --fps_ms 0 --tfix 3 >/dev/null 2>&1
sudo cp /tmp/scene.ppm /tmp/exitvis_desk.ppm
python3 tests/check_exit_ppm.py /tmp/exitvis_dlg.ppm exitdlg || rc=1
python3 tests/check_exit_ppm.py /tmp/exitvis_noui.ppm exitnone || rc=1
python3 tests/check_exit_ppm.py /tmp/exitvis_desk.ppm exitnone || rc=1

# the quit path: Enter in the dialog must end the process cleanly (exit 0),
# exactly once, even with autorepeat Enter after the real press
grep -q "^enter_quit 0" /tmp/exit_rc.txt || { echo "enter_quit did not exit 0"; rc=1; }
grep -q "^enter_rep 0" /tmp/exit_rc.txt || { echo "enter_rep did not exit 0"; rc=1; }
# every run rendered frames and none hit a fatal error
for lg in /tmp/exitlog_*.log; do
    grep -q "Rendered" "$lg" || { echo "no Rendered line in $lg"; rc=1; }
    if grep -qE "Segmentation|FAILED|Cannot|cannot" "$lg"; then
        echo "fatal in $lg"; rc=1
    fi
done

[ $rc -eq 0 ] && echo "exit_enter_smoke OK"
exit $rc
