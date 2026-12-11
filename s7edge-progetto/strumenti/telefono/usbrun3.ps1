param([string]$Image = "boot-t16.img", [string]$Commands = "", [int]$Settle = 26, [string]$Tag = "j")
$ErrorActionPreference = "Stop"
$adb = "C:\adb\adb.exe"
$dev = "S7EDGEUEFI0001"
$ff  = "C:\Users\Giorgio Gandolfo\AppData\Local\Microsoft\WinGet\Packages\Gyan.FFmpeg_Microsoft.Winget.Source_8wekyb3d8bbwe\ffmpeg-9.1-full_build\bin\ffmpeg.exe"
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$out = Join-Path $env:TEMP "s7edge-foto"; New-Item -ItemType Directory -Force $out | Out-Null
if ($Image -ne "-") {
  $img = "$root\out\$Image"
  $want = (Get-FileHash $img -Algorithm SHA256).Hash.ToLower()
  if (-not ((& $adb devices) -match "recovery")) { throw "telefono non in recovery" }
  & $adb push $img /tmp/t.img | Out-Null
  & $adb shell "dd if=/tmp/t.img of=/dev/block/platform/155a0000.ufs/by-name/BOOT && sync" | Out-Null
  $got = ((& $adb shell "sha256sum /dev/block/platform/155a0000.ufs/by-name/BOOT") -split " ")[0]
  if ($got -ne $want) { throw "hash diverso" }
  "scritto e verificato $($want.Substring(0,8))"
  & $adb reboot
  $t0 = Get-Date; $found = $false
  while (((Get-Date) - $t0).TotalSeconds -lt 60) {
    if ((& $adb devices) -match "$dev\s+device") { $found = $true; break }
    Start-Sleep -Seconds 1
  }
  if (-not $found) { "UEFI non visto via adb entro 60 s"; return }
  "UEFI visto via adb dopo $([int](((Get-Date)-$t0).TotalSeconds)) s"
  $w = $Settle - 8; if ($w -gt 0) { Start-Sleep -Seconds $w }
}
$n = 0
foreach ($cmd in ($Commands -split ";")) {
  $cmd = $cmd.Trim(); if (-not $cmd) { continue }
  if ($cmd -like "rec *") { $pp = $cmd -split " "; $wav = "$out\$($pp[2]).wav"; Remove-Item $wav -ErrorAction SilentlyContinue; Start-Process -FilePath $ff -ArgumentList ("-hide_banner -loglevel error -y -f dshow -i `"audio=Microfono (Fifine Microphone)`" -t " + $pp[1] + " `"" + $wav + "`"") -WindowStyle Hidden; "[registrazione $($pp[1]) s -> $wav]"; continue }
  if ($cmd -like "wait*") { Start-Sleep -Milliseconds ([int]([double]($cmd -replace "[^0-9.]","") * 1000)); continue }
  if ($cmd -like "photo*") { $n++; & "$root\strumenti\webcam\snap.ps1" -Out "$out\$Tag$n.jpg"; continue }
  if ($cmd -like "bg *") { $c2 = $cmd.Substring(3); "> (sfondo) $c2"; Start-Process -FilePath $adb -ArgumentList @("-s", $dev, "shell", $c2) -WindowStyle Hidden; continue }
  "> $cmd"
  $of = "$out\cmd.out"; Remove-Item $of -ErrorAction SilentlyContinue
  $pr = Start-Process -FilePath $adb -ArgumentList @("-s", $dev, "shell", $cmd) -RedirectStandardOutput $of -NoNewWindow -PassThru
  if (-not $pr.WaitForExit(15000)) { try { $pr.Kill() } catch {}; "  (nessuna risposta in 15 s: il telefono potrebbe essersi bloccato)"; if (Test-Path $of) { Get-Content $of }; break }
  if (Test-Path $of) { Get-Content $of }
}
if ($Image -ne "-") {
  "--- reboot recovery"; & $adb -s $dev reboot recovery
  $t2 = Get-Date
  while (((Get-Date) - $t2).TotalSeconds -lt 60) {
    if ((& $adb devices) -match "recovery") { "TORNATO in recovery dopo $([int](((Get-Date)-$t2).TotalSeconds)) s"; return }
    Start-Sleep -Seconds 2
  }
  "NON tornato"
}
