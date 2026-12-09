# Audio

## Hardware (dal dtsi vendor herolte)
- CPU audio: i2s@11440000 (i2s0) + sottosistema "Seiren/ABOX" Samsung (lpass); codec Cirrus Logic CS47L91 (Madera)
  (file exynos8890-sound-cs47l91.dtsi) collegato via SPI (spi_8/spi_9 candidati: 0x14390000 / 0x143A0000) e I2S.
  Amplificatori/altoparlante e microfoni dipendono dal codec; serve firmware DSP Cirrus per alcune funzioni.
- Non esiste nessun driver UEFI per questo hardware in nessun progetto noto.

## Valutazione onesta
- Un solo suono (beep) richiede: clock/alimentazioni del codec (PMIC s2mps16 via I2C), reset GPIO, init SPI del codec
  (centinaia di registri patch), routing I2S, DMA/FIFO I2S, amplificatore. E' un lavoro di molte ore con
  debug solo via schermo. NON affrontato finche' non abbiamo USB (debug rapido) e storage.
- Sorgenti utili da leggere quando si fara': drivers/mfd/cs47l91*, sound/soc/samsung/ (kernel vendor 3.18),
  il mainline Linux 6.18 ha sound/soc/codecs/cs47l92? (da verificare: madera) ma non il lato AP Exynos8890.

## 9 dic 2026 sera: inizio driver. Cablaggio verificato nel dtsi vendor (exynos8890-sound-cs47l91.dtsi)
Sorgenti locali (WSL): kernel Samsung `/root/s7edge/inspect-kernel/android_kernel_samsung_universal8890-*/` e Linux 6.18 `/root/s7edge/mainline/linux-6.18/` (sound/soc/codecs/madera.c).
- CORREZIONE: il codec CS47L91 e' su **spi_0 @ 0x14d20000** (non spi_8/9 come scritto sopra), SPI max 25 MHz, chip select = GPIO **gpe2[1]**.
- Reset codec: GPIO **gpe6[5]** (`wlf,reset`); pinctrl `codec_reset`, `codec_irq`.
- Alimentazioni: AVDD, DBVDD1-4, CPVDD, SPKVDDL/R = **ldo30** del PMIC; DCVDD = **ldo31**. Vanno accesi PRIMA del reset (PMIC principale: s2mps16, I2C hsi2c_15 0x10550000 addr 0x66, I2C software bus 3 in TouchKey.c).
- Da trovare ancora: indirizzi registro/valori per ldo30/ldo31 in s2mps16, clock che il codec riceve (MCLK/32 kHz: guardare `clocks`/`wlf,sysclk` in exynos8890-hero2lte_*audio*/ sound), pin SPI0 (pinctrl), mappa AIF/I2S verso ABOX e il percorso verso l'altoparlante.
- Il pinctrl dei GPIO del codec (`wlf,gpio-defaults`) e' quasi tutto 0xffffffff = default del chip.

## REGOLA DI SICUREZZA AUDIO (richiesta dell'utente, 9 dic 2026): volume al 20%
Primi suoni a volume basso, perche' si prova in condominio. Nel codice: costante unica `AUDIO_VOL_MAX_PCT = 20` che limita (a) il volume digitale/di uscita del codec e (b) l'ampiezza del tono generato;
nessun comando adb puo' superarla (se si chiede di piu' viene tagliato a 20 e lo schermo di debug lo scrive). Assunzione da confermare: 20% = 20% dell'ampiezza lineare piena (~ -14 dBFS), con
volume di uscita del codec al 20% della corsa; si parte dalla cuffia/uscita piu' sicura prima dell'altoparlante. Prima prova: SOLA LETTURA del registro ID del codec via SPI (nessun suono).

## Piano
1. Alimentare ldo30/ldo31 (PMIC), reset gpe6[5], SPI0 (clock+pin) -> leggere ID codec (sola lettura). Mostrarlo sullo schermo di debug.
2. Caricare la sequenza minima di init Madera (da madera.c / patch del kernel Samsung) per un solo percorso: tono interno del codec (tone generator) -> uscita; volume <= 20%.
3. Solo dopo: I2S/ABOX dal lato AP per riprodurre dati veri.

## 9 dic sera, misure sul telefono (boot-t71, sola lettura, PMIC s2mps16 addr 0x66 su I2C software bus 3)
- LDO30 = "VDD_1.8V_CODEC_PMIC" 1,8 V (dts herolte: boot-on, always-on): registro **0x5A = 0xEC** -> ACCESO da S-Boot (bit 7:6 = 11).
- LDO31 = "VDD_1.2V_CODEC" 1,2 V: registro **0x5B = 0xE8** -> ACCESO. (Controllo: 0x3B = 0x00, il rail SD, spento come previsto.)
- Quindi le alimentazioni del codec NON vanno accese da noi: basta verificarle. (Registri: S2MPS16_REG_L25CTRL = 0x55 ... L30 = 0x5A, L31 = 0x5B, da include/linux/mfd/samsung/s2mps16.h.)
- Da fare: leggere lo stato di gpe6[5] (reset codec) e gpe2[1] (CS SPI) e trovare le basi GPIO di gpe*; clock SPI0 (spi@14d20000) e pin; clock del codec (guardare sound/soc/samsung/lucky_arizona.c e seiren/).

## 9-10 dic 2026: DRIVER AUDIO UEFI `sorgenti\audio\Audio.c` (boot-t76.img) - codec acceso, tono sull'auricolare (ascolto da confermare)
Comandi `adb shell aud ...` (numeri esadecimali; risposta = codice + 4 valori; codice 0 = ok):
- `aud init`   controlla LDO30/31 (0x5A/0x5B del PMIC, devono essere ec/e8: gia' accesi da S-Boot), configura i pin SPI (gpe2) e rilascia il reset (gpe6-5).
- `aud id`     legge il registro 0x00: **0x6364 = CS47L90/91**, letto due volte (uguale). SPI bit-bang, nessun clock del controller SPI.
- `aud rd REG` / `aud wr REG VAL` registri a 16 bit; scrivere in 0x400-0x47F e' RIFIUTATO (sezione di uscita: solo con `tone`, che applica il limite).
- `aud clk [0|1]` clock di sistema: 0 = MCLK1 26 MHz (accende il clock AP con PMU_DEBUG 0x105C0A00 |= 0x1F00, bit0 = 0) -> FLL1 -> 98,304 MHz; 1 = MCLK2 32 kHz. Risposta Out0 = 1 se FLL1 agganciato (0x1881 bit 8).
  Parametri FLL da 26 MHz: REFDIV 1 (13 MHz), FRATIO 0, N 7, THETA 913, LAMBDA 1625, GAIN 5. **ATTENZIONE: il default di FLL1_CONTROL_1 (0x171) e' 0x0002 = FREERUN: va azzerato (scrivere 0x0001), altrimenti non aggancia.**
  Con 32 kHz (MCLK2) NON si e' agganciato (il 32 kHz del PMIC probabilmente non e' abilitato verso il codec): da qui la scelta di MCLK1.
- `aud tone 1 [PCT]` / `aud tone 0` tono interno 1 kHz -> OUT3L (HPOUT3L = auricolare/RCV). PCT e' tagliato a 20 (AUDIO_VOL_MAX_PCT): DAC_DIGITAL_VOLUME_3L (0x421) = 0x64 (-14 dB), mixer a 0 dB (0x6A1 = 0x20).
- `aud clkoff`, `aud off` (spegne tono e clock, rimette il reset attivo e PMU_DEBUG come prima; chiamata anche prima di ogni riavvio da SdRailsOff).
Verificato: stato dopo `tone 1`: OUTPUT_ENABLES 0x400 = 0x20, RAW_OUTPUT_STATUS 0x406 = 0x20 (OUT3L attiva), SAMPLE_RATE_1_STATUS 0x10A = 3 (48 kHz), TONE 0x20 = 1, mixer 0x6A0 sorgente 0x04.
NON verificato: che esca davvero suono. Il microfono Fifine non ha rilevato 1 kHz (ronzio ambiente 200-350 Hz): serve qualcuno che ascolti l'auricolare (in alto, vicino alla fotocamera frontale). HP_CTRL_3L/EDRE non toccati.
Altoparlante principale: NON e' pilotato dal codec ma da un amplificatore esterno (lucky_external_amp) alimentato in digitale da SPKDAT1: serve ancora capire quale amp (probabile MAX98505/06) e il suo I2C. Windows: nessun driver (Windows non parte ancora).

### Modalita' di uscita di `aud tone 1 PCT MODO` (boot-t77.img) - 10 dic, esito interno
- MODO 0 = OUT3L; MODO 1 = OUT3L + OUT3R in fase: stato RAW_OUTPUT_STATUS_1 (0x406) = 0x20 / 0x30 -> uscite ATTIVE.
- MODO 2 = OUT1 mono + EP_SEL (EPOUT); MODO 3 = OUT1 L+R (cuffie): 0x406 resta 0 e EP_SEL/MONO non restano scritti -> strada non funzionante senza altri passi (clamp HPDET di OUT1?).
- L'utente NON ha sentito suono dall'auricolare con il MODO 0 (9-10 dic, 20%). Ipotesi: l'auricolare e' un carico a ponte tra HPOUT3L e HPOUT3R (il machine driver Samsung collega RCV a entrambi): serve L/R in controfase o modalita' mono-BTL; con L+R in fase la differenza e' zero. Non ci sono i mixer_paths Android nei backup: da provare a orecchio.
- Prova d'ascolto consigliata (avvicinare la parte ALTA del telefono all'orecchio): `.\strumenti\telefono\usbrun3.ps1 -Image boot-t77.img -Settle 12 -Commands "aud init;aud clk 0;aud tone 1 20 0;wait 6;aud tone 1 20 1;wait 6;aud tone 0;aud off"` (6 s modo 0, poi 6 s modo 1).
- Le registrazioni del microfono PC sono inutili e invasive (il microfono era in uso): non usarle.

## 10 dic 2026, sera: AUDIO UDITO DALL'AURICOLARE (boot-t80.img)
- L'utente ha SENTITO il tono (basso, al 20%) solo in MODO 0 (OUT3L da solo); in MODO 1 (OUT3L+OUT3R in fase) NON si sente. Conferma: l'auricolare (RCV) e' un carico a ponte tra HPOUT3L e HPOUT3R, quindi i due canali in fase si annullano. Si pilota OUT3L da solo.
- Causa dell'inudibile precedente: volume del mixer scritto 0x20 (circa -48 dB) invece di 0x80 (0 dB, default). Corretto (MIX_VOL_SAFE = 0x80).
- Comando pronto: `adb shell aud beep MS PCT` (MS e PCT in ESADECIMALE: 1000 = 4096 ms; MS max 0x1388 = 5000, PCT max 0x14 = 20 dec; se si mette 20 esadecimale vale 32 e viene tagliato a 20). Fa da solo init + clock + tono OUT3L + spegnimento del tono.
- Modi 2 e 3 (OUT1/EPOUT) non funzionano; non servono.
- Mancano: altoparlante principale (amp esterno su SPKDAT1, probabile MAX98505/06), audio vero (I2S/ABOX dall'AP: il codec da solo sa fare solo tono), frequenza del tono (1 kHz fisso), driver Windows (non esiste).

## 10 dic 2026: ALTOPARLANTE PRINCIPALE - amplificatore MAX98506 trovato e acceso (boot-t84.img), suono DA CONFERMARE
Dal dtsi vendor (exynos8890-hero2lte_eur_open_00.dts) e da sound/soc/codecs/max98506.c + samsung/lucky_arizona.c:
- Amplificatore **MAX98506 @ I2C 0x31** su I2C a bit-bang: **gpd1[0]=SDA, gpd1[1]=SCL** (blocco GPIO PERIC0 0x136D0000, +0x040), aggiunto come **bus 4** in TouchKey.c (ir 4 0x31 0xff 1 = versione, risponde 0x80). Il secondo amp a 0x34 ("sub", interleave) NON risponde: non montato su questo modello.
  Attenzione: ir/iw mascheravano il bus con & 3 (il bus 4 diventava 0 = MUIC): ora & 7 con controllo Bus >= 5.
- gpa2[2] = "max98506_ctrl" e' un INGRESSO (probabile IRQ dell'amp), non un enable. gpa2[6] func 0xF = EINT. L'amp e' alimentato da S-Boot (R038 = 0 = spento ma risponde).
- Percorso audio: codec **SPKDAT1** (PDM, = OUT5L/R del codec) -> MAX98506 (DAI link "codec-pdm-dsm"). Il link AIF4 -> amp ("codec-dsm") e' solo il monitor V/I. sysclk amp 12,288 MHz (OPCLK del codec), spk-gain 0x14.
- Sequenza amp (da max98506_probe/set_slave/__spk_enable): R038=0; R020=0x02; R021=0xC8; R027-29=0xFF; R02A=0xF0; R02C=0xD9; R02D=0x60|gain(0x14); R02F=0x00; R034=0x12; R01A|=0x40 (clock da BCLK); R01B&=~0x0F; R036=0x93 (BST_EN|SPK_EN|V/I mon); R037=0x00; R03A=0xF8; poi R038=0x80 (GLOBAL_ENABLE). Letti dopo: R036=0x93, R038=0x80, R01A=0x40, R01B=0x00.
- Lato codec per `aud spk MS PCT [1=lascia acceso]` (esadecimale): OUT5LMIX_INPUT_1 (0x6C0)=0x04 tono, 0x6C1=0x80, DAC_VOL_5L 0x431 con il volume, PDM_SPK1_CTRL_1 0x490 muti tolti, OUTPUT_ENABLES_1 0x400 |= 0x200. Con tono acceso: 0x400=0x200, OUTPUT_STATUS_1 0x401=0x200 (OUT5L attiva).
- DUBBI APERTI: non e' certo che l'amp voglia il segnale come lo diamo (PDM con BCLK/clock dal codec? il driver Samsung non ha una modalita' PDM esplicita); OPCLK del codec non configurato; SPKCLK/SPKDAT1 e rate PDM non toccati. Se non si sente nulla: provare OPCLK 12,288 MHz dal FLL, MAX98506 R01A/R01B/R020 alternativi, o la modalita' I2S da AIF4/AIF1.
- `aud amp` = solo configurazione amp; `aud spk MS PCT` = tono sull'altoparlante (default 20%).

## CORREZIONE 10 dic 2026 (notte): il percorso dell'altoparlante e' AIF4 in I2S, NON il PDM SPKDAT1 (la sezione precedente sul PDM e' superata)
- Nel machine driver Samsung il link PDM sta dentro CONFIG_SND_SAMSUNG_PDM_EXT_AMP ed e' per il MAX98512. Per il MAX98506 vale "codec-dsm": codec **AIF4** (master) <-> amp (slave), I2S, 48 kHz, S16, 2 canali (dsm_params).
- Codec: AIF4 master BCLK 1,536 MHz (indice 11), BCLK/frame 32, slot 16 bit, mixer AIF4TX1/2 (0x7A0/0x7A8) = tono, TX_ENABLES 0x5B9 = 3.
- **CAUSA DEL SILENZIO (trovata da Gemini, 10 dic notte): i pin AIF4 del codec (GPIO27-30, registri 0x1734-0x173B) hanno di default CTRL_1 = 0x2001 = GP_FN 1 = pin GPIO normali. Il dtsi (wlf,gpio-defaults) li imposta a CTRL_1 = 0x2000 / CTRL_2 = 0x6000 (GP_FN 0 = funzione AIF): senza questo BCLK/LRCLK/DATA non escono dal chip.** Il driver ora li scrive in SpkToneOn.
- Amplificatore (sequenza completa): R038=0; R020=0x42 (slot 16 bit + ritardo I2S); R021=0xC0 e R01F=0x00 e R02F=0x00 (registers-of-amp del dts, applicati dopo il probe); R027-29=0xFF; R02A=0xF0; R02C=0xD9; R02D=0x74 (DIV2 summed + gain 0x14); R034=0x12; R01A=0x46 (BCLK come clock, MDLL x8; i bit bassi leggono 0 anche dopo la scrittura); R01B=0x80 (DAI_SR 48 kHz, slave, BSEL 32); R035 bit7=0; R036=0x93; R037=0; R03A=0xF8; poi R038=0x80.
- Esito dell'ascolto prima della correzione dei pin (t83-t87): silenzio; dopo la correzione (boot-t88.img, Gemini): da confermare dall'utente.

## CONFERMATO 10 dic 2026 (notte): L'ALTOPARLANTE PRINCIPALE SUONA (boot-t88.img)
Comando che l'utente ha provato e sentito: `.\strumenti\telefono\usbrun3.ps1 -Image boot-t88.img -Settle 12 -Commands "aud init;aud spk 7d0 14;aud off"` (7d0 esadecimale = 2000 ms; 14 esadecimale = 20%).
`aud spk MS PCT` fa da solo clock + amplificatore + tono su AIF4; non servono `aud clk` ne' `aud amp`. Cosa manca per la musica: dati PCM veri (il codec da solo produce solo il tono a 1 kHz) -> controller I2S dell'AP (I2S0/ABOX) verso AIF1 (o AIF4) del codec.
