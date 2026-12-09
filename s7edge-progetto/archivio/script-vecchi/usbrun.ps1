param([string]$Image = "boot-t13.img")
$ErrorActionPreference = "Stop"
$adb = "C:\adb\adb.exe"
$img = "C:\Users\Giorgio Gandolfo\Downloads\s7 edge Windows Phone\out\$Image"
$want = (Get-FileHash $img -Algorithm SHA256).Hash.ToLower()
if (-not ((& $adb devices) -match "recovery")) { throw "telefono non in recovery" }
& $adb push $img /tmp/t.img | Out-Null
& $adb shell "dd if=/tmp/t.img of=/dev/block/platform/155a0000.ufs/by-name/BOOT && sync" | Out-Null
$got = ((& $adb shell "sha256sum /dev/block/platform/155a0000.ufs/by-name/BOOT") -split " ")[0]
if ($got -ne $want) { throw "hash diverso" }
"scritto e verificato $($want.Substring(0,8))"
& $adb reboot
$t0 = Get-Date
$found = $false
while (((Get-Date) - $t0).TotalSeconds -lt 60) {
  if ((& $adb devices) -match "S7EDGEUEFI0001\s+device") { $found = $true; break }
  Start-Sleep -Seconds 2
}
if (-not $found) { "UEFI non visto via adb entro 60 s"; return }
"UEFI visto via adb dopo $([int](((Get-Date)-$t0).TotalSeconds)) s"
"--- adb shell"; & $adb -s S7EDGEUEFI0001 shell "help"
"--- peek GSNPSID"; & $adb -s S7EDGEUEFI0001 shell "peek 0x1540c120 1"
"--- peek PMU RUNFLAG e INFORM3"; & $adb -s S7EDGEUEFI0001 shell "peek 0x105c0808 2"
"--- reboot recovery via adb"; & $adb -s S7EDGEUEFI0001 reboot recovery
$t1 = Get-Date
while (((Get-Date) - $t1).TotalSeconds -lt 90) {
  if ((& $adb devices) -match "recovery") { "TORNATO in recovery dopo $([int](((Get-Date)-$t1).TotalSeconds)) s dal comando"; return }
  Start-Sleep -Seconds 3
}
"NON tornato in recovery entro 90 s dal comando"
