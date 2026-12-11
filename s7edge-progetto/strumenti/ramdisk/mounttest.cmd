@echo off
color 0A
cls
echo S7 TEST MONTAGGIO AUTOMATICO (senza SAN policy): atteso BSOD, codice in INFORM4
start "" /b cmd /c drvload X:\Windows\System32\ufsexy.inf ^> X:\a.txt
drvload X:\Windows\System32\s7keys.inf > X:\b.txt
ping -n 60 127.0.0.1 > nul
cls
mountvol
echo ---- nessun BSOD
pause
