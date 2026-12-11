# TODO (aggiornato 11 dicembre 2026, 10:30)

**Pronti da lanciare appena c'e' qualcuno al telefono (nessuno provato):** `mounttest` (codice BSOD), `keytest` (tasti+touch, serve un dito), `rwtest` (scrittura su CACHE, serve OK), UEFI t123 (`ir 5 0x48 0x52 3`), SMP `pw boot 61`/`e1`. Dettagli in STATO.md.

**11 dic: fatto lo STORAGE in lettura (Windows vede UFS e 18 partizioni, vedi STATO.md). Resta, in ordine:**
1. **Crash al montaggio automatico dei volumi** (schermata blu quando Windows monta le partizioni Android; aggirato con `san policy=OfflineAll`). Serve il codice di arresto: la webcam non riesce a leggere la schermata blu. Idee: `KeRegisterBugCheckReasonCallback` che scrive il codice in INFORM4; oppure `DisplayParameters=1` + foto migliore; oppure sospettare lo stack (StartIo ricorsivo da NextRequest) o la mappatura dell'MDL mai rilasciata (`GetVa` in ufsexy.c).
2. **Scrittura UFS** (permesso dell'utente a R/W, ma oggi bloccata con `ALLOW_WRITES 0`): provarla su CACHE (partizione 15, 200 MB), con backup. Nota: con la patch dell'`HeaderSize` Windows scriverebbe un header da 92 byte se ritocca la GPT: lasciare le scritture ai soli settori di partizioni, mai a LBA 0-5 e agli ultimi 6.
3. **SMP**: provare `pw boot 61`, `pw boot e1` per isolare il core che blocca; poi capire se Windows tollera il parcheggio ACPI.
4. **Input**: provare i tasti con le dita (menu batch con `pause`/`set /p`); touchscreen (sec_ts, serve un driver I2C+HID, non fatto).
5. Rete, audio, display, Windows 11: invariato (vedi sotto).

# TODO: cose da sistemare e da aggiungere (10 dicembre 2026)

**AGGIORNAMENTO 10 dic notte: WinPE ARM64 19041 PARTE sul telefono (t116, vedi STATO.md). Le voci 'serve un WinPE' e 'provare con Windows' sono superate; cio' che resta di Windows: SMP (CPU n. 1 oggi), input, storage, rete, audio, driver.**


## -1. DOPO IL TRAGUARDO WinPE (10 dic notte): cosa resta, in ordine di priorita'
Stato: WinPE ARM64 19041 parte con `out\boot-t116.img` + `pw boot c /EFI/BOOT/BOOTAA64.EFI` (vedi STATO.md). Il prossimo passo consigliato e' il punto 1.
**Per far funzionare Windows**
1. **SMP**: oggi `CPU n. 1`. Provare `pw boot 1` (parcheggio ACPI + FADT senza PSCI) e vedere `CPU n.` > 1. Conflitto: il guardiano del watchdog (bit 8) usa il core 1, lo stesso del parcheggio: serve un'altra soluzione (es. guardiano su un altro core, o bit 0x10 = WDT spento, con reset a mano se si pianta). Incerto se Windows tollera il PSCI 0.1 Samsung (VERSION = -1); risveglio da IPI non provato.
2. **Input** (priorita' subito dopo): touch (driver sec_ts, gia' scritto per Linux), oppure USB host + tastiera, oppure una shell comandata da UEFI. Senza input il prompt non si usa.
3. **Storage per Windows**: oggi X: e' un RAM disk. Servono driver Windows per DWMMC (microSD) e UFS: non esistono.
4. **Rete, audio, display** in Windows: assenti; il display usa il framebuffer di S-Boot a 30 fps, senza driver pannello.
5. **Windows 11**: richiede ARMv8.1, il Cortex-A53 e' v8.0: puo' rifiutarsi. Windows 10 19041 funziona.
6. Rischi aperti: UEFI a EL1 (niente EL2); patch timer 25952256 vs 26 MHz non verificata a fondo.
**Debiti tecnici UEFI**
- microSD: scrittura a 4 bit rotta (DCRC+EBE, ~6 MB/s a 1 bit); scheda bloccata dopo un errore di scrittura.
- UFS: dopo un blocco resta in errore fatale (OCS=7), `ufs v 2` a mano.
- Modalita' normale: l'UEFI di prova si riavvia in TWRP dopo 300 s e Android non parte; serve un menu di scelta e ripristino facile (`out\boot-prima-uefi.img`).
- I2C hardware non funziona (si usa il software); display a 60 fps; menu di boot a tasti/touch; tasti fisici mai provati con le dita.
**Lontano**: audio vero (sezione 5, M1-M12), batteria/carica, card-detect microSD, scrittura UFS (SOLO con OK esplicito e backup; mai EFS/CPEFS/modem/bootloader).
**Trappole nuove**: PMU INFORM6 0x105C0818 riavvia il telefono se letto, INFORM5 non scrivibile (traccia in INFORM4 = `peek 105c0810`); `pw boot` accetta modi esadecimali solo da t116; webcam abbagliata dai fondi chiari (`color 0A`).

Ordine = priorita' proposta (A = subito / sblocca altro, B = utile presto, C = lungo termine).
Le cose gia' fatte NON sono qui: stanno in STATO.md.
FATTI il 10 dic (ex punti 1.1-1.4): timer = 26 MHz confermato dal kernel Samsung, microSD automatica a tick 40 (boot-t89), guardia di build, registro aggiornato. Resta: rivedere 25952256 della patch Winload quando Windows parte.
Stato di partenza (immagine out\boot-t89.img): USB+adb, UFS lettura ~480 MiB/s, microSD lettura 22,5 MB/s / scrittura ~6 MB/s con GPT+FAT32, luci tasti, schermo di debug a testo, audio (tono 1 kHz su auricolare e altoparlante principale).

## 0. Driver: cosa abbiamo davvero (UEFI) e cosa serve per Windows
Tutto il codice di oggi e' bring-up dentro un unico modulo di prova (BringupTestDxe), comandato a mano con `adb shell`. Nessun driver e' "pronto all'uso" ne' per Windows: Windows non riusa i driver UEFI, vuole le tabelle ACPI e i suoi driver. Riutilizzabile per Windows e' solo la conoscenza (registri, sequenze, clock, pin).
| Componente | UEFI oggi | Cosa manca | Per Windows |
|------------|-----------|------------|-------------|
| USB / ADB | gadget ADB funzionante (shell, push/pull RAM) | non e' un protocollo USB UEFI (solo debug) | driver USB: da fare |
| UFS (memoria interna) | lettura ~480 MiB/s | init manuale (`ufs init`, `ufs v 2`), nessun Block IO, errore fatale dopo un blocco, scrittura vietata | nessun driver esiste |
| microSD | lettura 22,5 MB/s, scrittura 6 MB/s, GPT e FAT32 montati dal firmware | parte a mano (`sd mount` + `sd connect`); scrittura a 4 bit rotta | nessun driver DWMMC: da scrivere |
| I2C | solo bit-bang | il controller hardware non funziona | da fare |
| Tasti e luci | luci tasti si; tasti fisici non provati con le dita | | da fare |
| Display | framebuffer lasciato da S-Boot, 30 fps | nessun driver del pannello, 60 fps richiedono i clock | da fare |
| Audio | tono 1 kHz su auricolare (OUT3L) e altoparlante (MAX98506 via AIF4) | musica vera (sezione 5) | driver WDF/ACX: da scrivere, non fattibile finche' Windows non parte |
| Timer | funziona con calibrazione a mano | `cntfrq_el0` vuoto (errata) | Windows lo richiede giusto |
| ACPI, SMP/PSCI, GIC | fatto in UEFI (t107), non provato con Windows | provare con un WinPE ARM64 | prerequisito di Windows ARM64 |

## 1. Da SISTEMARE (bug e debiti tecnici)
| # | Cosa | Perche' | Pr. |
|---|------|---------|-----|
| 5 | **microSD: scrittura a 4 bit** (DCRC+EBE; a 1 bit va, ~6 MB/s) | porterebbe la scrittura a ~22 MB/s. Piste: confronto registri con Linux in scrittura, livelli reali DAT1-3, CARDTHRCTL/UHS_REG/ENABLE_SHIFT, SYSREG_FSYS1 (vault\11) | B |
| 6 | **UFS: dopo un blocco il controller resta in errore fatale (OCS=7)**; `ufs v 2` va dato a mano | init automatico e recuperabile senza riavviare | B |
| 7 | **L'UEFI di prova si riavvia da solo in TWRP dopo 300 s** e Android/pmOS non partono con l'UEFI nel BOOT | serve una modalita' "normale" con menu di scelta e ripristino facile (`out\boot-prima-uefi.img`) | B |
| 8 | **Display a 30 fps** (42 senza il bit 12 di 0x13960070; 60 richiedono clock CMU_DISP/DSIM, vedi vault\04) | fluidita' del menu e di Windows | B |
| 9 | **I2C hardware (Hsi2c.c) non funziona**: si usa il software (lento, bloccante) | PMIC, tasti, MUIC, amplificatore audio | C |
| 10 | Ipotesi non provata "pin PMIC sporchi fanno bloccare S-Boot": t44+ ripristinano comunque; verificare se serve ancora | pulizia | C |
| 11 | Scheda bloccata dopo un errore di scrittura SD finche' non si riavvia | recupero con CMD12/reset controller | C |

## 2. Da AGGIUNGERE (funzioni)
| # | Cosa | Note | Pr. |
|---|------|------|-----|
| 1 | **Test dei tasti fisici** (Volume, Home, Power) con le dita | lo schermo di debug (pagina KEYS) mostra "last" e "count"; Vol Su/Giu cambiano schermata, Power cambia dimensione | A |
| 2 | ~~Driver exFAT~~ FATTO il 10 dic (t90, sola lettura, provato oltre i 4 GiB). Resta solo: scrittura exFAT (non serve per Windows) e spazio libero | | - |
| 3 | ~~Caricare un'immagine grande in RAM dalla microSD~~ FATTO il 10 dic (t92, `rd load`, 1100 MiB a 22,8 MB/s, RAM alta ok). RESTA la prova con WinPE: serve un WinPE/Windows ARM64 (non c'e') e i prerequisiti del punto 2.4 | | A |
| 4 | ~~ACPI, SMP/PSCI, GICv2, mappa RAM alta~~ FATTO in UEFI il 10 dic (t107): tabelle ACPI verificate (checksum 0), CPU_ON su tutti gli 8 core, parcheggio ACPI con MADT/FADT patchati a runtime, RAM alta ok. RESTA: provarlo con Windows (serve WinPE ARM64). Rischi: PSCI_VERSION non supportato, UEFI a EL1, cntfrq patch non verificata, risveglio da IPI non provato | | B |
| 5 | **Boot manager / menu** (tasti o touch) per scegliere cosa avviare | FATTO il lanciatore da comando (`pw boot`, t107, provato con S7Hello dal RAM disk). RESTA il menu a tasti/touch e il collaudo con bootmgfw.efi vero | B |
| 6 | **Scheda FAT esterna formattata da Windows**: prova | non c'e' hardware, vedi vault\11 | B |
| 7 | **Touchscreen in UEFI** (driver sec_ts gia' scritto per Linux nel progetto pmOS) | input per il menu | B |
| 8 | **USB**: oggi solo gadget ADB; aggiungere RNDIS/mass storage e/o USB host | trasferimento rapido, tastiera | B |
| 9 | Verificare che **Windows 10 ARM64** parta su ARMv8.0 (Windows 11 richiede 8.1+) | rischio noto (vault\07) | B |
| 10 | **Batteria e carica** (PMIC/MAX77854): stato e limiti | evitare di scaricare/danneggiare in test lunghi | C |
| 11 | **Hotplug/card detect della microSD** (gpa1[5]) | oggi la scheda va presente all'avvio | C |
| 12 | **Scrittura su UFS** per installare sulla memoria interna | SOLO con OK esplicito dell'utente e dopo backup (mai EFS/CPEFS/modem/bootloader) | C |
| 13 | Driver di storage **per Windows** (UFS Exynos / DWMMC): non esistono | WinPE in RAM ne puo' fare a meno | C |
| 14 | **Altoparlante: guadagno e protezioni** del MAX98506 (boost, ALC, V/I monitor) e uscita sul secondo amplificatore se presente | oggi solo il tono; il secondo amp a 0x34 non risponde (non montato) | C |

## 3. Idee/misure rapide (poca fatica)
- Misurare la velocita' di scrittura SD sostenuta (comprese CMD13 e cambi di larghezza).
- Provare la lettura UFS con piu' comandi in coda (UTRL con piu' slot) per vedere se supera 500 MB/s.
- Rendere `usbrun3.ps1` capace di rileggere in automatico i risultati in un file di log.

## 4. Schermo di debug a testo
- Rileggere con la webcam il conteggio di cntpct (stima ~26 MHz) o aggiungere un comando `adb shell` che lo stampi esatto (TODO 1.1).
- Una riga lunga puo' spezzarsi tra due schermate: far partire ogni sezione a inizio schermata o ripetere l'ultima riga.
- Aggiungere allo schermo lo stato microSD/UFS/audio quando il bring-up diventa automatico (TODO 1.2).

## 5. MUSICA: far arrivare dati audio veri al codec
Gia' fatto: l'auricolare e l'altoparlante principale suonano con il tono interno a 1 kHz (`aud spk`, `aud beep`, boot-t88.img). Il codec da solo non riproduce musica: i campioni devono arrivare dal processore via I2S.
Percorso: file WAV su microSD -> RAM -> I2S0 dell'AP (0x11440000, PIO sul FIFO) -> AIF1 del codec -> mixer -> AIF4 -> MAX98506 (altoparlante) oppure OUT3L (auricolare). Dettagli e registri: vault\06-audio.md.
| # | Passo | Note e rischi | Pr. |
|---|-------|---------------|-----|
| M1 | **Mappa di memoria**: aggiungere LPASS (0x11400000 e 0x11500000, 0x100 ciascuno), I2S0 (0x11440000), CMU audio (base da trovare in pwrcal/S5E8890-cmusfr.h: CMU_AUD_BASE), SRAM audio (0x03000000, 0x24000) con un patch in build\patch | senza mappa ogni lettura blocca l'UEFI; le voci passano da 27 a circa 31: aggiornare la guardia (TODO 1.3) e dedupe-mm.py | A |
| M2 | **Alimentare il dominio audio (pd_aud)** dal PMU e leggerne lo stato (sola lettura prima) | leggere registri di un blocco spento BLOCCA il telefono (reset manuale Volume Giu + Power, poi TWRP): un registro alla volta | A |
| M3 | **Clock audio**: gate aud_lpass, aud_pll, gate_aud_mi2s, gate_aud_sclk_mi2s (CMU audio), poi il PLL audio a un multiplo di 48 kHz | i valori vengono da lpass-exynos8890.c e dal CMU del kernel Samsung | A |
| M4 | **Pin I2S0** dell'AP (i2s0_bus nel pinctrl) sulla funzione I2S; pin AIF1 del codec (GPIO15-18, registri 0x171C-0x1723: CTRL_1 = 0x2000 / CTRL_2 = 0x6000 come nel dtsi; il default 0x2001 e' GPIO!) | stessa causa del silenzio dell'altoparlante, risolta il 10 dic per AIF4 | A |
| M5 | **I2S0 in PIO**: IISCON/IISMOD/IISPSR, 48 kHz, 16 bit, stereo, I2S, master; scrivere i campioni in IISTXD controllando il livello del FIFO (IISFIC) | controller "samsung,i2s-v5": leggere i2s.c del kernel Samsung per i registri; senza DMA la CPU resta occupata durante la riproduzione | A |
| M6 | **Codec**: AIF1 come slave (BCLK/LRCLK dall'AP), RX1/RX2 -> mixer -> AIF4TX1/2 (altoparlante) o OUT3L (auricolare); SAMPLE_RATE_1 = 48 kHz | AIF4 e il lato amplificatore sono gia' fatti (`aud spk`) | A |
| M7 | **Comando `aud play`**: legge un WAV 16 bit 48 kHz stereo da un indirizzo di RAM (`adb push` verso /ram/0xADDR) e lo riproduce, con il volume limitato come `aud spk` | prima prova senza microSD: il file viene dal PC | A |
| M8 | **Riprodurre da microSD** (FAT S7DEV): `aud play FILE.WAV` | richiede la lettura FAT gia' funzionante (sd mount / sd connect) | B |
| M9 | **Volume e mute** a runtime (tasti Volume Su/Giu), rampa all'accensione per evitare i colpi | oggi il volume massimo e' una costante (AUDIO_VOL_MAX_PCT = 100, scelta dell'utente) | B |
| M10 | **Altre frequenze** (44,1 kHz, 16 kHz) e mono: ricalcolo dei divisori e di DAI_SR dell'amplificatore (R01B bit 7:4) | | C |
| M11 | **Alternativa rapida e limitata**: melodia di beep cambiando SAMPLE_RATE_1 (frequenza del tono = campionamento / 48), poche note e irregolari | solo se M1-M7 si bloccano | C |
| M12 | **Windows**: driver audio WDF/ACX per ARM64 che legga le risorse ACPI | NON fattibile finche' Windows non parte (ACPI, SMP, GIC: TODO 2.4); nessun driver Windows esiste | C |
