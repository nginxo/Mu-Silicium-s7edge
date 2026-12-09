# STATO (9 dicembre 2026, sera) â€” LEGGERE PER PRIMO, poi vault\00-INDICE.md

## NUOVO (10 dic): AUDIO UEFI - codec CS47L91 acceso, TONO UDITO dall'auricolare (boot-t80.img, `adb shell aud beep`)
Altoparlante principale: MAX98506 su AIF4 (I2S) del codec; i pin AIF4 (GPIO27-30 del codec) vanno messi sulla funzione audio (0x2000/0x6000), come nel dtsi: vedi vault\06-audio.md (correzione 10 dic notte, boot-t88.img).
`adb shell aud init / id / clk 0 / tone 1 / tone 0 / off` (dettagli e registri in vault\06-audio.md). Ottenuto: ID codec 0x6364 via SPI bit-bang, FLL1 agganciato da 26 MHz (clock AP via PMU_DEBUG),
SYSCLK 98,304 MHz, 48 kHz, uscita OUT3L attiva con tono. **Volume massimo 20% imposto dal codice** (DAC 0x64 = -14 dB; `aud wr` rifiuta 0x400-0x47F).
Da fare: confermare con l'orecchio che dall'auricolare esce 1 kHz; altoparlante principale (amp esterno su SPKDAT1); riproduzione di dati veri (I2S/ABOX dall'AP); driver Windows (non esiste, Windows non parte).

## NUOVO (9 dic, sera): SCHERMO DI DEBUG A TESTO (boot-t71.img = ULTIMA; sostituisce le cifre a 7 segmenti)
Solo righe `nome: valore` (nome = registro/campo, valore grezzo + al massimo una decodifica breve tipo `RUN ok`, `speed HS`), niente frasi: SYS, USB, DISPLAY, KEYS, TOUCHKEY LED. Sorgenti: `sorgenti\piattaforma\BringupTest.c` + `DbgFont.h`
(generato da `build\gen-font.py`); build-sd.sh li copia in WSL con `build\patch\patch-menu.py`. Versione vecchia: `archivio\piattaforma-vecchi\`.
- Il testo e' un documento unico, a capo automatico, mostrato a schermate. Vol Giu/Su = schermata dopo/prima; Power = dimensione testo 3/4/6 (TASTI NON ANCORA PROVATI CON LE DITA).
- Da PC: `adb shell "page N"` (schermata N, da 1; numeri in esadecimale come gli altri comandi) e `adb shell "scale N"` (3..8).
- PER LEGGERE CON LA WEBCAM: `scale 6` (a scala 3-4 le aste sono piu' sottili di 1 pixel nella foto e non si leggono; a scala 6 si legge, un po' sfocato).
  Esempio: `.\strumenti\telefono\usbrun3.ps1 -Image boot-t71.img -Settle 14 -Commands "scale 6;wait 2;page 1;wait 2.5;photo;page 2;wait 2.5;photo"` (a scala 6 sono 2 schermate).
  `wait N` (secondi) e' un comando nuovo di usbrun3.ps1: serve perche' dopo `page`/`scale` le righe si ridisegnano a gruppi di 14 per tick (0,2 s).
- Il BDS cancella lo schermo dopo l'avvio: per questo ogni 2 s tutte le righe vengono ridisegnate (senza, restavano solo le righe che cambiano).
- Verificato in foto (scala 6): USB init A0000004 OK, HS 480 Mbit/s, collegamento ON, controller in funzione, MUIC CONTROL1 scritto e riletto 0x49,
  messaggi ADB contati, luci tasti accese 20-30 s poi spente (icone viste accese/spente), cntfrq_el0 = 0 (VUOTO, conferma l'errata).
  Il conteggio per secondo di tick (cntpct) sembra ~26.000.000 (cifre sfocate nella foto, da rileggere): sosterrebbe 26 MHz per Windows (TODO 1.3), ma e' una stima basata sul timer UEFI stesso.
- Limite: una riga lunga puo' spezzarsi tra due schermate (la seconda parte compare senza nome).

## Mappa della cartella (riordinata 10 dic 2026) - vedi anche TODO.md per le cose da fare
- `sorgenti\` driver (una cartella ciascuno): sd\Sd.c, ufs\Ufs.c, usb\UsbGadget.c, touchkey\TouchKey.c, i2c\Hsi2c.c; piattaforma\ = copia di riserva dei file che vivono solo in WSL.
- `build\` build-sd.sh (usa build\patch\*.py), build-bringup.sh, dedupe-mm.py. Lancio: `wsl -d Ubuntu -u root -- bash ".../build/build-sd.sh" boot-tNN.img` (nome NUOVO).
  Dopo ogni build la mappa di memoria deve avere 27 voci.
- `strumenti\telefono\` usbrun3.ps1 (flash+comandi+foto), sdwrite.ps1, usbufs.ps1, usbwatch.ps1; `strumenti\scheda\mkcard.py`; `strumenti\webcam\` (webcam_viewer.py + snap.ps1); `strumenti\twrp\` binari per TWRP.
- `out\`: boot-prima-uefi.img (BACKUP del boot originale, NON cancellare), boot-t38 (vecchia buona), boot-t66 (ULTIMA, usare questa).
- `vault\` note estese (00-INDICE.md), `archivio\` vecchi script/patch, `TODO.md` lista di cose da sistemare/aggiungere.
- Esempio: `.\strumenti\telefono\usbrun3.ps1 -Image boot-t66.img -Settle 12 -Commands "sd mount;sd fs"`

## RISOLTO (9 dic, ~21:00): causa dei blocchi sul logo = MAPPA DI MEMORIA CON VOCI DUPLICATE
patch-sd.py aggiungeva a MemoryMapLib.c le stesse voci (SDMMC2, PMU2, CMU FSYS0/1...) a OGNI build-sd.sh (il controllo "esiste gia'" non
trovava il nome perche' nel file e' riempito di spazi): 168 voci, fino a 25 copie => UEFI si pianta prima di disegnare. t39-t43 erano tutte
colpite; t38 era stata compilata con poche voci. Corretto il controllo (regex) + build\dedupe-mm.py (27 voci uniche). boot-t44.img = BUONA,
provata 2 volte di fila (UEFI in 10 s, ritorno in TWRP in 24 s). Usare t44 (o nuove build da build-sd.sh: ora sicure).
Se dopo una build il telefono si pianta sul logo: controllare `grep -c AddDev` su MemoryMapLib.c (deve restare 27 voci, non crescere).
Strumenti nuovi: webcam_viewer.py (finestra live + lampo ACQUISIZIONE) e snap.ps1 (foto tramite il visualizzatore; usbrun3 "photo" lo usa).
L'ipotesi "pin PMIC sporchi" sotto NON e' provata (t38 usava l'I2C PMIC senza ripristino e ripartiva bene), t44 ripristina comunque.

## microSD: LETTURA FUNZIONA (9 dic ~22:30, boot-t46.img, `archivio\script-vecchi\sdread.ps1 -Image boot-t46.img -Lbas 2,2048`)
Verificato: LBA 2 = superblocco ext4 (magic EF53, volume "pmOS_sd", 256000 inode, blocchi da 4 KB) = la scheda di postmarketOS (rootfs scritto senza tabella
partizioni, quindi LBA 0/1 = zeri). Letture ripetute identiche. Sequenza: rail ON (iw 1 0x59 0x2f 0xd8; iw 3 0x66 0x3b 0xe8), sd pwr 0xfa, sd init, sd rd LBA, sd fifo 0x200 0x80.
LA CHIAVE: FIFO dwmmc LARGO 64 BIT; una voce (8 byte) esce dal FIFO solo quando si legge la parola ALTA: leggere 0x200 (bassa) POI 0x204 (alta).
Letture a 32 bit solo su 0x200 non svuotavano mai il FIFO (zeri o 0x81a4 ripetuto); MmioRead64 non svuota. 64 voci = 1 blocco. Il FIFO e' vuoto quando STATUS (0x48) = 0x8d06.
## microSD VELOCE (9 dic ~23:30, boot-t51.img): 4 bit + high speed 50 MHz, 8,7 MB/s in lettura PIO, dati identici a tutte le velocita'
Comandi nuovi (adb shell sd ...; i numeri sono ESADECIMALI): info (capacita' dal CSD: 0x1dc56 MB = 119 GiB), bus (ACMD6, 4 bit), hs (CMD6 high-speed, ok se 2o valore=1),
clk DIV (clock scheda = CIU/(2*DIV)), bench LBA BLOCCHI (CMD18 + auto-stop; risposta: us, checksum, voci, RINTSTS). Il tempo e' calibrato con Stall() (verificato col cronometro del PC).
SEQUENZA VELOCE: poke 0x10570480 0 (CMU_TOP DIV_SCLK_FSYS1_MMC2: S-Boot lo lascia a 0xf = /16 => CIU 12,5 MHz; a 0 => 200 MHz) PRIMA di accendere la scheda;
poi rail ON, sd pwr 0xfa, sd init, sd bus, sd clk 4, sd hs, sd clk 2. A fine prova poke 0x10570480 0xf e rail OFF.
Con PIO il limite era 8,7 MB/s; con IDMAC (vedi sotto) 22,5 MB/s.
## UFS: velocita' MISURATA (10 dic ~03:30): lettura ~480 MiB/s (~500 MB/s), come Linux (517 MB/s)
`ufs init; ufs ssu 1; ufs v 2; ufs cap 0; ufs bench LUN LBA BLOCCHI` (sola lettura, NUMERI IN ESADECIMALE: BOOT = LBA 0x2800, 0x2800 blocchi da 4 KB = 40 MiB).
Checksum verificati contro il file sul PC (primo MB db510750, 40 MB f6a75329). 40 MiB in 83,5 ms; 1 MiB in 3,7 ms. Serve `ufs v 2` (layout a dword), altrimenti i dati non arrivano (0xAA).
Dopo un blocco il controller resta in errore fatale (OCS=7): serve riavviare l'UEFI.

## microSD: LETTURA 22,5 MB/s + SCRITTURA + DISCO UEFI CON GPT/FAT32 (10 dic 2026 ~02:30, boot-t65.img = ULTIMA)
L'utente ha AUTORIZZATO scrittura e formattazione della microSD (scheda di sviluppo; mai UFS/EFS). Scheda formattata da noi: GPT, partizione 1 "S7DEV" FAT32 16 GiB
(LBA 2048..33556479, cluster 8 KB), con README.TXT e TEST.TXT. Strumenti: `strumenti\scheda\mkcard.py` (WSL: sgdisk + mkfs.fat -> piano in sd-plan\), `strumenti\telefono\sdwrite.ps1` (scrive il piano con
`sd wr` e verifica tutto). Telefono in TWRP con boot >= t60.
SEQUENZA SUL TELEFONO (adb shell sd ..., numeri in ESADECIMALE): `sd mount` (bring-up + Block IO) -> [`sd wen 1` se serve scrivere] -> `sd connect` (il firmware crea la partizione
e monta il FAT: ORDINE IMPORTANTE, wen 1 PRIMA di connect, altrimenti la partizione resta in sola lettura) -> `sd fs` (legge README.TXT del volume S7DEV) / `sd fw` (crea TEST.TXT via FAT del firmware).
Diagnostica: `sd census` (driver binding, DiskIo, BlockIo, SFS), `sd probe`, `sd state`, `sd dcfg`, `sd wen 2` (ignora errori dati in scrittura), `sd mount FLAGS` (1=bus 1 bit, 2=no HS, 4=clock lento).
SCRITTURA: IDMAC in scrittura (CMD25) ok SOLO a 1 BIT. A 4 bit la scrittura da' DCRC+EBE (anche a 400 kHz e con 1 blocco; pad, drive, pull-up, CLKSEL provati: nessun effetto) =>
il driver porta scheda+controller a 1 bit (ACMD6 + CTYPE) per ogni scrittura e poi torna a 4 bit. Scrittura ~6 MB/s, lettura 22,5 MB/s. BUG APERTO (vedi vault\11-da-testare.md).
FIFOTH corretto = 0x401F0020 (burst 32; con 64 il DMA in scrittura va in underrun).
STACK FIRMWARE: DiskIo/Partition/EnglishDxe/Fat erano nell'immagine SOLO con UNIXNU_PAYLOAD=1: `build\patch\patch-disk.py` (in build-sd.sh) li aggiunge sempre a DXE.inc. Senza, census = 0 DiskIo.
Verificato: persistenza dopo riavvio (checksum PC), GPT riconosciuta, FAT letta e scritta dal firmware, directory radice con README.TXT e TEST.TXT.
Il flag dei fine riga: gli script .sh/.py letti da WSL vanno salvati con LF (da Python su Windows usare open(...,'wb') o newline='\n').
## IDMAC (DMA interno): RISOLTO (10 dic ~01:00, boot-t57.img = ULTIMA) -> 22,5 MB/s in lettura, come Android
CAUSA: la memoria-protezione (SMU/MPS) del controller era chiusa (MPSCTRL0=0): le scritture del DMA venivano scartate (buffer a zero, IDMAC fermo dopo 8-16 byte).
RIMEDIO (copiato dal kernel vendor dw_mci_exynos_cfg_smu): SMC(0xC2001810, 8, 0x15741000, 0) [FMP_SECURITY, EMMC2_FMP, DESC_OFF], poi MPSBEGIN0 (0x15741200)=0,
MPSEND0 (0x15741204)=0xFFFFFFFF, MPSCTRL0 (0x1574120C)=0xF1 (bypass), e HS400_DQS_EN (0x180) |= 0x80 (AXI non-blocking write). Ripristinati al riavvio.
Resto della configurazione IDMAC: descrittori 64 bit (32 B), CTRL |= USE_IDMAC|DMA_ENABLE, BMOD=0x82, FIFOTH=0x503F0020, DBADDRL/U=0x88/0x8C, PLDMND=1; cache: dc cvac sui descrittori, dc civac sul buffer.
Comandi: `sd smu`, `sd dbench LBA BLOCCHI` (hex; checksum uguale a quello PIO: 16 blocchi=140429ae, 0x2000 blocchi da LBA 0x2048=6bbf234b), `sd dread`, `sd state`, `sd dcfg`.
`sd mount` ora include SMU e Block IO usa il DMA (ripiego su PIO se errore). Provato 2 giri di fila: ok.
Su Linux (cartella PostmarketOS) la microSD andava a 50 MHz / 22 MB/s con IDMAC e fix TMOUT esteso (patch 0001-mmc-dw_mmc-exynos-extended-data-timeout).
Nota: sd-dump\ contiene i blocchi letti di prova; esiste per errore anche C:\sd-dump2 (cartella da cancellare a mano).

## (storico, superato) Il telefono era fermo sul logo SAMSUNG. Reset a mano:
Volume Giu + Power finche' si spegne, poi subito Volume Su + Home + Power per entrare in TWRP.
Poi: da PowerShell, con la cartella del progetto:
  & ".\usbrun3.ps1" -Image boot-t41.img -Settle 12 -Commands "idly 30;ir 3 0x66 0x3b 1"
Se parte (UEFI visto via adb) rifare lo STESSO comando una seconda volta di fila (telefono tornato in TWRP da solo): serve a
verificare che il ciclo non si blocchi piu'.

## PERCHE' S-BOOT SI BLOCCA (ipotesi piu' forte, da verificare con t41)
Dopo che l'UEFI usa l'I2C software sui pin del PMIC (etc0, GPIO CCORE 0x105A0000) i registri dei pin restano in modalita' GPIO attraverso il
riavvio: al boot successivo S-Boot non riesce a parlare col PMIC e si pianta sul logo. Anche gpa3[7] (card power) e i rail SD possono restare.
boot-t41.img ripristina i pin (PinsRestore, SdPinRestore) e i rail (SdRailsOff) prima di ogni riavvio (adb reboot recovery, auto-reboot).
Un blocco dell'UEFI (watchdog) NON ripristina i pin: evitare comandi che bloccano. Se un'immagine si pianta sul logo, serve il reset manuale.
Immagini: boot-t38.img (ultima provata OK, ma NON ripristina i pin), boot-t40/t39 (si piantano al boot successivo), boot-t41 = da provare.

## COSA FUNZIONA (verificato)
USB+adb+push/pull RAM, adb reboot recovery, UFS in lettura (GPT, 1 MB BOOT identico), luci tasti capacitivi, fps display misurati (30, 42 senza bit 12).
## microSD (in corso, vault\03-storage.md)
Scoperte chiave: il PMIC principale e' sul controller hsi2c_15 0x10550000 con pin etc0[0]=SDA etc0[1]=SCL (GPIO CCORE 0x105A0000 CON/DAT +0/+4),
addr 0x66: I2C SOFTWARE bus 3 funziona (`ir 3 0x66 0x3b 1` legge 0x00 = rail IO SD spento). Sequenza che inizializza la scheda (OCR c0ff8000, SanDisk):
  idly 30; iw 1 0x59 0x2f 0x58; iw 3 0x66 0x3b 0xe8; iw 1 0x59 0x2f 0xd8; sd pwr 0xfa; sd init
Lettura blocco: `sd rd LBA` poi `sd fifo 0x200 128` (nuovo in t39+, mai provato): il vecchio `sd rd` restituiva 128 parole a zero e il comando
dopo falliva (carta lasciata con trasferimento a meta'): leggere il FIFO solo dopo RINTSTS RXDR/DTO; FIFO 64 parole (serve drenare a meta' blocco).
Controllare anche CLKSEL (0x9C) e FIFOTH. Alla fine SEMPRE spegnere rail: `iw 3 0x66 0x3b 0x00; iw 1 0x59 0x2f 0x58` (t41 lo fa da solo al reboot).
Il controller HSI2C hardware (Hsi2c.c) NON funziona ancora (RUN si azzera, nessuno stato): non serve piu' se si usa l'I2C software.
## ATTENZIONE: non leggere CMU_FSYS1 0x156E0608 e non fare peek su indirizzi non mappati (blocca l'UEFI).
## Regole: solo BOOT scrivibile; mai comandi di scrittura su UFS; backup boot di prima in out\boot-prima-uefi.img. L'utente vuole attese BREVI (timeout 30-60 s).


## Checklist dell'utente: situazione
1. USB e trasferimento dati: FATTO. `adb devices` vede l'UEFI; `adb shell peek/poke/dbg/fps/ir/iw`; `adb reboot recovery`;
   `adb push/pull` verso la RAM (/ram/0xADDR, hash verificato). Immagine: out\boot-t17.img. Dettagli: vault\02-usb.md.
2. UFS: FATTO in sola lettura (ho riletto 1 MB della partizione BOOT identico, e la tabella GPT). Comandi `ufs ...` da adb shell, vedi vault\03-storage.md. Immagine out\boot-t24.img. microSD: non fatto.
3. Display: misurato. Il pannello e' a 30 fps per un bit lasciato da S-Boot (HW_SW_TRIG bit 12): togliendolo 42 fps. 60 fps richiedono clock (vault\04).
4. Tasti: luci Recenti/Indietro FUNZIONANO (vault\05). Tasti fisici: gestiti dal fork, da provare con le dita.
5. Audio: solo analisi (vault\06).


**Traguardi:** UEFI Mu-Silicium gira sull'S7 edge (SM-G935F, rev 9, bootloader G935FXXU8EVH2). Riavvio automatico in
TWRP dall'UEFI (registri PMU) funziona. Debug a schermo con cifre a 7 segmenti, lette con la webcam (ffmpeg).

**Bloccato / in corso:**
- [RISOLTO 17:25, vedi vault\02-usb.md] USB: ora adb funziona con l'UEFI (immagine out\boot-t13.img, script usbrun.ps1).
  (storico:) il PC non vedeva nulla perche' il MUIC MAX77854 non instrada D+/D-
  (S-Boot lo lascia aperto: confermato dalle note di ieri, `usbswitch`: scrivere CONTROL1=0x49 a MUIC 0x25 su hsi2c_1).
  Fix scritto (Hsi2c.c + riserva bit-bang in TouchKey.c), compilato in `out\boot-t6.img`, NON ancora provato sul telefono.
- Watchdog: serve una rete di sicurezza contro i blocchi. Prova misurata in corso (boot-wdt1.img, blocco al tick 75);
  prima osservazione: il telefono e' tornato in TWRP da solo dopo ~7-10 min. Se confermato, boot-t6 ha timeout corto (~20 s).

**Immagini pronte (out\):** boot-t6.img = tutto insieme (watchdog corto, MUIC+USB+shell adb, test fps display al tick 70,
luci tasti capacitivi ON al tick 110 e OFF al 140, riavvio in TWRP al tick 600 = 120 s). boot-usb9.img = ultima sicura.

**Cosa succede dopo la prova di boot-t6 (leggere le foto):** vedi vault\10-ricette.md (mappa delle 24 righe di debug).
Poi, se USB va: `usbtest.ps1` (adb devices, adb shell dbg/peek/poke/recovery/download).

**Checklist dell'utente:** 1 USB (fix pronto) / 2 UFS+microSD (non fatto: UFS richiede init completa, vedi vault\03) /
3 display fps (test pronto) / 4 tasti+luci (luci pronte, tasti gia' nel fork) / 5 audio (solo analisi, vault\06).

**ATTENZIONE telefono:** in BOOT c'e' un UEFI di prova (che riavvia in TWRP da solo). Android/pmOS non partono finche'
non si rimette un boot normale: `out\boot-prima-uefi.img` (comandi in vault\10-ricette.md).
Mai toccare EFS, CPEFS, modem, bootloader. Si scrive solo BOOT.

