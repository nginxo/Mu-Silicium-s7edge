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

## 10 dicembre 2026 (pomeriggio) - punti A del TODO
- Guardia di build in build-sd.sh (27 voci mappa + LF su MemoryMapLib.c): prima prova ha segnalato per errore i .c con CRLF, ristretta al solo MemoryMapLib.c. Build con guardia ok.
- Timer: kernel Samsung exynos8890.dtsi `clock-frequency = <26000000>`; Mu-Silicium S5E8890Pkg PcdTimerFreqOverwrite=26000000; patch Winload ErrataPatchesLib usa 25952256 (0x18C << 16, un'istruzione). 26 MHz confermato, nessuna modifica necessaria all'UEFI.
- microSD automatica: SdAutoMount() in Sd.c (SdDo 12 + 13), chiamata a tick 40 da BringupTest.c; riga `sd_auto` nello schermo. `boot-t89.img`: `sd fs` e `sd census` senza `sd mount` -> ok (hash immagine f19dac2d..., ritorno in TWRP dopo 24 s).
- STATO.md riscritta (vecchia in archivio\STATO-storico-10dic.md).
- exFAT (pomeriggio 10 dic): nucleo C puro `sorgenti\exfat\ExFatCore.h` provato su PC (`strumenti\exfat\prova.py`: 3 immagini mkfs.exfat, 307+785+307 file, frammentati con catena FAT, cluster 4 KB e 128 KB, ASan/UBSan: PASS). Collegamento UEFI `ExFat.c` (Driver Binding su DiskIo + SimpleFileSystem + EFI_FILE_PROTOCOL sola lettura), `boot-t90.img`. Microscheda: GPT con partizione 2 exFAT "EXFTEST" 6 GiB scritta con sdwrite (53 blocchi, 13 MB, verifica ok). Prova sul telefono: census 3 DiskIo/3 BlockIo/2 SFS; hello 0x22 byte ck 32f5e32f; BIG.BIN 4500 MiB letto a 4200 MiB ck 6a086651 (offset > 4 GiB); grande 8 MB ck f251a85c; nome greco ok. Trappola: PowerShell Get-Content/Set-Content senza -Encoding rovina gli script con caratteri non ASCII (il nome greco sulla scheda era mojibake: ha dato NOT_FOUND).
- RAM disk (10 dic, sera): `RamDisk.c` (t91/t92). Bug: `rd load \NOME` apriva la radice (nome vuoto: il backslash si perde fra PowerShell/adb/shell UEFI); con `NOME` o `/NOME` ok. Prova con RAMTEST.IMG 1100 MiB: caricamento 50590 ms, base 0x8bb400000, ck 16 MiB iniziali 080816db, 800..816 MiB 9f73f112, immagine intera 1a3d432e (1 s di calcolo), `rd fs` DATA.BIN 3b9aca00 byte ck 45431154 in 2,6 s. TWRP vede la microSD come mmcblk0 (249737216 settori = totale GPT) e gli UFS come sda..sdd: `sdraw.ps1` scrive 969 MiB in 349 s con verifica md5 (dd di TWRP senza conv=notrunc).

## 10 dicembre 2026 (sera) - ACPI/SMP/boot (t93..t108)
- `pw` (sorgenti\smp\Smp.c): el, gic, ver, feat, aff, on, acpi, pmu, park, wake, boot. t93: EL1, GICv2 confermato, PSCI VERSION -1. Errore mio: `pw on 100` accendeva il core su cui girava l'UEFI -> telefono bloccato (il watchdog lo riporta da solo in UEFI entro ~1 min).
- `pw acpi 0` bloccava l'UEFI: la XSDT aveva la voce 0 a NULL (FADT assente) perche' avevo cambiato il FILE_GUID di AcpiTables.inf; con il GUID 7E374E25-...-C606CD le tabelle sono installate (XSDT 5 voci, checksum 0).
- CPU_ON ok ma lo stub non scriveva: il firmware non passa il context id in x0; contesto passato con la variabile globale SmpCtxVar (adrp+ldr). Dopo: tutti gli 8 core partono (PMU 0x0006000f / 0x2006000f).
- Parcheggio ACPI + patch MADT/FADT a runtime; `pw wake K` collaudato. `pw boot` + S7Hello.efi dal RAM disk: StartImage -> 0x7357. BootManagerMenuApp.efi resetta il telefono.
- ErrataPatchesLib Samsung attivata (patch cntfrq di Winload/kernel); non verificabile senza Windows.

## 10 dicembre 2026 (notte) - primo tentativo con il vero bootmgr (WinPE ARM64)
- ADK + add-on WinPE installati dall'utente; `copype arm64 C:\WinPE_arm64` (senza admin) ha copiato la cartella `media` (il montaggio del WIM e' fallito, non serve). WinPE = **build 28000 (Windows 11 recente): probabilmente richiede ARMv8.1, l'S7 e' v8.0** -> meglio un ADK vecchio (Win10 19041 / Win11 22000).
- Disco di prova: `mkboottest.py C:\WinPE_arm64\media` + `sdraw.ps1` (23 blocchi, 364 MiB, VERIFICA OK) sopra l'inizio di RAMTEST.IMG. `pw boot 2 /EFI/BOOT/BOOTAA64.EFI` carica il vero bootaa64.efi (3,2 MB).
- `pw boot 4 ...` (t109, TPL abbassato ad APPLICATION, tick fermo, watchdog spento): bootmgr parte, nessun disegno sullo schermo, dopo ~12-15 s il telefono si riavvia da solo (adb sparisce e torna). Prima di t109 (TPL_CALLBACK) stesso risultato. Causa NON nota: bootmgr non scrive nulla su GOP/ConOut visibile; serve strumentarlo (log ConOut, o vedere se arriva a leggere boot.wim/BCD).

## 10 dicembre 2026 (notte, ~21:00-22:15) - WINDOWS PE ARM64 PARTE (t110..t116)
- ADK vecchio installato dall'utente: WinPE **10.0.19041.5856** (`C:\WinPE_19041\media`, copype arm64 ok). La vecchia `C:\WinPE_arm64` era 28000. Disco di prova rigenerato (mkboottest + sdraw, verifica OK).
- t109/t110 stesso comportamento con 19041 -> non era la build. Causa trovata in Smp.c/BringupTest.c: `gPwBooting` fa uscire il tick prima di `WdtPet()`, quindi il WDT hardware resettava dopo 12-15 s. t110: il tick accarezza comunque. Foto: logo BGRT + spinner = Windows che carica.
- Strumentazione (t111-t113): gestore eccezioni via EFI_CPU_ARCH_PROTOCOL + gancio ResetSystem + traccia LBA in PMU INFORM4 + gancio ExitBootServices. Scoperto: INFORM5 non scrivibile, **leggere INFORM6 riavvia il telefono**. Risultato `peek 105c0810` = `b0000000`: winload ha chiamato ExitBootServices (nessuna eccezione, nessun reset richiesto).
- Dopo EBS lo schermo diventa blu WinPE con una finestra cmd piccola (due righe). t115/t116: guardiano del watchdog sul core 1 (CPU_ON, pagina Reserved, 300 s), `pw boot c`. Parser di `pw boot` esteso a modi esadecimali (prima solo 0-7: `c` veniva preso per il percorso -> rc -2).
- startnet.cmd/info.cmd dentro boot.wim con `wimlib-imagex update` (wimtools in WSL): seconda finestra cmd con font grande. **Foto leggibile (`vault\prova-winpe-19041-su-s7.png`): Microsoft Windows [Version 10.0.19041.1], Arch ARM64, CPU n. 1, ARMv8 (64-bit) Family 8 Model D03 Revision 4, X:\windows\system32>_** (webcam: usare color 0A, i fondi chiari la abbagliano).
