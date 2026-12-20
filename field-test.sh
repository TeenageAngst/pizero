#!/bin/sh
# field-test.sh - run over SSH AFTER the HDMI cable is plugged into the TV.
# Proves what scene720's KMS path actually sees, with unbuffered output,
# then restores the service. Read-only except for the service restart.
echo "=== connector now (want: connected) ==="
cat /sys/class/drm/card0-HDMI-A-1/status
echo "=== deployed binary sanity (should find 'scanout:') ==="
grep -c scanout /usr/local/bin/scene720
echo "=== stop service (free DRM master) ==="
sudo -n systemctl stop y2k-desktop.service
sleep 1
echo "=== scene720 unbuffered, 6s ==="
timeout 6 stdbuf -o0 -e0 /usr/local/bin/scene720 --scanout --select 1 2>&1 | head -40
echo "=== DRM state after run: CRTCs ==="
sudo -n cat /sys/kernel/debug/dri/0/state | sed -n '/CRTCs:/,/Planes:/p'
echo "=== DRM state after run: Connectors ==="
sudo -n cat /sys/kernel/debug/dri/0/state | sed -n '/Connectors:/,$p' | head -25
echo "=== restore service ==="
sudo -n systemctl start y2k-desktop.service
sleep 2
systemctl is-active y2k-desktop.service