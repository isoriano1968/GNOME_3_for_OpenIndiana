#!/bin/sh
# navi14-collect.sh: everything the Navi 14 tests (MacBookPro16,1, Radeon
# Pro 5500M, navi14-stage-plan.md) need for debugging, written to the stick's
# partition "OIDATA", so nothing depends on a network. One directory per
# run: OIDATA/navi14/<model>-<date>-<mode>/.
#
#   sudo sh /boot/macboot/navi14-collect.sh           facts (read-only)
#   sudo sh /boot/macboot/navi14-collect.sh stop      end the logger
#   navi14-collect.sh bootlog                         (SMF, amdgpu entry)
#
# facts (read-only): polaris-stage1-offline.sh's output and summary, the
#   full prtconf -v and -pv (PCI properties), acpidump (all tables, for
#   VFCT/ATRM/gmux offline), smbios, the boot messages (dmesg, ::msgbuf),
#   loader variables (prtconf boot props), fb_info, modinfo, devfs links.
# bootlog (the stick's "Boot with amdgpu" entry, started by the SMF
#   service site/navi14-bootlog): a logger copies the kernel message
#   buffer to OIDATA four times a second with sync; after 20 s amdgpu is
#   loaded, its parameters set from attach.conf and bound to the GPU
#   (deferred attach: bound at boot, the 16,1 reset before anything
#   reached the stick); 40 s later the facts plus amdgpu's state (display
#   node, interrupts, kstat, its module parameters, the amdgpu/firmware
#   lines). Headless only (DM masked): with DC on, amdgpu must bind at
#   boot, as it cannot take the display from the console driver at
#   runtime. The logger runs until `navi14-collect.sh stop` (the
#   service's stop method) or shutdown.
#
# Without OIDATA (another stick, or before the image has it) the run goes
# to /tmp/navi14/ and the summary says so. OIDATA is found by its label
# on a removable disk. If the live desktop has mounted it already
# (/media/OIDATA), that mount is used; otherwise it is mounted at /oidata
# (left mounted while the logger runs; `navi14-collect.sh stop` unmounts
# only a mount of its own, and syncs in any case).
#
# Test: OIDATA_DEVS="/dev/lofi/N" to look at a lofi FAT image instead.
#
# Copyright 2026 isoriano1968. CDDL-1.0.

PATH=/usr/sbin:/usr/bin:/sbin
here=$(dirname "$0")
mode=${1:-facts}
mnt=/oidata
pidf=/tmp/navi14-logger.pid

find_oidata() {
	# Candidates: every partition/slice of the removable disks
	# (rmformat), or $OIDATA_DEVS for a test.
	devs=$OIDATA_DEVS
	if [ -z "$devs" ]; then
		for r in $(rmformat -l 2>/dev/null | nawk '/Logical Node/ { print $NF }'); do
			b=$(echo "$r" | sed 's,/rdsk/,/dsk/,; s,p0$,,; s,s2$,,')
			devs="$devs $(ls ${b}p[1-4] ${b}s[0-9] 2>/dev/null)"
		done
	fi
	for d in $devs; do
		r=$(echo "$d" | sed 's,/dsk/,/rdsk/,; s,/lofi/,/rlofi/,')
		[ "$(fstyp "$r" 2>/dev/null)" = pcfs ] || continue
		if fstyp -v "$r" 2>/dev/null | grep -i "Volume Label" | grep -q -i OIDATA; then
			echo "$d"
			return 0
		fi
	done
	return 1
}

mount_oidata() {
	dev=$(find_oidata) || return 1
	echo "$dev" > /tmp/navi14-oidata.dev
	# The live desktop's volume manager may have mounted it already
	# (/media/OIDATA): use that mount and leave it alone at "stop".
	m=$(mount -p | nawk -v d="$dev" '$1 == d || $1 == d ":c" { print $3; exit }')
	if [ -n "$m" ]; then
		mnt=$m
		return 0
	fi
	mkdir -p "$mnt"
	mount -F pcfs "$dev" "$mnt" 2>/dev/null ||
	    mount -F pcfs "${dev}:c" "$mnt" 2>/dev/null || return 1
	touch /tmp/navi14-oidata.mine
}

if [ "$mode" = stop ]; then
	if [ -f "$pidf" ]; then
		p=$(cat "$pidf")
		kill "$p" 2>/dev/null
		# wait for the logger's last mdb/mv to finish before the umount
		i=0
		while kill -0 "$p" 2>/dev/null && [ $i -lt 10 ]; do
			sleep 1; i=$((i + 1))
		done
		rm -f "$pidf"
	fi
	sync; sleep 1
	if [ -f /tmp/navi14-oidata.mine ] && mount | grep -q "^$mnt on "; then
		umount "$mnt" && rm -f /tmp/navi14-oidata.mine &&
		    echo "OIDATA unmounted" ||
		    echo "OIDATA still busy: run stop again"
	else
		echo "OIDATA stays mounted where the desktop put it (synced)"
	fi
	exit 0
fi

model=$(smbios -t SMB_TYPE_SYSTEM 2>/dev/null | nawk -F': *' '/Product:/ { gsub(/[^A-Za-z0-9,._-]/, "", $2); print $2; exit }')
[ -n "$model" ] || model=unknown
stamp=$(date '+%Y%m%d-%H%M%S')
if mount_oidata; then
	base=$mnt/navi14
	where="OIDATA ($(cat /tmp/navi14-oidata.dev))"
else
	base=/tmp/navi14
	where="/tmp ONLY: no OIDATA partition found; copy it off before rebooting"
fi
dir=$base/$model-$stamp-$mode
mkdir -p "$dir" || exit 1

run() {	# run <file> <command...>: output and errors into the run directory
	f=$1; shift
	"$@" > "$dir/$f" 2>&1
	sync
}

msgbuf() { echo "::msgbuf -v" | mdb -k 2>/dev/null; }

facts() {
	off=$here/polaris-stage1-offline.sh
	[ -f "$off" ] || off=/usr/share/macboot/polaris-stage1-offline.sh
	sh "$off" > "$dir/summary.txt" 2>&1
	cp /tmp/polaris-stage1-$model.txt "$dir/stage1.txt" 2>/dev/null
	run prtconf-v.txt prtconf -v
	run prtconf-pv.txt prtconf -pv
	run prtconf-boot.txt prtconf -b -v
	run smbios.txt smbios
	run acpidump.txt acpidump
	run acpi-tables.txt acpidump -s
	run dmesg.txt dmesg
	run msgbuf.txt msgbuf
	run modinfo.txt modinfo
	run fb_info.txt sh -c 'echo "fb_info::print" | mdb -k'
	run devfs.txt sh -c 'ls -l /dev/fb* /dev/dri /dev/applegmux /dev/applesmc 2>&1; ls -lR /dev/dri 2>&1'
	run release.txt sh -c 'uname -a; cat /etc/release; pkg list -H "*drm*" "*amdgpu*" "*mesa*" 2>&1; ls -l /kernel/firmware/amdgpu | head -80'
	sync
}

amdgpu_state() {
	run amdgpu-display-node.txt sh -c 'prtconf -v -D | nawk "/display, instance/ { s = 1 } s { print } /^[ \t]*$/ { s = 0 }"'
	run amdgpu-interrupts.txt sh -c 'echo "::interrupts -d" | mdb -k'
	run amdgpu-kstat.txt sh -c 'kstat -m amdgpu 2>&1; kstat -c misc -m drm 2>&1'
	run amdgpu-params.txt sh -c 'printf "amdgpu_dpm/D\namdgpu_runtime_pm/D\namdgpu_aspm/D\namdgpu_audio/D\namdgpu_ip_block_mask/X\n" | mdb -k'
	run amdgpu-lines.txt sh -c 'grep -i -E "amdgpu|drm|firmware|navi|discovery|psp|smu|sdma|gfx|vcn|jpeg|ring|ip block|gfx_private|console|panic" '"$dir"'/msgbuf.txt'
	sync
}

if [ "$mode" = facts ]; then
	facts
	tail -14 "$dir/summary.txt"
	echo "saved to: $dir  [$where]"
	exit 0
fi

# bootlog: run by the SMF service site/navi14-bootlog in the stick's
# "Boot with amdgpu" entry, as early as /usr and the stick's devices are
# there. A logger copies the kernel message buffer (amdgpu's attach is in
# it from the kernel's start) to OIDATA every second with sync, so the
# lines up to a hang or panic after this point are on the stick; after
# 60 s the facts and amdgpu's state follow. Nothing to type.
#
# Deferred attach (2026-11-26): with amdgpu bound at boot the 16,1 reset
# before SMF ran, so nothing reached the stick. The archive now carries no
# alias for the GPU; the logger starts first, and after 20 s amdgpu is
# loaded, its parameters set (attach.conf: OIDATA/navi14/attach.conf if
# present, else the image's), and only then bound to the GPU. Each step is
# written to attach.txt with sync before it runs.
(
	while :; do
		msgbuf > "$dir/msgbuf-live.tmp" 2>&1 &&
		    mv "$dir/msgbuf-live.tmp" "$dir/msgbuf-live.txt"
		sync
		sleep 0.25
	done
) > /dev/null 2>&1 &
echo $! > "$pidf"
echo "navi14-bootlog: logging to $dir [$where]"

step() {	# step <text>: note the step with sync before it runs
	echo "$(date '+%H:%M:%S') $*" >> "$dir/attach.txt"
	sync
}

sleep 20
run prtconf-D-pre.txt prtconf -D
run fb_info-pre.txt sh -c 'echo "fb_info::print" | mdb -k'
conf=$here/navi14-attach.conf
[ -f "$mnt/navi14/attach.conf" ] && [ "$base" = $mnt/navi14 ] &&
    conf=$mnt/navi14/attach.conf
cp "$conf" "$dir/attach.conf" 2>/dev/null
alias=$(nawk -F= '$1 == "alias" { print $2 }' "$conf")
[ -n "$alias" ] || alias=pciex1002,7340.106b.20f
step "attach.conf: $conf"
if nawk -F= '$1 == "attach" { print $2 }' "$conf" | grep -q '^no$'; then
	step "attach=no: amdgpu is not bound"
else
	step "modload amdgpu"
	modload /kernel/drv/amd64/amdgpu >> "$dir/attach.txt" 2>&1
	step "modload rc=$?"
	# set <variable> <hex>: amdgpu's parameters before attach
	nawk -F'[= ]+' '$1 == "set" { print $2, $3 }' "$conf" |
	    while read v x; do
		step "set $v = $x"
		echo "$v/W $x" | mdb -kw >> "$dir/attach.txt" 2>&1
	done
	printf "amdgpu_ip_block_mask/X\namdgpu_runtime_pm/D\namdgpu_aspm/D\namdgpu_audio/D\namdgpu_dpm/D\n" |
	    mdb -k >> "$dir/attach.txt" 2>&1
	step "update_drv -a -i $alias amdgpu (attach)"
	update_drv -a -i "\"$alias\"" amdgpu >> "$dir/attach.txt" 2>&1
	step "update_drv rc=$?"
fi
sleep 40
facts
amdgpu_state
echo "navi14-bootlog: facts and amdgpu state saved to $dir"
# Stage 3 and later: tests on OIDATA (navi14/tests/run.sh and its
# programs), so they can change without a new stick image.
if [ -f "$mnt/navi14/tests/run.sh" ] && [ "$base" = $mnt/navi14 ]; then
	echo "navi14-bootlog: running $mnt/navi14/tests/run.sh"
	sh "$mnt/navi14/tests/run.sh" "$dir"
	echo "navi14-bootlog: tests done, see $dir/tests.txt"
fi
exit 0
