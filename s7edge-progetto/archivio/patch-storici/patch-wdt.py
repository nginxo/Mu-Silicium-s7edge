import re, sys
hang = int(sys.argv[1]) if len(sys.argv) > 1 else 0
base = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/"

m = open(base + "Library/MemoryMapLib/MemoryMapLib.c").read()
if '"WDT"' not in m:
    m = m.replace('  {"UFS HCI",', '  {"WDT",                0x10020000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO,   NS_DEVICE},\n  {"UFS HCI",')
    open(base + "Library/MemoryMapLib/MemoryMapLib.c", "w").write(m)

p = base + "Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
if "WdtPet" not in c:
    c = c.replace("STATIC\nVOID\nRebootToRecovery (", r'''#define WDT_BASE   0x10020000
STATIC BOOLEAN mWdtArmed;

STATIC
VOID
WdtArm (
  VOID
  )
{
  // Hang safety net: if we stop petting, the SoC resets into recovery.
  MmioWrite32 (PMU_BASE + PMU_INFORM2, 0x12345678);
  MmioWrite32 (PMU_BASE + PMU_INFORM3, REASON_RECOVERY);
  MmioAnd32 (PMU_BASE + 0x408, ~(1U << 24));
  MmioAnd32 (PMU_BASE + 0x40C, ~(1U << 24));
  MmioWrite32 (WDT_BASE + 0x04, 0xFFFF);
  MmioWrite32 (WDT_BASE + 0x08, 0xFFFF);
  MmioWrite32 (WDT_BASE + 0x00, (0xFFU << 8) | (3U << 3) | (1U << 5) | 1U);
  mWdtArmed = TRUE;
}

STATIC
VOID
WdtPet (
  VOID
  )
{
  if (mWdtArmed) {
    MmioWrite32 (WDT_BASE + 0x08, 0xFFFF);
  }
}

STATIC
VOID
RebootToRecovery (''', 1)
    c = c.replace("  mTick++;\n  EnsureKeyNotify ();", "  mTick++;\n  if (!mWdtArmed) {\n    WdtArm ();\n  }\n  WdtPet ();\n  EnsureKeyNotify ();", 1)
    open(p, "w").write(c)

c = open(p).read()
c = re.sub(r"\n  if \(mTick == HANGTEST\)[^\n]*\n[^\n]*\n[^\n]*\n  \}\n", "\n", c)
if hang:
    c = c.replace("  WdtPet ();\n", "  WdtPet ();\n  if (mTick == %d) {\n    for (;;) {\n    }\n  }\n" % hang, 1) if ("mTick == %d" % hang) not in c else c
open(p, "w").write(c)
print("ok hang=%d" % hang)
