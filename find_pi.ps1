$key = "$env:USERPROFILE\.ssh\pi_zero"
$found = @()
for ($i = 1; $i -le 254; $i++) {
  $ip = "10.0.0.$i"
  $c = New-Object System.Net.Sockets.TcpClient
  $iar = $c.BeginConnect($ip, 22, $null, $null)
  if ($iar.AsyncWaitHandle.WaitOne(250)) {
    Write-Output "OPEN22: $ip"
    $found += $ip
  }
  $c.Close()
}
Write-Output "--- key testing ---"
foreach ($ip in $found) {
  $r = & ssh -i $key -o StrictHostKeyChecking=accept-new -o ConnectTimeout=5 -o GSSAPIAuthentication=no -o PreferredAuthentications=publickey -o BatchMode=yes "carl@$ip" 'echo AUTHED; hostname; cat /proc/device-tree/model 2>/dev/null; ls /tmp/scene720 2>/dev/null' 2>&1
  Write-Output "${ip}: $r"
}
Write-Output "sweep done"
