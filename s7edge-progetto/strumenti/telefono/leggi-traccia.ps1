# Aspetta che il watchdog riporti l'UEFI, stampa PMU INFORM4 (traccia che sopravvive al reset) e riporta il telefono in TWRP.
$adb = "C:\adb\adb.exe"
$t0 = Get-Date
while (((Get-Date) - $t0).TotalSeconds -lt 700) {
  if ((& $adb devices) -match "S7EDGEUEFI0001\s+device") {
    $r = (& $adb -s S7EDGEUEFI0001 shell "peek 105c0810" 2>$null) -join ' '
    if ($r -match "105c0810") { "INFORM4: $r"; if ($r -match "0x7[bB]([0-9a-fA-F]{3})([0-9a-fA-F]{3})\b|7[bB]([0-9a-fA-F]{3})([0-9a-fA-F]{3})\s*$") { $m=$matches; "BSOD: codice stop = 0x" + $(if($m[1]){$m[1]}else{$m[3]}) + "  parametro1(basso) = 0x" + $(if($m[2]){$m[2]}else{$m[4]}) }; & $adb -s S7EDGEUEFI0001 reboot recovery; Start-Sleep 25; return }
  }
  if ((& $adb devices) -match "recovery") { "gia' in TWRP"; return }
  Start-Sleep 5
}
"timeout"
