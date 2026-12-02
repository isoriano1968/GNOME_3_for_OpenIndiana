#!/bin/sh
# navi14-tests-run.sh: stage 3 of the Navi 14 tests (navi14-stage-plan.md),
# run without typing by navi14-collect.sh's bootlog mode after the facts,
# from OIDATA/navi14/tests/run.sh with the test programs next to it
# (amdtest, egltri, kmstest from this directory, built on the OI guest).
# The stick's attach.conf (OIDATA/navi14/attach.conf) turns DC on for the
# deferred attach; the tests change on OIDATA alone, no new stick image.
#
#   run.sh <run directory>
#
# Steps (each logged before it runs, output synced to the run directory):
#   0 DC's lines in the kernel messages (dm, dcn, eDP link, panel modes);
#   1 kmstest list: amdgpu's KMS connectors, encoders, CRTCs and modes
#     (eDP and the panel's native 3072x1920);
#   2 amdtest q, then s 10: device info and 10 s of clocks, temperature,
#     power and load through libdrm_amdgpu;
#   3 egltri: one triangle through EGL surfaceless and radeonsi (gfx10),
#     read back to egltri.ppm (render node only);
#   4 kmstest card0 5: a test pattern on the panel for 5 s through
#     amdgpu's own mode setting; closing the DRM device puts the illumos
#     console back (amdgpu_con_kms_restore);
#   5 the kernel messages after all of it.
# No X in this entry (vgatext is excluded, see navi14-stage2-system).
#
# Copyright 2026 isoriano1968. CDDL-1.0.

PATH=/usr/sbin:/usr/bin:/sbin
dir=$1
here=$(dirname "$0")
[ -n "$dir" ] && [ -d "$dir" ] || { echo "usage: $0 <run directory>"; exit 1; }
log=$dir/tests.txt
bin=/tmp/navi14-tests
mkdir -p "$bin"
for b in amdtest egltri kmstest; do
	cp "$here/$b" "$bin/$b" 2>/dev/null && chmod 0755 "$bin/$b"
done

say() { echo "$(date '+%H:%M:%S') $*" >> "$log"; sync; }

# limit <seconds> <file> <command...>: output to the file, killed after
# <seconds> so a hung GPU call does not stop the rest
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
		say "  $f: still running after $s s, killed"
	else
		wait $p; say "  $f: exit $?"
	fi
	sync
}

say "stage 3 start"
say "0 DC lines"
mb=$dir/msgbuf-after-attach.txt	# navi14-trace-run.sh's, after the attach
[ -f "$mb" ] || mb=$dir/msgbuf.txt
grep -i -E "dm|dc|dcn|edp|link|panel|mode|hpd|backlight|console|takeover" \
    "$mb" | grep -v "ACPI" > "$dir/dc-lines.txt" 2>&1
sync

say "1 kmstest list"
limit 30 kms-list.txt "$bin/kmstest" /dev/dri/card0 0 list

say "2 amdtest q, s 10"
limit 30 amdtest-q.txt "$bin/amdtest" /dev/dri/renderD128 q
limit 40 amdtest-s.txt "$bin/amdtest" /dev/dri/renderD128 s 10

say "3 egltri"
limit 60 egltri.txt env EGL_LOG_LEVEL=debug MESA_DEBUG=1 "$bin/egltri" "$dir/egltri.ppm"

if grep -q -E "^kmstest: connector .*: connected," "$dir/kms-list.txt" 2>/dev/null; then
	say "4 kmstest card0 5 (test pattern on the panel)"
	limit 30 kms-pattern.txt "$bin/kmstest" /dev/dri/card0 5
else
	say "4 kmstest pattern skipped: no connected connector"
fi

say "5 kernel messages"
echo "::msgbuf -v" | mdb -k > "$dir/msgbuf-after-tests.txt" 2>&1
say "stage 3 done"
sync
exit 0
