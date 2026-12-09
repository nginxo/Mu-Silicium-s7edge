p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
c = c.replace("Y0 = 650 + (Row % 7) * 170;", "Y0 = 160 + (Row % 7) * 140;")
open(p, "w").write(c)
print("ok")
