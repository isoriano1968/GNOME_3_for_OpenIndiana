#!/bin/sh
# navi14-t1-fetch.sh: after the Navi 14 test boot, back in the default BE:
# make the crash dump that savecore wrote (if the test boot panicked)
# readable for the analysis, next to the test's logs.
#
#   sudo sh ~/navi14-t1/navi14-t1-fetch.sh
#
# Copyright 2026 isoriano1968. CDDL-1.0.

PATH=/usr/sbin:/usr/bin:/sbin
out=/export/home/isoriano/navi14-logs/crash
[ "$(id -u)" = 0 ] || { echo "run it with sudo"; exit 1; }
beadm list
dumpadm
ls -la /var/crash
mkdir -p "$out"
n=$(cat /var/crash/bounds 2>/dev/null)
if [ -n "$n" ] && [ "$n" -gt 0 ]; then
	last=$((n - 1))
	for f in /var/crash/vmdump.$last /var/crash/unix.$last /var/crash/vmcore.$last; do
		[ -f "$f" ] && cp "$f" "$out/" && echo "copied $f"
	done
else
	echo "no crash dump in /var/crash: savecore looks at the dump device again"
	savecore -v
	n=$(cat /var/crash/bounds 2>/dev/null)
	[ -n "$n" ] && [ "$n" -gt 0 ] && cp /var/crash/vmdump.$((n - 1)) "$out/"
fi
chown -R isoriano:staff /export/home/isoriano/navi14-logs
chmod -R a+rX /export/home/isoriano/navi14-logs
ls -laR /export/home/isoriano/navi14-logs | tail -30
