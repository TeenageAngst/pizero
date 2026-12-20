#!/bin/sh
# persistent WiFi power-save disable (NM-managed) + boot trim; progress -> /run (tmpfs)
L=/run/fix.log
echo "start $(date '+%T')" > "$L"
W=$(nmcli -t -f NAME,TYPE connection show | awk -F: '$2=="802-11-wireless"{print $1; exit}')
echo "conn=$W" >> "$L"
[ -n "$W" ] && sudo nmcli connection modify "$W" wifi.powersave 2 && echo "nm-modified $(date '+%T')" >> "$L"
sudo systemctl disable --now cloud-config.service cloud-final.service cloud-init-local.service cloud-init-main.service cloud-init-network.service cloud-init-hotplugd.socket bluetooth.service NetworkManager-wait-online.service avahi-daemon.service avahi-daemon.socket udisks2.service >> "$L" 2>&1
echo "disable-done $(date '+%T')" >> "$L"
grep -q disable-bt /boot/firmware/config.txt || echo dtoverlay=disable-bt | sudo tee -a /boot/firmware/config.txt >> "$L"
echo "tee-done $(date '+%T')" >> "$L"
sudo /usr/sbin/iw dev wlan0 set power off >> "$L" 2>&1
sudo /usr/sbin/iw dev wlan0 get power_save >> "$L" 2>&1
echo "all-done $(date '+%T')" >> "$L"
