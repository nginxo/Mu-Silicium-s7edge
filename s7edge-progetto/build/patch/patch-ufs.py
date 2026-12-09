import shutil
src = "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone/"
d = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/"
shutil.copy(src + "sorgenti/ufs/Ufs.c", d + "Ufs.c")
i = open(d + "BringupTestDxe.inf").read()
if "Ufs.c" not in i:
    i = i.replace("  TouchKey.c\n", "  TouchKey.c\n  Ufs.c\n")
    open(d + "BringupTestDxe.inf", "w").write(i)
print("ok")
