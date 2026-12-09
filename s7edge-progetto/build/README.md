# build/
Si lancia da PowerShell:
`wsl -d Ubuntu -u root -- bash "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone/build/build-sd.sh" boot-tNN.img`
(il nome deve essere NUOVO; l'immagine finisce in `out\`). Passi: patch in `patch\` (copiano i sorgenti da `sorgenti\`, aggiungono la mappa di memoria e lo stack dischi) -> `build-bringup.sh`.
Dopo ogni build: la mappa di memoria deve avere 27 voci (`grep -c AddDev .../MemoryMapLib.c`). `dedupe-mm.py` toglie eventuali duplicati.
I file .sh/.py letti da WSL devono avere fine riga LF.
`patch\patch-menu.py` copia BringupTest.c e DbgFont.h (schermo di debug) da `sorgenti\piattaforma\`; il font si rigenera con `python build\gen-font.py 15 sorgenti\piattaforma\DbgFont.h`.
