# Storage: UFS (RISOLTO in sola lettura) e microSD (da fare)

## UFS: FUNZIONA (read-only), verificato 9 dicembre 2026 ~18:30 con boot-t24.img
Verifica: 1 MB della partizione BOOT letto da UFS == primo MB del file scritto (sha256 390c4376...).
Comandi da `adb shell` (numeri in ESADECIMALE: 10240 decimale = 0x2800):
  ufs init | ufs ssu 1 | ufs v 2 | ufs cap LUN | ufs rd LUN LBA BLOCCHI   (BLOCCHI di 4096 byte, max 256 = 1 MB)
Il dato finisce in RAM all'indirizzo stampato da `ufs init` (4a colonna; CAMBIA a ogni avvio): poi
`adb pull /ram/0xADDR/0xLUNGHEZZA file`. Script: `usbufs.ps1 -Image boot-t45.img -Lun 0 -Lba 0x2800 -Blocks 256 -Out f.bin`.

### Fatti verificati
- S-Boot lascia il controller ACCESO e il link attivo (HCE=1, HCS=0x10f, UTRL a 0xEF002000, UTRLRSR=1, NEXUS_TYPE=0xFFFF,
  DATA_REORDER=0xA, TXPRDT/RXPRDT=0xC, AXI burst 0xF): NON serve ripetere la init PHY/UniPro. (Su Linux ieri era servita perche' il kernel
  fa il reset del controller.) L'ultimo comando di S-Boot e' START STOP UNIT con power condition 3 (dispositivo addormentato) alla W-LUN 0xD0.
- Per svegliarlo: START STOP UNIT alla W-LUN 0xD0 con byte4 = 0x10 (power condition 1 = Active). Funziona.
- Il controller Exynos ha il quirk UFSHCI_QUIRK_BROKEN_DWORD_UTRD: nel UTRD offset e lunghezze sono in BYTE:
  DW0 = 0x01000000 (INT) | 0x04000000 se dispositivo->host; DW2 = 0x0F; DW4/5 = base UCD (almeno 128 B allineata);
  DW6 = (offset risposta <<16) | lunghezza risposta = (0x200<<16)|0x200; DW7 = (offset PRDT <<16) | (voci * 16) con PRDT a +0x400.
  UCD: command UPIU a +0, response UPIU a +0x200, PRDT a +0x400. Voce PRDT = 16 byte: DBA lo, DBA hi, 0, (byte-1) con MAX 4096 byte per voce
  => una voce ogni 4 KB (letture di N blocchi = N voci). Command UPIU: byte0 0x01, byte1 0x40 se lettura, byte2 LUN, byte12..15 lunghezza attesa
  (big endian), CDB da byte 16. Risposta: byte6 = response, byte7 = SCSI status, sense a +34.
  (Con layout in dword come Linux generico il comando "riesce" ma i dati non arrivano. Stride PRDT 128 B (FMP) NON va.)
- Blocchi da 4096 byte. LUN: 0 (utente, ~32 GB: ultimo LBA 0x7723FF), 1 e 2 (4 MB ciascuna = BOTA0/BOTA1), 3 (8 MB), LUN 4-7 non esistono.
- GPT su LUN 0 (LBA 1 = "EFI PART", voci da LBA 2), blocchi da 4 KB. Partizioni (LBA decimali):
  1 BOTA0 1024-2047 | 2 BOTA1 2048-3071 | 3 EFS 3072-8191 | 4 PARAM 8192-10239 | 5 BOOT 10240-20479 (40 MB) | 6 RECOVERY 20480-32255 |
  7 OTA 32256-34303 | 8 RADIO 34304-45055 | 9 TOMBSTONES | 10 DNT | 11 PERSISTENT | 12 STEADY | 13 PERSDATA 45824-48127 |
  14 SYSTEM 48128-1148927 (4300 MB) | 15 CACHE 1148928-1200127 | 16 HIDDEN 1200128-1225727 | 17 CP_DEBUG | 18 USERDATA 1227008-7806207 (25,7 GB).
- ATTENZIONE: il driver NON invia mai comandi di scrittura (solo SSU, TUR, READ CAPACITY, READ(10)).

## microSD: IN CORSO, bloccata sull'alimentazione dei pad (9 dicembre 2026, ~19:00)
Driver scritto (Sd.c, comandi `adb shell sd pwr DIV | sd init | sd rd LBA | sd cmd IDX ARG FLAGS`, immagine out\\boot-t31.img):
- Controller dwmmc2 a 0x15740000: registri leggibili, VERID 0x5342270a (FIFO a +0x200), HCON 0x08e42541. Il clock CIU gira (il comando di
  aggiornamento clock completa). Pin gpj0[0..6] (blocco GPIO FSYS1 0x15690000) GIA' in funzione 2 (SD) da S-Boot. Carta presente (gpa1[5]=0).
- Card VDD: rail s2mpb02 reg 0x2F (bus gpd1[4]/[5], addr 0x59): S-Boot lo lascia a 0x58 (spento); scrivere 0xD8 lo accende (fatto). gpa3[7]
  (vmmc-gpio) portato alto (CON 0x10580060 bit 31:28 = 1, DAT 0x10580064 bit 7).
- `sd init`: CMD0 parte (rc 0), CMD8 -> timeout (nessuna risposta). Causa piu' probabile [IPOTESI]: manca il rail dei PAD SD (IO 2.8 V) = PMIC principale
  s2mps16 (addr 0x66, bus hsi2c0 0x10550000, pin gpd1[0]=SDA gpd1[1]=SCL), registro 0x3B = 0xE8 (valore noto da Linux di ieri, ml-init).
- Il PMIC principale NON risponde: I2C software (anche a 10 bit e 7 bit 0x33) = nessun ack; il mio driver HSI2C hardware (Hsi2c.c) fallisce
  ANCHE sul MUIC (bus 0x13650000, dove l'I2C software funziona) => bug nel mio driver hardware (la fase di scrittura non completa: INT_STATUS e
  TRANS_STATUS restano 0, FIFO TX si svuota). In TWRP (kernel vendor, bus i2c-9 = 10550000) `i2ctool 9 0x66 r 0x3b` da' "Remote I/O error"
  in lettura: probabilmente indirizzamento a 10 bit (dtsi: ten-bit-address) e/o bus gestito dall'APM.
- S-Boot azzera i rail a ogni avvio (card rail letto 0x58 nell'UEFI anche se in TWRP e' 0xD8): non si puo' accendere da TWRP.
### Prossimi passi possibili
1. Far funzionare Hsi2c.c confrontando riga per riga con exynos5_i2c_xfer_msg del kernel 3.18 (e provare HS mode / ten-bit sul bus 0x10550000).
2. Poi scrivere reg 0x3B = 0xE8 sul PMIC 0x66, ripetere sd pwr/init, provare divisori diversi (sd pwr 0xFF), CLKSEL (0x9C).
3. Lettura blocco: Op 2 di SdDo gia' scritto (CMD17 + FIFO PIO), mai provato.


(Nota 9 dic sera: le immagini di prova vecchie (t13, t17, t24, t31, t41...) sono state cancellate; restano out\boot-t44.img, boot-t45.img (con UFS+microSD, usare queste), boot-t38.img e il backup boot-prima-uefi.img.)


## microSD (aggiornamento 10 dic 2026 notte) - vedi STATO.md per la sequenza completa
Lettura DMA 22,5 MB/s (bypass SMU/MPS + SMC FMP_SECURITY), scrittura DMA a 1 bit ~6 MB/s (4 bit: bug aperto), Block IO UEFI lettura/scrittura, scheda GPT+FAT32 "S7DEV" letta e scritta
attraverso DiskIo/Partition/Fat del firmware. Strumenti: mkcard.py, sdwrite.ps1; patch-disk.py aggiunge lo stack dischi/FAT all'immagine di prova.

## UFS velocita' (10 dic 2026): ~480 MiB/s in lettura nell'UEFI (bench verificato con checksum). Vedi STATO.md.

## exFAT (10 dic 2026, boot-t90.img)
Driver sola lettura in `sorgenti\exfat\`. Come funziona: `ExFatDriverInit` (chiamata dall'entry point) installa un EFI_DRIVER_BINDING su un handle nuovo; Supported() apre DiskIo BY_DRIVER, legge il settore 0 e controlla "EXFAT   " + zeri 11..63 + 0xAA55; Start() monta (ExfMount) e installa SimpleFileSystem sullo stesso handle della partizione. Va agganciato con ConnectController (il `sd connect` o l'auto-mount a tick 40 lo fanno gia'). Nucleo: FAT letta a pezzi da 4 KB con cache, file NoFatChain = cluster contigui senza toccare la FAT, letture unite in un solo ReadDisk fino a 4 MiB di cluster contigui, cursore sulla catena per letture sequenziali, cache di un cluster per le directory, tabella maiuscole letta dalla voce 0x82 (confronto nomi senza distinzione). Limiti: sola lettura, FreeSpace=0 nel FileSystemInfo, nessun TexFAT/ACL. Prova: `strumenti\exfat\prova.py` (PC) e `sd xt` (telefono).
