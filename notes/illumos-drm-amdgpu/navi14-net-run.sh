#!/bin/sh
# navi14-net-run.sh: Wi-Fi and ssh on the MacBookPro16,1's test stick, so
# the tests run over the network and nobody has to carry the stick between
# the Mac and the P52 (navi14-stage-plan.md). Goes to
# OIDATA/navi14/tests/run.sh; navi14-collect.sh runs it as root after its
# facts, in the "Boot with amd[G]pu" entry (livessh=enable: sshd on). With
# attach.conf "attach=no" amdgpu is not bound, so the Mac stays up.
#
#   run.sh <run directory>
#
# Needs on OIDATA/navi14/:
#   wifi.conf        essid=<name> and key=<WPA key>, written by the user
#                    (mk-wifi-conf.sh on the P52); the key is never logged
#   authorized_keys  the public key(s) for the live user jack
#   net.conf         optional: p52=<address>, pinged every 30 s so the
#                    P52's neighbour table shows the Mac
#
# 1 the key into ~jack/.ssh/authorized_keys;
# 2 NWAM off, network/physical:default on (NWAM's wpa failed on the 16,1);
# 3 urtwn0 (the USB Wi-Fi dongle) joins the network (WPA), DHCP;
# 4 a watchdog every 30 s (after step 5): if the link or the address is gone (the dongle
#   has dropped off the hub and come back before), join again. The address
#   goes to net.txt in the run directory and to OIDATA/navi14/address.txt.
#
# Copyright 2026 isoriano1968. CDDL-1.0.

PATH=/usr/sbin:/usr/bin:/sbin
dir=$1
here=$(dirname "$0")
top=$here/..
[ -n "$dir" ] && [ -d "$dir" ] || { echo "usage: $0 <run directory>"; exit 1; }
log=$dir/net.txt
say() { echo "$(date '+%H:%M:%S') $*" >> "$log"; sync; }
link=urtwn0
sec=navi14wifi

# 1 ssh key for jack
home=$(getent passwd jack | cut -d: -f6)
if [ -n "$home" ] && [ -f "$top/authorized_keys" ]; then
	mkdir -p "$home/.ssh"
	cp "$top/authorized_keys" "$home/.ssh/authorized_keys"
	chown -R jack "$home/.ssh"
	chmod 700 "$home/.ssh"; chmod 600 "$home/.ssh/authorized_keys"
	# sshd's StrictModes refuses keys under a group/world-writable home
	chmod go-w "$home"
	say "1 authorized_keys for jack ($home)"
	ls -ld "$home" "$home/.ssh" "$home/.ssh/authorized_keys" >> "$log" 2>&1
else
	say "1 no jack or no authorized_keys"
fi
svcs -H ssh ipfilter >> "$log" 2>&1
grep -i -E '^[^#]*(pubkey|authorizedkeys|strictmodes|allowusers|denyusers|passwordauth|listen)' \
    /etc/ssh/sshd_config >> "$log" 2>&1

conf=$top/wifi.conf
essid=$(sed -n 's/^essid=//p' "$conf" 2>/dev/null | tr -d '\r' | head -1)
[ -n "$essid" ] || { say "no essid in $conf: no Wi-Fi"; exit 0; }
p52=$(sed -n 's/^p52=//p' "$top/net.conf" 2>/dev/null | tr -d '\r' | head -1)

# 2 manual network configuration
svcadm disable -s network/physical:nwam >> "$log" 2>&1
svcadm enable -s network/physical:default >> "$log" 2>&1
say "2 nwam off, physical:default $(svcs -H -o state network/physical:default)"

join() {
	i=0
	while ! dladm show-phys -p -o link 2>/dev/null | grep -q "^$link\$"; do
		[ $i -ge 30 ] && { say "no $link"; return 1; }
		sleep 2; i=$((i + 1))
	done
	k=/tmp/navi14-wifi.key
	umask 077
	sed -n 's/^key=//p' "$conf" | tr -d '\r' | head -1 > $k
	dladm delete-secobj $sec > /dev/null 2>&1
	dladm create-secobj -c wpa -f $k $sec >> "$log" 2>&1
	rm -f $k
	ipadm delete-ip $link > /dev/null 2>&1
	dladm disconnect-wifi $link > /dev/null 2>&1
	say "3 connect-wifi $essid"
	dladm connect-wifi -e "$essid" -s wpa -k $sec -T 30 $link >> "$log" 2>&1
	dladm show-wifi $link >> "$log" 2>&1
	ipadm create-ip $link >> "$log" 2>&1
	ipadm create-addr -T dhcp -w 30 $link/v4 >> "$log" 2>&1
	addr
}

addr() {
	a=$(ipadm show-addr -p -o addr $link/v4 2>/dev/null | sed 's,/.*,,')
	case $a in
	''|0.0.0.0) return 1 ;;
	esac
	if [ "$a" != "$(cat "$top/address.txt" 2>/dev/null)" ]; then
		echo "$a" > "$top/address.txt"
		say "address $a"
	fi
	return 0
}

join || say "first join failed; the watchdog tries again"

# 5 a test build of applebce (the T2's keyboard, trackpad and USB) on
#   OIDATA/navi14/applebce: installed and bound once the network is up
if [ -f "$top/applebce" ] && ! grep -q '^applebce ' /etc/name_to_major; then
	cp "$top/applebce" /kernel/drv/amd64/applebce
	say "5 applebce $(digest -a sha256 /kernel/drv/amd64/applebce | cut -c1-16): add_drv"
	add_drv -i '"pciex106b,1801"' applebce >> "$log" 2>&1
	say "5 add_drv rc=$?"
fi
n=0
while :; do
	sleep 30
	n=$((n + 1))
	st=$(dladm show-wifi -p -o status $link 2>/dev/null)
	if [ "$st" != connected ] || ! addr; then
		say "4 link '$st', no address: join again"
		join
	fi
	[ -n "$p52" ] && ping $p52 2 > /dev/null 2>&1
	# a line every 10 minutes that the Mac is alive
	[ $((n % 20)) -eq 0 ] && say "alive, $(cat "$top/address.txt" 2>/dev/null)"
done
