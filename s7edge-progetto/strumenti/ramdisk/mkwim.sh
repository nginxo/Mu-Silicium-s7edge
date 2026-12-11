set -e
S="/mnt/c/Users/Giorgio Gandolfo/AppData/Local/Temp/claude/s/940921140516/scratchpad"
W=/mnt/c/WinPE_19041b/media/sources/boot.wim
printf "add '%s/startnet.cmd' /Windows/System32/startnet.cmd\nadd '%s/info.cmd' /Windows/System32/info.cmd\n" "$S" "$S" | wimlib-imagex update $W 1 2>&1 | tail -3
wimlib-imagex dir $W 1 --path=/Windows/System32 | grep -iE "startnet|info.cmd"
wimlib-imagex extract $W 1 /Windows/System32/startnet.cmd --dest-dir=/tmp/x >/dev/null 2>&1 || (mkdir -p /tmp/x; wimlib-imagex extract $W 1 /Windows/System32/startnet.cmd --dest-dir=/tmp/x)
head -3 /tmp/x/startnet.cmd; ls -la $W
