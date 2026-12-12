# TODO (riscritto l'11 dicembre 2026, aggiornato il 12 dicembre all'alba)

Il vecchio TODO (tre sezioni sovrapposte, parte superata) e' in `archivio\TODO-fino-11dic-1030.md`, con il piano musica M1-M12 completo.
Le cose gia' fatte stanno in `STATO.md`, non qui. Priorita': **A** = sblocca Windows, **B** = utile presto, **C** = lungo termine.
Regola del progetto: un driver e' "pronto" solo quando funziona **sia in UEFI sia in Windows**.

## 0. Test gia' pronti, da lanciare appena c'e' qualcuno al telefono (NESSUNO provato)
Ogni ciclo dura circa 13 minuti (`strumenti\telefono\ciclo.ps1 -Image ... -Test ... -Sys ...`, poi `leggi-traccia.ps1`).
| Test | Cosa scopre | Serve |
|------|-------------|-------|
| `mounttest` | codice di arresto (BSOD) quando Windows monta da solo le partizioni Android; il callback scrive in INFORM4 e `leggi-traccia` lo decodifica | niente |
| `keytest` | contatori `Z_K*` (tasti) e `Z_T*` (touch) nel registro di Windows | una persona che preme i tasti e tocca lo schermo |
| `rwtest` con `-Sys ufsexy-wcache` | scrittura solo sulla partizione CACHE (LBA 1148928-1200127): format NTFS e file di prova | **OK esplicito** dell'utente a ogni lancio |
| UEFI `boot-t123.img` | `ir 5 0x48 0x52 3` deve dare `ac a5 52`; DSDT con TCH0 | niente |
| SMP `pw boot 61` e `pw boot e1` | quale core blocca Windows con il parcheggio ACPI | niente |

## 1. Windows: cosa manca, per componente
| Componente | UEFI | Windows | Cosa fare | Pr. |
|------------|------|---------|-----------|-----|
| **CPU / SMP** | CPU_ON su 8 core, parcheggio ACPI, GIC | **1 sola CPU**; con `pw boot 11/21` WinPE si pianta dopo `ver` | provare `pw boot 61`/`e1`; capire se Windows tollera PSCI 0.1 Samsung (VERSION=-1) e il risveglio da IPI | A |
| **Storage UFS** | **Block IO in lettura (`ufs bio`), 18 partizioni e FAT16 della CACHE montati, esegue un EFI dalla memoria interna** (12 dic); manca init automatico e recuperabile (OCS=7) | `ufsexy.sys` storport: lettura + **scrittura sulla CACHE provata** (format FAT16, file, dismount); `ufsexy-win` (CACHE+USERDATA) compilato, NON usato | vedi `vault\14-installazione-windows.md`: serve immagine Windows, partizione (USERDATA = perdita Android), avvio da UFS | A |
| **Crash al montaggio automatico** | - | BSOD quando Windows monta le partizioni Android (aggirato con `san policy=OfflineAll`) | lanciare `mounttest`; se serve: StartIo ricorsivo da NextRequest, MDL mai rilasciata in `GetVa` (possibile perdita) | A |
| **Cache e SMP** | - | `ufsexy` usa `DcFlushAll` (set/way), valido solo con 1 CPU | quando parte l'SMP: pulizia per indirizzo virtuale su ogni DMA. **Dipendenza dell'SMP, da non dimenticare** | A |
| **Tasti** | luci si; tasti mai provati con le dita | `s7keys.sys` (GPIO, contatori nel registro); mai eseguito con dita | `keytest` con una persona | A |
| **Touchscreen** | solo lettura I2C del bus 5 (`ir 5`); **nessun driver UEFI vero** | `s7touch.sys` (KMDF+VHF, 1 contatto, I2C bit-bang gpf1) + TCH0 in DSDT; compila, mai eseguito | `keytest`; poi accendere i rail (LDO32 1,85 V, LDO33 3,3 V, reg PMIC 0x5C/0x5D **presunti, da verificare**); verificare l'ordine nibble/tid di sec_ts; driver UEFI per il menu. Dati in `vault\13-touch.md` | A |
| **microSD** | lettura 22,5 MB/s, scrittura ~6 MB/s (4 bit rotta: DCRC+EBE) | nessun driver DWMMC | driver Windows DWMMC; correggere i 4 bit in UEFI (vault\11) | B |
| **USB** | gadget ADB (solo debug) | nessun driver (ne' host ne' gadget) | USB host per tastiera, gadget RNDIS/mass storage | B |
| **Display** | framebuffer lasciato da S-Boot, 30 fps | solo quel framebuffer, nessun driver pannello | driver pannello; 60 fps richiede clock CMU_DISP/DSIM (vault\04) | B |
| **Spegnimento / riavvio** | - | **non verificato** che Windows sappia spegnere o riavviare (PSCI SYSTEM_OFF/RESET); oggi il reset lo fa il guardiano WDT | provare `shutdown /r` e `/s` in WinPE | B |
| **Windows su UFS** | UEFI vede le partizioni e avvia EFI da FAT sulla UFS | WinPE ancora solo in RAM (X: da microSD) | **non c'e' un'immagine Windows completa sul PC** (serve OK a scaricarla); scegliere la partizione; poi `dism /apply-image`, `bcdboot`, ufsexy come driver di avvio | B |
| **Firma driver** | - | tutto va con testsigning + certificato di test nel boot.wim | strada per un uso normale (firma vera o test-signing permanente) | C |
| **Rete (Wi-Fi/BT)** | - | assente | driver | C |
| **Audio** | tono 1 kHz su auricolare e altoparlante | assente | piano M1-M12 in archivio; driver WDF/ACX solo dopo SMP/ACPI stabili | C |
| **Batteria / carica / sensori** | - | assenti | PMIC/MAX77854; evitare di scaricare/danneggiare nei test lunghi | C |
| **Windows 11** | - | richiede ARMv8.1, il Cortex-A53 e' v8.0 | puo' rifiutarsi; Windows 10 19041 funziona | C |

## 2. Scrittura su UFS (sola cache, con cautela)
Permesso dell'utente per R/W di test (ha i backup), ma restano vietati EFS/CPEFS/modem/bootloader/PARAM/BOTA senza nuovo OK.
1. Provare `ufsexy-wcache` + `rwtest` sulla CACHE (partizione 15, LBA 1148928-1200127, ~200 MB). Mai lanciare senza OK a quel giro.
2. **GPT**: la patch dell'header (HeaderSize 512->92 + CRC) e' solo in lettura. Se Windows ritocca la GPT scriverebbe un header da 92 byte: decidere una strategia simmetrica oppure lasciare **bloccati LBA 0-5 e gli ultimi 6**.
3. **UFS a interrupt** invece del polling; piu' slot/LUN.
4. UEFI: BlockIO R/W sull'UFS (oggi manca), init automatico e recuperabile dopo OCS=7.

## 3. Debiti tecnici UEFI
| # | Cosa | Perche' | Pr. |
|---|------|---------|-----|
| 1 | **microSD scrittura a 4 bit** (DCRC+EBE; a 1 bit ~6 MB/s) | ~22 MB/s; piste: registri vs Linux, livelli DAT1-3, CARDTHRCTL/UHS_REG/ENABLE_SHIFT, SYSREG_FSYS1 | B |
| 2 | **UFS dopo un blocco: OCS=7**, serve `ufs v 2` a mano | init automatico e recuperabile | B |
| 3 | **Modalita' normale**: l'UEFI di prova si riavvia in TWRP dopo 300 s, Android non parte | menu di scelta e ripristino facile (`out\boot-prima-uefi.img` = Android originale) | B |
| 4 | **Display 30 fps** (42 senza bit 12 di 0x13960070) | fluidita' | B |
| 5 | **I2C hardware (Hsi2c.c) non funziona**, si usa il bit-bang | PMIC, tasti, MUIC, amplificatore | C |
| 6 | Pin PMIC "sporchi" bloccano S-Boot? (ipotesi non provata) | pulizia | C |
| 7 | Scheda SD bloccata dopo un errore di scrittura fino al riavvio | CMD12/reset controller | C |
| 8 | Card-detect microSD (gpa1[5]) | oggi la scheda deve esserci all'avvio | C |
| 9 | Patch timer 25952256 vs 26 MHz non verificata a fondo; UEFI a EL1 (niente EL2) | rischi per Windows | C |
| 10 | Menu di boot a tasti/touch (oggi solo `pw boot` da comando); collaudo con bootmgfw vero fatto con WinPE | comodita' | B |
| 11 | Altoparlante: guadagno e protezioni MAX98506 (boost, ALC); il secondo amp a 0x34 non risponde | oggi solo il tono | C |

## 4. Idee rapide
- Misurare la velocita' di scrittura SD sostenuta; lettura UFS con piu' comandi in coda (UTRL multi-slot).
- `usbrun3.ps1` che rilegge i risultati in un file di log.
- Schermo di debug: righe lunghe che si spezzano tra schermate; mostrare stato microSD/UFS/audio quando il bring-up sara' automatico.
- Verificare con la webcam `cntpct` esatto (stima 26 MHz).

## 5. Trappole da ricordare
- PMU INFORM6 (0x105C0818) **riavvia il telefono se letto**; INFORM5 non scrivibile. La traccia sta in INFORM4 (`peek 105c0810`); il guardiano WDT non la tocca se il nibble alto e' 7.
- Leggere registri di un blocco spento (es. audio) **blocca il telefono**: reset manuale Volume Giu + Power, poi TWRP.
- Webcam abbagliata dai fondi chiari (`color 0A`); per leggerla `scale 6` e un `wait` prima della foto.
- Script `.cmd` sempre CRLF (altrimenti `goto` si rompe); da PowerShell, non da Git Bash, per `wsl ... bash /mnt/c/...`.
- Accesso remoto al PC: nessuno strumento con persistenza si installa senza un clic fisico sull'UAC (solo AnyDesk portatile con accettazione a mano).

## 6. Piano musica (M1-M12)
Resta invariato, dettagli completi in `archivio\TODO-fino-11dic-1030.md` e `vault\06-audio.md`. In breve: mappa memoria LPASS/I2S0/CMU audio -> pd_aud -> clock -> pin I2S0/AIF1 -> I2S0 in PIO -> codec -> `aud play` da RAM -> da microSD -> volume. Windows (ACX) solo molto dopo.
