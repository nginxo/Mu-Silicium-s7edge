param([string]$Image, [string]$Tag = "t", [int[]]$Shots = @(18, 32, 46), [int]$MaxWait = 160)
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
if ($got -ne $want) { throw "hash diverso: $got" }
"scritto e verificato $($want.Substring(0,8))"
& $adb reboot
$t0 = Get-Date; $i = 0
foreach ($s in $Shots) {
  $wait = $s - ((Get-Date) - $t0).TotalSeconds; if ($wait -gt 0) { Start-Sleep -Seconds $wait }
  $i++; & $ff -hide_banner -loglevel error -y -f dshow -framerate 30 -i video="Trust 1080P Webcam" -ss 1 -frames:v 1 -vf "fps=2,crop=460:760:770:90,tile=4x1" -t 2.5 "$out\$Tag$i.jpg"
  "foto $Tag$i.jpg"
  $pnp = (Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -like 'USB\VID_04E8*' -or $_.InstanceId -like 'USB\VID_18D1*' -or $_.Status -eq 'Error' -and $_.InstanceId -like 'USB\*' } | ForEach-Object { "$($_.Status):$($_.InstanceId)" }) -join " | "
  "  pnp: $pnp"
  "  adb: " + ((& $adb devices | Select-Object -Skip 1) -join ";")
}
for ($n = 0; $n -lt ($MaxWait / 4); $n++) { if ((& $adb devices) -match "recovery") { "tornato in recovery dopo $([int](((Get-Date)-$t0).TotalSeconds)) s"; return }; Start-Sleep -Seconds 4 }
"NON tornato in recovery entro il tempo: servono i tasti"
