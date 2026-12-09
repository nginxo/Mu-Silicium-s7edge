import re, sys
base = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/"

c = open(base + "BringupTest.c").read()
if "RebootToRecovery" not in c:
    c = c.replace("#include <Library/CacheMaintenanceLib.h>",
                  "#include <Library/CacheMaintenanceLib.h>\n#include <Library/IoLib.h>")
    c = c.replace("#define COUNT_MAX     20",
"""#define COUNT_MAX     20

// Exynos 8890 PMU: Samsung reboot reason (sec_reboot.c) then software reset.
#define PMU_BASE            0x105C0000
#define PMU_SWRESET         0x0400
#define PMU_INFORM2         0x0808
#define PMU_INFORM3         0x080C
#define REASON_RECOVERY     0x12345674
#define RECOVERY_AFTER_TICKS 150  // 30 s at 200 ms""")
    c = c.replace("STATIC\nEFI_STATUS\nEFIAPI\nKeyNotify (",
"""STATIC
VOID
RebootToRecovery (
  VOID
  )
{
  MmioWrite32 (PMU_BASE + PMU_INFORM2, 0x12345678);
  MmioWrite32 (PMU_BASE + PMU_INFORM3, REASON_RECOVERY);
  MmioWrite32 (PMU_BASE + PMU_SWRESET, 1);
  for (;;) {
  }
}

STATIC
EFI_STATUS
EFIAPI
KeyNotify (""", 1)
    c = c.replace("  mTick++;\n  EnsureKeyNotify ();",
"""  mTick++;
  EnsureKeyNotify ();

  if (mTick >= RECOVERY_AFTER_TICKS - 10) {
    FillRect (20, 500, 720, 60, 0x00FF8000); // orange: reboot to recovery imminent
  }
  if (mTick >= RECOVERY_AFTER_TICKS) {
    RebootToRecovery ();
  }""")
    open(base + "BringupTest.c", "w").write(c)

i = open(base + "BringupTestDxe.inf").read()
if "IoLib" not in i:
    i = i.replace("  CacheMaintenanceLib\n", "  CacheMaintenanceLib\n  IoLib\n")
    open(base + "BringupTestDxe.inf", "w").write(i)
print("ok")
