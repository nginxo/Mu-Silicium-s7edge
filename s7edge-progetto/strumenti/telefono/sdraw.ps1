param([Parameter(Mandatory=$true)][string]$Plan, [long]$ExpectSectors = 249737216)
# Scrive sulla microSD di sviluppo (SOLO mmcblk0 di TWRP, e solo se ha esattamente $ExpectSectors settori: mai UFS = sda..sdd)
# i blocchi grandi di un piano prodotto da mkexfatcard.py (CHUNK_SECT=32768): adb push in /tmp -> dd -> poi rilettura con md5.
# Telefono in TWRP. Piu' veloce di sdwrite.ps1 (che passa dall'UEFI a 6 MB/s) ma serve la scheda vista da TWRP.
$ErrorActionPreference = "Stop"
$adb = "C:\adb\adb.exe"
function Sh($c) { $o = "$env:TEMP\sdraw.txt"; $e = "$env:TEMP\sdraw.err"
  $pr = Start-Process $adb -ArgumentList "shell", $c -RedirectStandardOutput $o -RedirectStandardError $e -NoNewWindow -PassThru
  if (-not $pr.WaitForExit(240000)) { try { $pr.Kill() } catch {}; throw "nessuna risposta a: $c" }; ((Get-Content $o) -join " ").Trim() }
if (-not ((& $adb devices) -match "recovery")) { throw "telefono non in recovery" }
$sz = Sh "cat /sys/block/mmcblk0/size"
if ($sz -ne "$ExpectSectors") { throw "mmcblk0 ha $sz settori, attesi ${ExpectSectors} - NON scrivo" }
$lines = Get-Content "$Plan\plan.txt" | Where-Object { $_.Trim() }
"piano: $($lines.Count) blocchi, mmcblk0 = $sz settori (ok)"
$sw = [Diagnostics.Stopwatch]::StartNew(); $n = 0; $mb = 0
foreach ($l in $lines) {
  $f = $l.Trim() -split " "; $lba = [int64]$f[0]; $cnt = [int64]$f[1]; $file = $f[2]
  $ErrorActionPreference = "Continue"; & $adb push "$Plan\$file" /tmp/c.bin 2>&1 | Out-Null; $ErrorActionPreference = "Stop"
  $r = Sh "dd if=/tmp/c.bin of=/dev/block/mmcblk0 bs=512 seek=$lba 2>&1; echo rc=`$?"
  if ($r -notmatch "rc=0") { throw "dd fallito LBA ${lba}: $r" }
  $n++; $mb += $cnt / 2048
  if ($n % 5 -eq 0) { "scritti $n/$($lines.Count) ($([int]$mb) MiB, $([int]$sw.Elapsed.TotalSeconds) s)" }
}
Sh "sync; echo 3 > /proc/sys/vm/drop_caches" | Out-Null
"verifica (rilettura dalla scheda)..."; $bad = 0
foreach ($l in $lines) {
  $f = $l.Trim() -split " "; $lba = [int64]$f[0]; $cnt = [int64]$f[1]
  if ($f.Count -lt 5) { continue }
  $m = (Sh "dd if=/dev/block/mmcblk0 bs=512 skip=$lba count=$cnt 2>/dev/null | md5sum") -split " "
  if ($m[0] -ne $f[4]) { "MISMATCH LBA ${lba}: atteso $($f[4]) letto $($m[0])"; $bad++ }
}
Sh "rm -f /tmp/c.bin" | Out-Null
if ($bad -eq 0) { "VERIFICA OK: $($lines.Count) blocchi, $([int]$mb) MiB in $([int]$sw.Elapsed.TotalSeconds) s" } else { "VERIFICA FALLITA: $bad blocchi"; exit 1 }


