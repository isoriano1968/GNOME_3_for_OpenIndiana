#!/bin/sh
# navi14-desk-setup.sh: a BE in which amdgpu drives the MacBook Pro 16,1's
# Radeon Pro 5500M from boot: the illumos console on the panel through
# amdgpu (Display Core, DCN 2.0) and GNOME on Xorg modesetting + glamor
# (radeonsi). Activated for ONE boot only; the default BE stays as it is.
#
#   sudo sh ~/navi14-t1/navi14-desk-setup.sh [base BE]
#
# base BE: default openindiana-mbp16-bce-e3265861 (the T2 keyboard and
# trackpad drivers and the dock cursor fix).
#
# What the new BE (openindiana-mbp16-amdgpu) gets over its base:
#   - the illumos-drm stack 0.0.2.15 (amdgpu binds pciex1002,7340, tested
#     on the 16,1 with 0.0.2.14 on 2026-12-02) and the Navi 14 firmware,
#     from the p5p archives in this directory (the same packages as in
#     oi-local);
#   - gdm enabled.
# Nothing else: no test service, no vgatext exclusion (amdgpu's alias
# wins over vgatext's class binding), no deadman.
#
# Copyright 2026 isoriano1968. CDDL-1.0.

set -e
PATH=/usr/sbin:/usr/bin:/sbin
kit=$(cd "$(dirname "$0")" && pwd)
base=${1:-openindiana-mbp16-bce-e3265861}
be=openindiana-mbp16-amdgpu
mnt=/tmp/navi14-desk-be
ver=0.0.2.15

[ "$(id -u)" = 0 ] || { echo "run it with sudo"; exit 1; }
beadm list -H "$base" > /dev/null || { echo "no BE $base"; exit 1; }
for f in drm-$ver.p5p amdgpu-navi14-fw.p5p; do
	[ -f "$kit/$f" ] || { echo "missing $kit/$f"; exit 1; }
done
(cd "$kit" && digest -a sha256 drm-$ver.p5p amdgpu-navi14-fw.p5p)
pool=$(zfs list -H -o name / | cut -d/ -f1)
[ -f "/$pool/boot/menu.lst" ] || { echo "/$pool/boot/menu.lst missing: beadm would fail"; exit 1; }

if beadm list -H "$be" > /dev/null 2>&1; then
	echo "== BE $be exists: destroying it first"
	beadm destroy -F "$be"
fi
echo "== beadm create -e $base $be"
beadm create -e "$base" -d "amdgpu on the 5500M (Navi 14), GNOME on modesetting" "$be"
mkdir -p "$mnt"
beadm mount "$be" "$mnt"
trap 'beadm umount "$be" 2>/dev/null || true' EXIT

echo "== packages"
pkg -R "$mnt" install --accept -g "$kit/drm-$ver.p5p" -g "$kit/amdgpu-navi14-fw.p5p" \
    driver/graphics/drm-core@$ver driver/graphics/linuxkpi@$ver \
    driver/graphics/drm-helpers@$ver driver/graphics/drm-kms@$ver \
    driver/graphics/drmadm@$ver driver/graphics/amdgpu@$ver \
    system/firmware/amdgpu-navi14
pkg -R "$mnt" list "driver/graphics/*" "system/firmware/amdgpu*"
echo "== amdgpu aliases in $be:"
grep '^amdgpu ' "$mnt/etc/driver_aliases"
grep -q '^amdgpu "pciex1002,7340"' "$mnt/etc/driver_aliases" ||
    { echo "the Navi 14 alias is missing"; exit 1; }
ls "$mnt/kernel/firmware/amdgpu" | grep -c '^navi14_'
cat "$mnt/etc/system.d/driver:graphics:amdgpu"

echo "== gdm on in $be"
SVCCFG_REPOSITORY="$mnt/etc/svc/repository.db" svccfg -s \
    application/graphical-login/gdm:default setprop general/enabled = boolean: true
SVCCFG_REPOSITORY="$mnt/etc/svc/repository.db" svccfg -s \
    application/graphical-login/gdm:default listprop general/enabled

echo "== boot archive"
bootadm update-archive -R "$mnt"
trap - EXIT
beadm umount "$be"
echo "== activate $be for the next boot only"
beadm activate -t "$be"
beadm list
echo "Ready: the next boot is $be; later boots go back to the BE marked R."
