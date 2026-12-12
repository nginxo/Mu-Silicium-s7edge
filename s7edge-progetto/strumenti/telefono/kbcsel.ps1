# kbcsel.ps1: esegue il ciclo di prova (patch kernel in memoria) piu' volte, ogni volta con un selettore diverso di INFORM4,
# e raccoglie i pezzi da 24 bit letti dopo il reset del watchdog. Uso: .\kbcsel.ps1 -Sel 8,9,16,17
param([int[]]$Sel = @(8,9,16,17), [string]$Image = "boot-t134.img", [string]$Test = "smpinfo", [string]$Sys = "ufsexy", [int]$Wait1 = 112, [int]$Wait2 = 30, [string]$Base = "360")
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
foreach ($s in $Sel) {
  $mode = [Convert]::ToInt32($Base,16) -bor (($s -band 0xF) -shl 12)
  if ($s -band 0x10) { $mode = $mode -bor 0x400 }
  if ($s -band 0x20) { $mode = $mode -bor 0x800 }
  $m = '{0:x}' -f $mode
  & "$PSScriptRoot\ciclo.ps1" -Image $Image -Tag "sel$s" -BootMode $m -Wait1 $Wait1 -Wait2 $Wait2 -Test $Test -Sys $Sys -SkipMedia 2>&1 | Out-Null
  $v = $null; $t = Get-Date
  while (((Get-Date) - $t).TotalSeconds -lt 420) {
    if ((& "C:\adb\adb.exe" devices) -match "S7EDGEUEFI0001\s+device") { Start-Sleep 3; $v = ((& "C:\adb\adb.exe" -s S7EDGEUEFI0001 shell "peek 105c0810") -join ' '); break }
    Start-Sleep 2
  }
  "sel=$s mode=$m -> $v"
}
