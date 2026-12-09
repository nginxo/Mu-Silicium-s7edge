param([string]$Plan = "$((Resolve-Path "$PSScriptRoot\..\..").Path)\sd-plan", [switch]$NoVerify)
# Scrive sulla microSD (SOLO la microSD, mai UFS) i blocchi elencati in sd-plan\plan.txt (prodotto da mkcard.py):
# per ogni riga "LBA BLOCCHI FILE CHECKSUM": adb push in RAM -> `sd wr` -> controlla il checksum, poi rilegge tutto e confronta.
# Telefono in TWRP all'inizio, con un'immagine boot recente (>= t60) gia' nel BOOT. Alla fine rimette la scrittura in blocco e va in TWRP.
$ErrorActionPreference = "Stop"
$adb = "C:\adb\adb.exe"; $dev = "S7EDGEUEFI0001"
function Sh($c) { $o = "$env:TEMP\sdw.txt"; $pr = Start-Process $adb -ArgumentList "-s", $dev, "shell", $c -RedirectStandardOutput $o -NoNewWindow -PassThru
  if (-not $pr.WaitForExit(30000)) { try { $pr.Kill() } catch {}; throw "nessuna risposta a: $c" }; ((Get-Content $o) -join " ").Trim() }
$lines = Get-Content "$Plan\plan.txt" | Where-Object { $_.Trim() }
"piano: $($lines.Count) blocchi"
if (-not ((& $adb devices) -match "recovery")) { throw "telefono non in recovery" }
& $adb reboot | Out-Null
$t0 = Get-Date; $ok = $false
while (((Get-Date) - $t0).TotalSeconds -lt 60) { if ((& $adb devices) -match "$dev\s+device") { $ok = $true; break }; Start-Sleep 1 }
if (-not $ok) { throw "UEFI non visto" }
Start-Sleep 5
$m = Sh "sd mount"; "mount: $m"
if (($m -split " ")[0] -ne "00000000") { throw "mount fallito" }
Sh "sd dcfg 0x401F0020 0x82" | Out-Null
$r = Sh "sd dread 0 1"; $addr = ($r -split " ")[1]; "buffer RAM: 0x$addr"
Sh "sd wen 1" | Out-Null
$fail = $false; $n = 0; $sw = [Diagnostics.Stopwatch]::StartNew()
try {
  foreach ($l in $lines) {
    $f = $l.Trim() -split " "; $lba = [int64]$f[0]; $cnt = [int]$f[1]; $file = $f[2]; $want = $f[3]
    $ErrorActionPreference = "Continue"; & $adb -s $dev push "$Plan\$file" "/ram/0x$addr" 2>&1 | Out-Null; $ErrorActionPreference = "Stop"
    $w = (Sh ("sd wr 0x{0:x} 0x{1:x}" -f $lba, $cnt)) -split " "
    if ($w[0] -ne "00000000") { "ERRORE scrittura LBA $lba : $($w -join ' ')"; $fail = $true; break }
    if ($w[3] -ne $want) { "ERRORE checksum buffer LBA ${lba}: atteso $want ottenuto $($w[3]) (trasferimento adb)"; $fail = $true; break }
    $n++; if ($n % 10 -eq 0) { "scritti $n/$($lines.Count) ($([int]$sw.Elapsed.TotalSeconds) s)" }
  }
  if (-not $fail -and -not $NoVerify) {
    "verifica: rilettura di tutti i blocchi..."
    $bad = 0
    foreach ($l in $lines) {
      $f = $l.Trim() -split " "; $lba = [int64]$f[0]; $cnt = [int]$f[1]; $want = $f[3]
      $v = (Sh ("sd dbench 0x{0:x} 0x{1:x}" -f $lba, $cnt)) -split " "
      if ($v[0] -ne "00000000" -or $v[2] -ne $want) { "MISMATCH LBA ${lba}: atteso $want letto $($v[2]) (rc $($v[0]))"; $bad++ }
    }
    if ($bad -eq 0) { "VERIFICA OK: tutti i $($lines.Count) blocchi coincidono." } else { "VERIFICA FALLITA: $bad blocchi diversi."; $fail = $true }
  }
} finally {
  try { Sh "sd wen 0" | Out-Null } catch {}
  & $adb -s $dev reboot recovery | Out-Null
}
if ($fail) { exit 1 }
"fatto in $([int]$sw.Elapsed.TotalSeconds) s"
