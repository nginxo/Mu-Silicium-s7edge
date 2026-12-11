#!/usr/bin/env python3
"""(WSL root) Crea /root/ramtest/ramtest.img: disco GPT di SIZE_MIB MiB con una partizione FAT32 "RAMTEST" che contiene
DATA.BIN (dati casuali, ~DATA_MB MB) e HELLO.TXT. Scrive atteso.json con i checksum (stessa funzione dei comandi `rd ck` / `rd fs`).
Uso: python3 mkramtest.py [SIZE_MIB=1100] [DATA_MB=1000]"""
import os, subprocess, json, random, sys
SIZE = int(sys.argv[1]) if len(sys.argv) > 1 else 1100
DATA = int(sys.argv[2]) if len(sys.argv) > 2 else 1000
W = "/root/ramtest"; os.makedirs(W, exist_ok=True)
IMG = f"{W}/ramtest.img"; HERE = os.path.dirname(os.path.abspath(__file__))
def sh(*a):
    print("+", " ".join(a)); return subprocess.run(a, check=True, capture_output=True, text=True).stdout
sh("gcc", "-O2", "-o", f"{W}/ck32", f"{HERE}/ck32.c")
if os.path.exists(IMG): os.remove(IMG)
with open(IMG, "wb") as f: f.truncate(SIZE << 20)
START = 2048; END = (SIZE << 20) // 512 - 34
sh("sgdisk", "-o", "-a", "2048", "-n", f"1:{START}:{END}", "-t", "1:0700", "-c", "1:RAMTEST", IMG)
sh("mkfs.fat", "-F", "32", "-S", "512", "-n", "RAMTEST", "--offset", str(START), IMG, str((END - START + 1) // 2))
with open(f"{W}/DATA.BIN", "wb") as f:
    r = random.Random(5); left = DATA * 1000 * 1000
    while left:
        c = min(left, 1 << 20); f.write(r.randbytes(c)); left -= c
open(f"{W}/HELLO.TXT", "w").write("RAM disk di prova\r\n")
for n in ("DATA.BIN", "HELLO.TXT"): sh("mcopy", "-i", f"{IMG}@@{START * 512}", f"{W}/{n}", f"::{n}")
sh("fsck.fat", "-n", "--offset", str(START), IMG) if False else None
ck = lambda *a: sh(f"{W}/ck32", *map(str, a)).strip()
exp = {"size_bytes": os.path.getsize(IMG), "data_bytes": DATA * 1000 * 1000, "data_ck": ck(f"{W}/DATA.BIN"),
       "img_ck_0_16MiB": ck(IMG, 0, 16 << 20), "img_ck_1000MiB_16MiB": ck(IMG, 1000 << 20, 16 << 20), "img_ck_all": ck(IMG)}
json.dump(exp, open(f"{W}/atteso.json", "w"), indent=1); print(json.dumps(exp, indent=1))
