param([int]$Seconds = 100)
$prev = @{}
$t0 = Get-Date
while (((Get-Date) - $t0).TotalSeconds -lt $Seconds) {
  $cur = @{}
  Get-PnpDevice -Class USB -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -notmatch 'ROOT_HUB|^USB\\VID_(046D|0B05|1532|0951|0781|8087)' } | ForEach-Object { $cur[$_.InstanceId] = "$($_.Present)/$($_.Status)" }
  foreach ($k in $cur.Keys) { if ($prev[$k] -ne $cur[$k]) { "{0,5:N0}s  {1}  {2}" -f ((Get-Date) - $t0).TotalSeconds, $cur[$k], $k } }
  foreach ($k in $prev.Keys) { if (-not $cur.ContainsKey($k)) { "{0,5:N0}s  GONE  {1}" -f ((Get-Date) - $t0).TotalSeconds, $k } }
  $prev = $cur
  Start-Sleep -Milliseconds 700
}
