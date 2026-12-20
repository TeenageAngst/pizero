#!/bin/sh
# check_pi.sh - run over SSH once the Pi is reachable: why did it die?
echo "== uptime / last boot =="
uptime
last reboot 2>/dev/null | head -5 || who -b

echo "== kernel ring buffer: panic/oops/thermal/undervolt =="
dmesg 2>/dev/null | grep -iE "panic|oops|bug|thermal|throttl|undervolt|voltage|gpu|vc4|v3d" | tail -30

echo "== throttle / voltage / temp =="
vcgencmd get_throttled 2>/dev/null
vcgencmd measure_temp 2>/dev/null
vcgencmd measure_volts 2>/dev/null

echo "== memory / swap =="
free -m
cat /proc/sys/vm/swappiness 2>/dev/null

echo "== wireguard server alive? =="
wg show 2>/dev/null | head -20
systemctl is-active wg-quick@wg0 2>/dev/null

echo "== last kernel log lines =="
dmesg 2>/dev/null | tail -15