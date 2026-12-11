# Sceglie quale driver (-Sys: ufsexy = sola lettura, ufsexy-wcache = scrive solo in CACHE) e quale test (-Test: file strumenti\ramdisk\<nome>.cmd)
# finiscono nel WinPE del prossimo ciclo. Il driver scelto viene copiato su out\winufs\ufsexy.sys (nome fisso, e' quello che firma.ps1 firma).
param([string]$Test = "ufstest", [string]$Sys = "ufsexy")
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
if (-not (Test-Path "$root\strumenti\ramdisk\$Test.cmd")) { throw "test inesistente: $Test" }
if ($Sys -ne "ufsexy") {
  if (-not (Test-Path "$root\out\winufs\$Sys.sys")) { throw "driver inesistente: $Sys.sys (compilalo con build\build-winufs.sh)" }
  Copy-Item "$root\out\winufs\$Sys.sys" "$root\out\winufs\ufsexy.sys" -Force
} else {
  # ricompila quello di sola lettura per essere sicuri che out\winufs\ufsexy.sys non sia rimasto una variante
  $o = wsl -d Ubuntu -u root -- bash "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone/build/build-winufs.sh" 2>&1
  if (-not (($o | Select-Object -Last 1) -match "ufsexy.sys")) { throw "build ufsexy fallita" }
}
Set-Content "$root\out\test-name.txt" $Test -Encoding ascii
"variante: driver=$Sys test=$Test"
