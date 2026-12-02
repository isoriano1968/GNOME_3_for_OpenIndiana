#!/bin/sh
#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
# You may only use this file in accordance with the terms of version
# 1.0 of the CDDL.
#
# A full copy of the text of the CDDL should have accompanied this
# source.  A copy of the CDDL is also available via the Internet at
# http://www.illumos.org/license/CDDL.
#

#
# Copyright 2026 isoriano1968
#

# applebce-test.sh: try a test build of applebce on a T2 Mac running OI
# from its internal disk, safely:
#
#   sudo sh applebce-test.sh          load, bind, wait for USB, report
#   sudo sh applebce-test.sh report   only the report again
#   sudo sh applebce-test.sh unload   remove the driver again
#
# The module is ./applebce-test/applebce next to this script, checked
# against its sha256 (applebce-test/applebce.sha256).
#
# Safety: before the driver is loaded, /etc/system.d/applebce-test
# excludes it from the next boot (and the boot archive is updated), so if
# the T2 or the kernel hangs and the Mac is reset, the next boot comes up
# without it.  The internal SSD is function 0 of the T2: a T2 that hangs
# takes the disk with it, so save your work before you run this.
#
# The report goes to the terminal and to ./applebce-test.log.

PATH=/usr/sbin:/usr/bin:/sbin
export PATH
dir=$(cd "$(dirname "$0")" && pwd)
mod=$dir/applebce-test/applebce
log=$dir/applebce-test.log
excl=/etc/system.d/applebce-test
alias='"pciex106b,1801"'
owner=$(ls -ld "$dir" | awk '{print $3}')

[ "$(id -u)" = 0 ] || { echo "run as root: sudo sh $0 $*"; exit 1; }

report() {
	echo "== $(date '+%Y-%m-%d %H:%M:%S') applebce report"
	modinfo | grep -E 'applebce|  hid |usbkbm|usbms|hidparser'
	echo "== device tree below the T2"
	prtconf -D | sed -n '/pci106b,1801/,/pci106b,1802/p'
	echo "== USB devices (mdb ::prtusb)"
	echo "::prtusb" | mdb -k 2>&1 | head -60
	echo "== keyboards and mice"
	ls -l /dev/usb/hid* /dev/kbd /dev/mouse 2>&1 | head -20
	echo "== kernel messages of applebce, hid, usba"
	echo "::msgbuf -v" | mdb -k 2>/dev/null | \
	    grep -i -E 'applebce|hid|usbkbm|usbms|usba|hubd' | tail -250
}

case "$1" in
unload)
	{
		echo "== unload"
		rem_drv applebce
		echo "rem_drv rc=$?"
		rm -f /kernel/drv/amd64/applebce "$excl"
		bootadm update-archive
		modinfo | grep applebce
		echo "(if the module is still listed, it goes at the next boot)"
	} 2>&1 | tee "$log"
	chown "$owner" "$log"
	exit 0
	;;
report)
	report 2>&1 | tee "$log"
	chown "$owner" "$log"
	exit 0
	;;
"")
	;;
*)
	echo "usage: sudo sh $0 [report|unload]"
	exit 1
	;;
esac

if grep -q '^applebce ' /etc/name_to_major; then
	echo "applebce is installed already: 'sudo sh $0 unload' first"
	exit 1
fi
[ -f "$mod" ] || { echo "no module $mod"; exit 1; }
want=$(cat "$mod.sha256")
have=$(digest -a sha256 "$mod")
if [ "$want" != "$have" ]; then
	echo "$mod: sha256 $have, expected $want"
	exit 1
fi
free=$(df -k / | awk 'NR == 2 {print $4}')
[ "$free" -gt 1048576 ] || { echo "less than 1 GB free on /"; exit 1; }

{
	echo "== $(date '+%Y-%m-%d %H:%M:%S') applebce test, module $have"
	echo "exclude: drv/applebce" > "$excl"
	echo "next boot excludes applebce ($excl); updating the boot archive"
	bootadm update-archive
	cp "$mod" /kernel/drv/amd64/applebce
	chmod 755 /kernel/drv/amd64/applebce
	sync
	echo "loading applebce in 5 s (Ctrl-C stops)"
	sleep 5
	add_drv -i "$alias" applebce
	echo "add_drv rc=$?"
	echo "waiting 20 s for the T2's USB devices"
	sleep 20
	report
} 2>&1 | tee "$log"
chown "$owner" "$log"
echo
echo "Now try the internal keyboard (and the trackpad).  The driver stays"
echo "loaded; it is excluded from the next boot until we make it permanent."
