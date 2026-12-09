p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
c = c.replace("UINT32       Col = 0x00FFFFFF;", "UINT32       Col = 0x00606060;")
open(p, "w").write(c)
print("ok", "0x00606060" in c)
