# Touchscreen dell'S7 edge (11 dic 2026) - misure fatte da TWRP, sola lettura

Fonte: device tree del kernel di TWRP (`/proc/device-tree`, `adb shell`), nessuna scrittura.
- IC: **Samsung sec_ts** (driver `sec_ts`, `compatible = sec,sec_ts`). Esiste anche un nodo STM `fts_touch` (@0x49) ma e' l'altra variante di pannello: su questo telefono e' legato sec_ts a **0x48**.
- Bus: **hsi2c@14E10000** (Linux `i2c-4`), interrupt SPI 0x1b8; pin bus dal DT: `gpio_sda` = gpf1[0], `gpio_scl` = gpf1[1]. Il banco **gpf1** e' l'unico del blocco `pinctrl@14CE0000` (reg 0x1000), quindi CON = 0x14CE0000, DAT = 0x14CE0004.
- Interrupt del touch: `sec,irq_gpio` = gpa1[0] (phandle 0x3e = banco gpa1 di pinctrl@10580000 ALIVE: CON 0x10580020, DAT 0x10580024), `sec,irq_type` = 0x2008 (basso, a livello). `sec,tspid_gpio` = gpe7[1] (distingue sec_ts da STM).
- Alimentazioni (regolatori s2mps16, indirizzo 0x66): **tsp_io = LDO32 (1,85 V)**, **tsp_avdd = LDO33 (3,3 V)**. Registri di controllo (da `s2mps16.h`: L25CTRL=0x55 ... L30=0x5A, L31=0x5B): LDO32 = **0x5C**, LDO33 = **0x5D** (da verificare; in TWRP sono "enabled"). Non letti da me: `i2ctool 9 0x33` da TWRP da' "Remote I/O error".
- Coordinate: `sec,max_coords` = 4095 x 4095 (0xFFF), `sec,num_lines` = 28 x 16, firmware `tsp_sec/hero2la.bin`, progetto HERO2 G935.
- Letture dal vivo da TWRP con `i2ctool 4 0x48 r REG N` (sola lettura; il kernel e' il proprietario del bus): reg 0x52 (ID) = `ac a5 52`, reg 0x55 (boot status) = `0x20` (modalita' applicazione), reg 0xAF = `ff ff ff ff`. Quindi l'IC risponde ed e' in app mode.
- Protocollo sec_ts (da memoria del driver Samsung S6SY761X, NON verificato su questo telefono): 0x10 sense on, 0x11 sense off, 0x60 legge UN evento da 8 byte, 0x61 legge tutti, 0x62 svuota la pila; evento coordinata: b0 = eid(2) | tid(4)<<2 | tchsta(2)<<6 (eid 0; tchsta 1 press, 2 move, 3 release), b1 = x[11:4], b2 = y[11:4], b3 = y[3:0] / x[3:0] (ordine dei nibble da verificare).

## Cosa e' pronto
- **UEFI**: nuovo bus 5 nello shell (`ir 5 0x48 0x52 3`): I2C a bit-bang su gpf1[0]/[1] (TouchKey.c). Immagine **out\boot-t123.img** (contiene anche il DSDT con `TCH0`, HID `SMSG0003`, risorsa 0x14CE0000). NON provata sul telefono.
- **Windows**: `sorgenti\wintouch\s7touch.c/.inf` (KMDF + VHF, digitizer a un contatto, thread di sistema che interroga 0x60 ogni 8 ms, contatori nel registro `Z_T*`): compila (`build\build-wintouch.sh` -> out\winufs\s7touch.sys), mai eseguito. Test: `strumenti\ramdisk\keytest.cmd` mostra i contatori. **Serve un dito sul telefono.**
- Rischi noti: i rail tsp potrebbero essere spenti da S-Boot/UEFI (nessun driver li accende); ordine dei nibble x/y e numerazione tid da verificare; il bit-bang gira a ~100 kHz (5 us per mezza onda).
