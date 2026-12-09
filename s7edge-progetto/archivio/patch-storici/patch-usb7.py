p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
a = c.find("typedef struct { UINT64 Addr; } PROBE_REG;")
b = c.find("};", a) + 3 if a >= 0 else -1
if a >= 0:
    c = c[:a] + c[b:]
c = c.replace("STATIC UINT32  mVal[ARRAY_SIZE (mProbe)];\n", "")
c = c.replace("ARRAY_SIZE (mProbe)", "10")
open(p, "w").write(c)
print("ok")
