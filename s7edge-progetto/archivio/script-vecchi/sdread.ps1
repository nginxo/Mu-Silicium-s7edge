param([string]$Image = "-", [string[]]$Lbas = @("0"), [string]$OutDir = "$PSScriptRoot\sd-dump", [int]$Entries = 64)
# Scrive l'immagine (se data), avvia l'UEFI, accende la microSD, legge i blocchi indicati (512 B ciascuno) e li scarica in OutDir\lba-N.bin.
# Poi spegne i rail e riavvia in TWRP. Telefono in TWRP all'inizio.
$ErrorActionPreference = "Stop"
$adb = "C:\adb\adb.exe"; $dev = "S7EDGEUEFI0001"
New-Item -ItemType Directory -Force $OutDir | Out-Null
if ($Image -ne "-") {
  $img = "$PSScriptRoot\out\$Image"
  $want = (Get-FileHash $img -Algorithm SHA256).Hash.ToLower()
  if (-not ((& $adb devices) -match "recovery")) { throw "telefono non in recovery" }
  & $adb push $img /tmp/t.img | Out-Null
  & $adb shell "dd if=/tmp/t.img of=/dev/block/platform/155a0000.ufs/by-name/BOOT && sync" | Out-Null
  $got = ((& $adb shell "sha256sum /dev/block/platform/155a0000.ufs/by-name/BOOT") -split " ")[0]
  if ($got -ne $want) { throw "hash diverso" }
  "scritto e verificato $($want.Substring(0,8))"
}
& $adb reboot
$t0 = Get-Date; $ok = $false
while (((Get-Date) - $t0).TotalSeconds -lt 60) { if ((& $adb devices) -match "$dev\s+device") { $ok = $true; break }; Start-Sleep 1 }
if (-not $ok) { "UEFI non visto: probabile blocco, serve reset a mano"; return }
Start-Sleep 5
function Sh($c) { (& $adb -s $dev shell $c) -join " " }
foreach ($c in "idly 30", "iw 1 0x59 0x2f 0x58", "iw 3 0x66 0x3b 0xe8", "iw 1 0x59 0x2f 0xd8", "sd pwr 0xfa") { Sh $c | Out-Null }
"init: " + (Sh "sd init")
foreach ($l in $Lbas) {
  $r = Sh "sd rd $l"
  $f = (Sh ("sd fifo 0x200 0x{0:x}" -f $Entries)).Trim() -split "\s+"
  $addr = $f[1]
  $ErrorActionPreference = "Continue"; & $adb -s $dev pull "/ram/0x$addr/0x200" "$OutDir\lba-$l.bin" | Out-Null; $ErrorActionPreference = "Stop"
  $nz = 0; if (Test-Path "$OutDir\lba-$l.bin") { $nz = ([IO.File]::ReadAllBytes("$OutDir\lba-$l.bin") | Where-Object { $_ -ne 0 }).Count }
  "LBA $l : rd=[$r] fifo=[$($f -join ' ')] byte non zero=$nz"
}
foreach ($c in "iw 3 0x66 0x3b 0x00", "iw 1 0x59 0x2f 0x58") { Sh $c | Out-Null }
& $adb -s $dev reboot recovery
$t2 = Get-Date
while (((Get-Date) - $t2).TotalSeconds -lt 60) { if ((& $adb devices) -match "recovery") { "TORNATO in recovery dopo $([int](((Get-Date)-$t2).TotalSeconds)) s"; return }; Start-Sleep 2 }
"NON tornato"

