# Ricette (comandi che funzionano)

## Build (WSL, root)
- Compilare e impacchettare: `bash "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone/build/build-sd.sh" NOME.img`
  (esegue build_uefi.py -d hero2lte --bringup-test, test del fork, repack Samsung -> out\NOME.img; il nome deve essere NUOVO).
- I sorgenti del driver di prova vivono in `Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/`:
  BringupTest.c (display di debug, timer, riavvio, watchdog, fps, tasti), UsbGadget.c, Hsi2c.c, TouchKey.c.
  Le copie "master" stanno nella cartella progetto (UsbGadget.c, Hsi2c.c, TouchKey.c) e vi si copiano con
  `patch-usb5.py` (UsbGadget), `patch-muic.py` (Hsi2c + memory map + INF), `patch-tk.py` (TouchKey), `patch-fps.py`.
  Ordine per ricostruire da zero: patch-recovery -> patch-usbprobe..4 -> patch-usb5..10 -> patch-muic -> patch-wdt 0 ->
  patch-fps -> patch-tk -> patch-nohang. (Se il sorgente WSL e' intatto non serve rifare nulla.)
- ATTENZIONE: patch-wdt.py N (N>0) inserisce un blocco volontario al tick N; `patch-nohang.py` lo toglie.
  Controllare sempre `grep -n "for (;;)"` in BringupTest.c: deve esserci solo il ciclo dopo SWRESET.

## Prova sul telefono (PowerShell)
- Telefono in TWRP, poi: `flashtest.ps1 -Image NOME.img -Tag x -Shots @(20) [-MaxWait 160]`
  scrive BOOT (verifica sha256), `adb reboot`, scatta foto con la webcam (ffmpeg dshow "Trust 1080P Webcam",
  crop=460:760:770:90), aspetta il ritorno in TWRP. Foto in scratchpad. L'UEFI di prova riavvia da solo in
  recovery dopo 600 tick (~120 s).
- Leggere le cifre: ritagliare `crop=460:420:0:60,scale=1380:-1` dal file foto (prima tessera 460 px).
- `usbwatch.ps1 -Seconds N` mostra ogni dispositivo USB che compare/scompare sul PC.
- Ripristino boot normale (da TWRP): `adb push out\boot-prima-uefi.img /tmp/p.img; adb shell "dd if=/tmp/p.img of=/dev/block/platform/155a0000.ufs/by-name/BOOT && sync"`.
- dd in TWRP: NON usare bs=4M (busybox non lo accetta).
- Strumenti ARM64 statici per TWRP in `tools/` (i2ctool; devmem non funziona senza /dev/mem). Da Git Bash usare MSYS_NO_PATHCONV=1.

## [SUPERATO dal 9 dic sera] Interpretazione schermo di debug a cifre (gUsbDbg, 2 colonne x 12 righe)
Ora lo schermo e' testo gia' spiegato (vedi STATO.md, sezione NUOVO); la mappa sotto resta valida per `adb shell dbg` (32 voci gUsbDbg).
 sinistra righe 0-11, destra 12-23: 0 init USB (A0000004 = ok), 1 DSTS, 2/7 ultimi eventi, 3 conteggio eventi, 4 stato ep0,
 5-6 ultimo SETUP, 8 GSTS/ultimo comando ADB, 9 errori comando, 10-13 registri PHY/PMU, 14 stato MUIC (B0000004.. = ok),
 15-17 registri MUIC, 18 fps pannello, 19 frame disegnati, 20 PENDING grezzo, 21 INT_EN DECON, 22/23 ACK tasti luminosi.


## Aggiornamento 10 dic 2026 (nuova struttura)
Sorgenti in `sorgenti\<driver>\`, patch in `build\patch\`, script in `strumenti\`. Le patch storiche (usb6..10, muic, tk, fps, wdt...) sono in `archivio\patch-storici\` e vanno adattate prima dell'uso.
Build corrente: `build\build-sd.sh NOME.img` (vedi build\README.md).
