# build/
Si lancia da PowerShell:
`wsl -d Ubuntu -u root -- bash "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone/build/build-sd.sh" boot-tNN.img`
(il nome deve essere NUOVO; l'immagine finisce in `out\`). Passi: patch in `patch\` (copiano i sorgenti da `sorgenti\`, aggiungono la mappa di memoria e lo stack dischi) -> `build-bringup.sh`.
Dopo ogni build: la mappa di memoria deve avere 27 voci (`grep -c AddDev .../MemoryMapLib.c`). `dedupe-mm.py` toglie eventuali duplicati.
I file .sh/.py letti da WSL devono avere fine riga LF.
`patch\patch-menu.py` copia BringupTest.c e DbgFont.h (schermo di debug) da `sorgenti\piattaforma\`; il font si rigenera con `python build\gen-font.py 15 sorgenti\piattaforma\DbgFont.h`.
`patch\patch-exfat.py` copia ExFat.c e ExFatCore.h in BringupTestDxe e li mette nell'inf.
`patch\patch-ramdisk.py` aggiunge RamDisk.c.
`patch\patch-smp.py` aggiunge Smp.c (+ librerie e protocolli nell'inf); `patch-acpi.py` copia le tabelle in Silicium-ACPI, compila il DSDT con `iasl` e le aggancia a hero2lte.dsc/DXE.inc; `patch-errata.py` attiva la patch cntfrq di Windows; `patch-hello.py` compila S7Hello.efi (resta fuori dal firmware).
Serve `iasl` in WSL: `apt-get install acpica-tools`.
