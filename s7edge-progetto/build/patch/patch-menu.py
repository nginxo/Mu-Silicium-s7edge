import shutil
src = "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone/sorgenti/piattaforma/"
d = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe/"
for f in ("BringupTest.c", "DbgFont.h"):
    shutil.copy(src + f, d + f)
print("menu di debug copiato")
