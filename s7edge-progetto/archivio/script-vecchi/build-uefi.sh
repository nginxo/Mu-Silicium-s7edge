set -e
cd /root/s7uefi/Mu-Silicium
git submodule update --init --recursive --depth 1
[ -d ../venv ] || python3 -m venv ../venv
. ../venv/bin/activate
./setup_env.sh -p apt
sed -i "s/, 'edk2-build')/)/" Platforms/Samsung/hero2ltePkg/DeviceBuild.py
python3 build_uefi.py -d hero2lte
ls -l Mu-hero2lte*
