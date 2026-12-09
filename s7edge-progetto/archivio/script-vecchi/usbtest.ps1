$adb = "C:\adb\adb.exe"
"devices:"; & $adb devices
"--- shell dbg"; & $adb shell dbg
"--- shell peek GSNPSID"; & $adb shell "peek 0x1540c120 1"
"--- shell peek PMU INFORM3"; & $adb shell "peek 0x105c080c 1"
