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
python3 "$P/build/patch/patch-disk.py"
bash "$P/build/build-bringup.sh" "$1" > /tmp/bsd.log 2>&1 || true
tail -n 2 /tmp/bsd.log
grep -nE "error:" /root/s7uefi/Mu-Silicium/Build/BUILDLOG_hero2ltePkg.txt | head -5 || true
