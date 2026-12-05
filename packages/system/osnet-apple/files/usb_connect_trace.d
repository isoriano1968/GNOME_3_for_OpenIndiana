#!/usr/sbin/dtrace -s
/*
 * This file and its contents are supplied under the terms of the
 * Common Development and Distribution License ("CDDL"), version 1.0.
 * You may only use this file in accordance with the terms of version
 * 1.0 of the CDDL.
 *
 * Copyright 2026 isoriano1968
 */

/*
 * usb_connect_trace.d: what hubd and xhci do while a device is plugged in,
 * to classify a "Connecting device on port N failed".  Run as root, plug the
 * device, stop with ^C after the message (or after it attached):
 *
 *	dtrace -Z -q -s usb_connect_trace.d -o /var/tmp/usbconnect.out
 *
 * Read it like this:
 *  - hubd_handle_port_connect with "child exists" before setdevaddr: the
 *    reconnect path (port reset of an existing child); with the stock xhci
 *    the transfers after it end in cc 4 (fixed by osnet-apple patch 0021);
 *  - hubd_create_child failing with cc 4/13 on dci 1: the device does not
 *    answer the first descriptor reads after the reset (timing/retry);
 *  - command cc other than 1 on Enable Slot/Address Device: controller side.
 */

#pragma D option quiet

fbt:usba:hubd_handle_port_connect:entry
{
	self->port = args[1];
	printf("%d connect port %d child %s\n", timestamp / 1000000, args[1],
	    args[0]->h_children_dips[args[1]] != NULL ? "exists" : "none");
}

fbt:usba:hubd_handle_port_connect:return,
fbt:usba:hubd_create_child:return,
fbt:usba:hubd_setdevaddr:return,
fbt:usba:hubd_check_same_device:return,
fbt:usba:hubd_reset_port:return,
fbt:xhci:xhci_hcdi_device_init:return,
fbt:xhci:xhci_hcdi_device_address:return,
fbt:xhci:xhci_command_*:return
{
	printf("%d %s rc %d\n", timestamp / 1000000, probefunc, (int)arg1);
}

fbt:xhci:xhci_command_event_callback:entry
{
	t = (uint32_t *)args[1];
	printf("%d   command done cc %d slot %d\n", timestamp / 1000000,
	    (t[2] >> 24) & 0xff, (t[3] >> 24) & 0xff);
}

fbt:xhci:xhci_hcdi_pipe_ctrl_xfer:entry
/args[0]->p_usba_device->usb_addr != 1/
{
	printf("%d CTRL %02x %02x %04x %04x %04x\n", timestamp / 1000000,
	    args[1]->ctrl_bmRequestType, args[1]->ctrl_bRequest,
	    args[1]->ctrl_wValue, args[1]->ctrl_wIndex, args[1]->ctrl_wLength);
}

fbt:xhci:xhci_endpoint_transfer_callback:entry
/(((uint32_t *)args[1])[2] >> 24) != 1/
{
	t = (uint32_t *)args[1];
	printf("%d   xfer cc %d left %d slot %d dci %d\n", timestamp / 1000000,
	    (t[2] >> 24) & 0xff, t[2] & 0xffffff, (t[3] >> 24) & 0xff,
	    (t[3] >> 16) & 0x1f);
}

fbt:scsa2usb:scsa2usb_attach:return
{
	printf("%d scsa2usb_attach rc %d\n", timestamp / 1000000, (int)arg1);
}
