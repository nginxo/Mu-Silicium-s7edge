#!/usr/bin/env python3
# Crea un disco di prova avviabile (GPT + FAT32 "BOOTTEST" con \EFI\BOOT\BOOTAA64.EFI) grande come RAMTEST.IMG e
# prepara il piano per sdraw.ps1 che lo scrive SOPRA L'INIZIO di RAMTEST.IMG nella partizione exFAT della microSD
# di sviluppo (solo i blocchi non vuoti). Si lancia da WSL come root:
#   python3 mkboottest.py APP.efi OUTDIR [PIANO_ESISTENTE_exfat_ex.img]
# Serve: sfdisk, mkfs.fat, mtools. Non tocca nessun disco: lavora su file in /root.
import mmap, os, subprocess, sys, hashlib

app, outdir = sys.argv[1], sys.argv[2]
EX = "/root/exfat-card/ex.img"                 # immagine della partizione exFAT (come scritta sulla scheda)
OLD = "/root/ramtest/ramtest.img"              # vecchio RAMTEST.IMG, per trovare dove sta nella scheda
P2_START = 33556480                            # LBA di inizio della partizione EXFTEST sulla scheda
SIZE = os.path.getsize(OLD)                    # 1153433600 = 1100 MiB
IMG = "/root/boottest.img"
os.makedirs(outdir, exist_ok=True)

# 1) dove sta RAMTEST.IMG dentro ex.img
head = open(OLD, "rb").read(4096)
with open(EX, "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as m:
    off = m.find(head)
    assert off >= 0 and off % 512 == 0, "RAMTEST.IMG non trovato in ex.img"
    assert m.find(head, off + 1) < 0, "piu' di una copia: ambiguo"
start_lba = P2_START + off // 512
print("RAMTEST.IMG inizia a LBA", start_lba)

# 2) disco di prova
with open(IMG, "wb") as f:
    f.truncate(SIZE)
last = SIZE // 512 - 34
subprocess.run(["sfdisk", "--quiet", IMG], check=True, input=f"label: gpt\nstart=2048, size={(last - 2048 + 1)}, type=U\n".encode())
subprocess.check_call(["mkfs.fat", "-F", "32", "-n", "BOOTTEST", "-s", "8", "--offset", "2048", IMG, str((last - 2048 + 1) // 2)])
if os.path.isdir(app):     # una cartella (es. media di WinPE): copiata intera nella radice
    for name in sorted(os.listdir(app)):
        subprocess.check_call(["mcopy", "-s", "-i", IMG + "@@1048576", os.path.join(app, name), "::/"])
else:
    for cmd in (["mmd", "-i", IMG + "@@1048576", "::EFI"], ["mmd", "-i", IMG + "@@1048576", "::EFI/BOOT"],
                ["mcopy", "-i", IMG + "@@1048576", app, "::EFI/BOOT/BOOTAA64.EFI"]):
        subprocess.check_call(cmd)

# 3) piano: blocchi da 32768 settori che contengono dati non nulli
CH = 32768
zero = bytes(CH * 512)
lines = []
with open(IMG, "rb") as f:
    n = 0
    while True:
        b = f.read(CH * 512)
        if not b:
            break
        if b != zero[:len(b)]:
            name = "%09x.bin" % (start_lba + n * CH)
            open(os.path.join(outdir, name), "wb").write(b)
            lines.append("%d %d %s %08x %s" % (start_lba + n * CH, len(b) // 512, name, 0, hashlib.md5(b).hexdigest()))
        n += 1
open(os.path.join(outdir, "plan.txt"), "w").write("\n".join(lines) + "\n")
print("piano:", len(lines), "blocchi non vuoti in", outdir)
