#!/usr/bin/env python3
"""Costruisce (in WSL, come root) un'immagine GPT + FAT32 della stessa dimensione della microSD (sparsa) e ricava il PIANO di scrittura:
solo le parti che contano (GPT, metadati FAT, directory radice + README, GPT di backup), a blocchi da 256 KB, con checksum attesi.

Uso (WSL root):  python3 strumenti/scheda/mkcard.py TOTAL_SETTORI [DIMENSIONE_PARTIZIONE_GIB]
Output: /mnt/c/.../sd-plan/plan.txt (righe "LBA BLOCCHI FILE CHECKSUM_HEX") + i file blocco.
Il checksum e' lo stesso del comando `sd wr` / `sd dbench` dell'UEFI (rotazione a sinistra di 1 bit, XOR con ogni parola da 32 bit little endian).
"""
import os, subprocess, struct, sys, shutil

SEC = 512
total = int(sys.argv[1])
part_gib = int(sys.argv[2]) if len(sys.argv) > 2 else 16
WIN = "/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone"
PLAN = f"{WIN}/sd-plan"
IMG = "/root/sdimg/card.img"
START = 2048
PART_SECTORS = part_gib * 1024 * 1024 * 1024 // SEC
LABEL = "S7DEV"

def run(*a, **k):
    print("+", " ".join(a))
    subprocess.run(a, check=True, **k)

os.makedirs("/root/sdimg", exist_ok=True)
if os.path.exists(IMG):
    os.remove(IMG)
with open(IMG, "wb") as f:
    f.truncate(total * SEC)
run("sgdisk", "-o", "-a", "2048", "-n", f"1:{START}:{START + PART_SECTORS - 1}", "-t", "1:0700", "-c", "1:" + LABEL, IMG)
run("mkfs.fat", "-F", "32", "-s", "16", "-S", "512", "-n", LABEL, "--offset", str(START), IMG, str(PART_SECTORS // 2))
readme = "/root/sdimg/README.TXT"
with open(readme, "w") as f:
    f.write("S7 edge UEFI - scheda di sviluppo (GPT + FAT32).\r\nFormattata dall'UEFI di prova il 10 dicembre 2026.\r\n")
run("mcopy", "-i", f"{IMG}@@{START * SEC}", readme, "::README.TXT")
run("fsck.fat", "-n", "--offset", str(START), IMG) if False else None

with open(IMG, "rb") as f:
    f.seek(START * SEC)
    bpb = f.read(512)
rsv = struct.unpack_from("<H", bpb, 14)[0]
nfat = bpb[16]
fatsz = struct.unpack_from("<I", bpb, 36)[0]
spc = bpb[13]
meta_end = START + rsv + nfat * fatsz + 64 * spc          # reserved + FATs + first 64 clusters (root dir, README)
print(f"reserved={rsv} fats={nfat} fatsz={fatsz} spc={spc} -> metadati fino al settore {meta_end}")

ranges = [(0, START), (START, meta_end - START), (total - 34, 34)]   # GPT primaria + riservati, metadati FAT, GPT di backup

if os.path.isdir(PLAN):
    shutil.rmtree(PLAN)
os.makedirs(PLAN)
M = 0xFFFFFFFF
lines = []
with open(IMG, "rb") as img:
    for (lba, cnt) in ranges:
        done = 0
        while done < cnt:
            n = min(512, cnt - done)
            img.seek((lba + done) * SEC)
            data = img.read(n * SEC)
            name = f"{lba + done:09x}.bin"
            with open(f"{PLAN}/{name}", "wb") as o:
                o.write(data)
            s = 0
            for (w,) in struct.iter_unpack("<I", data):
                s = ((((s << 1) | (s >> 31)) & M) ^ w) & M
            lines.append(f"{lba + done} {n} {name} {s:08x}")
            done += n
with open(f"{PLAN}/plan.txt", "w") as o:
    o.write("\n".join(lines) + "\n")
print(len(lines), "blocchi,", sum(int(l.split()[1]) for l in lines) * SEC // 1024, "KB da scrivere")
