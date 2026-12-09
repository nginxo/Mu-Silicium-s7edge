p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/BringupTest.c"
c = open(p).read()
marker = "STATIC\nUINT32\nCountFrames ("
first = c.find(marker)
second = c.find(marker, first + 1)
if second > 0:
    end_first = c.index("\n}\n", first) + 3
    c = c[:first] + c[end_first:].lstrip("\n")
    open(p, "w").write(c)
print("duplicati rimossi" if second > 0 else "nessun duplicato", c.count("CountFrames ("))
