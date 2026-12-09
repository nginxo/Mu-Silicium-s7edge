base = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/"

m = open(base + "Library/MemoryMapLib/MemoryMapLib.c").read()
if "USB DRD" not in m:
    m = m.replace('  {"UFS HCI",',
'''  {"USB DRD",            0x15400000, 0x00010000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"USB PHY",            0x15500000, 0x00010000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},
  {"UFS HCI",''')
    open(base + "Library/MemoryMapLib/MemoryMapLib.c", "w").write(m)

p = base + "Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
if "UsbProbe" not in c:
    c = c.replace("STATIC\nVOID\nRebootToRecovery (",
r'''#define USB_BASE      0x15400000
#define USBPHY_BASE   0x15500000

typedef struct { UINT64 Addr; } PROBE_REG;
STATIC PROBE_REG mProbe[] = {
  { USB_BASE + 0xC120 },    // GSNPSID, expect 0x5533xxxx
  { USB_BASE + 0xC110 },    // GCTL
  { USB_BASE + 0xC704 },    // DCTL
  { USB_BASE + 0xC70C },    // DSTS
  { USB_BASE + 0xC200 },    // GUSB2PHYCFG0
  { USB_BASE + 0xC2C0 },    // GUSB3PIPECTL0
  { USBPHY_BASE + 0x00 },
  { USBPHY_BASE + 0x04 },
  { USBPHY_BASE + 0x08 },
  { USBPHY_BASE + 0x0C }
};
STATIC BOOLEAN mProbed;

STATIC
VOID
UsbProbe (
  VOID
  )
{
  UINTN  Row;
  UINT32 Bit;
  UINT32 Value;

  for (Row = 0; Row < ARRAY_SIZE (mProbe); Row++) {
    // Marker: orange = about to read this row (stays if the bus hangs).
    FillRect (20, 650 + Row * 44, 30, 30, 0x00FF8000);
    Value = MmioRead32 (mProbe[Row].Addr);
    FillRect (20, 650 + Row * 44, 30, 30, 0x0000FF00);
    for (Bit = 0; Bit < 32; Bit++) {
      FillRect (70 + Bit * 40, 650 + Row * 44, 34, 30, ((Value >> (31 - Bit)) & 1) != 0 ? 0x00FFFFFF : 0x00303030);
    }
  }
}

STATIC
VOID
RebootToRecovery (''', 1)
    c = c.replace("  if (mTick >= RECOVERY_AFTER_TICKS - 10) {",
"""  if (!mProbed && mTick >= 20) {
    mProbed = TRUE;
    UsbProbe ();
  }

  if (mTick >= RECOVERY_AFTER_TICKS - 10) {""", 1)
    c = c.replace("#define RECOVERY_AFTER_TICKS 150  // 30 s at 200 ms",
                  "#define RECOVERY_AFTER_TICKS 250  // 50 s at 200 ms")
    open(p, "w").write(c)
print("ok")
