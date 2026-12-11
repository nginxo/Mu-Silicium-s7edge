set -e
P="/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone"
python3 "$P/build/patch/patch-menu.py"
python3 "$P/build/patch/patch-usb5.py"
python3 "$P/build/patch/patch-tk2.py"
python3 "$P/build/patch/patch-sd.py"
python3 "$P/build/patch/patch-sb.py"
python3 "$P/build/patch/patch-ufs.py"
python3 "$P/build/patch/patch-audio.py"
python3 "$P/build/patch/patch-sdc.py"
python3 "$P/build/patch/patch-rails.py"
python3 "$P/build/patch/patch-exfat.py"
python3 "$P/build/patch/patch-ramdisk.py"
python3 "$P/build/patch/patch-smp.py"
python3 "$P/build/patch/patch-acpi.py"
python3 "$P/build/patch/patch-errata.py"
python3 "$P/build/patch/patch-hello.py"
python3 "$P/build/patch/patch-disk.py"
# --- GUARDIA: si ferma prima di compilare se la mappa di memoria o i fine riga sono sbagliati ---
D=/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg
python3 "$P/build/dedupe-mm.py"
N=$(grep -c AddDev "$D/Library/MemoryMapLib/MemoryMapLib.c" || true)
EXPECT=${EXPECT_MM:-27}
if [ "$N" != "$EXPECT" ]; then
  echo "GUARDIA: la mappa di memoria ha $N voci, attese $EXPECT. Build FERMATA (un numero sbagliato pianta l'UEFI sul logo). Se hai aggiunto voci apposta: EXPECT_MM=$N" >&2
  exit 1
fi
if grep -lU $'\r' "$D/Library/MemoryMapLib/MemoryMapLib.c" 2>/dev/null | grep -q .; then
  echo "GUARDIA: MemoryMapLib.c ha fine riga CRLF (i patch Python lo rovinano). Build FERMATA." >&2
  exit 1
fi
echo "guardia ok: $N voci mappa, fine riga LF"
bash "$P/build/build-bringup.sh" "$1" > /tmp/bsd.log 2>&1 || true
tail -n 2 /tmp/bsd.log
grep -nE "error:" /root/s7uefi/Mu-Silicium/Build/BUILDLOG_hero2ltePkg.txt | head -5 || true
