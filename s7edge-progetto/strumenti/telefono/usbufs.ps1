param([string]$Image = "boot-t45.img", [int]$Lun = 0, [string]$Lba = "2", [int]$Blocks = 8, [string]$Out = "gpt.bin")
$ErrorActionPreference = "Continue"
$adb = "C:\adb\adb.exe"; $dev = "S7EDGEUEFI0001"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$tmp = Join-Path $env:TEMP "s7edge-foto"; New-Item -ItemType Directory -Force $tmp | Out-Null
if ($Image -ne "-") {
  $img = "$root\out\$Image"
  $want = (Get-FileHash $img -Algorithm SHA256).Hash.ToLower()
  if (-not ((& $adb devices) -match "recovery")) { throw "telefono non in recovery" }
  & $adb push $img /tmp/t.img | Out-Null
  & $adb shell "dd if=/tmp/t.img of=/dev/block/platform/155a0000.ufs/by-name/BOOT && sync" | Out-Null
  $got = ((& $adb shell "sha256sum /dev/block/platform/155a0000.ufs/by-name/BOOT") -split " ")[0]
  if ($got -ne $want) { throw "hash diverso" }
  & $adb reboot
  $t0 = Get-Date; $found = $false
  while (((Get-Date) - $t0).TotalSeconds -lt 60) { if ((& $adb devices) -match "$dev\s+device") { $found = $true; break }; Start-Sleep -Seconds 1 }
  if (-not $found) { "UEFI non visto"; return }
  Start-Sleep -Seconds 3
}
function Sh($c) { (& $adb -s $dev shell $c 2>&1 | Out-String).Trim() }
$ini = Sh "ufs init"; "init: $ini"; $dataAddr = "0x" + ($ini -split "\s+")[4]; "ssu: " + (Sh "ufs ssu 1"); "v: " + (Sh "ufs v 2")
$r = Sh "ufs rd $Lun $Lba $Blocks"; "rd: $r"
$len = $Blocks * 4096
$dst = "$tmp\$Out"; Remove-Item $dst -ErrorAction SilentlyContinue
$o = & $adb -s $dev pull ("/ram/$dataAddr/0x{0:X}" -f $len) $dst 2>&1 | Out-String
"pull: " + ($o.Trim() -split "`n")[-1]
if ($Image -ne "-") {
  & $adb -s $dev reboot recovery | Out-Null
  $t2 = Get-Date
  while (((Get-Date) - $t2).TotalSeconds -lt 60) { if ((& $adb devices) -match "recovery") { "TORNATO in recovery"; break }; Start-Sleep -Seconds 2 }
}
if (Test-Path $dst) {
  $b = [IO.File]::ReadAllBytes($dst)
  "primi byte: " + (($b[0..15] | ForEach-Object { $_.ToString("x2") }) -join " ")
}
