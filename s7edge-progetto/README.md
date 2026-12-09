# Galaxy S7 edge (SM-G935F, Exynos 8890) verso Windows: stato del progetto

Questo repository e' un fork di Mu-Silicium (UEFI) per `hero2lte`. Questa cartella contiene le note, gli strumenti e i sorgenti
del lavoro di bring-up, in italiano. Chi vuole aiutare parta da qui:

1. `STATO.md`  - cosa funziona oggi e cosa no (leggere per primo; le sezioni in alto sono le piu' recenti).
2. `TODO.md`   - cose da sistemare e da aggiungere, con priorita' (A = sblocca altro).
3. `vault/`    - note estese (USB, storage, display, tasti, audio, Windows). Indice: `vault/00-INDICE.md`.
4. `sorgenti/` - copie "master" dei driver (SD, UFS, USB gadget/ADB, I2C, tasti, schermo di debug). Dentro l'albero
   Mu-Silicium vivono in `Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/`.
5. `build/`    - script di build (WSL/Ubuntu) e patch. Le modifiche a `Mu_Basecore` sono in `../patches/`.
6. `strumenti/` - script PowerShell/Python per scrivere l'immagine nel BOOT del telefono (via TWRP + adb), parlare con l'UEFI
   (`adb shell peek/poke/sd/ufs/page/scale`), leggere lo schermo con una webcam e preparare la microSD.

## Stato in breve
UEFI Mu-Silicium parte sul telefono; USB+adb, UFS in lettura (~480 MB/s), microSD in lettura/scrittura (GPT+FAT32), luci dei tasti
capacitivi e uno schermo di debug a testo funzionano. Mancano: bring-up automatico della microSD, ACPI/SMP/GIC per Windows ARM64,
touchscreen, exFAT, boot manager.

## Cautele (importanti)
- Si scrive SOLO la partizione BOOT del telefono. Mai EFS, CPEFS, modem, bootloader. Mai scrivere sull'UFS interno.
- Tenere un backup del BOOT originale prima di provare (non e' incluso qui: contiene firmware Samsung).
- Le immagini `boot-*.img` non sono nel repository: si generano con `build/build-sd.sh` (nome NUOVO a ogni build).
- Gli script hanno percorsi della macchina dell'autore (cartella `Downloads\s7 edge Windows Phone`, Ubuntu in WSL, `C:\adb`):
  vanno adattati. I file `.sh`/`.py` letti da WSL devono avere fine riga LF.

## Contatti
gio@exertia.it
