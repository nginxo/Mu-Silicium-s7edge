# sorgenti/ (driver scritti da noi, copie "master")
Una cartella per driver. Le patch in `build\patch\` le copiano nell'albero WSL (`/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/`) prima di ogni build.
- `sd\Sd.c`        microSD: dwmmc2, IDMAC, SMU, Block IO, scrittura, file system (comandi `sd ...`)
- `ufs\Ufs.c`      UFS in sola lettura + benchmark (comandi `ufs ...`)
- `usb\UsbGadget.c` USB gadget ADB + shell dei comandi (peek, poke, sd, ufs, ir, iw, ...)
- `touchkey\TouchKey.c` I2C software (bit-bang), luci dei tasti, MUIC, riavvio con ripristino pin/rail
- `i2c\Hsi2c.c`    driver I2C hardware (NON funziona: si usa il software)
- `piattaforma\`   copia statica dei file che vivono solo in WSL (BringupTest.c, MemoryMapLib.c, DXE.inc, .inf, .dsc, .fdf): riserva, non e' la fonte di build
