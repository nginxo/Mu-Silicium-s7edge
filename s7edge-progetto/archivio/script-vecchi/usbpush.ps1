param([string]$Image = "boot-t17.img", [int]$SizeKB = 1024)
$ErrorActionPreference = "Stop"
$adb = "C:\adb\adb.exe"; $dev = "S7EDGEUEFI0001"
$tmp = "C:\Users\Giorgio Gandolfo\AppData\Local\Temp\claude\s\399433575254\scratchpad"
$src = "$tmp\push.bin"; $dst = "$tmp\pull.bin"
$rnd = New-Object byte[] ($SizeKB * 1024); (New-Object Random 42).NextBytes($rnd); [IO.File]::WriteAllBytes($src, $rnd)
if ($Image -ne "-") {
  $img = "C:\Users\Giorgio Gandolfo\Downloads\s7 edge Windows Phone\out\$Image"
  $want = (Get-FileHash $img -Algorithm SHA256).Hash.ToLower()
  if (-not ((& $adb devices) -match "recovery")) { throw "telefono non in recovery" }
  & $adb push $img /tmp/t.img | Out-Null
  & $adb shell "dd if=/tmp/t.img of=/dev/block/platform/155a0000.ufs/by-name/BOOT && sync" | Out-Null
  $got = ((& $adb shell "sha256sum /dev/block/platform/155a0000.ufs/by-name/BOOT") -split " ")[0]
  if ($got -ne $want) { throw "hash diverso" }
  "scritto e verificato $($want.Substring(0,8))"
  & $adb reboot
  $t0 = Get-Date; $found = $false
  while (((Get-Date) - $t0).TotalSeconds -lt 60) { if ((& $adb devices) -match "$dev\s+device") { $found = $true; break }; Start-Sleep -Seconds 1 }
  if (-not $found) { "UEFI non visto via adb"; return }
  Start-Sleep -Seconds 3
}
$addr = "0x8E0000000"
$sw = [Diagnostics.Stopwatch]::StartNew()
"push:"; & $adb -s $dev push $src "/ram/$addr" 2>&1
"  tempo push: $([int]$sw.Elapsed.TotalMilliseconds) ms"
$sw.Restart()
"pull:"; Remove-Item $dst -ErrorAction SilentlyContinue
& $adb -s $dev pull ("/ram/$addr/0x{0:X}" -f ($SizeKB * 1024)) $dst 2>&1
"  tempo pull: $([int]$sw.Elapsed.TotalMilliseconds) ms"
if (Test-Path $dst) {
  $h1 = (Get-FileHash $src -Algorithm SHA256).Hash; $h2 = (Get-FileHash $dst -Algorithm SHA256).Hash
  "sha256 inviato : $h1"; "sha256 riletto : $h2"; if ($h1 -eq $h2) { "TRASFERIMENTO IDENTICO ($SizeKB KB)" } else { "DIVERSO" }
}
if ($Image -ne "-") {
  & $adb -s $dev reboot recovery
  $t2 = Get-Date
  while (((Get-Date) - $t2).TotalSeconds -lt 60) { if ((& $adb devices) -match "recovery") { "TORNATO in recovery"; return }; Start-Sleep -Seconds 2 }
  "NON tornato"
}
