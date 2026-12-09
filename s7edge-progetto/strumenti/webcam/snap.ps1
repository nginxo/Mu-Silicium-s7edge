param([Parameter(Mandatory)][string]$Out, [int]$TimeoutSec = 5)
# Chiede una foto al visualizzatore webcam (webcam_viewer.py). Se il visualizzatore non e' aperto, usa ffmpeg direttamente.
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$req = Join-Path $here "snap.req"
$running = Get-CimInstance Win32_Process -Filter "Name like 'python%'" | Where-Object { $_.CommandLine -like "*webcam_viewer.py*" }
if ($running) {
  Set-Content -Path $req -Value $Out -Encoding utf8
  $t0 = Get-Date
  while ((Test-Path $req) -and (((Get-Date) - $t0).TotalSeconds -lt $TimeoutSec)) { Start-Sleep -Milliseconds 100 }
  if (Test-Path $req) { Remove-Item $req; throw "il visualizzatore non ha risposto" }
  "[foto $Out]"
} else {
  $ff = "C:\Users\Giorgio Gandolfo\AppData\Local\Microsoft\WinGet\Packages\Gyan.FFmpeg_Microsoft.Winget.Source_8wekyb3d8bbwe\ffmpeg-9.1-full_build\bin\ffmpeg.exe"
  & $ff -hide_banner -loglevel error -y -f dshow -framerate 30 -i video="Trust 1080P Webcam" -ss 1 -frames:v 1 -vf "crop=700:900:600:60" $Out
  "[foto $Out via ffmpeg]"
}
