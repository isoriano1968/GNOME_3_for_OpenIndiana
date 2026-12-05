#!/bin/ksh
#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
# You may only use this file in accordance with the terms of version
# 1.0 of the CDDL.
#
# Copyright 2026 isoriano1968
#
# xhci_joystick_test.sh: hardware test of osnet-apple patch 0021 (xhci:
# address a device again after its port was reset) with a USB HID joystick
# on an xHCI port.  Run as root (sudo), no user action needed; the stick must
# be plugged in and idle, and no program may have its hid node open.
#
#   1. The running xhci has the fix (xhci_command_reset_device exists).
#   2. Poll test: open the stick's hid node for 5 s and trace the transfer
#      completion codes.  An idle stick gives NO event: the first interrupt
#      IN transfer stays pending.  Any USB Transaction Error (code 4) or hid
#      pipe exception fails the test.
#   3. Reset test (the cause of the bug): cfgadm unconfigure + configure of
#      the stick's own port, which resets the port and addresses the
#      existing device again.  With the stock xhci every transfer after this
#      ended with code 4 and hid could not attach (2026-12-05 trace); with
#      the fix the trace shows Reset Device + Address Device, hid attaches,
#      and the poll test of step 2 passes again.
#
# Only the port whose cfgadm -lv line names the stick (STICK_MATCH) is
# touched; nothing else on any USB bus is reset.
#
# Exit 0 = pass, 1 = fail, 2 = cannot run.

STICK_MATCH=${STICK_MATCH:-"SPEEDLINK COMPETITION PRO"}
SECS=${SECS:-5}
TMP=$(mktemp -d /tmp/xhcijoy.XXXXXX) || exit 2
trap 'rm -rf $TMP' EXIT

fail=0

if [[ $(id -u) != 0 ]]; then
	echo "run as root (sudo $0)" >&2
	exit 2
fi

# 1. the fixed module is loaded (SKIP_MODCHECK=1 runs the test against an
# old xhci, to see it fail there)
if [[ -z $SKIP_MODCHECK ]] && ! dtrace -l -n 'fbt:xhci:xhci_command_reset_device:entry' >/dev/null 2>&1
then
	echo "FAIL: the running xhci has no xhci_command_reset_device" \
	    "(not osnet-apple 23512.7 or later)"
	exit 1
fi
[[ -z $SKIP_MODCHECK ]] && echo "ok: xhci with Reset Device support is loaded"

find_stick() {
	# ap_id of the stick, e.g. usb1/2
	cfgadm -lv 2>/dev/null | nawk -v m="$STICK_MATCH" '
	    /^usb[0-9]+\/[0-9.]+ / && index($0, m) { print $1; exit }'
}

find_hid() {
	# /dev/usb/hidN of the stick: a hid node of the child at port N of
	# the hub X (cfgadm Phys_Id /devices/X:N -> /devices/X/<name>@N:...)
	typeset phys=$1 hub port l
	hub=${phys%:*}
	port=${phys##*:}
	hub=${hub#/devices}
	for l in /dev/usb/hid*; do
		[[ $(readlink $l) == *"$hub"/+([a-z])@"$port":* ]] && \
		    { echo $l; return; }
	done
}

poll_test() {
	typeset hid=$1 out=$TMP/poll.$2
	cat > $TMP/poll.d <<'EOF'
#pragma D option quiet
fbt:xhci:xhci_endpoint_transfer_callback:entry
{
	t = (uint32_t *)args[1];
	printf("XFER cc %d left %d slot %d dci %d\n", (t[2] >> 24) & 0xff,
	    t[2] & 0xffffff, (t[3] >> 24) & 0xff, (t[3] >> 16) & 0x1f);
}
fbt:hid:hid_interrupt_pipe_exception_callback:entry
{
	printf("HID EXCEPTION cr %d\n",
	    ((usb_intr_req_t *)arg1)->intr_completion_reason);
}
fbt:hid:hid_interrupt_pipe_callback:entry
{
	printf("HID DATA\n");
}
fbt:xhci:xhci_command_configure_endpoint:return
{
	printf("CONFIGURE_EP rc %d\n", arg1);
}
EOF
	dtrace -s $TMP/poll.d -o $out &
	typeset dp=$!
	sleep 3
	sleep $SECS < $hid
	typeset orc=$?
	sleep 1
	kill $dp
	wait $dp 2>/dev/null
	if [[ $orc != 0 ]]; then
		echo "FAIL($2): cannot open $hid"
		return 1
	fi
	if grep -q 'HID EXCEPTION' $out || grep -q 'XFER cc 4 ' $out; then
		echo "FAIL($2): transfer errors while polling $hid:"
		sed 's/^/    /' $out
		return 1
	fi
	echo "ok($2): $hid polled ${SECS}s:" \
	    "$(grep -c 'HID DATA' $out) reports, no transfer error"
	return 0
}

ap=$(find_stick)
if [[ -z $ap ]]; then
	echo "cannot run: no cfgadm attachment point names '$STICK_MATCH'" >&2
	exit 2
fi
phys=$(cfgadm -lv $ap | nawk 'NR == 4 { print $NF }')
hid=$(find_hid "$phys")
if [[ -z $hid ]]; then
	echo "cannot run: no /dev/usb/hid node for $ap" >&2
	exit 2
fi
if fuser $hid 2>/dev/null | grep -q '[0-9]'; then
	echo "cannot run: $hid is open (close FS-UAE/VICE first)" >&2
	exit 2
fi
echo "stick: $ap ($hid)"

# 2. poll test as plugged in
poll_test $hid plugged || fail=1

# 3. reset test on the stick's own port only
cfgadm -lv $ap | grep -q "$STICK_MATCH" || { echo "port changed" >&2; exit 2; }
cat > $TMP/reset.d <<'EOF'
#pragma D option quiet
fbt:xhci:xhci_command_reset_device:return,
fbt:xhci:xhci_command_set_address:return,
fbt:xhci:xhci_command_configure_endpoint:return,
fbt:hid:hid_attach:return
{
	printf("%s rc %d\n", probefunc, arg1);
}
fbt:xhci:xhci_endpoint_transfer_callback:entry
/(((uint32_t *)args[1])[2] >> 24) == 4/
{
	printf("XFER cc 4 (transaction error)\n");
}
EOF
dtrace -Z -s $TMP/reset.d -o $TMP/reset.out &
dp=$!
sleep 3
cfgadm -y -c unconfigure $ap && sleep 2 && cfgadm -y -c configure $ap
crc=$?
sleep 3
kill $dp
wait $dp 2>/dev/null
if [[ $crc != 0 ]] || ! grep -q 'xhci_command_reset_device rc 0' \
    $TMP/reset.out || grep -q 'cc 4' $TMP/reset.out || \
    ! grep -q 'hid_attach rc 0' $TMP/reset.out; then
	echo "FAIL(reset): cfgadm configure rc $crc; trace:"
	sed 's/^/    /' $TMP/reset.out
	fail=1
else
	echo "ok(reset): Reset Device + Address Device, hid attached"
	hid=$(find_hid "$phys")
	poll_test $hid after-reset || fail=1
fi

if [[ $fail == 0 ]]; then
	echo "PASS: the joystick polls without errors, also after a port reset"
else
	echo "FAIL"
fi
exit $fail
