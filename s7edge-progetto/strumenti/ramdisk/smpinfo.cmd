@echo off
color 0A
cls
echo S7 CPU %NUMBER_OF_PROCESSORS%
echo san policy=OfflineAll > X:\sp.txt
diskpart /s X:\sp.txt > X:\sp.out
drvload X:\Windows\System32\ufsexy.inf > X:\a.txt
ping -n 6 127.0.0.1 > nul
cls
echo S7 CPU %NUMBER_OF_PROCESSORS%
reg query HKLM\SYSTEM\CurrentControlSet\Services\ufsexy | find "Z_S"
echo ---- sonda SMP
pause
