/**
  Cirrus Logic CS47L91 (Madera) audio codec, hero2lte.

  Il codec e' su spi_0 (0x14d20000): qui l'SPI e' pilotato a mano (bit-bang) sui pin gpe2
  del blocco GPIO PERIC1, cosi' non servono i clock del controller SPI.
    gpe2-0 = SCLK, gpe2-1 = CS, gpe2-2 = MISO, gpe2-3 = MOSI;  reset codec = gpe6-5 (alto = attivo).
  Alimentazioni: LDO30 (1,8 V, reg 0x5A) e LDO31 (1,2 V, reg 0x5B) del PMIC s2mps16 (I2C 0x66, bus soft 3):
  le accende S-Boot, qui si controlla soltanto.
  Frame Madera: indirizzo 32 bit BE (bit 31 = lettura), 16 bit di padding, dato 16 bit BE. SPI modo 0.

  SICUREZZA: il volume non puo' superare AUDIO_VOL_MAX_PCT (richiesta dell'utente: prove in condominio).
  I registri della sezione di uscita (0x400-0x47F) NON si scrivono con "aud wr": passano solo da
  operazioni che applicano il limite.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>

#define AUDIO_VOL_MAX_PCT   100    // l'utente ha autorizzato fino al 100% (10 dic 2026); era 20 per le prime prove

#define SPI_CON   0x14CC00A0UL     // gpe2
#define SPI_DAT   0x14CC00A4UL
#define RST_CON   0x14CC0040UL     // gpe6
#define RST_DAT   0x14CC0044UL
#define PIN_CLK   0
#define PIN_CS    1
#define PIN_MISO  2
#define PIN_MOSI  3
#define PIN_RST   5

#define MADERA_ID_CS47L90   0x6364     // vale anche per CS47L91

// MCLK1 del codec = clock 26 MHz dell'AP (vclk oscclk_aud): PMU_DEBUG bit 8..12 = TCXO_IN0..4 a 1, bit 0 = CLKOUT0_DISABLE a 0.
#define PMU_DEBUG           0x105C0A00UL
#define PMU_DEBUG_MCLK_ON   0x00001F00UL

INTN BitI2cRead (UINT32 Bus, UINT8 Addr, UINT8 Reg, UINT8 *Out, UINT32 Len);
INTN BitI2cWrite (UINT32 Bus, UINT8 Addr, UINT8 Reg, UINT8 Val);

// Amplificatore altoparlante principale: MAX98506 a 0x31 sul bus I2C a bit-bang 4 (gpd1[0]=SDA, gpd1[1]=SCL).
#define AMP_BUS   4
#define AMP_ADDR  0x31

STATIC BOOLEAN mInit;
STATIC UINT32  mSavedSpiCon;
STATIC UINT32  mSavedSpiDat;
STATIC UINT32  mSavedRstCon;
STATIC UINT32  mSavedRstDat;
STATIC BOOLEAN mPmuSaved;
STATIC BOOLEAN mClkOn;
STATIC UINT32  mSavedPmuDebug;

STATIC
VOID
SpiSet (
  IN UINT32 Pin,
  IN UINT32 High
  )
{
  if (High != 0) {
    MmioOr32 (SPI_DAT, 1U << Pin);
  } else {
    MmioAnd32 (SPI_DAT, ~(1U << Pin));
  }
}

STATIC
UINT8
SpiByte (
  IN UINT8 Out
  )
{
  UINT8  In = 0;
  UINT32 I;

  for (I = 0; I < 8; I++) {
    SpiSet (PIN_MOSI, (Out >> (7 - I)) & 1);
    gBS->Stall (1);
    SpiSet (PIN_CLK, 1);
    gBS->Stall (1);
    In = (UINT8)((In << 1) | ((MmioRead32 (SPI_DAT) >> PIN_MISO) & 1));
    SpiSet (PIN_CLK, 0);
  }
  return In;
}

STATIC
UINT32
SpiXfer (
  IN BOOLEAN Read,
  IN UINT32  Reg,
  IN UINT32  Val
  )
{
  UINT32 Hi;
  UINT32 Lo;

  SpiSet (PIN_CS, 0);
  gBS->Stall (2);
  SpiByte ((UINT8)((Reg >> 24) | (Read ? 0x80 : 0)));
  SpiByte ((UINT8)(Reg >> 16));
  SpiByte ((UINT8)(Reg >> 8));
  SpiByte ((UINT8)Reg);
  SpiByte (0);   // padding 16 bit
  SpiByte (0);
  Hi = SpiByte (Read ? 0 : (UINT8)(Val >> 8));
  Lo = SpiByte (Read ? 0 : (UINT8)Val);
  gBS->Stall (2);
  SpiSet (PIN_CS, 1);
  gBS->Stall (2);
  return (Hi << 8) | Lo;
}

STATIC UINT32 Rd (UINT32 Reg) { return SpiXfer (TRUE, Reg, 0); }
STATIC VOID   Wr (UINT32 Reg, UINT32 Val) { SpiXfer (FALSE, Reg, Val & 0xFFFF); }
STATIC VOID   Upd (UINT32 Reg, UINT32 Mask, UINT32 Val) { Wr (Reg, (Rd (Reg) & ~Mask) | (Val & Mask)); }

// Registri Madera (CS47L90/91) usati qui. Valori da Linux sound/soc/codecs/madera.c e registers.h.
#define R_TONE_GEN_1        0x020
#define R_SYSTEM_CLOCK_1    0x101
#define R_SAMPLE_RATE_1     0x102
#define R_FLL1_CTRL_1       0x171
#define R_FLL1_CTRL_2       0x172
#define R_FLL1_CTRL_3       0x173    // THETA
#define R_FLL1_CTRL_4       0x174    // LAMBDA
#define R_FLL1_CTRL_5       0x175    // FRATIO [11:8]
#define R_FLL1_CTRL_6       0x176    // REFCLK_DIV [7:6], REFCLK_SRC [3:0]
#define R_FLL1_CTRL_7       0x179    // GAIN [5:2]
#define R_FLL1_EFS_2        0x17A    // PHASE_ENA [11], PHASE_GAIN [15:12]
#define R_OUTPUT_ENABLES_1  0x400    // OUT3L_ENA = bit 5
#define R_DAC_VOL_3L        0x421    // VOL [7:0] (0x80 = 0 dB, 0,5 dB/passo), MUTE bit 8, VU bit 9
#define R_OUT3LMIX_SRC      0x6A0    // 0x04 = Tone Generator 1
#define R_OUT3LMIX_VOL      0x6A1    // [7:1], 0x80 = 0 dB (default), 1 dB/passo, minimo -32 dB

// Limite di volume: DAC al 20% lineare = -14 dB = 28 passi sotto 0x80.
#define DAC_VOL_20PCT       0x64
// Mixer a 0 dB. ATTENZIONE: nel registro il campo [7:1] ha 0 dB = 0x80 (default del chip), 0x20 sarebbe -48 dB:
// con 0x20 il tono era inudibile (errore del 9-10 dic). Il livello totale e' quello del DAC, al massimo il 20% (-14 dB).
#define MIX_VOL_SAFE        0x80

// Tabella percentuale -> registro DAC. Qualsiasi valore sopra AUDIO_VOL_MAX_PCT viene tagliato.
STATIC
UINT32
DacVolFromPct (
  IN UINT32 Pct
  )
{
  if (Pct > AUDIO_VOL_MAX_PCT) {
    Pct = AUDIO_VOL_MAX_PCT;
  }
  if (Pct >= 100) return 0x80;             // 0 dB
  if (Pct >= 70) return 0x78;              // -4 dB
  if (Pct >= 50) return 0x74;              // -6 dB
  if (Pct >= 30) return 0x6C;              // -10 dB
  if (Pct >= 20) return DAC_VOL_20PCT;     // -14 dB
  if (Pct >= 10) return 0x58;              // -20 dB
  if (Pct >= 5)  return 0x4C;              // -26 dB
  if (Pct >= 2)  return 0x3C;              // -34 dB
  return 0x30;                             // -40 dB
}

STATIC
VOID
ClockOff (
  VOID
  )
{
  mClkOn = FALSE;
  Wr (R_SYSTEM_CLOCK_1, 0x0004);           // SYSCLK spento (ENA = 0), sorgente FLL1 lasciata
  Upd (R_FLL1_CTRL_1, 0x0001, 0);          // FLL1 spento
}

// FLL1 -> 98,304 MHz per SYSCLK. Parametri calcolati con lo stesso algoritmo di madera_calc_fll.
//   Src 0: MCLK1 = 26 MHz (clock AP): REFDIV 1 (13 MHz), FRATIO 0, N 7, THETA 913, LAMBDA 1625, GAIN 5
//   Src 1: MCLK2 = 32768 Hz (PMIC):  REFDIV 0, FRATIO 15, N 187, THETA 1, LAMBDA 2, GAIN 0
STATIC
UINT32
ClockOn (
  IN UINT32 Src
  )
{
  UINT32 I;

  if (Src == 0) {
    if (!mPmuSaved) {
      mSavedPmuDebug = MmioRead32 (PMU_DEBUG);
      mPmuSaved = TRUE;
    }
    MmioAndThenOr32 (PMU_DEBUG, ~1UL, PMU_DEBUG_MCLK_ON);   // 26 MHz verso il codec
    gBS->Stall (1000);
    Wr (R_FLL1_CTRL_3, 913);
    Wr (R_FLL1_CTRL_4, 1625);
    Upd (R_FLL1_CTRL_5, 0x0F00, 0U << 8);
    Upd (R_FLL1_CTRL_6, 0x00CF, (1U << 6) | 0U);         // div 2, sorgente MCLK1
    Upd (R_FLL1_CTRL_7, 0x003C, 5U << 2);
    Upd (R_FLL1_EFS_2, 0xF800, 2U << 12);
    Wr (R_FLL1_CTRL_2, 0x8000 | 7);
  } else {
    Wr (R_FLL1_CTRL_3, 1);
    Wr (R_FLL1_CTRL_4, 2);
    Upd (R_FLL1_CTRL_5, 0x0F00, 15U << 8);
    Upd (R_FLL1_CTRL_6, 0x00CF, (0U << 6) | 1U);         // div 1, sorgente MCLK2
    Upd (R_FLL1_CTRL_7, 0x003C, 0);
    Upd (R_FLL1_EFS_2, 0xF800, 2U << 12);
    Wr (R_FLL1_CTRL_2, 0x8000 | 187);
  }
  Upd (R_FLL1_CTRL_1, 0x0003, 0x0001);                    // FLL1_ENA = 1, FREERUN = 0 (il default del chip e' FREERUN = 1)
  for (I = 0; I < 100 && (Rd (0x1881) & 0x0100) == 0; I++) {   // attesa lock (IRQ1_RAW_STATUS_2 bit 8)
    gBS->Stall (1000);
  }
  Wr (R_SAMPLE_RATE_1, 0x0003);                           // 48 kHz
  Wr (R_SYSTEM_CLOCK_1, (4U << 8) | 0x40 | 0x4);          // SYSCLK 98 MHz, ENA, sorgente FLL1
  gBS->Stall (5000);
  mClkOn = TRUE;
  return (Rd (0x1881) >> 8) & 1;                          // 1 = FLL1 agganciato
}

// Tono interno del codec (1 kHz). Pct e' il volume richiesto, tagliato a 20. Mode sceglie l'uscita:
//   0 = OUT3L (HPOUT3L)            1 = OUT3L + OUT3R (L e R in fase)
//   2 = OUT1 mono + EP_SEL (EPOUT, uscita auricolare del codec)      3 = OUT1 L+R (cuffie)
// Tutti i DAC usati ricevono lo stesso volume limitato.
#define R_OUT1LMIX_SRC      0x680
#define R_OUT1LMIX_VOL      0x681
#define R_OUT1RMIX_SRC      0x688
#define R_OUT1RMIX_VOL      0x689
#define R_OUT3RMIX_SRC      0x6A8
#define R_OUT3RMIX_VOL      0x6A9
#define R_DAC_VOL_1L        0x411
#define R_DAC_VOL_1R        0x415
#define R_DAC_VOL_3R        0x425
#define R_OUTPATH_1         0x412    // OUT1_MONO = bit 12

STATIC
VOID
ToneOff (
  VOID
  )
{
  Wr (R_TONE_GEN_1, 0);
  Upd (R_OUTPUT_ENABLES_1, 0x8000 | 0x00F0 | 0x0030 | 0x000C, 0);   // EP_SEL, OUT1L/R, OUT3L/R, (OUT2L/R) spenti
  Wr (R_DAC_VOL_3L, 0x0300);                          // muto + VU
  Wr (R_DAC_VOL_3R, 0x0300);
  Wr (R_DAC_VOL_1L, 0x0300);
  Wr (R_DAC_VOL_1R, 0x0300);
  Upd (R_OUTPATH_1, 0x1000, 0);
  Wr (R_OUT3LMIX_SRC, 0);
  Wr (R_OUT3RMIX_SRC, 0);
  Wr (R_OUT1LMIX_SRC, 0);
  Wr (R_OUT1RMIX_SRC, 0);
}

STATIC
VOID
ToneOn (
  IN UINT32 Pct,
  IN UINT32 Mode
  )
{
  UINT32 Vol = 0x0200 | DacVolFromPct (Pct);         // VU + volume limitato, MUTE = 0

  ToneOff ();
  if (Mode == 0 || Mode == 1) {
    Wr (R_OUT3LMIX_SRC, 0x04);
    Wr (R_OUT3LMIX_VOL, MIX_VOL_SAFE);
    Wr (R_DAC_VOL_3L, Vol);
    Upd (R_OUTPUT_ENABLES_1, 0x0020, 0x0020);        // OUT3L_ENA
    if (Mode == 1) {
      Wr (R_OUT3RMIX_SRC, 0x04);
      Wr (R_OUT3RMIX_VOL, MIX_VOL_SAFE);
      Wr (R_DAC_VOL_3R, Vol);
      Upd (R_OUTPUT_ENABLES_1, 0x0010, 0x0010);      // OUT3R_ENA
    }
  } else {
    Wr (R_OUT1LMIX_SRC, 0x04);
    Wr (R_OUT1LMIX_VOL, MIX_VOL_SAFE);
    Wr (R_DAC_VOL_1L, Vol);
    if (Mode == 2) {
      Upd (R_OUTPATH_1, 0x1000, 0x1000);             // OUT1_MONO
      Upd (R_OUTPUT_ENABLES_1, 0x8000, 0x8000);      // EP_SEL: OUT1 verso EPOUT
      Upd (R_OUTPUT_ENABLES_1, 0x0080, 0x0080);      // OUT1L_ENA
    } else {
      Wr (R_OUT1RMIX_SRC, 0x04);
      Wr (R_OUT1RMIX_VOL, MIX_VOL_SAFE);
      Wr (R_DAC_VOL_1R, Vol);
      Upd (R_OUTPUT_ENABLES_1, 0x00C0, 0x00C0);      // OUT1L_ENA + OUT1R_ENA
    }
  }
  gBS->Stall (40000);                                // sequenza di abilitazione delle uscite HP (~34 ms)
  Wr (R_TONE_GEN_1, 0x0001);                         // TONE1_ENA
}

STATIC UINT8 AmpRd (UINT8 Reg) { UINT8 V = 0xEE; BitI2cRead (AMP_BUS, AMP_ADDR, Reg, &V, 1); return V; }
STATIC VOID  AmpWr (UINT8 Reg, UINT8 Val) { BitI2cWrite (AMP_BUS, AMP_ADDR, Reg, Val); }
STATIC VOID  AmpUpd (UINT8 Reg, UINT8 Mask, UINT8 Val) { AmpWr (Reg, (UINT8)((AmpRd (Reg) & ~Mask) | (Val & Mask))); }

STATIC BOOLEAN mAmpOn;

// Sequenza del driver Samsung max98506.c (probe + set_slave + __max98506_spk_enable), amplificatore singolo, gain 0x14.
STATIC
UINT32
AmpOn (
  VOID
  )
{
  UINT8 Ver = AmpRd (0xFF);

  if (Ver != 0x80 && Ver != 0x50 && Ver != 0x40) {
    return 0xE0000030 | Ver;                    // l'amplificatore non risponde
  }
  AmpWr (0x38, 0x00);                           // GLOBAL_ENABLE off
  AmpWr (0x20, 0x40 | 0x02);                    // FORMAT: slot da 16 bit (CHANSZ_16) + ritardo I2S
  AmpWr (0x21, 0xC0);                           // TDM slot (registers-of-amp del dts: 0x21 = 0xC0, applicato dopo il probe)
  AmpWr (0x1F, 0x00);                           // registers-of-amp: 0x1F = 0x00
  AmpWr (0x27, 0xFF);
  AmpWr (0x28, 0xFF);
  AmpWr (0x29, 0xFF);
  AmpWr (0x2A, 0xF0);
  AmpWr (0x2C, 0xD9);                           // filtri
  AmpWr (0x2D, 0x60 | 0x14);                    // ingresso = somma/2 dei due canali, guadagno 0x14
  AmpWr (0x2F, 0x00);                           // SPK_AMP (registers-of-amp del dts)
  AmpWr (0x34, 0x12);                           // ALC
  AmpUpd (0x1A, 0x4F, 0x40 | 6);                // clock dal BCLK (set_slave) + MDLL x8 (set_clock: 1,536 MHz x 8 = 12,288 MHz)
  AmpUpd (0x1B, 0xFF, 8U << 4);                 // DAI_SR = 8 (48 kHz), slave, BCLK/LRCLK = 32
  AmpUpd (0x35, 0x80, 0x00);                    // BST_SYNC per 48 kHz
  AmpWr (0x36, 0x80 | 0x10 | 0x03);             // BST_EN + SPK_EN + ADC V/I mon
  AmpWr (0x37, 0x00);                           // boost 8,5 V
  AmpWr (0x3A, 0xF8);
  gBS->Stall (2000);
  AmpWr (0x38, 0x80);                           // GLOBAL_ENABLE
  gBS->Stall (5000);
  mAmpOn = TRUE;
  return 0;
}

STATIC
VOID
AmpOff (
  VOID
  )
{
  if (mAmpOn) {
    AmpWr (0x38, 0x00);
    mAmpOn = FALSE;
  }
}

// Tono sull'altoparlante: AIF4 del codec (I2S master, 48 kHz, frame da 32 bit = BCLK 1,536 MHz) verso il MAX98506
// (link "codec-dsm" del machine driver Samsung: moon-aif4 <-> max98506-aif1, I2S, amp slave).
// NOTA: il link PDM (SPKDAT1) del driver Samsung e' dentro CONFIG_SND_SAMSUNG_PDM_EXT_AMP e vale per il MAX98512, non per questo telefono.
#define R_AIF4_BCLK_CTRL    0x5A0
#define R_AIF4_TX_PIN_CTRL  0x5A1
#define R_AIF4_RX_PIN_CTRL  0x5A2
#define R_AIF4_RATE_CTRL    0x5A3
#define R_AIF4_FORMAT       0x5A4
#define R_AIF4_RX_BCLK_RATE 0x5A6
#define R_AIF4_FRAME_CTRL_1 0x5A7
#define R_AIF4_FRAME_CTRL_2 0x5A8
#define R_AIF4_TX_ENABLES   0x5B9
#define R_AIF4TX1MIX_SRC    0x7A0
#define R_AIF4TX1MIX_VOL    0x7A1
#define R_AIF4TX2MIX_SRC    0x7A8
#define R_AIF4TX2MIX_VOL    0x7A9
#define R_GPIO27_CTRL_1     0x1734   // AIF4TXDAT (default 0x2001 = GPIO, 0xF000 = input)
#define R_GPIO30_CTRL_2     0x173B   // fino a AIF4LRCLK (GPIO30): dal dtsi serve 0x2000 / 0x6000

STATIC
VOID
SpkToneOff (
  VOID
  )
{
  Wr (R_TONE_GEN_1, 0);
  Wr (R_AIF4_TX_ENABLES, 0);
  Wr (R_AIF4TX1MIX_SRC, 0);
  Wr (R_AIF4TX2MIX_SRC, 0);
}

STATIC
VOID
SpkToneOn (
  IN UINT32 Pct
  )
{
  UINT32 Vol = DacVolFromPct (Pct);              // stessa scala: 0x80 = 0 dB, 2 passi per dB
  UINT32 Reg;

  SpkToneOff ();
  for (Reg = R_GPIO27_CTRL_1; Reg < R_GPIO30_CTRL_2; Reg += 2) {
    Wr (Reg, 0x2000);                            // GP_FN = 0 (funzione AIF4 su GPIO27..30)
    Wr (Reg + 1, 0x6000);                        // GP_DIR = 0 (uscita, come in exynos8890-sound-cs47l91.dtsi)
  }
  Upd (R_AIF4_RATE_CTRL, 0xF800, 0);             // AIF4 su SYSCLK_1 (48 kHz)
  Upd (R_AIF4_BCLK_CTRL, 0x00BF, 0x20 | 11);     // BCLK master, frequenza indice 11 = 1,536 MHz, non invertito
  Upd (R_AIF4_TX_PIN_CTRL, 0x0005, 0x0001);      // LRCLK master, non invertito
  Upd (R_AIF4_RX_PIN_CTRL, 0x0005, 0x0001);
  Upd (R_AIF4_FORMAT, 0x0007, 2);                // I2S
  Upd (R_AIF4_RX_BCLK_RATE, 0x1FFF, 32);         // 32 BCLK per frame
  Upd (R_AIF4_FRAME_CTRL_1, 0x3FFF, 0x1010);     // TX: 16 bit, slot da 16
  Upd (R_AIF4_FRAME_CTRL_2, 0x3FFF, 0x1010);     // RX: 16 bit, slot da 16
  Wr (R_AIF4TX1MIX_SRC, 0x04);                   // tono -> AIF4 TX1 (slot sinistro)
  Wr (R_AIF4TX1MIX_VOL, Vol);
  Wr (R_AIF4TX2MIX_SRC, 0x04);                   // e TX2 (slot destro): l'amp somma e dimezza i due canali
  Wr (R_AIF4TX2MIX_VOL, Vol);
  Wr (R_AIF4_TX_ENABLES, 0x0003);                // AIF4TX1 + AIF4TX2
  gBS->Stall (10000);
  Wr (R_TONE_GEN_1, 0x0001);
}

// Rimette pin e reset come li ha lasciati S-Boot (reset del codec attivo). Chiamata prima di ogni riavvio.
VOID
AudioRestore (
  VOID
  )
{
  AmpOff ();
  if (!mInit) {
    return;
  }
  MmioAnd32 (RST_DAT, ~(1U << PIN_RST));      // reset attivo
  gBS->Stall (1000);
  MmioWrite32 (SPI_DAT, mSavedSpiDat);
  MmioWrite32 (SPI_CON, mSavedSpiCon);
  MmioWrite32 (RST_DAT, mSavedRstDat);
  MmioWrite32 (RST_CON, mSavedRstCon);
  if (mPmuSaved) {
    MmioWrite32 (PMU_DEBUG, mSavedPmuDebug);
    mPmuSaved = FALSE;
  }
  mClkOn = FALSE;
  mInit = FALSE;
}

// Op: 0 init, 1 id, 2 rd REG, 3 wr REG VAL, 4 off. Come SdDo/UfsDo: 0 = ok, Out[0..3] = risultati.
INTN
AudioDo (
  IN  UINT32 Op,
  IN  UINT32 A,
  IN  UINT32 B,
  IN  UINT32 C,
  OUT UINT32 *Out
  )
{
  UINT8  L30 = 0;
  UINT8  L31 = 0;
  UINT32 Con;

  Out[0] = Out[1] = Out[2] = Out[3] = 0;

  if (Op == 8 && !mInit) {                       // beep parte anche da spento: init automatico
    INTN R = AudioDo (0, 0, 0, 0, Out);

    if (R != 0) {
      return R;
    }
    Out[0] = Out[1] = Out[2] = Out[3] = 0;
  }

  if (Op == 0) {
    if (BitI2cRead (3, 0x66, 0x5A, &L30, 1) != 0 || BitI2cRead (3, 0x66, 0x5B, &L31, 1) != 0) {
      return (INTN)0xE0000011;                 // PMIC illeggibile
    }
    Out[0] = L30;
    Out[1] = L31;
    if ((L30 >> 6) != 3 || (L31 >> 6) != 3) {
      return (INTN)0xE0000010;                 // alimentazioni codec spente: non si va avanti
    }
    if (!mInit) {
      mSavedSpiCon = MmioRead32 (SPI_CON);
      mSavedSpiDat = MmioRead32 (SPI_DAT);
      mSavedRstCon = MmioRead32 (RST_CON);
      mSavedRstDat = MmioRead32 (RST_DAT);
      mInit = TRUE;
    }
    // reset attivo (basso), SPI a riposo: CS alto, CLK e MOSI bassi
    Con = MmioRead32 (RST_CON);
    MmioWrite32 (RST_DAT, MmioRead32 (RST_DAT) & ~(1U << PIN_RST));
    MmioWrite32 (RST_CON, (Con & ~(0xFU << (PIN_RST * 4))) | (1U << (PIN_RST * 4)));
    MmioWrite32 (SPI_DAT, (MmioRead32 (SPI_DAT) | (1U << PIN_CS)) & ~((1U << PIN_CLK) | (1U << PIN_MOSI)));
    Con  = MmioRead32 (SPI_CON);
    Con &= ~((0xFU << (PIN_CLK * 4)) | (0xFU << (PIN_CS * 4)) | (0xFU << (PIN_MISO * 4)) | (0xFU << (PIN_MOSI * 4)));
    Con |= (1U << (PIN_CLK * 4)) | (1U << (PIN_CS * 4)) | (1U << (PIN_MOSI * 4));   // MISO resta ingresso
    MmioWrite32 (SPI_CON, Con);
    gBS->Stall (2000);
    MmioOr32 (RST_DAT, 1U << PIN_RST);          // rilascio del reset
    gBS->Stall (30000);                         // avvio interno del codec (errata DCVDD: 10-15 ms)
    return 0;
  }

  if (Op == 4) {
    if (mInit) {
      ToneOff ();
      ClockOff ();
    }
    AudioRestore ();
    return 0;
  }

  if (!mInit) {
    return (INTN)0xE0000001;                    // prima serve "aud init"
  }

  switch (Op) {
    case 1:
      Out[0] = SpiXfer (TRUE, 0x00, 0);         // SOFTWARE_RESET legge l'ID del chip
      Out[1] = SpiXfer (TRUE, 0x01, 0);         // HARDWARE_REVISION
      Out[2] = SpiXfer (TRUE, 0x00, 0);         // seconda lettura: deve essere uguale
      return (Out[0] == MADERA_ID_CS47L90 && Out[2] == Out[0]) ? 0 : (INTN)0xE0000002;
    case 2:
      Out[0] = SpiXfer (TRUE, A, 0);
      return 0;
    case 3:
      if (A >= 0x400 && A < 0x480) {
        return (INTN)0xE0000003;                // sezione di uscita: solo con il limite di volume
      }
      SpiXfer (FALSE, A, B & 0xFFFF);
      Out[0] = SpiXfer (TRUE, A, 0);            // rilettura
      return 0;
    case 5:                                      // clk: FLL1 + SYSCLK; Out0 = FLL1_CTRL_1, Out1 = SYSTEM_CLOCK_1
      Out[0] = ClockOn (A);
      Out[1] = Rd (R_SYSTEM_CLOCK_1);
      Out[2] = Rd (0x1880);                      // IRQ1_RAW_STATUS_1 (bit 7 = BOOT_DONE)
      Out[3] = Rd (0x1881);                      // IRQ1_RAW_STATUS_2 (bit 8 = FLL1_LOCK)
      return 0;
    case 6:                                      // tone A=1 acceso / 0 spento, B = volume % (max 20), C = modo uscita 0..3
      if (A != 0) {
        ToneOn (B == 0 ? AUDIO_VOL_MAX_PCT : B, C);
      } else {
        ToneOff ();
      }
      Out[0] = Rd (R_OUTPUT_ENABLES_1);
      Out[1] = Rd (R_DAC_VOL_3L) | (Rd (R_DAC_VOL_1L) << 16);
      Out[2] = Rd (R_TONE_GEN_1);
      Out[3] = Rd (0x406);                       // RAW_OUTPUT_STATUS_1
      return 0;
    case 8: {                                    // beep: A = durata in ms (max 5000), B = volume % (max 20). Accende tutto da solo.
      UINT32 Ms = (A == 0) ? 500 : (A > 5000 ? 5000 : A);
      UINT32 Lock;

      if (!mClkOn) {
        Lock = ClockOn (0);
        if (Lock == 0) {
          return (INTN)0xE0000020;                // FLL1 non agganciato: niente suono
        }
      }
      ToneOn (B == 0 ? AUDIO_VOL_MAX_PCT : B, 0);  // modo 0 = OUT3L da solo (l'auricolare e' a ponte L-R: L+R in fase si annullano)
      for (Lock = 0; Lock < Ms; Lock++) {
        gBS->Stall (1000);
      }
      ToneOff ();
      Out[0] = Ms;
      return 0;
    }
    case 9:                                      // amp: configura il MAX98506. Out0 = esito, Out1 = R036, Out2 = R038, Out3 = R1A|R1B<<8
      Out[0] = AmpOn ();
      Out[1] = AmpRd (0x36);
      Out[2] = AmpRd (0x38);
      Out[3] = AmpRd (0x1A) | (AmpRd (0x1B) << 8);
      return (Out[0] == 0) ? 0 : (INTN)Out[0];
    case 10: {                                   // spk: A = ms (max 5000), B = volume % (default 20). Init clock + amp + tono su SPKDAT1.
      UINT32 Ms = (A == 0) ? 500 : (A > 5000 ? 5000 : A);
      UINT32 R;

      if (!mClkOn && ClockOn (0) == 0) {
        return (INTN)0xE0000020;
      }
      if (!mAmpOn) {
        R = AmpOn ();
        if (R != 0) {
          return (INTN)R;
        }
      }
      SpkToneOn (B == 0 ? 20 : B);
      for (R = 0; R < Ms; R++) {
        gBS->Stall (1000);
      }
      Out[0] = AmpRd (0x38);
      Out[1] = Rd (R_AIF4_TX_ENABLES);
      Out[2] = AmpRd (0x03) | (AmpRd (0x04) << 8);   // LIVE_STATUS1/2 dell'amplificatore
      if (C == 0) {                              // C != 0: lascia acceso, per leggere i registri (poi aud off)
        SpkToneOff ();
        AmpOff ();
      }
      return 0;
    }
    case 7:                                      // clkoff
      ToneOff ();
      ClockOff ();
      return 0;
    default:
      return (INTN)0xE00000FF;
  }
}
