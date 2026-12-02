#!/bin/sh
# mk-wifi-conf.sh: run by the user on the P52 with the test stick plugged
# in. Asks for the Wi-Fi name and WPA key and writes them to
# OIDATA/navi14/wifi.conf, which navi14-net-run.sh reads on the Mac. The key
# is typed only here and is not shown. It also puts the network runner
# (tests/run.sh), the P52's public test key (authorized_keys for jack) and
# the P52's address (net.conf) on the stick, then ejects it. Delete the file when the tests are
# done: rm /media/$USER/OIDATA/navi14/wifi.conf
#
# Copyright 2026 isoriano1968. CDDL-1.0.

d=$(findmnt -rn -S LABEL=OIDATA -o TARGET 2>/dev/null)
[ -n "$d" ] || { echo "OIDATA is not mounted: plug in the stick"; exit 1; }
printf "Wi-Fi name (ESSID): "
read -r essid
printf "WPA key (not shown): "
stty -echo; read -r key; stty echo; echo
[ -n "$essid" ] && [ -n "$key" ] || { echo "nothing written"; exit 1; }
mkdir -p "$d/navi14"
printf 'essid=%s\nkey=%s\n' "$essid" "$key" > "$d/navi14/wifi.conf"
here=$(dirname "$(readlink -f "$0")")
mkdir -p "$d/navi14/tests"
cp "$here/navi14-net-run.sh" "$d/navi14/tests/run.sh"
cp "$HOME/.ssh/id_ed25519_x72.pub" "$d/navi14/authorized_keys"
p52=$(ip -4 route get 1.1.1.1 2>/dev/null | sed -n 's/.* src \([0-9.]*\).*/\1/p')
echo "p52=$p52" > "$d/navi14/net.conf"
grep -q '^attach=no' "$d/navi14/attach.conf" 2>/dev/null ||
    echo "attach=no" >> "$d/navi14/attach.conf"
sync
echo "written: wifi.conf, tests/run.sh, authorized_keys, net.conf (p52=$p52)"
dev=$(findmnt -rn -o SOURCE "$d")
udisksctl unmount -b "$dev" > /dev/null && udisksctl power-off -b "/dev/$(lsblk -no pkname "$dev")" &&
    echo "stick ejected: boot the 16,1 with it (Option, EFI Boot, G)"
