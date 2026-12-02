#!/bin/sh
# applebce-try.sh: load a test build of applebce on a T2 Mac running the
# OI-Mac live stick, bind it to the T2's BCE (pciex106b,1801) and show what
# it logged. Run as root over ssh, with the module next to the script:
#
#   sudo sh applebce-try.sh [module]       (default: ./applebce)
#   sudo sh applebce-try.sh unload
#
# The stick's boot logger copies the kernel messages to OIDATA four times a
# second, so if the Mac hangs, the last lines are on the stick.
#
# Copyright 2026 isoriano1968. CDDL-1.0.

PATH=/usr/sbin:/usr/bin:/sbin
mod=${1:-$(dirname "$0")/applebce}
alias='"pciex106b,1801"'

lines() { echo "::msgbuf -v" | mdb -k | grep -i -E 'applebce|bce|vhci' | tail -${1:-40}; }

if [ "$1" = unload ]; then
	rem_drv applebce
	modinfo | grep applebce
	lines 10
	exit 0
fi

[ -f "$mod" ] || { echo "no module $mod"; exit 1; }
if grep -q '^applebce ' /etc/name_to_major; then
	echo "applebce installed already: run '$0 unload' first"
	exit 1
fi
digest -a sha256 "$mod"
cp "$mod" /kernel/drv/amd64/applebce
sync
echo "add_drv (bind to the T2 BCE)"
add_drv -i "$alias" applebce
echo "add_drv rc=$?"
sleep 3
modinfo | grep applebce
prtconf -D | grep -i -B1 -A1 applebce
lines 40
