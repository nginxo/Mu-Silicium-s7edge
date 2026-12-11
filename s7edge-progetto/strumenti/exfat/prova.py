#!/usr/bin/env python3
"""Prova del nucleo exFAT su PC (WSL, root). Crea immagini exFAT vere con mkfs.exfat + driver Linux, le riempie
(file piccoli, annidati, nomi Unicode, file grandi, file FRAMMENTATI), compila host_test.c e confronta ogni checksum.
Uso: python3 prova.py   (stampa PASS/FAIL)"""
import os, subprocess, struct, random, shutil, sys
HERE = os.path.dirname(os.path.abspath(__file__))
W = "/root/exfat-test"; os.makedirs(W, exist_ok=True)
def sh(*a, **k): return subprocess.run(a, check=True, capture_output=True, text=True, **k).stdout
def ck(path):
    s = 0
    with open(path, "rb") as f:
        while True:
            b = f.read(1 << 20)
            if not b: break
            b += b"\0" * (-len(b) % 4)
            for (w,) in struct.iter_unpack("<I", b): s = (((s << 1) | (s >> 31)) & 0xFFFFFFFF) ^ w
    return s
def fastck(path):  # stesso risultato, piu' veloce con numpy se c'e'
    try:
        import numpy as np
    except Exception:
        return ck(path)
    s = 0
    with open(path, "rb") as f:
        while True:
            b = f.read(1 << 24)
            if not b: break
            b += b"\0" * (-len(b) % 4)
            a = np.frombuffer(b, dtype="<u4")
            # rotl 1 + xor e' una ricorrenza: s_n = rotl(s_{n-1}) ^ w_n  => s_N = XOR_i rotl(w_i, N-1-i)
            n = len(a); sh_ = ((n - 1 - np.arange(n, dtype=np.uint64)) % 32).astype(np.uint64)
            a64 = a.astype(np.uint64)
            r = ((a64 << sh_) | (a64 >> (np.uint64(32) - sh_))) & np.uint64(0xFFFFFFFF)
            r = np.where(sh_ == 0, a64, r)
            x = int(np.bitwise_xor.reduce(r))
            s = (((s << (n % 32)) | (s >> (32 - n % 32))) & 0xFFFFFFFF if n % 32 else s) ^ x
    return s
def build(name, size_mb, cluster_kb, fill):
    img = f"{W}/{name}.img"; mnt = f"{W}/mnt-{name}"
    if os.path.exists(img): os.remove(img)
    with open(img, "wb") as f: f.truncate(size_mb << 20)
    sh("mkfs.exfat", "-L", "EXFTEST", "-c", f"{cluster_kb}K", img)
    os.makedirs(mnt, exist_ok=True)
    sh("mount", "-o", "loop", img, mnt)
    try: fill(mnt)
    finally:
        sh("sync"); sh("umount", mnt)
    return img, mnt
def rnd(path, n, seed):
    r = random.Random(seed)
    with open(path, "wb") as f:
        left = n
        while left:
            c = min(left, 1 << 20); f.write(r.randbytes(c)); left -= c
def fill1(m):
    open(f"{m}/hello.txt", "w").write("Ciao exFAT dal firmware!\r\n")
    open(f"{m}/README.TXT", "w").write("S7 edge\r\n" * 10)
    os.makedirs(f"{m}/Dir1/Sotto/Ancora", exist_ok=True)
    open(f"{m}/Dir1/Sotto/Ancora/profondo.bin", "wb").write(bytes(range(256)) * 100)
    open(f"{m}/Dir1/àèìòù è un nome lungo con spazi e àccènti.txt", "w").write("unicode\n")
    open(f"{m}/Dir1/ΑΒΓ-greco-日本語.txt", "w").write("greco e giapponese\n")
    open(f"{m}/vuoto.dat", "w").close()
    rnd(f"{m}/grande.bin", 37 * 1000 * 1000 + 13, 1)
    for i in range(300): open(f"{m}/Dir1/f{i:03d}.txt", "w").write(f"file {i}\n" * (i % 7 + 1))   # radice della directory > 1 cluster
def fill2(m):  # FRAMMENTAZIONE vera: riempio il disco fino in fondo, libero un file si' e uno no, poi scrivo file grandi nei buchi
    os.makedirs(f"{m}/pieni", exist_ok=True)
    n = 0
    while True:
        try: rnd(f"{m}/pieni/p{n:04d}.bin", 64 * 1024, 100 + n)
        except OSError: break
        n += 1
        if n > 5000: break
    sh("sync")
    for i in range(0, n, 2):
        try: os.remove(f"{m}/pieni/p{i:04d}.bin")
        except OSError: pass
    sh("sync")
    rnd(f"{m}/frammentato.bin", 20 * 1000 * 1000 + 7, 7)
    try: rnd(f"{m}/frammentato2.bin", 5 * 1024 * 1024, 8)
    except OSError: pass
def check(img, mnt, off=0, fill_has_hello=True):
    out = sh(os.path.join(W, "host_test"), img, str(off))
    exp = {}
    for root, ds, fs in os.walk(mnt):
        for f in fs:
            p = os.path.join(root, f); exp[p[len(mnt):]] = (os.path.getsize(p), fastck(p))
    got = {}
    bad = 0
    for l in out.splitlines():
        if l.startswith("F "):
            _, rest = l.split(" ", 1); path, size, c = rest.rsplit(" ", 2); got[path] = (int(size), int(c, 16))
        elif l.startswith(("ERRORE", "mount")): print(l); bad += 1
    for k, v in exp.items():
        if got.get(k) != v: print("DIVERSO", k, v, got.get(k)); bad += 1
    for k in got:
        if k not in exp: print("IN PIU'", k); bad += 1
    print(f"  {len(exp)} file attesi, {len(got)} visti, {bad} problemi;", [l for l in out.splitlines() if l.startswith(('MOUNT', 'LOOKUP', 'ERRORI'))])
    if fill_has_hello and 'LOOKUP hello.txt (minuscolo) -> 0' not in out: print('LOOKUP senza maiuscole FALLITO'); bad += 1
    return bad == 0, out
if __name__ == "__main__":
    sh("gcc", "-O1", "-g", "-fsanitize=address,undefined", "-Wall", "-Wno-unused-function", "-o", f"{W}/host_test", f"{HERE}/host_test.c")
    ok = True
    for name, size, cl, fill in (("a", 256, 4, fill1), ("b", 100, 4, fill2), ("c", 256, 128, fill1)):
        print(f"[{name}] {size} MB, cluster {cl} KB")
        img, mnt = build(name, size, cl, fill)
        # i file ora sono nell'immagine; rimonto in sola lettura solo per calcolare i checksum attesi
        sh("mount", "-o", "loop,ro", img, mnt)
        try: r, _ = check(img, mnt, 0, fill is fill1)
        finally: sh("umount", mnt)
        ok &= r
    print("PASS" if ok else "FAIL"); sys.exit(0 if ok else 1)
