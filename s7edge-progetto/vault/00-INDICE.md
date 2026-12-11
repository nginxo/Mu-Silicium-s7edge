# Vault (memoria estesa del progetto UEFI S7 edge)

Regole: ogni sessione rilegge questo indice. Un file per argomento. Scrivere fatti verificati
(con "come l'ho verificato"), non supposizioni; le supposizioni vanno marcate [IPOTESI].

- 00-INDICE.md          questo file
- 01-registro.md        diario cronologico delle prove (ora, immagine, esito)
- 02-usb.md             USB / MUIC / I2C
- 03-storage.md         UFS e microSD
- 04-display.md         display e fps
- 05-pulsanti.md        tasti fisici e luci tasti
- 06-audio.md           audio
- 10-ricette.md         comandi e script che funzionano (build, flash, foto)
- 11-da-testare.md      bug aperti e cose da testare (hardware mancante)
- 12-driver-windows.md   driver Windows (ufsexy.sys storage UFS, s7keys.sys tasti): toolchain, firma, diagnosi, esito
- ../TODO.md            lista di cose da sistemare e da aggiungere (priorita')

Percorsi chiave:
- Progetto: C:\Users\Giorgio Gandolfo\Downloads\s7 edge Windows Phone
- Sorgente UEFI (WSL): /root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg
- Sorgente kernel Samsung (WSL): /root/s7edge/inspect-kernel/android_kernel_samsung_universal8890-57884d864fb572642fcf84abf13b099db7efc5b8
- Backup boot di prima: out\boot-prima-uefi.img  (RIPRISTINO: dd su BOOT da TWRP)

Nota 10 dic 2026: il progetto e' stato riordinato in sorgenti\ (driver), build\, strumenti\, archivio\ (vedi STATO.md, sezione "Mappa della cartella").
- 13-touch.md            touchscreen sec_ts: bus, pin, rail, protocollo, stato dei driver
