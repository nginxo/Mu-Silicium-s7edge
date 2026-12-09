base = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/"
FLAG = "0x0000081C"
c = open(base + "BringupTest.c").read()
if "RUNFLAG" not in c:
    c = c.replace("#define WDT_BASE   0x10020000", "#define WDT_BASE   0x10020000\n#define RUNFLAG    (PMU_BASE + 0x81C)\n#define RUNMAGIC   0xB0071A60")
    # check the flag as the very first thing WdtArm does
    c = c.replace("  // Hang safety net: if we stop petting, the SoC resets into recovery.\n",
"""  // Hang safety net: a previous run that never cleared the flag ended in a hang + watchdog reset.
  if (MmioRead32 (RUNFLAG) == RUNMAGIC) {
    MmioWrite32 (RUNFLAG, 0);
    MmioWrite32 (PMU_BASE + PMU_INFORM2, 0x12345678);
    MmioWrite32 (PMU_BASE + PMU_INFORM3, REASON_RECOVERY);
    MmioWrite32 (PMU_BASE + PMU_SWRESET, 1);
    for (;;) {
    }
  }
  MmioWrite32 (RUNFLAG, RUNMAGIC);
""", 1)
    # clean end: clear the flag before the planned reboot
    c = c.replace("  MmioWrite32 (PMU_BASE + PMU_INFORM2, 0x12345678);\n  MmioWrite32 (PMU_BASE + PMU_INFORM3, REASON_RECOVERY);\n  MmioWrite32 (PMU_BASE + PMU_SWRESET, 1);\n  for (;;) {\n  }\n}",
                  "  MmioWrite32 (RUNFLAG, 0);\n  MmioWrite32 (PMU_BASE + PMU_INFORM2, 0x12345678);\n  MmioWrite32 (PMU_BASE + PMU_INFORM3, REASON_RECOVERY);\n  MmioWrite32 (PMU_BASE + PMU_SWRESET, 1);\n  for (;;) {\n  }\n}", 1)
    # RUNFLAG macro must exist before RebootToRecovery: it is defined next to WDT_BASE, which precedes WdtArm; move RebootToRecovery check
    open(base + "BringupTest.c", "w").write(c)

u = open(base + "UsbGadget.c").read()
if "0x81C" not in u:
    u = u.replace("  MmioWrite32 (PMU_BASE + 0x808, 0x12345678);\n  MmioWrite32 (PMU_BASE + 0x80C, 0x12345670 | Mode);",
                  "  MmioWrite32 (PMU_BASE + 0x81C, 0);\n  MmioWrite32 (PMU_BASE + 0x808, 0x12345678);\n  MmioWrite32 (PMU_BASE + 0x80C, 0x12345670 | Mode);")
    open(base + "UsbGadget.c", "w").write(u)
print("ok", "RUNFLAG" in c, "0x81C" in u)
