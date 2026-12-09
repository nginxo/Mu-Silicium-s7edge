import re
p = "/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Library/MemoryMapLib/MemoryMapLib.c"
out, seen = [], set()
for l in open(p).read().split("\n"):
    m = re.match(r'\s*\{"([^"]*?)\s*",\s*(0x[0-9A-Fa-f]+),.*AddDev', l)
    if m:
        k = (m.group(1), m.group(2))
        if k in seen:
            continue
        seen.add(k)
    out.append(l)
open(p, "w").write("\n".join(out))
print("voci AddDev:", len(seen))
