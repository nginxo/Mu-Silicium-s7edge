import sys
cnt = sys.argv[1] if len(sys.argv) > 1 else "0x0C00"
p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
c = c.replace("MmioWrite32 (WDT_BASE + 0x04, 0xFFFF);", "MmioWrite32 (WDT_BASE + 0x04, %s);" % cnt)
c = c.replace("MmioWrite32 (WDT_BASE + 0x08, 0xFFFF);", "MmioWrite32 (WDT_BASE + 0x08, %s);" % cnt)
open(p, "w").write(c)
print("ok", c.count(cnt))
