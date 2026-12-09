# USB / MUIC / I2C — RISOLTO (9 dicembre 2026, ~17:25)

## Risultato
`out\boot-t13.img`: l'UEFI si presenta al PC come dispositivo ADB (VID 04E8 PID 6860, seriale S7EDGEUEFI0001).
`adb devices` lo vede; `adb shell` risponde con i comandi: `peek ADDR [N]`, `poke ADDR VAL`, `dbg`, `recovery`, `download`;
`adb reboot recovery` riporta in TWRP in ~24 s. Script: `usbrun.ps1` (scrive BOOT, riavvia, prova i comandi, torna in TWRP).

## Le tre cause (tutte necessarie)
1. **MUIC MAX77854 chiuso da S-Boot**: CONTROL1 (reg 0x0C, i2c addr 0x25 su hsi2c1) = 0x00. Va scritto 0x49 (USB verso AP).
   Il controller HSI2C hardware (Hsi2c.c) NON ha risposto: ha funzionato l'I2C software sui pin gpd1[2]=SDA gpd1[3]=SCL
   (GPIO PERIC0 0x136D0000, banco gpd1 a +0x40: CON +0x40, DAT +0x44) -> TouchKey.c, funzioni MuicBitRead/MuicBitWrite.
2. **PHY (0x15500000) con clock di riferimento sbagliato**: S-Boot lascia PHYCLKRST=0x80180549 (FSEL 0x2A, riferimento 24 MHz,
   REFCLKSEL=2). Il kernel Samsung per l'8890 (ref 26 MHz, diff-internal) scrive: PORTRESET=1; REFCLKSEL bits3:2=0 e bit4=1;
   FSEL=2; COMMONONN=0; EN_UTMISUSPEND=0; RETENABLEN=1; REF_SSP_EN=1; MPLL_MULT=0x60; REF_CLKDIV2=0; SSC_EN=1;
   PHYREG0(0x14) SSC_REFCLKSEL=0x108, SSC_RANGE=0; PHYPIPE(0x0C) bit4 (PHY_CLOCK_SEL)=1; PHYPARAM0(0x1C) REF_USE_PAD=0;
   scrive PHYCLKRST, attende 10 us, azzera PORTRESET, PHYTEST(0x28) azzera i bit 2 e 3 (power down), attende 500 us.
   Poi HS tune su PHYPARAM0: TXVREF=0xB, TXRISE=3, TXRES=2, PREEMPAMP=3, FSLS=3, SQRX=7, OTG=4; LINKSYSTEM FLADJ=0x20.
   Prima di tutto: PMU 0x105C0704 |= 1 (isolamento), PHYRESUME q-channel (bit 13,12,11,10 on, bit 9 off, poi bit 9 on),
   PHYUTMI: azzerare FORCESLEEP/FORCESUSPEND/DM/DP pulldown/DRVVBUS, impostare OTGDISABLE. (Tutto in UsbGadget.c, UsbGadgetInit.)
   Sintomo della causa: eventi connect-done e reset, ma SOFFN (DSTS bit 16:3) sempre 0 e nessun SETUP.
3. DWC3: sequenza del kernel (STARTCFG, XFERCFG, SETEPCONFIG ep0/ep1, DALEPENA, TRB setup, DEVTEN, RUN_STOP); a ogni CONNECT_DONE
   rifare STARTCFG/XFERCFG/SETEPCONFIG e ripartire con il TRB di setup.

## Debug
- Dopo un riavvio dalle immagini di prova, nuove schermate a cifre (vedi 10-ricette.md). Per vedere dal PC senza foto: `adb shell dbg`.
## Prossimo
- Trasferimento dati grandi (oggi solo peek/poke a parole): implementare `exec:`/sync per caricare file in RAM.

## TRASFERIMENTO DATI: FUNZIONA (boot-t17.img, 18:00)
- `adb push file /ram/0xINDIRIZZO` scrive nella RAM del telefono; `adb pull /ram/0xINDIRIZZO/0xLUNGHEZZA file` rilegge.
  Verificato: 256 KB a 0x8E0000000, hash identico (push 130 KB/s, pull 187 KB/s; driver a polling 1 ms, ack per ogni WRTE da 4 KB).
  Implementazione: servizio `sync:` minimale (STAT/SEND/DATA/DONE/RECV) in UsbGadget.c; i percorsi non /ram/ restituiscono stat vuoto.
- Shell (`adb shell CMD`): peek ADDR [N], poke ADDR VAL, dbg, fps, ir BUS ADDR REG [N], iw BUS ADDR REG VAL, idly US, recovery, download.
  `adb reboot recovery` e `adb reboot download` funzionano (PMU INFORM3 + SWRESET).
- RAM utilizzabile per payload: regione "RAM Partition" 0x880000000-0x900000000 (2 GB, memory map). Non usare l'heap UEFI 0xB1440000-0xBFF40000.
- Script: usbrun.ps1/usbrun3.ps1 (flash + comandi shell + foto), usbpush.ps1 (push/pull con confronto hash).
- Limite attuale: velocita' ~150 KB/s. Miglioramenti possibili: UsbPoll piu' rapido, TRB multipli, aumentare maxdata a 64 KB.
