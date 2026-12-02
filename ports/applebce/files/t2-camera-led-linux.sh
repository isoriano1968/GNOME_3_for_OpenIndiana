#!/bin/bash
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

# t2-camera-led-linux.sh: on Ubuntu (t2linux) on a T2 Mac, find out what
# keeps the FaceTime camera (05ac:8514) and its green LED off, for the
# illumos driver (applebce).  Run as root; it asks you to look at the LED
# at each step and to answer with y or n.
#
#   sudo bash t2-camera-led-linux.sh    report in ./t2-camera-led.log

log=$(dirname "$0")/t2-camera-led.log
exec > >(tee "$log") 2>&1

cam=
for d in /sys/bus/usb/devices/*; do
	[ "$(cat "$d/idVendor" 2>/dev/null):$(cat "$d/idProduct" 2>/dev/null)" = \
	    "05ac:8514" ] && cam=$d
done
[ -n "$cam" ] || { echo "no 05ac:8514"; exit 1; }

ask() {
	printf '%s  LED on? [y/n] ' "$1" >/dev/tty
	read a </dev/tty
	echo "== $1: LED ${a}"
}

state() {
	echo "-- $(date +%T) $cam: control=$(cat $cam/power/control)" \
	    "runtime_status=$(cat $cam/power/runtime_status)" \
	    "autosuspend_ms=$(cat $cam/power/autosuspend_delay_ms 2>/dev/null)" \
	    "active_ms=$(cat $cam/power/runtime_active_time)" \
	    "suspended_ms=$(cat $cam/power/runtime_suspended_time)"
	for i in $cam/$(basename $cam):*; do
		echo "   $(basename $i) driver=$(basename $(readlink $i/driver) 2>/dev/null)" \
		    "class=$(cat $i/bInterfaceClass)"
	done
}

uname -a
lsmod | grep -E 'uvc|bce|aaudio|apple'
state
ask "1 now (idle)"

echo "== keep it resumed (power/control=on)"
echo on > $cam/power/control
sleep 3
state
ask "2 forced on (no autosuspend)"

echo "== autosuspend again (power/control=auto)"
echo auto > $cam/power/control
sleep 5
state
ask "3 back to auto"

echo "== without uvcvideo bound (unbind interfaces)"
for i in $cam/$(basename $cam):*; do
	[ -e $i/driver ] && echo $(basename $i) > $i/driver/unbind
done
echo on > $cam/power/control
sleep 3
state
ask "4 no driver, resumed"
echo auto > $cam/power/control
sleep 5
state
ask "5 no driver, auto"

echo "== the device deauthorized (configuration 0)"
echo 0 > $cam/authorized
sleep 3
state
ask "6 deauthorized"
echo 1 > $cam/authorized
sleep 5
state
ask "7 authorized again"

echo "== dmesg (bce-vhci, uvc)"
dmesg | grep -i -E 'bce|vhci|uvc|8514' | tail -40
echo "report: $log"
