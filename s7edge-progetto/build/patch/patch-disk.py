# Aggiunge al volume firmware (DXE.inc) lo stack dischi/FAT anche senza UNIXNU_PAYLOAD (serve alla microSD come disco UEFI).
# Idempotente: se il marcatore c'e' gia' non fa nulla.
p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Include/DXE.inc"
c = open(p).read()
MARK = "# S7 bringup: storage stack (DiskIo/Partition/Fat)"
if MARK not in c:
    block = (MARK + "\n"
             "  INF MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf\n"
             "  INF MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf\n"
             "  INF MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf\n"
             "  INF FatPkg/EnhancedFatDxe/Fat.inf\n\n")
    # i quattro INF dentro il blocco UNIXNU_PAYLOAD vanno tolti per non duplicarli quando UNIXNU_PAYLOAD=1
    for l in ["  INF MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf\n",
              "  INF MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf\n",
              "  INF MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf\n",
              "  INF FatPkg/EnhancedFatDxe/Fat.inf\n"]:
        c = c.replace(l, "", 1)
    anchor = "!if $(USE_CUSTOM_DISPLAY_DRIVER) == 0\n"
    assert anchor in c
    c = c.replace(anchor, block + anchor, 1)
    open(p, "w").write(c)
print("ok", MARK in c)
