p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
if "SdRailsOff" not in c:
    c = c.replace("STATIC BOOLEAN mWdtArmed;", "VOID SdRailsOff (VOID);\nSTATIC BOOLEAN mWdtArmed;", 1)
    c = c.replace("  MmioWrite32 (RUNFLAG, 0);\n  MmioWrite32 (PMU_BASE + PMU_INFORM2, 0x12345678);\n  MmioWrite32 (PMU_BASE + PMU_INFORM3, REASON_RECOVERY);\n  MmioWrite32 (PMU_BASE + PMU_SWRESET, 1);\n  for (;;) {\n  }\n}",
                  "  SdRailsOff ();\n  MmioWrite32 (RUNFLAG, 0);\n  MmioWrite32 (PMU_BASE + PMU_INFORM2, 0x12345678);\n  MmioWrite32 (PMU_BASE + PMU_INFORM3, REASON_RECOVERY);\n  MmioWrite32 (PMU_BASE + PMU_SWRESET, 1);\n  for (;;) {\n  }\n}", 1)
    open(p, "w").write(c)
print("ok", "SdRailsOff" in c)
