#!/bin/sh
# navi14-t1-setup.sh: make the Navi 14 KMS test BE on the MacBook Pro 16,1,
# activated for ONE boot only. The default BE is not changed at all.
#
#   sudo sh ~/navi14-t1/navi14-t1-setup.sh
#
# then, when the machine is free (work saved), reboot it yourself. The test
# boot has no desktop and the panel keeps the boot frame; it runs by itself
# (navi14-test.sh, about 2 minutes) and the machine stays reachable over
# ssh if amdgpu attaches. If it freezes, wait 2 minutes (the deadman panics
# and writes a crash dump, then reboots), else power it off. Every reboot
# after the test boot comes back to the default BE.
#
# What the test BE gets (BE navi14-t1, a clone of the running BE):
#   - the illumos-drm stack 0.0.2.14 (amdgpu/navi14 branch: Display Core
#     with DC_FP for DCN 2.0, the VBIOS-trained UCLK levels) and the
#     Navi 14 firmware, from the p5p archives in this directory;
#   - navi14-t1.system: vgatext excluded, deadman on, panic -> dump;
#   - gdm disabled; the service site/navi14-test (navi14-test.sh).
# Logs: /export/home/isoriano/navi14-logs/<date>/.
#
# Copyright 2026 isoriano1968. CDDL-1.0.

set -e
PATH=/usr/sbin:/usr/bin:/sbin
kit=$(cd "$(dirname "$0")" && pwd)
be=navi14-t1
mnt=/tmp/navi14-t1-be

[ "$(id -u)" = 0 ] || { echo "run it with sudo"; exit 1; }
# The test BE is a clone of the default BE (active on reboot, "R"), not of
# whatever BE runs now (another test BE may be running).
cur=$(beadm list -H | nawk -F';' '$3 ~ /R/ { print $1 }')
[ -n "$cur" ] || { echo "no BE is active on reboot"; exit 1; }
echo "== default BE (base of the test BE): $cur; running: $(beadm list -H | nawk -F';' '$3 ~ /N/ { print $1 }')"
for f in drm-0.0.2.14.p5p amdgpu-navi14-fw.p5p navi14-test.sh navi14-test-method \
    navi14-test.xml navi14-test.conf navi14-t1.system kmstest amdtest egltri; do
	[ -f "$kit/$f" ] || { echo "missing $kit/$f"; exit 1; }
done
(cd "$kit" && digest -a sha256 drm-0.0.2.14.p5p amdgpu-navi14-fw.p5p) 2>/dev/null || true
# beadm create needs the pool's top dataset at /rpool with boot/menu.lst,
# as the OI installer makes it (the 16,1's pool came from Ubuntu with
# mountpoint=none until 2026-12-02; README.phase2 step 3 now sets it).
pool=$(zfs list -H -o name / | cut -d/ -f1)
if [ "$(zfs get -H -o value mountpoint "$pool")" != "/$pool" ] ||
    [ ! -f "/$pool/boot/menu.lst" ]; then
	echo "$pool is not mounted at /$pool with boot/menu.lst; beadm create"
	echo "would fail. Fix: zfs set mountpoint=/$pool $pool;"
	echo "mkdir -p /$pool/boot; touch /$pool/boot/menu.lst"
	exit 1
fi
grep -q "Dump device: /dev/zvol/dsk/rpool/dump" <<EOF || { echo "no dump device: dumpadm first"; exit 1; }
$(dumpadm)
EOF

if beadm list -H "$be" > /dev/null 2>&1; then
	echo "== BE $be exists already: destroying the old test BE first"
	beadm destroy -F "$be"
fi
echo "== beadm create $be"
beadm create -e "$cur" -d "Navi 14 KMS test (one boot)" "$be"
mkdir -p "$mnt"
beadm mount "$be" "$mnt"
trap 'beadm umount "$be" 2>/dev/null || true' EXIT

echo "== packages into $be"
pkg -R "$mnt" install --accept -g "$kit/drm-0.0.2.14.p5p" -g "$kit/amdgpu-navi14-fw.p5p" \
    driver/graphics/drm-core@0.0.2.14 driver/graphics/linuxkpi@0.0.2.14 \
    driver/graphics/drm-helpers@0.0.2.14 driver/graphics/drm-kms@0.0.2.14 \
    driver/graphics/drmadm@0.0.2.14 driver/graphics/amdgpu@0.0.2.14 \
    system/firmware/amdgpu-navi14
pkg -R "$mnt" list "driver/graphics/*" "system/firmware/amdgpu*"

echo "== test files into $be"
mkdir -p "$mnt/opt/navi14-test" "$mnt/lib/svc/manifest/site"
for f in navi14-test.sh navi14-test-method navi14-test.conf kmstest amdtest egltri; do
	cp "$kit/$f" "$mnt/opt/navi14-test/$f"
done
chmod 0755 "$mnt/opt/navi14-test/"*
chmod 0644 "$mnt/opt/navi14-test/navi14-test.conf"
cp "$kit/navi14-test.xml" "$mnt/lib/svc/manifest/site/navi14-test.xml"
chmod 0444 "$mnt/lib/svc/manifest/site/navi14-test.xml"
cp "$kit/navi14-t1.system" "$mnt/etc/system.d/zz-navi14-t1"
chmod 0644 "$mnt/etc/system.d/zz-navi14-t1"
mkdir -p /export/home/isoriano/navi14-logs
chown isoriano:staff /export/home/isoriano/navi14-logs

echo "== gdm off in $be"
SVCCFG_REPOSITORY="$mnt/etc/svc/repository.db" svccfg -s \
    application/graphical-login/gdm:default setprop general/enabled = boolean: false
SVCCFG_REPOSITORY="$mnt/etc/svc/repository.db" svccfg -s \
    application/graphical-login/gdm:default listprop general/enabled

echo "== the GPU's alias is NOT in $be's driver_aliases (deferred attach):"
grep amdgpu "$mnt/etc/driver_aliases" || true
grep -q "1002,7340" "$mnt/etc/driver_aliases" && { echo "unexpected 7340 alias"; exit 1; }

echo "== boot archive of $be"
bootadm update-archive -R "$mnt"
trap - EXIT
beadm umount "$be"
echo "== activate $be for the next boot only"
beadm activate -t "$be"
beadm list
echo
echo "Ready. Reboot when the machine is free (init 6). The test runs alone;"
echo "every later reboot comes back to $cur."
