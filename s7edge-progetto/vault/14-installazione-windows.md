# 14 - Installare Windows sul S7 edge: stato e piano (aggiornato 12 dic 2026, mattina presto)

## Dove siamo (provato sul telefono)
- WinPE ARM64 19041 parte da RAM disk, **1 solo core**, driver `ufsexy` (UFS), `s7keys`, `s7touch` (mai provati con le dita).
- **Windows SCRIVE sulla memoria interna (UFS)**: `ufsexy-wcache` formatta la CACHE (sda15, 200 MB) in FAT16, crea cartelle e file, li rilegge e fa `fsutil volume dismount` senza crash. (Bug 0x1A_3453 risolto: l'MDL mappato in `GetVa` non veniva rilasciato.)
- **L'UEFI legge la stessa memoria**: `ufs bio` pubblica un Block IO su UFS (4096 B, sola lettura, GPT corretta in lettura), PartitionDxe riconosce le 18 partizioni, il FAT16 della CACHE si monta e `pw boot 4 /EFI/BOOT/BOOTAA64.EFI` **esegue un EFI letto dalla memoria interna**.
- Quindi i due mondi (UEFI e Windows) vedono gli stessi dati. Restano da fare: la parte "grande" (immagine, partizione, avvio persistente) e gli input.

## Cosa manca per installare Windows davvero
| # | Cosa | Stato | Serve dall'utente |
|---|------|-------|-------------------|
| 1 | **Immagine di Windows ARM64** (install.wim/ESD o ISO), build >= 19041 | **non c'e' sul PC** (solo i boot.wim del WinPE) | OK a scaricarla (qualche GB, da Microsoft/UUP). Poi la metto sulla microSD (exFAT) |
| 2 | **Partizione per il sistema** (>= ~15 GB, NTFS) | la CACHE e' solo 200 MB (va bene per l'ESP FAT16). Il solo posto grande e' **USERDATA (sda18, 25 GB)** = perdita dei dati Android | **Decisione dell'utente** + backup. Driver pronto: `out\winufs\ufsexy-win.sys` (scrive in CACHE + USERDATA, NON ancora usato) |
| 3 | **Applicare l'immagine**: `diskpart` (format ntfs su sda18) + `dism /apply-image` dal WinPE | da fare con 1 core: lento (ore?) | - |
| 4 | **Avvio**: ESP FAT16 = CACHE con `\EFI\BOOT\BOOTAA64.EFI` (bootmgfw) + BCD che punta a USERDATA per GUID, testsigning/nointegritychecks | da fare (`bcdboot`) | - |
| 5 | **UEFI**: `ufs bio` automatico a ogni avvio + `pw boot` automatico (oggi sono comandi a mano via adb). Attenzione: con la CACHE gia' avviabile il comando `pw boot` trovera' il primo `\EFI\BOOT\BOOTAA64.EFI` di tutti i volumi | da fare dopo il punto 4 | - |
| 6 | **ufsexy come driver di avvio** nell'hive SYSTEM dell'immagine installata (Start=0, firma di test) + `dism /add-driver` per ufsexy/s7keys/s7touch; versione di scrittura per USERDATA solo dopo la decisione | da fare | - |
| 7 | **Input in Windows**: s7touch/s7keys mai provati. Senza un input funzionante l'OOBE non e' completabile: serve `unattend.xml` per saltarlo | da provare con una persona | una persona al telefono |
| 8 | Rete / USB host / audio / batteria: assenti | senza questi Windows installato e' un "schermo fermo" | - |
| 9 | SMP (1 core -> 8): non necessario per installare, ma Windows su 1 core e' molto lento | in lavorazione, vedi sotto | - |

## PIANO B (consigliato): preparare le partizioni sul PC e scriverle dal TWRP
Il punto 3 sopra (`dism /apply-image` dal WinPE) NON e' praticabile: il WinPE non legge la microSD (nessun driver DWMMC), l'install.wim pesa 4-5 GB (la RAM non basta) e con 1 core sarebbe lentissimo. Invece:
1. **Sul PC, in WSL**: scaricata l'immagine, creare un file da ~25 GB, `mkntfs -F -s 4096 -L WINDOWS` (il disco ha settori da 4096 byte: un NTFS con 512 non si monta), poi `wimlib-imagex apply install.wim 1 FILE --ntfs` (o montare con ntfs-3g e applicare).
2. **Driver offline**: copiare `ufsexy.sys`/`s7keys.sys`/`s7touch.sys` + `.inf` in `\Windows\System32\drivers` e `\Windows\INF`, e con `hivexregedit` creare i servizi (Start=0 per ufsexy) e la voce `CriticalDeviceDatabase` per l'HID ACPI dell'UFS, il certificato di test nello store, testsigning/nointegritychecks nel BCD (le stesse tecniche gia' usate in `mkmedia-ufs.sh`). `unattend.xml` per saltare l'OOBE.
3. **ESP**: file FAT16 da 200 MB con `mkfs.fat -F 16 -S 4096`, con `\EFI\BOOT\BOOTAA64.EFI` (bootmgfw del WinPE ARM64) e `\EFI\Microsoft\Boot\BCD` che punta alla partizione Windows per GUID.
4. **Sul telefono, da TWRP** (driver Linux affidabile, niente limiti del nostro driver): `dd` dell'ESP su `sda15` (CACHE) e dell'immagine NTFS su `sda18` (USERDATA). L'immagine arriva via `adb` o dalla microSD.
5. **Avvio**: UEFI con `ufs bio` automatico + `pw boot` (oggi comandi a mano), poi winload legge NTFS dal Block IO UFS (sola lettura va bene) e carica `ufsexy` come driver di avvio.
Vantaggi: niente scrittura NTFS dal nostro driver, niente download sul telefono, tempi ragionevoli. Rischi: NTFS con settore 4096 e CDDB offline mai provati qui; **USERDATA verrebbe sovrascritta** (serve il tuo OK e il backup).

## Ordine che propongo domani (con te al telefono)
1. Tu scegli: (a) scaricare un'immagine Windows 10 ARM64 (dimmelo e ti dico cosa scaricare), (b) dove installare: USERDATA (perdi Android) oppure restare per ora sul RAM disk.
2. Prima prova a basso rischio: costruire l'ESP nella CACHE con il vero bootmgfw del WinPE e avviare WinPE **dalla memoria interna** (senza microSD) con `pw boot` (e `ufs bio`).
3. Poi, solo con il tuo OK esplicito: applicare l'immagine su USERDATA (versione `ufsexy-win`).

## SMP: stato
- Patch del kernel su disco: rifiutata (firma). Patch in memoria dall'UEFI a ExitBootServices (stub in `strumenti\ntpatch`, base kernel 0xFFFFF801EE400000): Windows chiama CPU_ON(0x101), lo stub ricostruisce il context id, il core parte (SMPEN gia' attivo), ma quando esegue il codice di avvio di Windows c'e' BSOD 0xBE (P1=0xFFFF8800386991C0, pagina fisica 0xBE800000 = EfiBootServicesData). Con trampolino fermo nessun BSOD, WinPE a 1 CPU. Causa non trovata.
- Attenzione: le prove con la patch del kernel alterano `diskpart` ("parameter is incorrect"): per le prove di storage usare modo `24`.
