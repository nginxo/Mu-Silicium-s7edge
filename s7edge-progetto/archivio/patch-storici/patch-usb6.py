p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
a = c.find("STATIC\nVOID\nUsbProbe (")
if a >= 0:
    b = c.index("\n}\n", a) + 3
    c = c[:a] + c[b:].lstrip("\n")
    open(p, "w").write(c)
print("ok", a)
