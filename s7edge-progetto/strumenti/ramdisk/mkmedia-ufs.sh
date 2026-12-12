#!/bin/bash
# Prepara WinPE (copia 19041b) con driver UFS + test signing e crea il piano per la microSD. Lanciare da WSL come root.
set -e
P="/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone"
M=/mnt/c/WinPE_19041b/media
W=$M/sources/boot.wim
[ -f $M/EFI/Microsoft/Boot/BCD.orig ] || cp $M/EFI/Microsoft/Boot/BCD $M/EFI/Microsoft/Boot/BCD.orig
cp $M/EFI/Microsoft/Boot/BCD.orig /tmp/BCD
cat > /tmp/x.reg <<'R'
Windows Registry Editor Version 5.00

[\Objects\{7619dcc9-fafe-11d9-b411-000476eba25f}\Elements\16000049]
"Element"=hex(3):01

[\Objects\{7619dcc9-fafe-11d9-b411-000476eba25f}\Elements\16000048]
"Element"=hex(3):01
R
hivexregedit --merge /tmp/BCD /tmp/x.reg
cp /tmp/BCD $M/EFI/Microsoft/Boot/BCD
R="$P/strumenti/ramdisk"
T=ufstest; [ -f "$P/out/test-name.txt" ] && T=$(tr -d '\r\n ' < "$P/out/test-name.txt")
echo "test nel WinPE: $T"
cat > /tmp/upd.txt <<U
add '$R/startnet-ufs.cmd' /Windows/System32/startnet.cmd
add '$R/$T.cmd' /Windows/System32/ufstest.cmd
add '$P/out/winufs/ufsexy.sys' /Windows/System32/ufsexy.sys
add '$P/sorgenti/winufs/ufsexy.inf' /Windows/System32/ufsexy.inf
add '$P/out/winufs/ufsexy.cat' /Windows/System32/ufsexy.cat
add '$P/out/winufs/s7keys.cat' /Windows/System32/s7keys.cat
add '$P/out/winufs/s7keys.sys' /Windows/System32/s7keys.sys
add '$P/sorgenti/winkeys/s7keys.inf' /Windows/System32/s7keys.inf
add '$P/out/winufs/s7touch.cat' /Windows/System32/s7touch.cat
add '$P/out/winufs/s7touch.sys' /Windows/System32/s7touch.sys
add '$P/sorgenti/wintouch/s7touch.inf' /Windows/System32/s7touch.inf
U
[ -f "$P/out/S7Hello.efi" ] && echo "add '$P/out/S7Hello.efi' /Windows/System32/S7Hello.efi" >> /tmp/upd.txt
if [ -f "$P/out/kpatch.flag" ]; then echo "add '$P/out/nt/ntoskrnl-psci.exe' /Windows/System32/ntoskrnl.exe" >> /tmp/upd.txt; echo "KERNEL PATCHATO (psci)"; else echo "add '$P/out/nt/ntoskrnl.exe' /Windows/System32/ntoskrnl.exe" >> /tmp/upd.txt; echo "kernel originale"; fi
wimlib-imagex update $W 1 < /tmp/upd.txt 2>&1 | tail -2
# hive SYSTEM e SOFTWARE: ripartono puliti dal boot.wim originale; il certificato di test va tra i trusted
O=/mnt/c/WinPE_19041/media/sources/boot.wim
rm -rf /tmp/h; mkdir -p /tmp/h
wimlib-imagex extract $O 1 /Windows/System32/config/SYSTEM /Windows/System32/config/SOFTWARE --dest-dir=/tmp/h >/dev/null
python3 "$R/mkcertreg.py" "$P/out/winsign/s7test.cer" "$P/out/winsign/thumb.txt" /tmp/cert.reg
hivexregedit --merge --prefix 'HKEY_LOCAL_MACHINE\SOFTWARE' /tmp/h/SOFTWARE /tmp/cert.reg
printf "add /tmp/h/SYSTEM /Windows/System32/config/SYSTEM\nadd /tmp/h/SOFTWARE /Windows/System32/config/SOFTWARE\n" | wimlib-imagex update $W 1 2>&1 | tail -1
rm -rf /tmp/plan-ufs; python3 "$R/mkboottest.py" $M /tmp/plan-ufs
rm -rf "$P/sd-plan-ufs"; cp -r /tmp/plan-ufs "$P/sd-plan-ufs"
