@echo off
color 0A
cls
echo S7 TEST SCRITTURA FAT16 su CACHE - ufsexy-wcache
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
echo format fs=fat quick label=S7TEST >> X:\dp.txt
start "" /b cmd /c diskpart /s X:\dp.txt ^> X:\c.txt
ping -n 70 127.0.0.1 > nul
set V=
for %%L in (Q P O N M L K J I H G F E D Z Y W V U T S R) do (vol %%L: 2>nul | find "S7TEST" >nul && set V=%%L)
if defined V (
  mkdir %V%:\EFI 2> nul
  mkdir %V%:\EFI\BOOT 2> nul
  copy X:\Windows\System32\S7Hello.efi %V%:\EFI\BOOT\BOOTAA64.EFI > nul 2> nul
  echo prova-scrittura-S7 > %V%:\S7.TXT 2> nul
  ping -n 15 127.0.0.1 > nul
  fsutil volume dismount %V%: > X:\dm.txt 2>&1
  ping -n 10 127.0.0.1 > nul
)
cls
echo ==== diskpart
find /i "success" X:\c.txt
find /i "error" X:\c.txt
echo ==== volume S7TEST: %V%
if defined V (dir %V%:\ /s /b)
if defined V (type %V%:\S7.TXT)
echo dismount:
if exist X:\dm.txt type X:\dm.txt
echo ---- fine
pause
