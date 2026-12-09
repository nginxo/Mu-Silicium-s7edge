set -e
cd /root/s7uefi/Mu-Silicium
. ../venv/bin/activate
P="/mnt/c/Users/Giorgio Gandolfo/Downloads/s7 edge Windows Phone"
python3 build_uefi.py -d hero2lte --bringup-test
python3 Resources/Scripts/test_hero2lte_build.py --bringup-test
python3 Resources/Scripts/repack_samsung_boot.py \
  --stock "/mnt/c/Users/Giorgio Gandolfo/Downloads/S7 edge PostmarketOS/backup-telefono/BOOT.img" \
  --uefi Mu-hero2lte.img --output "$P/out/${1:-boot-uefi-bringup.img}"
