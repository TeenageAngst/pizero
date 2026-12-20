$key = "$env:USERPROFILE\.ssh\pi_zero"
$bundle = 'echo ===CONFIG; grep -vE "^#|^$" /boot/firmware/config.txt; echo ===BLAME; systemd-analyze blame 2>/dev/null | head -12; echo ===PS; ps -eo pid,pcpu,stat,comm --sort=-pcpu | head -8; echo ===WIFI; sudo /usr/sbin/iw dev wlan0 link; sudo /usr/sbin/iw dev wlan0 get power_save; echo ===DMESG; sudo dmesg | tail -60'
for ($i = 0; $i -lt 150; $i++) {
  $p = New-Object System.Net.NetworkInformation.Ping
  try { $r = $p.Send('10.0.0.224', 500); if ($r.Status -eq 'Success') { break } } catch {}
  Start-Sleep -Seconds 2
}
$p = New-Object System.Net.NetworkInformation.Ping
$r = $p.Send('10.0.0.224', 800)
if ($r.Status -ne 'Success') { 'PI NEVER CAME BACK'; exit 1 }
"PI UP $(Get-Date -Format HH:mm:ss)"
& ssh -i $key -o StrictHostKeyChecking=accept-new -o ConnectTimeout=8 carl@10.0.0.224 $bundle 2>&1 | Tee-Object -FilePath D:\PiZero\grab1.txt
Start-Sleep -Seconds 45
& ssh -i $key -o StrictHostKeyChecking=accept-new -o ConnectTimeout=8 carl@10.0.0.224 $bundle 2>&1 | Tee-Object -FilePath D:\PiZero\grab2.txt
'GRAB DONE'
