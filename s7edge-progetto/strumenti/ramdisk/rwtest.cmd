@echo off
color 0A
cls
echo S7 TEST SCRITTURA su CACHE (partizione 15) - driver ufsexy-wcache
echo san policy=OfflineAll > X:\sp.txt
diskpart /s X:\sp.txt > X:\sp.out
start "" /b cmd /c drvload X:\Windows\System32\ufsexy.inf ^> X:\a.txt
drvload X:\Windows\System32\s7keys.inf > X:\b.txt
ping -n 28 127.0.0.1 > nul
echo rescan > X:\dp.txt
echo select disk 0 >> X:\dp.txt
echo online disk noerr >> X:\dp.txt
echo attributes disk clear readonly noerr >> X:\dp.txt
echo select partition 15 >> X:\dp.txt
echo detail partition >> X:\dp.txt
echo format fs=ntfs quick label=S7TEST >> X:\dp.txt
echo assign letter=R >> X:\dp.txt
echo list volume >> X:\dp.txt
start "" /b cmd /c diskpart /s X:\dp.txt ^> X:\c.txt
ping -n 60 127.0.0.1 > nul
cls
type X:\c.txt
ping -n 20 127.0.0.1 > nul
echo prova-scrittura-S7 > R:\prova.txt
type R:\prova.txt
dir R:\
reg query HKLM\SYSTEM\CurrentControlSet\Services\ufsexy | find "Z_R"
echo ---- fine rw
pause
