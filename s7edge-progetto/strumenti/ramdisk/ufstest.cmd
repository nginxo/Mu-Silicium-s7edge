@echo off
color 0A
cls
echo S7 CPU %NUMBER_OF_PROCESSORS%
echo san policy=OfflineAll > X:\sp.txt
diskpart /s X:\sp.txt > X:\sp.out
start "" /b cmd /c drvload X:\Windows\System32\ufsexy.inf ^> X:\a.txt
drvload X:\Windows\System32\s7keys.inf > X:\b.txt
ping -n 28 127.0.0.1 > nul
echo rescan > X:\dp.txt
echo list disk >> X:\dp.txt
echo select disk 0 >> X:\dp.txt
echo list partition >> X:\dp.txt
start "" /b cmd /c diskpart /s X:\dp.txt ^> X:\c.txt
ping -n 30 127.0.0.1 > nul
cls
type X:\c.txt
ping -n 25 127.0.0.1 > nul
cls
mountvol
echo ---- vivo e stabile
pause
