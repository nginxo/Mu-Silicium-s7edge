/**
  Minimal polled Exynos HSI2C master (auto mode), after Samsung 3.18 i2c-exynos5.c.
  Used only to read/write the MAX77854 MUIC (I2C addr 0x25) on hsi2c@13650000.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>

#define HSI2C_CTL          0x00
#define HSI2C_FIFO_CTL     0x04
#define HSI2C_TRAILIG_CTL  0x08
#define HSI2C_INT_ENABLE   0x20
#define HSI2C_INT_STATUS   0x24
#define HSI2C_FIFO_STATUS  0x30
#define HSI2C_TX_DATA      0x34
#define HSI2C_RX_DATA      0x38
#define HSI2C_CONF         0x40
#define HSI2C_AUTO_CONF    0x44
#define HSI2C_TIMEOUT      0x48
#define HSI2C_TRANS_STATUS 0x50
#define HSI2C_ADDR         0x70

#define HSI2C_MASTER       (1U << 3)
#define HSI2C_RXCHON       (1U << 6)
#define HSI2C_TXCHON       (1U << 7)
#define HSI2C_AUTO_MODE    (1U << 31)
#define HSI2C_READ_WRITE   (1U << 16)
#define HSI2C_STOP_AFTER   (1U << 17)
#define HSI2C_MASTER_RUN   (1U << 31)
#define HSI2C_TIMEOUT_EN   (1U << 31)
#define HSI2C_TRANSFER_DONE (1U << 7)

STATIC UINTN mBase;

STATIC UINT32 R (UINTN O) { return MmioRead32 (mBase + O); }
STATIC VOID   W (UINTN O, UINT32 V) { MmioWrite32 (mBase + O, V); }

// Snapshot of the controller registers for on-screen debugging.
UINT32 gHsi2cRegs[4];

VOID
Hsi2cSnapshot (
  VOID
  )
{
  gHsi2cRegs[0] = R (HSI2C_CTL);
  gHsi2cRegs[1] = R (HSI2C_CONF);
  gHsi2cRegs[2] = R (HSI2C_TRANS_STATUS);
  gHsi2cRegs[3] = R (HSI2C_FIFO_STATUS);
}

VOID
Hsi2cInit (
  UINTN Base
  )
{
  UINT32 Conf;

  mBase = Base;
  W (HSI2C_CTL, R (HSI2C_CTL) | (1U << 31));
  gBS->Stall (10);
  W (HSI2C_CTL, R (HSI2C_CTL) & ~(1U << 31));
  W (HSI2C_TIMEOUT, R (HSI2C_TIMEOUT) & ~HSI2C_TIMEOUT_EN);
  W (HSI2C_CTL, 1U | HSI2C_MASTER);
  W (HSI2C_TRAILIG_CTL, 0xF);
  Conf = R (HSI2C_CONF);
  W (HSI2C_CONF, Conf | HSI2C_AUTO_MODE);
}

// Returns 0 on success, negative on timeout/error. Always ends with STOP. Mirrors Linux 6.18 i2c-exynos5.c message_start().
INTN
Hsi2cXfer (
  UINT32  Addr,
  BOOLEAN Read,
  UINT8   *Buf,
  UINT32  Len
  )
{
  UINT32 Ctl;
  UINT32 Fifo;
  UINT32 IntEn;
  UINT32 Auto;
  UINT32 Done = 0;
  UINT32 I;
  UINT32 St;
  UINT32 Trig = (Len > 64) ? 48 : Len;

  W (HSI2C_TIMEOUT, R (HSI2C_TIMEOUT) & ~HSI2C_TIMEOUT_EN);
  Ctl  = R (HSI2C_CTL) & ~(HSI2C_TXCHON | HSI2C_RXCHON);
  Fifo = 0x3;
  IntEn = (1U << 9);
  Auto = 0;
  if (Read) {
    Ctl   |= HSI2C_RXCHON;
    Auto  |= HSI2C_READ_WRITE;
    Fifo  |= (Trig << 4);
    IntEn |= (1U << 1) | (1U << 6);
  } else {
    Ctl   |= HSI2C_TXCHON;
    Fifo  |= (Trig << 16);
    IntEn |= (1U << 0);
  }
  W (HSI2C_ADDR, (Addr & 0x3FFU) << 10);
  W (HSI2C_FIFO_CTL, Fifo);
  W (HSI2C_CTL, Ctl);
  W (HSI2C_INT_STATUS, 0xFFFFFFFF);
  W (HSI2C_INT_ENABLE, IntEn);
  Auto |= HSI2C_STOP_AFTER | Len | HSI2C_MASTER_RUN;
  W (HSI2C_AUTO_CONF, Auto);

  if (Read) {
    for (I = 0; I < 20000 && Done < Len; I++) {
      if ((R (HSI2C_FIFO_STATUS) & 0x1000000) == 0) {
        Buf[Done++] = (UINT8)R (HSI2C_RX_DATA);
      } else {
        St = R (HSI2C_TRANS_STATUS);
        if ((St & 0xE) != 0) {
          return -3;
        }
        gBS->Stall (5);
      }
    }
    return (Done >= Len) ? 0 : -1;
  }

  for (I = 0; I < 20000 && Done < Len; I++) {
    if ((R (HSI2C_FIFO_STATUS) & 0x7F) < 0x40) {
      W (HSI2C_TX_DATA, Buf[Done++]);
    } else {
      gBS->Stall (5);
    }
  }
  if (Done < Len) {
    return -1;
  }
  for (I = 0; I < 20000; I++) {
    UINT32 Is = R (HSI2C_INT_STATUS);
    St = R (HSI2C_TRANS_STATUS);
    if ((St & 0xE) != 0) {
      return -3;
    }
    if ((St & 1) != 0 || (Is & HSI2C_TRANSFER_DONE) != 0) {
      return 0;
    }
    gBS->Stall (5);
  }
  return -2;
}

INTN
Hsi2cReadReg (
  UINT32 Addr,
  UINT8  Reg,
  UINT8  *Out,
  UINT32 Len
  )
{
  INTN Ret;

  Ret = Hsi2cXfer (Addr, FALSE, &Reg, 1);
  if (Ret != 0) {
    return Ret - 10;
  }
  return Hsi2cXfer (Addr, TRUE, Out, Len);
}

INTN
Hsi2cWriteReg (
  UINT32 Addr,
  UINT8  Reg,
  UINT8  Val
  )
{
  UINT8 B[2];

  B[0] = Reg;
  B[1] = Val;
  return Hsi2cXfer (Addr, FALSE, B, 2);
}
