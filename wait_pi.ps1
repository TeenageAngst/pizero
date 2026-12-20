$key = "$env:USERPROFILE\.ssh\pi_zero"
# Phase 1: wait for .224 to come back (up to ~4 min)
for ($i = 0; $i -lt 48; $i++) {
  $p = New-Object System.Net.NetworkInformation.Ping
  try { $r = $p.Send("10.0.0.224", 500); if ($r.Status -eq 'Success') { break } } catch {}
  Start-Sleep -Seconds 5
}
$p = New-Object System.Net.NetworkInformation.Ping
$r = $p.Send("10.0.0.224", 800)
if ($r.Status -eq 'Success') {
  Write-Output "PI BACK AT .224"
  & ssh -i $key -o StrictHostKeyChecking=accept-new -o ConnectTimeout=8 -o GSSAPIAuthentication=no -o BatchMode=yes carl@10.0.0.224 'hostname; cat /proc/device-tree/model; uptime' 2>&1
  exit 0
}
Write-Output ".224 still down; sweeping subnet for key-accepting sshd..."
$found = @()
for ($n = 1; $n -le 254; $n++) {
  $c = New-Object System.Net.Sockets.TcpClient
  $iar = $c.BeginConnect("10.0.0.$n", 22, $null, $null)
  if ($iar.AsyncWaitHandle.WaitOne(200)) { $found += "10.0.0.$n" }
  $c.Close()
}
Write-Output "ssh hosts: $($found -join ', ')"
foreach ($ip in $found) {
  $out = & ssh -i $key -o StrictHostKeyChecking=accept-new -o ConnectTimeout=5 -o GSSAPIAuthentication=no -o PreferredAuthentications=publickey -o BatchMode=yes "carl@$ip" 'echo AUTHED; hostname; cat /proc/device-tree/model 2>/dev/null' 2>&1
  if ("$out" -match 'AUTHED') { Write-Output "MATCH ${ip}: $out" } else { Write-Output "no   ${ip}" }
}
Write-Output "sweep complete"
