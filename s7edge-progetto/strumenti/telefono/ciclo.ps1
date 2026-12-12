param([string]$Image = "boot-t120.img", [string]$Tag = "c", [string]$BootMode = "24", [int]$Wait1 = 55, [int]$Wait2 = 25, [switch]$SkipMedia, [string]$Test = "ufstest", [string]$Sys = "ufsexy", [switch]$KPatch, [switch]$Kbc, [int]$Wait3 = 0)
# Ciclo completo di prova: (aspetta UEFI vivo -> TWRP) -> rigenera WinPE -> scrive microSD -> flash BOOT + rd load + pw boot + foto.
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$adb = "C:\adb\adb.exe"
function Up { try { $r = & $adb -s S7EDGEUEFI0001 shell "peek 105c0810" 2>$null; return ($r -match "105c0810") } catch { return $false } }
$t0 = Get-Date
while (-not ((& $adb devices) -match "recovery")) {
  if ((& $adb devices) -match "S7EDGEUEFI0001\s+device") {
    if (Up) { "INFORM4 dopo il reset: " + ((& $adb -s S7EDGEUEFI0001 shell "peek 105c0810") -join ' '); & $adb -s S7EDGEUEFI0001 reboot recovery; Start-Sleep 25 }
  }
  Start-Sleep 5
  if (((Get-Date) - $t0).TotalSeconds -gt 900) { "timeout in attesa di TWRP"; return }
}
"TWRP ok"
if (-not $SkipMedia) {
  if ($KPatch) { Set-Content "$root\out\kpatch.flag" "1" } else { Remove-Item "$root\out\kpatch.flag" -ErrorAction SilentlyContinue }
  powershell -NoProfile -ExecutionPolicy Bypass -File "$PSScriptRoot\prepara-variante.ps1" -Test $Test -Sys $Sys
  powershell -NoProfile -ExecutionPolicy Bypass -File "$root\strumenti\winsign\firma.ps1" | Out-Null
  wsl -d Ubuntu -u root -- bash "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone/strumenti/ramdisk/mkmedia-ufs.sh" 2>&1 | Select-String "piano|rror|cannot"
  $ok = $false
  for ($try = 1; $try -le 3 -and -not $ok; $try++) {
    $r = powershell -NoProfile -ExecutionPolicy Bypass -File "$PSScriptRoot\sdraw.ps1" -Plan "$root\sd-plan-ufs" 2>&1 | Select-String "VERIFICA|dd fallito"
    $r
    if ("$r" -match "VERIFICA OK") { $ok = $true } else {
      & $adb reboot recovery; Start-Sleep 30
      $t1 = Get-Date; while (-not ((& $adb devices) -match "recovery") -and ((Get-Date) - $t1).TotalSeconds -lt 120) { Start-Sleep 3 }
    }
  }
  if (-not $ok) { "scrittura scheda fallita 3 volte: mi fermo"; return }
}
powershell -NoProfile -ExecutionPolicy Bypass -File "$PSScriptRoot\usbrun3.ps1" -Image $Image -Settle 14 -Tag $Tag -Commands "rd load RAMTEST.IMG;wait 62;rd stat;bg pw boot $BootMode /EFI/BOOT/BOOTAA64.EFI;wait $Wait1;photo;wait $Wait2;photo$(if ($Wait3 -gt 0) { ";wait $Wait3;photo" })" 2>&1 | Select-String -NotMatch "NativeCommand|CategoryInfo|FullyQualified|^\s*$|At line|\+ "
if ($Kbc) {
  "--- attendo l'UEFI dopo il reset del watchdog per leggere il kernel dalla RAM (max 420 s)"
  $t3 = Get-Date
  while (((Get-Date) - $t3).TotalSeconds -lt 420) {
    if ((& $adb devices) -match "S7EDGEUEFI0001\s+device") {
      foreach ($k in 0..3) { "pw kbc ${k}: " + ((& $adb -s S7EDGEUEFI0001 shell "pw kbc $k") -join ' ') }
      & $adb -s S7EDGEUEFI0001 reboot recovery
      break
    }
    Start-Sleep -Seconds 2
  }
}
