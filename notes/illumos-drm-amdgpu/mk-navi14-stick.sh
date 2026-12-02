#!/bin/sh
# Navi 14 stage 2 stick image (navi14-stage-plan.md), on the P52 (Linux):
# the OI-Mac r1 v10e ISO remastered with boot_archive-amdgpu (built by
# mk-ba-amdgpu.sh in the OI guest), the "Boot with amd[G]pu (Navi 14
# test)" menu entry, a GPT ESP for the Mac firmware, and a 2 GiB FAT32
# partition OIDATA after the ISO data (the boot logger writes there).
#   mk-navi14-stick.sh IN.iso BA-AMDGPU.gz MENU.rc.local OUT.img
# Same recipe as the Polaris stick (../macbookpro-desktop-stick/mk.sh).
set -e
IN=$1 BA=$2 MENU=$3 T=$4
H=$(dirname "$(readlink -f "$0")")
XO=${XO:-$HOME/navi14-stage2/xo}
X=$XO/usr/bin/xorriso
export LD_LIBRARY_PATH=$XO/usr/lib/x86_64-linux-gnu
rm -f "$T"
$X -indev "$IN" -outdev "$T" -boot_image any replay \
  -boot_image any efi_boot_part=--efi-boot-image -boot_image any partition_cyl_align=off \
  -map "$BA" /platform/i86pc/amd64/boot_archive-amdgpu \
  -map "$H/navi14-boot.4th" /boot/forth/navi14-boot.4th \
  -map "$MENU" /boot/menu.rc.local \
  -chown_r 0 /boot/forth/navi14-boot.4th /boot/menu.rc.local /platform/i86pc/amd64/boot_archive-amdgpu -- \
  -chgrp_r 0 /boot/forth/navi14-boot.4th /boot/menu.rc.local /platform/i86pc/amd64/boot_archive-amdgpu -- \
  2>&1 | grep -E "completed|FAILURE|SORRY"
START=$(( ($(stat -c %s "$T")/512 + 2047) / 2048 * 2048 )); OSZ=$((2*1024*1024*1024))
truncate -s $(( START*512 + OSZ + 1024*1024 )) "$T"
sgdisk -e "$T" >/dev/null
sgdisk -n 4:$START:+2G -t 4:0700 -c 4:OIDATA "$T" >/dev/null
mkfs.vfat -F 32 -n OIDATA --offset $START "$T" $((OSZ/1024)) >/dev/null
mdir -i "$T@@$((START*512))" :: | head -2
sgdisk -p "$T" | tail -6
sha256sum "$T" > "$T.sha256"
