#!/bin/sh
# wifi-watchdog: if wlan0 loses connectivity for THRESH consecutive checks, reboot.
# The Pi Zero W has been observed dropping off the network mid-session; this
# makes the box self-heal so the desktop comes back on its own.
IFACE=wlan0
TARGET=10.0.0.1
THRESH=3
INTERVAL=20
LOG=/var/log/wifi-watchdog.log
DSTRIKES=0

# Disable WiFi power save: beacon-miss disconnects under load are the known
# Pi Zero W signature (display alive, network gone). Idempotent.
if command -v iw >/dev/null 2>&1; then
    iw dev "$IFACE" set power off 2>>"$LOG" || true
fi

while true; do
    # fork-free D-state probe: /proc is RAM, immune to an mmc hang. A dying SD
    # card shows up as processes stuck in uninterruptible sleep + load spikes.
    DST=0
    for f in /proc/[0-9]*/stat; do
        if line=$(cat "$f" 2>/dev/null); then
            st=${line#*) }; st=${st%% *}
            [ "$st" = "D" ] && DST=$((DST + 1))
        fi
    done
    if [ "$DST" -ge 3 ]; then
        DSTRIKES=$((DSTRIKES + 1))
        echo "$(date '+%F %T') D-state procs=$DST (strike $DSTRIKES/2)" >> "$LOG"
        if [ "$DSTRIKES" -ge 2 ]; then
            { echo "=== hang diag at $(date '+%F %T') ==="; ps -eo pid,stat,comm 2>&1 | head -40; dmesg 2>&1 | tail -40; } >> /var/log/wifi-drop-diag.log 2>&1
            echo "$(date '+%F %T') D-state threshold reached, rebooting" >> "$LOG"
            /sbin/reboot
        fi
    else
        DSTRIKES=0
    fi
    if ping -I "$IFACE" -c 1 -W 3 "$TARGET" >/dev/null 2>&1; then
        FAILS=0
    else
        FAILS=$((FAILS + 1))
        echo "$(date '+%F %T') ping $TARGET via $IFACE failed ($FAILS/$THRESH)" >> "$LOG"
        if [ "$FAILS" -ge "$THRESH" ]; then
            # snapshot the failing state BEFORE rebooting - this is the evidence
            # we could never catch on previous drops
            {
                echo "=== drop diag at $(date '+%F %T') ==="
                iw dev "$IFACE" link 2>&1
                iw dev "$IFACE" info 2>&1
                vcgencmd get_throttled 2>&1
                dmesg | tail -50
            } >> /var/log/wifi-drop-diag.log 2>&1
            echo "$(date '+%F %T') threshold reached, rebooting" >> "$LOG"
            /sbin/reboot
        fi
    fi
    sleep "$INTERVAL"
done
