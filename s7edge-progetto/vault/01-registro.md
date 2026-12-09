# Registro prove

## 9 dicembre 2026

- 15:13 UEFI Mu-Silicium (fork DokuroMitsukai) compilato in WSL e scritto in BOOT da TWRP. Logo Silicium OK.
- 15:23 `boot-uefi-bringup.img`: cubo magenta/ciano in alto a sinistra = timer+refresh OK.
- 15:31 `boot-uefi-recov.img`: riavvio automatico in recovery via PMU (INFORM2=0x12345678,
  INFORM3=0x12345674, SWRESET=1) FUNZIONA. In TWRP `adb` compare ~30 s dopo il reset.
- 15:44..16:08 USB (DWC3 a 0x15400000): GSNPSID=0x5533280A. PHY sveglio con la sequenza del kernel.
  Eventi arrivano (link state), ma il PC non vede nessun dispositivo. Vedi 02-usb.md.
- 16:29 PROVA WATCHDOG `boot-wdt1.img` (blocco volontario al tick 75): il watchdog NON ha riavviato
  il telefono. Telefono rimasto BLOCCATO sull'UEFI (schermo con le cifre di debug). Serve Volume Giu +
  Power (poi Volume Su + Home + Power per TWRP). NESSUN RIPRISTINO possibile da PC.
  [RISULTATO FINALE 16:51] Seconda prova misurata (17 min): il telefono NON e' tornato. IL WATCHDOG NON FUNZIONA
  (cosi' configurato). Il ritorno in TWRP della prima volta era l'utente (mano visibile nelle foto). Ignorare l'ipotesi seguente.
  [CORREZIONE ~16:45, SMENTITA] Il telefono e' poi tornato in TWRP da solo dopo circa 10 minuti (foto: schermo nero,
  logo Galaxy S7 edge, TWRP). [IPOTESI] il watchdog funziona ma con timeout molto lungo (~9-10 min) perche'
  il clock del WDT e' lento. Da verificare con prova misurata (flashtest -MaxWait 1000).
  => LEZIONE: un blocco costa ~10 min di attesa o un reset manuale. BOOT rimesso su boot-usb9 (sicura).
  Watchdog: 0x10020000, PMU 0x408/0x40C bit 24 azzerati, WTCON=ENABLE|RSTEN|DIV128|prescale 255, WTDAT/WTCNT=0xFFFF.

- 17:25 USB RISOLTO con boot-t13.img: MUIC (CONTROL1=0x49 via I2C software gpd1[2]/[3]) + sequenza PHY del kernel
  (FSEL 2 / MPLL 0x60 / PHYPIPE bit4 ...). `adb devices` = S7EDGEUEFI0001 device; `adb shell peek/poke/dbg`; `adb reboot recovery` OK (24 s).
- 17:15 CHIARITO: il watchdog funziona (reset dopo ~40 s con count 0xFFFF; il phone non era 'bloccato' ma in ciclo di reset),
  ma dopo un reset da WDT S-Boot rilancia l'UEFI invece del recovery. Soluzione in boot-t8+: flag PMU 0x105C081C
  (0xB0071A60 = esecuzione in corso); se l'UEFI parte e lo trova acceso => salta in recovery (SWRESET con INFORM3).
  WDT count ora 0x8000. Risultato: un blocco ora torna in TWRP da solo in ~40-60 s.
- 17:20 Display: DECON conta 30 FRAME_DONE/s (pannello a 30 Hz come lasciato da S-Boot); la CPU disegna ~32 frame/s sincronizzati.
- 17:20 Luci tasti capacitivi: nessun ACK all'indirizzo 0x20 su gpe5[2]/[3] (vedi 05-pulsanti.md, da indagare: alimentazione/indirizzo/bus).

- 19:30 microSD: PMIC principale raggiunto (hsi2c_15, pin etc0, I2C software bus 3), rail IO SD 0x3B=0xE8 + card 0x2F=0xD8 => la carta si inizializza.
  Dopo queste prove S-Boot si e' bloccato sul logo (t39, t40) richiedendo reset manuali. Ipotesi: pin etc0/gpa3 lasciati in GPIO attraverso il riavvio.
  Rimedio scritto in boot-t41.img (ripristino pin/rail al reboot), da verificare con DUE cicli consecutivi.

## 9-10 dicembre 2026, sera-notte (riepilogo)
- ~20:00 blocchi sul logo Samsung (t39-t43) = mappa di memoria con voci DUPLICATE (patch-sd.py): corretto, boot-t44 ok due volte. Webcam viewer + snap.ps1.
- microSD: init ok; FIFO largo 64 bit, la voce esce leggendo la parola ALTA (0x204) -> lettura giusta (ext4 pmOS_sd). Clock: CMU_TOP 0x10570480 da 0xf a 0 -> 4 bit + HS 8,7 MB/s PIO.
- IDMAC: fermo finche' la SMU/MPS del controller e' chiusa; SMC FMP_SECURITY + MPSCTRL0=0xF1 (dal kernel vendor) -> 22,5 MB/s (boot-t57).
- Block IO UEFI (sd mount), scrittura DMA (a 1 bit; 4 bit DCRC/EBE), formattazione GPT+FAT32 da PC (mkcard.py/sdwrite.ps1), stack DiskIo/Partition/Fat aggiunto al firmware (patch-disk.py): partizione e file letti/scritti dal firmware (boot-t65).
- UFS: benchmark lettura ~480 MiB/s, verificato con checksum (boot-t66). Riordino cartella: hash t66 identico dopo la ricostruzione. Vedi TODO.md.
