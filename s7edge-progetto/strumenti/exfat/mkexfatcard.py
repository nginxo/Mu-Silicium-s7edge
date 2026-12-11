#!/usr/bin/env python3
"""Costruisce (WSL, root) il piano di scrittura per la microSD di sviluppo con una 2a partizione exFAT "EXFTEST" (6 GiB) dopo la FAT32 S7DEV.
Come mkcard.py produce sd-plan-exfat\\plan.txt ("LBA BLOCCHI FILE CHECKSUM") da dare a strumenti\\telefono\\sdwrite.ps1 -Plan ...
Scrive solo: GPT (settori 0..2047 e ultimi 34), i primi 8 MiB della partizione exFAT (metadati) e i cluster NON nulli del resto.
BIG.BIN e' un file da 4500 MiB (oltre i 4 GiB): ha dati veri solo nel primo MiB e a 4200 MiB; il resto non viene scritto (sulla scheda resta quel che c'era).
Uso: python3 mkexfatcard.py TOTALE_SETTORI"""
import os, subprocess, struct, sys, shutil, random, json, hashlib
SEC = 512
total = int(sys.argv[1])
WIN = "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone"
PLAN = f"{WIN}/sd-plan-exfat"
W = "/root/exfat-card"; os.makedirs(W, exist_ok=True)
CARD = f"{W}/card.img"; EX = f"{W}/ex.img"; MNT = f"{W}/mnt"
P1_START, P1_SECT = 2048, 16 * 1024 * 1024 * 1024 // SEC
P2_START = P1_START + P1_SECT                     # 33556480, multiplo di 2048
P2_SECT = 6 * 1024 * 1024 * 1024 // SEC
CL = 32 * 1024
CHUNK = int(os.environ.get("CHUNK_SECT", "512"))   # settori per blocco del piano (512 = 256 KB per sdwrite.ps1; 32768 = 16 MiB per sdraw.ps1)
assert P2_START % 2048 == 0
def sh(*a): print("+", " ".join(a)); return subprocess.run(a, check=True, capture_output=True, text=True).stdout
def ck_bytes(data, s=0):
    data += b"\0" * (-len(data) % 4)
    for (w,) in struct.iter_unpack("<I", data): s = (((s << 1) | (s >> 31)) & 0xFFFFFFFF) ^ w
    return s
def rnd(n, seed): return random.Random(seed).randbytes(n)

# 1. GPT (due partizioni) su un'immagine sparsa grande come la scheda
for p in (CARD, EX):
    if os.path.exists(p): os.remove(p)
with open(CARD, "wb") as f: f.truncate(total * SEC)
sh("sgdisk", "-o", "-a", "2048", "-n", f"1:{P1_START}:{P1_START + P1_SECT - 1}", "-t", "1:0700", "-c", "1:S7DEV",
   "-n", f"2:{P2_START}:{P2_START + P2_SECT - 1}", "-t", "2:0700", "-c", "2:EXFTEST", CARD)
# 2. exFAT in un'immagine a parte
with open(EX, "wb") as f: f.truncate(P2_SECT * SEC)
sh("mkfs.exfat", "-L", "EXFTEST", "-c", "32K", EX)
os.makedirs(MNT, exist_ok=True)
sh("mount", "-o", "loop", EX, MNT)
exp = {}
try:
    open(f"{MNT}/hello.txt", "w").write("Ciao exFAT dal firmware S7 edge!\r\n")
    open(f"{MNT}/README.TXT", "w").write("Partizione exFAT di prova (sola lettura dal firmware).\r\n")
    os.makedirs(f"{MNT}/Dir1/Sotto/Ancora")
    d = rnd(25600, 12)
    open(f"{MNT}/Dir1/Sotto/Ancora/profondo.bin", "wb").write(d); exp["profondo"] = (len(d), ck_bytes(d))
    g = "\u0391\u0392\u0393-greco-\u65e5\u672c\u8a9e.txt"
    d = ("greco e giapponese\n" * 50).encode(); open(f"{MNT}/Dir1/{g}", "wb").write(d); exp["greco"] = (len(d), ck_bytes(d))
    open(f"{MNT}/vuoto.dat", "w").close()
    d = rnd(8 * 1000 * 1000 + 5, 11); open(f"{MNT}/GRANDE.BIN", "wb").write(d); exp["grande"] = (len(d), ck_bytes(d))
    h = open(f"{MNT}/hello.txt", "rb").read(); exp["hello"] = (len(h), ck_bytes(h))
    BIG = 4500 * 1024 * 1024; OFF = 4200
    with open(f"{MNT}/BIG.BIN", "wb") as f:
        head = rnd(1 << 20, 21); f.write(head)
        f.seek(OFF << 20); mid = rnd(1 << 20, 22); f.write(mid)
        f.truncate(BIG)
    if os.environ.get("RAMIMG"):                      # immagine disco da caricare in RAM (strumenti\\ramdisk\\mkramtest.py)
        shutil.copyfile(os.environ["RAMIMG"], f"{MNT}/RAMTEST.IMG")
    exp["big_head"] = ck_bytes(head); exp["big_mid_4200MiB"] = ck_bytes(mid); exp["big_size_MiB"] = 4500
finally:
    sh("sync"); sh("umount", MNT)
print(sh("fsck.exfat", EX)[-200:] if os.path.exists("/usr/sbin/fsck.exfat") else "")

# 3. intervalli da scrivere
ranges = [(0, P1_START), (total - 34, 34)]       # GPT primaria + settori riservati, GPT di backup
unit = CL // SEC
with open(EX, "rb") as f:
    meta = 8 * 1024 * 1024 // SEC                # primi 8 MiB sempre (boot region, FAT, bitmap, upcase, radice)
    ranges.append((P2_START, meta))
    ZERO = bytes(CL); lba = meta
    while True:
        f.seek(lba * SEC); blk = f.read(CL)
        if not blk: break
        if blk != ZERO[:len(blk)]:
            if ranges and ranges[-1][0] + ranges[-1][1] == P2_START + lba: ranges[-1] = (ranges[-1][0], ranges[-1][1] + len(blk) // SEC)
            else: ranges.append((P2_START + lba, len(blk) // SEC))
        lba += unit
# 4. piano a blocchi da 256 KB
if os.path.isdir(PLAN): shutil.rmtree(PLAN)
os.makedirs(PLAN)
lines = []
def src(lba):                                     # da quale immagine si legge quel LBA
    return (EX, lba - P2_START) if lba >= P2_START and lba < P2_START + P2_SECT else (CARD, lba)
for (lba, cnt) in ranges:
    done = 0
    while done < cnt:
        n = min(CHUNK, cnt - done)
        path, o = src(lba + done)
        with open(path, "rb") as img:
            img.seek(o * SEC); data = img.read(n * SEC)
        name = f"{lba + done:09x}.bin"
        open(f"{PLAN}/{name}", "wb").write(data)
        ck = ck_bytes(data) if n <= 512 else 0           # chunk grandi (modo raw/dd): vale l'md5
        lines.append(f"{lba + done} {n} {name} {ck:08x} {hashlib.md5(data).hexdigest()}")
        done += n
open(f"{PLAN}/plan.txt", "w").write("\n".join(lines) + "\n")
json.dump(exp, open(f"{PLAN}/atteso.json", "w"), indent=1)
print(len(lines), "blocchi,", sum(int(l.split()[1]) for l in lines) * SEC // 1024, "KB da scrivere")
print(json.dumps(exp))
