import re
p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
c2 = re.sub(r"  if \(mTick == \d+\) \{\n    for \(;;\) \{\n    \}\n  \}\n", "", c)
open(p, "w").write(c2)
print("rimosso" if c != c2 else "nessun blocco trovato", "| for(;;) rimasti:", c2.count("for (;;)"))
