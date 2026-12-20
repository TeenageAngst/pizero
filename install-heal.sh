#!/bin/sh
# Run as root on the Pi after it comes back up. Installs the self-heal setup:
#  - scene720 binary to /usr/local/bin (survives reboots; /tmp is tmpfs)
#  - wifi-watchdog (reboot if wlan0 dark for 3x20s)
#  - y2k-desktop autostart (KMS scanout comes back on its own after any reboot)
#  - kernel.panic=10 (auto-reboot 10s after a kernel panic instead of hanging)
set -e
cd /tmp
install -m 755 /tmp/scene720 /usr/local/bin/scene720
sed -i 's/\r$//' /tmp/wifi-watchdog.sh /tmp/wifi-watchdog.service /tmp/y2k-desktop.service
install -m 755 /tmp/wifi-watchdog.sh /usr/local/bin/wifi-watchdog.sh
install -m 644 /tmp/wifi-watchdog.service /etc/systemd/system/wifi-watchdog.service
install -m 644 /tmp/y2k-desktop.service /etc/systemd/system/y2k-desktop.service
printf 'kernel.panic = 10\n' > /etc/sysctl.d/99-panic.conf
sysctl -q -p /etc/sysctl.d/99-panic.conf
# persistent journal so the NEXT network drop leaves evidence (diagnosing brcmfmac)
mkdir -p /var/log/journal
systemd-tmpfiles --create --prefix /var/log/journal 2>/dev/null || true
# capture diagnostics from the failed state on next boot
echo "--- diagnostics ---" >> /var/log/pi-diag.txt
date >> /var/log/pi-diag.txt
vcgencmd get_throttled >> /var/log/pi-diag.txt 2>&1 || true
dmesg | grep -iE 'brcmf|wlan|sdio|mmc|voltage|undervolt' | tail -30 >> /var/log/pi-diag.txt 2>&1 || true
systemctl daemon-reload
systemctl enable wifi-watchdog.service y2k-desktop.service
systemctl restart wifi-watchdog.service
systemctl restart y2k-desktop.service
echo "HEAL-INSTALLED"
systemctl is-active wifi-watchdog.service
systemctl is-active y2k-desktop.service
pidof scene720
