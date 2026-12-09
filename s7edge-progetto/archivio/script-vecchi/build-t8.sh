set -e
P="/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone"
D=/root/s7uefi/Mu-Silicium/Platforms/Samsung/hero2ltePkg/Drivers/BringupTestDxe
python3 "$P/patch-usb5.py"
python3 "$P/patch-flag.py"
sed -i 's/WDT_BASE + 0x04, 0x0C00/WDT_BASE + 0x04, 0x8000/; s/WDT_BASE + 0x08, 0x0C00/WDT_BASE + 0x08, 0x8000/g' $D/BringupTest.c
grep -n "WDT_BASE + 0x0[48]\|RUNFLAG\|RUNMAGIC" $D/BringupTest.c | head -12
bash "$P/build-bringup.sh" "$1" > /tmp/bt8.log 2>&1 || true
tail -n 2 /tmp/bt8.log
grep -nE "error:" /root/s7uefi/Mu-Silicium/Build/BUILDLOG_hero2ltePkg.txt | head -5 || true
