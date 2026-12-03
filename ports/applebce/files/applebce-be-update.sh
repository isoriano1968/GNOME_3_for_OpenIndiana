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

# applebce-be-update.sh: put a new applebce build into a new boot
# environment, active for the next boot only.  The running driver holds the
# internal keyboard (console input), so it cannot be swapped live.
#
#   sudo sh applebce-be-update.sh [base [debug] [nousbvc]]
#                                          make the BE (a clone of base,
#                                          default the running BE), active
#                                          for the next boot only;
#                                          debug: bring-up logging on
#   sudo sh applebce-be-update.sh keep     after a good boot: keep this BE
#
# The module is ./applebce-test/applebce next to this script, checked
# against applebce-test/applebce.sha256.  If applebce-test/ also holds
# appletp (the multitouch trackpad, with appletp.sha256, appletp_link.so,
# 60-appletp-trackpad.conf, appletp-xorg, appletp-xorg.xml), it goes into
# the BE too, with what its package would install, bound to the trackpad
# interface instead of hid.  The same for appleaudio (+ .conf, .sha256),
# a patched usbvc and applebce.conf.  If the new driver hangs the Mac,
# a power cycle boots the old BE again (beadm activate -t).

PATH=/usr/sbin:/usr/bin:/sbin
export PATH
dir=$(cd "$(dirname "$0")" && pwd)
mod=$dir/applebce-test/applebce

[ "$(id -u)" = 0 ] || { echo "run as root: sudo sh $0 $*"; exit 1; }

if [ "$1" = keep ]; then
	cur=$(beadm list -H | awk -F';' '$3 ~ /N/ {print $1}')
	beadm activate "$cur" && echo "BE $cur is now the default"
	exit $?
fi

[ -f "$mod" ] || { echo "no module $mod"; exit 1; }
want=$(cat "$mod.sha256")
have=$(digest -a sha256 "$mod")
[ "$want" = "$have" ] || { echo "$mod: sha256 $have, expected $want"; exit 1; }

# options after the base BE: debug (bring-up logging), nousbvc (the test
# BE excludes usbvc, to see whether the camera's LED is its doing)
debug=
nousbvc=
for o in "$2" "$3"; do
	case "$o" in
	debug)	debug=1 ;;
	nousbvc) nousbvc=1 ;;
	"")	;;
	*)	echo "unknown option $o"; exit 1 ;;
	esac
done
cur=${1:-$(beadm list -H | awk -F';' '$3 ~ /N/ {print $1}')}
beadm list -H | awk -F';' '{print $1}' | grep -qx "$cur" || {
	echo "no BE $cur"; exit 1; }
# the new BE's name: the base without our earlier suffixes, then -tb-<appletb>
# when the kit has appletb, else -bce-<applebce>; never an existing name
stem=$(echo "$cur" | sed -E 's/(-(bce|tb|kbm|aud)-[0-9a-f]{8})+(-[0-9]+)?$//')
if [ -f "$dir/applebce-test/appletb.sha256" ]; then
	be=$stem-tb-$(cut -c1-8 "$dir/applebce-test/appletb.sha256")
elif [ -f "$dir/applebce-test/appleaudio.sha256" ]; then
	be=$stem-aud-$(cut -c1-8 "$dir/applebce-test/appleaudio.sha256")
elif [ -f "$dir/applebce-test/usbkbm.sha256" ]; then
	be=$stem-kbm-$(cut -c1-8 "$dir/applebce-test/usbkbm.sha256")
else
	be=$stem-bce-$(echo "$have" | cut -c1-8)
fi
n=1
base_be=$be
while beadm list -H | awk -F';' '{print $1}' | grep -qx "$be"; do
	n=$((n + 1))
	be=$base_be-$n
done
mnt=/tmp/applebce-be.$$
echo "BE $cur -> $be (module $have)"
beadm create -e "$cur" "$be" || exit 1
mkdir -p "$mnt"
beadm mount "$be" "$mnt" || exit 1
grep -q '^applebce ' "$mnt/etc/name_to_major" || {
	echo "applebce is not installed in $cur (use applebce-test.sh)"
	beadm umount "$be"; beadm destroy -F "$be"; exit 1
}
cp "$mod" "$mnt/kernel/drv/amd64/applebce"
chmod 755 "$mnt/kernel/drv/amd64/applebce"
tp=$dir/applebce-test
if [ -f "$tp/appletp" ]; then
	if [ "$(cat "$tp/appletp.sha256")" != "$(digest -a sha256 "$tp/appletp")" ]
	then
		echo "appletp: wrong sha256"
		beadm umount "$be"; beadm destroy -F "$be"; exit 1
	fi
	echo "appletp $(cat "$tp/appletp.sha256")"
	cp "$tp/appletp" "$mnt/kernel/drv/amd64/appletp"
	chmod 755 "$mnt/kernel/drv/amd64/appletp"
	cp "$tp/appletp_link.so" "$mnt/usr/lib/devfsadm/linkmod/"
	mkdir -p "$mnt/usr/share/appletp"
	cp "$tp/60-appletp-trackpad.conf" "$mnt/usr/share/appletp/"
	cp "$tp/appletp-xorg" "$mnt/lib/svc/method/"
	chmod 555 "$mnt/lib/svc/method/appletp-xorg"
	mkdir -p "$mnt/lib/svc/manifest/system/input"
	cp "$tp/appletp-xorg.xml" "$mnt/lib/svc/manifest/system/input/"
	if [ -f "$tp/appletpctl" ]; then
		cp "$tp/appletpctl" "$mnt/usr/sbin/appletpctl"
		chmod 555 "$mnt/usr/sbin/appletpctl"
		mkdir -p "$mnt/etc/appletp"
		cp "$tp/appletp.exec_attr" "$mnt/etc/security/exec_attr.d/appletp"
		grep -q '^appletp ' "$mnt/etc/name_to_major" &&
		    update_drv -b "$mnt" -a -m 'ctl 0644 root sys' appletp
	fi
	grep -q '^appletp ' "$mnt/etc/name_to_major" ||
	    add_drv -b "$mnt" -n -m '* 0666 root sys' \
	    -i '"usbif5ac,340.config1.2"' appletp
fi
rm -f "$mnt/etc/system.d/applebce-test"
# a patched usbvc (ports/usbvc-v4l2) for the test, if there is one
if [ -f "$tp/usbvc" ]; then
	if [ "$(cat "$tp/usbvc.sha256")" != "$(digest -a sha256 "$tp/usbvc")" ]
	then
		echo "usbvc: wrong sha256"
		beadm umount "$be"; beadm destroy -F "$be"; exit 1
	fi
	echo "usbvc $(cat "$tp/usbvc.sha256")"
	cp "$tp/usbvc" "$mnt/kernel/drv/amd64/usbvc"
	chmod 755 "$mnt/kernel/drv/amd64/usbvc"
fi
rm -f "$mnt/etc/system.d/appleaudio-debug"
# a patched usbkbm (ports/usbkbm-ledid: LED report with its report id)
if [ -f "$tp/usbkbm" ]; then
	if [ "$(cat "$tp/usbkbm.sha256")" != "$(digest -a sha256 "$tp/usbkbm")" ]
	then
		echo "usbkbm: wrong sha256"
		beadm umount "$be"; beadm destroy -F "$be"; exit 1
	fi
	echo "usbkbm $(cat "$tp/usbkbm.sha256")"
	cp "$tp/usbkbm" "$mnt/kernel/strmod/amd64/usbkbm"
	chmod 755 "$mnt/kernel/strmod/amd64/usbkbm"
fi
# applebce.conf: attach at boot (before appleaudio)
[ -f "$tp/applebce.conf" ] && cp "$tp/applebce.conf" "$mnt/kernel/drv/"
# the T2's audio (ports/appleaudio), if there is one
if [ -f "$tp/appleaudio" ]; then
	if [ "$(cat "$tp/appleaudio.sha256")" != \
	    "$(digest -a sha256 "$tp/appleaudio")" ]; then
		echo "appleaudio: wrong sha256"
		beadm umount "$be"; beadm destroy -F "$be"; exit 1
	fi
	echo "appleaudio $(cat "$tp/appleaudio.sha256")"
	cp "$tp/appleaudio" "$mnt/kernel/drv/amd64/appleaudio"
	chmod 755 "$mnt/kernel/drv/amd64/appleaudio"
	cp "$tp/appleaudio.conf" "$mnt/kernel/drv/"
	if [ -f "$tp/appleaudio.pa" ]; then
		mkdir -p "$mnt/etc/pulse/default.pa.d"
		cp "$tp/appleaudio.pa" "$mnt/etc/pulse/default.pa.d/"
	fi
	grep -q '^appleaudio ' "$mnt/etc/name_to_major" ||
	    add_drv -b "$mnt" -n -i '"pciex106b,1803"' appleaudio
	# a test BE runs appleaudio even if the base excluded it
	for f in $(grep -l 'exclude:[ 	]*drv/appleaudio' \
	    "$mnt"/etc/system.d/* 2>/dev/null); do
		echo "test BE: removing $f"
		rm -f "$f"
	done
	[ -n "$debug" ] && echo "set appleaudio:appleaudio_debug = 1" > \
	    "$mnt/etc/system.d/appleaudio-debug"
fi
# the Touch Bar (ports/appletb) and its settings app, if there
if [ -f "$tp/appletb" ]; then
	if [ "$(cat "$tp/appletb.sha256")" != \
	    "$(digest -a sha256 "$tp/appletb")" ]; then
		echo "appletb: wrong sha256"
		beadm umount "$be"; beadm destroy -F "$be"; exit 1
	fi
	echo "appletb $(cat "$tp/appletb.sha256")"
	cp "$tp/appletb" "$mnt/kernel/drv/amd64/appletb"
	chmod 755 "$mnt/kernel/drv/amd64/appletb"
	cp "$tp/appletb_link.so" "$mnt/usr/lib/devfsadm/linkmod/"
	cp "$tp/appletbctl" "$mnt/usr/sbin/appletbctl"
	chmod 555 "$mnt/usr/sbin/appletbctl"
	mkdir -p "$mnt/etc/appletb" "$mnt/usr/lib/appletb" \
	    "$mnt/lib/svc/manifest/system/input" "$mnt/etc/xdg/autostart"
	cp "$tp/appletb-settings" "$mnt/lib/svc/method/"
	chmod 555 "$mnt/lib/svc/method/appletb-settings"
	cp "$tp/appletb-settings.xml" "$mnt/lib/svc/manifest/system/input/"
	cp "$tp/appletb-idle" "$mnt/usr/lib/appletb/appletb-idle"
	chmod 555 "$mnt/usr/lib/appletb/appletb-idle"
	cp "$tp/appletb-idle.desktop" "$mnt/etc/xdg/autostart/"
	cp "$tp/appletb.exec_attr" "$mnt/etc/security/exec_attr.d/appletb"
	if grep -q '^appletb ' "$mnt/etc/name_to_major"; then
		for a in 8302.config1.0 8102.config1.0 340.config1.1; do
			grep -q "^appletb \"usbif5ac,$a\"" \
			    "$mnt/etc/driver_aliases" ||
			    update_drv -b "$mnt" -a -i "\"usbif5ac,$a\"" appletb
		done
		update_drv -b "$mnt" -a -m 'ctl 0666 root sys' appletb
	else
		add_drv -b "$mnt" -n -m 'ctl 0666 root sys' -i \
		    '"usbif5ac,8302.config1.0" "usbif5ac,8102.config1.0" "usbif5ac,340.config1.1"' \
		    appletb
	fi
	# a test BE runs appletb even if the base excluded it
	rm -f "$mnt/etc/system.d/appletb-off"
fi
# the Mac Input settings app, if there
[ -f "$tp/mac-input" ] && cp "$tp/mac-input" "$mnt/usr/bin/mac-input" &&
    chmod 555 "$mnt/usr/bin/mac-input"
# camera test: usbvc excluded in this BE only
rm -f "$mnt/etc/system.d/usbvc-off"
[ -n "$nousbvc" ] && echo "exclude: drv/usbvc" > "$mnt/etc/system.d/usbvc-off"
# bring-up logging for the test boot (remove the file to quiet it)
rm -f "$mnt/etc/system.d/applebce-debug"
if [ -n "$debug" ]; then
	echo "set applebce:applebce_debug = 1" > \
	    "$mnt/etc/system.d/applebce-debug"
fi
digest -a sha256 "$mnt/kernel/drv/amd64/applebce"
bootadm update-archive -R "$mnt"
beadm umount "$be"
rmdir "$mnt"
beadm activate -t "$be" || exit 1
beadm list
echo
echo "Reboot when ready: the next boot (only) uses $be."
echo "If it hangs, power off and on: the Mac boots its default BE again."
echo "After a good boot: sudo sh $0 keep"
