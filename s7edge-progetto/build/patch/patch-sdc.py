import shutil
src = "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone/"
d = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/"
shutil.copy(src + "sorgenti/sd/Sd.c", d + "Sd.c")
i = open(d + "BringupTestDxe.inf").read()
if "Sd.c" not in i:
    i = i.replace("  Ufs.c\n", "  Ufs.c\n  Sd.c\n")
    open(d + "BringupTestDxe.inf", "w").write(i)
print("ok")
