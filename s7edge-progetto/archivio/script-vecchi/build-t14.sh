set -e
P="/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone"
python3 "$P/patch-usb5.py"
python3 "$P/patch-tk2.py"
python3 "$P/patch-t14.py"
bash "$P/build-bringup.sh" "$1" > /tmp/bt14.log 2>&1 || true
tail -n 2 /tmp/bt14.log
grep -nE "error:" /root/s7uefi/Mu-Silicium/Build/BUILDLOG_hero2ltePkg.txt | head -5 || true
