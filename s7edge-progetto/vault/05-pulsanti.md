# Pulsanti fisici e luci tasti — LUCI RISOLTE (9 dicembre 2026)

## Luci dei tasti capacitivi (Recenti / Indietro): FUNZIONANO (foto j1.jpg, 17:50)
Procedura verificata (TouchKey.c, I2C software, comandi shell `ir`/`iw`):
1. Alimentazione 3,3 V dei tasti = regolatore LDO16 del PMIC s2mpb02: bus hsi2c9 (pin gpd1[4]=SDA gpd1[5]=SCL, blocco GPIO PERIC0
   0x136D0000, banco gpd1 a +0x40), chip addr 0x59, registro 0x2D: valore 0x6C = spento -> scrivere 0xEC (bit 0x80). Attendere 150 ms.
2. Controller ABOV MC96FT16xx: bus gpe5[2]=SDA gpe5[3]=SCL (blocco PERIC1 0x14CC0000, banco gpe5 a +0x20: CON +0x20, DAT +0x24),
   addr 0x20. Lettura reg 0x00 = 00 0f 09 00 (versione/stato). Scrittura reg 0x00: 0x10 luce ON, 0x20 luce OFF.
3. Serve I2C lento con clock stretching (ritardo 60 us per mezzo bit; con 6 us l'indirizzo e' ack ma i byte dopo no).
Da shell: `adb shell "idly 60"`, `adb shell "ir 2 0x20 0 4"`, `adb shell "iw 2 0x20 0 0x10"` (ON), `... 0x20` (OFF).

## Tasti fisici (Volume Su/Giu, Home, Power)
- Gestiti dal fork Mu-Silicium (KeypadDeviceLib, GPIO ALIVE 0x10580000: GPA0[3] vol+, GPA0[4] vol-, GPA0[5] home, GPA2[4] power, attivi bassi).
  NON verificati da me: servono dita (BringupTest: barra rossa/verde/blu/bianca + quadratini contatore). Si possono anche leggere con
  `adb shell "peek 0x10580044 1"` (GPA0 DAT, bit 3,4,5) e `peek 0x10580064 1` (GPA2 DAT bit 4) mentre si premono.
