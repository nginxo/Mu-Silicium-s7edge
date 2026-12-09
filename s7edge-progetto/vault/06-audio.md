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
