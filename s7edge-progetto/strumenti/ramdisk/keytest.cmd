@echo off
color 0A
cls
echo S7 TEST TASTI + TOUCH - premi i tasti e tocca lo schermo
echo san policy=OfflineAll > X:\sp.txt
diskpart /s X:\sp.txt > X:\sp.out
start "" /b cmd /c drvload X:\Windows\System32\ufsexy.inf ^> X:\a.txt
drvload X:\Windows\System32\s7keys.inf > X:\b.txt
drvload X:\Windows\System32\s7touch.inf > X:\t.txt
set /a n=0
:giro
set /a n+=1
cls
echo TASTI %n%/55  (conteggio pressioni)
reg query HKLM\SYSTEM\CurrentControlSet\Services\s7keys | find "Z_K"
reg query HKLM\SYSTEM\CurrentControlSet\Services\s7touch | find "Z_T"
echo.
echo + tastiera: scrivi qualcosa (1=Vol+ 2=Vol- 3=Home 4=Power)
ping -n 6 127.0.0.1 > nul
if %n% LSS 55 goto giro
echo ---- fine test tasti
pause
