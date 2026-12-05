# illumos issue draft: xhci loses a device whose port is reset after it was addressed

Status: draft, not filed. Fix = osnet-apple patch 0021
(packages/system/osnet-apple/patches/0021-xhci-address-device-again-after-port-reset.patch).

## Title

xhci loses a device whose port is reset after it was addressed

## Description

When hubd resets the port of a device that already has a child node, it then
calls hubd_setdevaddr(), which for xHCI calls usba_hcdi_device_address().
xhci_hcdi_device_address() returns USB_SUCCESS at once when the slot is
already addressed (xd_addressed), on the assumption that only an unconfigure
happened.  But every caller of hubd_setdevaddr() resets the port first:

- hubd_handle_port_connect() with an existing child: a connect status change
  on a port whose device is still attached (a device that re-enumerates, a
  short glitch), cfgadm -c configure, usb_reset_device() (USB_RESET_LVL_DEFAULT),
  hubd_recover_disabled_port();
- hubd_restore_device_state() (resume).

After the port reset the device is in the Default state at USB address 0, while
the xHCI slot is still Addressed/Configured with the old address.  The device
ignores all following transactions: every transfer, control or interrupt,
completes with Completion Code 4 (USB Transaction Error).  hid attach then
fails ("Failed to receive the Report Descriptor"), an open hid stops at the
first interrupt IN transfer (USB_CR_DEV_NOT_RESP, then USB_CR_PIPE_RESET),
and a storage device fails hubd_check_same_device(), so hubd gives up with
"Connecting device on port N failed".  The device only comes back after it is
unplugged and its child node has been removed.

## How to reproduce

Any USB device on an xHCI root port (here a full-speed HID joystick on an
Intel Cannon Lake PCH xHCI, 8086:a36d):

    cfgadm -c unconfigure usbN/P
    cfgadm -c configure usbN/P      # port reset + hubd_setdevaddr()

DTrace of xhci_endpoint_transfer_callback shows SET_CONFIGURATION and every
later transfer on the slot ending with code 4; no Address Device command is
issued after hubd_reset_port().  The same after a re-plug that hubd treats as
a reconnect.

## Linux

Linux issues a Reset Device command after every port reset of an existing
device (hub_port_finish_reset() -> hcd->driver->reset_device(), i.e.
xhci_discover_or_reset_device(), which accepts a Context State Error when the
slot is already in the Default state), then Address Device again
(hub_port_init() -> xhci_address_device(), EP0 dequeue pointer from the ring,
xhci_copy_ep0_dequeue_into_input_ctx()), and in usb_reset_and_verify_device()
re-adds the endpoints of the current configuration (usb_hcd_alloc_bandwidth()).

## Fix

xhci_hcdi_device_address(): when the slot is already addressed, issue Reset
Device (new xhci_command_reset_device(); Success and Context State Error are
both fine), free the closed endpoints the command disabled, Address Device
(BSR=0) with a one-entry slot context and a fresh default endpoint context,
and add back the endpoints whose pipes are still open (e.g. hid keeps its
interrupt pipe open across a reconnect and only stops polling) with one
Configure Endpoint command.  Refuse (USB_FAILURE) while an endpoint still
has transfers outstanding; the slot stays marked addressed so that hubd's
next retry starts again with Reset Device.

## Testing

Pending (BE openindiana-mbp16-23512-6, osnet-apple 23512.7). MacBook Pro 16,1, OpenIndiana osnet 23512 + fix: SPEEDLINK Competition Pro
(usb79,181c, FS HID, interrupt IN 0x81 MPS 64 bInterval 8) polls without
errors after cfgadm unconfigure/configure; the stock module fails every
transfer after the same steps (trace in the issue).
