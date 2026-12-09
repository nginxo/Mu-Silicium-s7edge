param([string]$Image = "boot-t14.img", [int]$Wait = 24, [string]$Tag = "k")
$ErrorActionPreference = "Stop"
$adb = "C:\adb\adb.exe"
$ff  = "C:\Users\Giorgio Gandolfo\AppData\Local\Microsoft\WinGet\Packages\Gyan.FFmpeg_Microsoft.Winget.Source_8wekyb3d8bbwe\ffmpeg-9.1-full_build\bin\ffmpeg.exe"
$out = "C:\Users\Giorgio Gandolfo\AppData\Local\Temp\claude\s\399433575254\scratchpad"
$img = "C:\Users\Giorgio Gandolfo\Downloads\s7 edge Windows Phone\out\$Image"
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
  if ((& $adb devices) -match "S7EDGEUEFI0001\s+device") { $found = $true; break }
  Start-Sleep -Seconds 1
}
if (-not $found) { "UEFI non visto via adb entro 60 s"; return }
$t1 = Get-Date
"UEFI visto via adb dopo $([int](($t1)-$t0).TotalSeconds) s"
$wait = $Wait - 6; if ($wait -gt 0) { Start-Sleep -Seconds $wait }
& $ff -hide_banner -loglevel error -y -f dshow -framerate 30 -i video="Trust 1080P Webcam" -ss 1 -frames:v 1 -vf "crop=700:900:600:60" "$out\$Tag.jpg"
"--- dbg"; & $adb -s S7EDGEUEFI0001 shell "dbg"
"--- reboot recovery"; & $adb -s S7EDGEUEFI0001 reboot recovery
$t2 = Get-Date
while (((Get-Date) - $t2).TotalSeconds -lt 60) {
  if ((& $adb devices) -match "recovery") { "TORNATO in recovery dopo $([int](((Get-Date)-$t2).TotalSeconds)) s"; return }
  Start-Sleep -Seconds 2
}
"NON tornato"
