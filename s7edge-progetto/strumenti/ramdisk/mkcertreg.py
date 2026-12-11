#!/usr/bin/env python3
# Genera il .reg che mette il certificato di test tra i trusted (ROOT e TrustedPublisher) dell'hive SOFTWARE del WinPE.
import struct, sys
der = open(sys.argv[1], "rb").read()
th = open(sys.argv[2]).read().strip().upper()
blob = struct.pack("<III", 0x20, 1, len(der)) + der
hx = ",".join("%02x" % b for b in blob)
P = r"[HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\SystemCertificates"
o = ["Windows Registry Editor Version 5.00", ""]
o.append(P + "]"); o.append("")
for store in ("ROOT", "TrustedPublisher"):
    o.append(P + "\\" + store + "]"); o.append("")
    o.append(P + "\\" + store + "\\Certificates]"); o.append("")
    o.append(P + "\\" + store + "\\Certificates\\" + th + "]"); o.append('"Blob"=hex:' + hx); o.append("")
open(sys.argv[3], "w", newline="\n").write("\n".join(o) + "\n")
