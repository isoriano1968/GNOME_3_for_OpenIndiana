#!/bin/sh
# navi14-test.sh: the Navi 14 KMS test (step 3) on the MacBook Pro 16,1's
# installed OI, in the test BE made by navi14-t1-setup.sh only. Started by
# the SMF service site/navi14-test (navi14-test.xml) at every boot of that
# BE; the BE is activated for one boot only (beadm activate -t), so any
# reboot after it, a panic's included, comes back to the default BE.
#
# The question of this boot: does amdgpu attach with Display Core on
# (ip_block_mask 0xffffffff), on the installed system? On the live stick
# (2026-11-26, stage 3) the 16,1 stopped in that attach; it had
# halt_on_panic = 1 and no dump device, so a panic could not be told from a
# hang. Here a panic writes a crash dump (rpool/dump, savecore at the next
# boot) and the deadman (snooping = 1, navi14-t1.system) panics on a hard
# hang, so either way the next boot has the kernel's state.
#
#   1 a logger copies the kernel message buffer to the log directory four
#     times a second with sync (the lines up to a hang reach the disk);
#   2 after the system is up and the dump device configured, amdgpu is
#     loaded and bound to the GPU (deferred attach; vgatext is excluded in
#     this BE, so the node is free);
#   3 if the attach returns: amdgpu's state, kmstest list, amdtest, egltri,
#     a 5 s test pattern on the panel (kmstest), the kernel messages.
#
# Logs: /export/home/isoriano/navi14-logs/<date>/ (a dataset outside the
# BEs, so the default BE reads them without mounting anything).
#
# Copyright 2026 isoriano1968. CDDL-1.0.

PATH=/usr/sbin:/usr/bin:/sbin
here=/opt/navi14-test
conf=$here/navi14-test.conf
base=/export/home/isoriano/navi14-logs
pidf=/var/run/navi14-logger.pid
alias=pciex1002,7340.106b.20f

if [ "$1" = stop ]; then
	[ -f "$pidf" ] && kill "$(cat $pidf)" 2>/dev/null
	rm -f "$pidf"; sync
	exit 0
fi

stamp=$(date '+%Y%m%d-%H%M%S')
dir=$base/$stamp
mkdir -p "$dir" || exit 1
chmod 0755 "$base" "$dir"

step() {	# note the step with sync before it runs
	echo "$(date '+%H:%M:%S') $*" >> "$dir/steps.txt"
	sync
}
run() {		# run <file> <command...>, output into the log directory
	f=$1; shift
	"$@" > "$dir/$f" 2>&1
	sync
}
msgbuf() { echo "::msgbuf -v" | mdb -k 2>/dev/null; }

(
	while :; do
		msgbuf > "$dir/msgbuf-live.tmp" 2>&1 &&
		    mv "$dir/msgbuf-live.tmp" "$dir/msgbuf-live.txt"
		sync
		sleep 0.25
	done
) > /dev/null 2>&1 &
echo $! > "$pidf"
step "logger pid $(cat $pidf), log directory $dir"

# limit <seconds> <file> <command...>: killed after <seconds>, so a hung
# GPU call does not stop the rest
limit() {
	s=$1; f=$2; shift 2
	"$@" > "$dir/$f" 2>&1 &
	p=$!
	i=0
	while kill -0 $p 2>/dev/null && [ $i -lt "$s" ]; do
		sleep 1; i=$((i + 1)); sync
	done
	if kill -0 $p 2>/dev/null; then
		kill $p 2>/dev/null; sleep 1; kill -9 $p 2>/dev/null
		step "  $f: still running after $s s, killed"
	else
		wait $p; step "  $f: exit $?"
	fi
}

attach=yes; mask=0xffffffff; delay=60
[ -f "$conf" ] && . "$conf"
cp "$conf" "$dir/" 2>/dev/null
step "attach=$attach mask=$mask delay=$delay"

# The system up first (multi-user, network for ssh) and the dump device
# configured, so a panic in the attach leaves a crash dump.
sleep "$delay"
run dumpadm.txt dumpadm
run prtconf-D-pre.txt prtconf -D
run release.txt sh -c 'uname -a; beadm list; pkg list -H "*drm*" "*amdgpu*" "*linuxkpi*" "*mesa*" "*libdrm*"; ls -l /kernel/firmware/amdgpu | grep navi14'
run system-settings.txt sh -c 'cat /etc/system.d/*; printf "snooping/D\nhalt_on_panic/D\nnopanicdebug/D\n" | mdb -k'
if ! grep -q "Dump device: /dev/zvol/dsk/rpool/dump" "$dir/dumpadm.txt"; then
	step "no dump device configured: not attaching"
	attach=no
fi
if [ "$attach" != yes ]; then
	step "attach=$attach: amdgpu not bound"
	exit 0
fi

step "modload amdgpu"
modload /kernel/drv/amd64/amdgpu >> "$dir/steps.txt" 2>&1
step "modload rc=$?"
step "amdgpu_ip_block_mask = $mask"
echo "amdgpu_ip_block_mask/W $mask" | mdb -kw >> "$dir/steps.txt" 2>&1
printf "amdgpu_ip_block_mask/X\namdgpu_runtime_pm/D\namdgpu_aspm/D\namdgpu_audio/D\namdgpu_dpm/D\namdgpu_dc/D\n" |
    mdb -k >> "$dir/steps.txt" 2>&1
step "update_drv -a -i $alias amdgpu (attach)"
update_drv -a -i "\"$alias\"" amdgpu >> "$dir/steps.txt" 2>&1
step "update_drv rc=$?"
sleep 5
run msgbuf-after-attach.txt msgbuf
run amdgpu-node.txt sh -c 'prtconf -v -D | nawk "/display, instance/ { s = 1 } s { print } /^[ \t]*$/ { s = 0 }"'
run interrupts.txt sh -c 'echo "::interrupts -d" | mdb -k'
run devfs.txt sh -c 'ls -lL /dev/fb /dev/dri/* /dev/fbs/* 2>&1'
run amdgpu-lines.txt grep -i -E "amdgpu|drm|dc|dcn|dm_|edp|link|panel|firmware|psp|smu|ring|panic|warn" "$dir/msgbuf-after-attach.txt"

step "kmstest list"
limit 30 kms-list.txt $here/kmstest /dev/dri/card0 0 list
step "amdtest q, s 10"
limit 30 amdtest-q.txt $here/amdtest /dev/dri/renderD128 q
limit 40 amdtest-s.txt $here/amdtest /dev/dri/renderD128 s 10
step "egltri (radeonsi, render node)"
limit 60 egltri.txt env EGL_LOG_LEVEL=debug "$here/egltri" "$dir/egltri.ppm"
if grep -q -E "^kmstest: connector .*: connected," "$dir/kms-list.txt" 2>/dev/null; then
	step "kmstest card0 5 (test pattern on the panel for 5 s)"
	limit 30 kms-pattern.txt $here/kmstest /dev/dri/card0 5
else
	step "kmstest pattern skipped: no connected connector"
fi
run msgbuf-after-tests.txt msgbuf
chmod -R a+rX "$dir"
step "done"
exit 0
