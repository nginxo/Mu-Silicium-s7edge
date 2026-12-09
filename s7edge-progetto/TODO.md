# TODO: cose da sistemare e da aggiungere (10 dicembre 2026)

Ordine = priorita' proposta (A = subito / sblocca altro, B = utile presto, C = lungo termine).
Stato di partenza: USB+adb, UFS lettura ~480 MiB/s, microSD lettura 22,5 MB/s / scrittura ~6 MB/s / disco UEFI con GPT+FAT32, luci tasti. Immagine: out\boot-t66.img.

## 1. Da SISTEMARE (bug e debiti tecnici)
| # | Cosa | Perche' | Pr. |
|---|------|---------|-----|
| 1 | **microSD: scrittura a 4 bit** (DCRC+EBE; a 1 bit va, ~6 MB/s) | porterebbe la scrittura a ~22 MB/s. Piste: confronto registri con Linux in scrittura, livelli reali DAT1-3, CARDTHRCTL/UHS_REG/ENABLE_SHIFT, SYSREG_FSYS1, ricerca web (vault\11) | B |
| 2 | **Bring-up microSD automatico all'avvio** (oggi serve `sd mount` + `sd connect` a mano) | Windows/boot manager devono trovare la scheda da soli | A |
| 3 | **Timer: `cntfrq_el0` vuoto** (errata HAS_CNTFRQ_EL0_EMPTY_ERRATA, Stall() calibrato a mano) | Windows ARM64 e ACPI vogliono la frequenza giusta (probabile 26 MHz, da verificare) | A |
| 4 | **Guardia di build**: `build-sd.sh` deve FALLIRE se le voci della mappa di memoria non sono 27 o se i file hanno CRLF | il bug dei duplicati ci e' costato 3 reset a mano | A |
| 5 | **Backup dei sorgenti WSL**: BringupTest.c, MemoryMapLib.c, DXE.inc, .inf, .dsc/.fdf vivono solo in WSL (copia statica in sorgenti\piattaforma, da tenere allineata) | una perdita dell'albero WSL costa ore | A |
| 6 | **UFS: dopo un blocco il controller resta in errore fatale (OCS=7)**; `ufs v 2` va dato a mano | rendere l'init automatico e recuperabile senza riavviare | B |
| 7 | **L'UEFI di prova si riavvia da solo in TWRP dopo ~120 s** e Android/pmOS non partono con l'UEFI nel BOOT | serve una modalita' "normale" con menu di scelta e ripristino facile (`out\boot-prima-uefi.img`) | B |
| 8 | **Display a 30 fps** (42 senza il bit 12 di 0x13960070; 60 richiedono clock CMU_DISP/DSIM, vedi vault\04) | fluidita' del menu e di Windows | B |
| 9 | **I2C hardware (Hsi2c.c) non funziona**: si usa il software (lento, bloccante) | PMIC, tasti, MUIC | C |
| 10 | Ipotesi non provata "pin PMIC sporchi fanno bloccare S-Boot": t44+ ripristinano comunque; verificare se serve ancora | pulizia | C |
| 11 | Scheda bloccata dopo un errore di scrittura SD finche' non si riavvia | recupero con CMD12/reset controller | C |
| 12 | Aggiornare il diario `vault\01-registro.md` (ferma al 9 dic pomeriggio) | memoria del progetto | A |

## 2. Da AGGIUNGERE (funzioni)
| # | Cosa | Note | Pr. |
|---|------|------|-----|
| 1 | **Test dei tasti fisici** (Volume, Home, Power) con le dita | gia' nel fork; servono solo le dita (vault\05) | A |
| 2 | **Driver exFAT** nel firmware (o immagini split `.swm`) | install.wim di Windows supera spesso i 4 GB, FAT32 non basta | A |
| 3 | **Scheda FAT esterna formattata da Windows**: prova | non c'e' hardware, vedi vault\11 | B |
| 4 | **Caricare un'immagine grande in RAM dalla microSD** (RamDisk UEFI) e prova con WinPE | e' la strada per Windows (vault\07), ora possibile: leggiamo FAT a 22 MB/s | A |
| 5 | **Boot manager / menu** (tasti o touch) per scegliere cosa avviare | prerequisito di Windows e di pmOS | B |
| 6 | **ACPI, SMP/PSCI (multi-core), GICv2, mappa RAM alta 0x880000000** | richiesti da Windows ARM64; nessun lavoro fatto | B |
| 7 | **Touchscreen in UEFI** (driver sec_ts gia' scritto per Linux nel progetto pmOS) | input per il menu | B |
| 8 | **USB**: oggi solo gadget ADB; aggiungere RNDIS/mass storage e/o USB host | trasferimento rapido, tastiera | B |
| 9 | **Batteria e carica** (PMIC/MAX77854): stato e limiti | evitare di scaricare/danneggiare in test lunghi | C |
| 10 | **Audio**: codec CS47L91 acceso e tono 1 kHz su OUT3L/auricolare (`aud`, vault\06; volume max 20%). Mancano: conferma d'ascolto, altoparlante (amp esterno su SPKDAT1), I2S/ABOX per audio vero, driver Windows | molte ore di lavoro | B |
| 11 | **Hotplug/card detect della microSD** (gpa1[5]) | oggi la scheda va presente all'avvio | C |
| 12 | **Scrittura su UFS** per installare sulla memoria interna | SOLO con OK esplicito dell'utente e dopo backup (mai EFS/CPEFS/modem/bootloader) | C |
| 13 | Driver di storage **per Windows** (UFS Exynos / DWMMC): non esistono | WinPE in RAM ne puo' fare a meno | C |
| 14 | Verificare che **Windows 10 ARM64** parta su ARMv8.0 (Windows 11 richiede 8.1+) | rischio noto (vault\07) | B |

## 3. Idee/misure rapide (poca fatica)
- Misurare la velocita' di scrittura SD sostenuta (comprese CMD13 e cambi di larghezza) e la lettura UFS con letture piu' grandi (oggi 1 MB a comando).
- Provare la lettura UFS con piu' comandi in coda (UTRL con piu' slot) per vedere se supera 500 MB/s.
- Rendere `usbrun3.ps1` capace di rileggere automaticamente `STATO.md`-style risultati in un file di log.

## 4. Dallo schermo di debug a testo (9 dic sera)
- Provare con le dita Vol Su/Giu (cambio schermata), Power (dimensione), Home: la riga "ultimo tasto ricevuto" dice cosa arriva (TODO 2.1).
- Rileggere con la webcam il conteggio di cntpct (stima ~26 MHz) o aggiungere un comando `adb shell` che lo stampi esatto (TODO 1.3).
- Una riga lunga puo' spezzarsi tra due schermate: far partire ogni sezione a inizio schermata o ripetere l'ultima riga.
- Aggiungere allo schermo lo stato microSD/UFS quando il bring-up diventa automatico (TODO 1.2).

