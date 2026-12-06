/*
 * This file and its contents are supplied under the terms of the
 * Common Development and Distribution License ("CDDL"), version 1.0.
 * You may only use this file in accordance with the terms of version
 * 1.0 of the CDDL.
 *
 * A full copy of the text of the CDDL should have accompanied this
 * source.  A copy of the CDDL is also available via the Internet at
 * http://www.illumos.org/license/CDDL.
 */

/*
 * Copyright 2026 isoriano1968
 */

/*
 * The T2's virtual USB host controller as a USBA host controller driver
 * (HCDI version 2, as xhci): a USB 2.0 root hub with the T2's ports, and
 * the devices and endpoints behind it.
 *
 * Root hub: emulated, as ehci and xhci do.  Port status comes from
 * PORT_STATUS; the T2 reports port changes with PORT_STATUS_CHANGE, which
 * feeds the root hub's status change pipe.  Reset, suspend and enable
 * changes are kept in software (the T2 runs the reset to its end before
 * it answers).
 *
 * Devices: usba_hcdi_device_init() creates the device on its port
 * (DEVICE_CREATE gives the T2's device id) and its endpoint 0; the T2
 * assigns addresses itself, so usba_hcdi_device_address() has nothing to
 * do.  Every endpoint has a completion queue and an IN and/or OUT
 * submission queue named "VHC1-<id>-<address>".
 *
 * Transfers, one at a time per endpoint (further requests wait in a
 * FIFO):
 *  - IN (bulk, interrupt, control data stage): the buffer goes on the IN
 *    queue and a TRANSFER_REQUEST with the length to the T2; the
 *    completion carries the length received.
 *  - OUT: the T2 asks with a TRANSFER_REQUEST when it is ready; then the
 *    data goes on the OUT queue.
 *  - Control: the T2's TRANSFER_REQUEST on endpoint 0 asks for the setup
 *    packet (8 bytes on the OUT queue); then the data stage as above; the
 *    T2's CONTROL_TRANSFER_STATUS ends the transfer (success or stall).
 *  - Interrupt IN polling: one transfer outstanding, re-posted after each
 *    completion; each completion goes to the client as a copy of the
 *    original request, as xhci does.
 *  - Isochronous: not supported yet (only the camera uses it).
 *
 * Context: queue completions arrive in the DMA interrupt and the T2's
 * messages in the firmware event queues' callbacks; both are queued to
 * the VHCI task queue (applebce_vhci.c), so everything here runs in
 * kernel thread context.  ve_lock (adaptive) protects an endpoint;
 * usba_hcdi_cb() is called without it.
 */

#include <sys/types.h>
#include <sys/errno.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/cmn_err.h>
#include <sys/kmem.h>
#include <sys/sysmacros.h>
#include <sys/strsun.h>
#include <sys/usb/usba.h>
#include <sys/usb/usba/hcdi.h>
#include <sys/usb/hubd/hub.h>
#include <sys/usb/usba/hubdi.h>
#include "applebce.h"
#include "applebce_vhci.h"

#define	VHU_EP_QLEN		16	/* entries of an endpoint's queues */
#define	VHU_CTRL_TIMEOUT	5	/* seconds, when the request has none */
/*
 * The largest bulk transfer: the endpoint's DMA buffer grows to it on
 * demand.  The reference drivers have no limit (a URB's own buffer); the
 * largest client is appletbfb, which sends a whole Touch Bar frame in one
 * transfer as Linux appletbdrm does (60 x 2170 x 3 bytes and the request
 * header and footer, about 382 KB).  Interrupt IN polls stay at the
 * length their client asks for.
 */
#define	VHU_BULK_MAX		(512 * 1024)

/*
 * Bulk IN requests on the T2 at once: as many as ENDPOINT_CREATE declares
 * (BCE_VBULK_ACTIVE_POW2), as the reference keeps that many URBs active
 * (BCE_VHCI_BULK_MAX_ACTIVE_URBS).  With one, the FaceTime camera's
 * stream (bulk, about 40 MB/s at 720p) waits for the host between
 * requests; the T2 then pauses the endpoint over and over and the stream
 * stops.
 */
#define	VHU_BIN_MAX		(1 << BCE_VBULK_ACTIVE_POW2)
#define	VHU_SETUP_LEN		8	/* a control setup packet */
#define	VHU_EP_IDX(a)		(((a) & USB_EP_NUM_MASK) + \
				(((a) & USB_EP_DIR_IN) && \
				((a) & USB_EP_NUM_MASK) ? 16 : 0))
#define	VHU_NEP			32

/*
 * 1: log every control transfer to a device (setup and result) and every
 * new root hub port status in the system log; for bring-up.  0: quiet.
 */
int applebce_debug = 0;

/*
 * Selective suspend, as Linux's USB autosuspend does it for the T2's
 * devices: the port of a device with no pipe open but the default one and
 * no transfer for applebce_autosuspend_ms is suspended on the T2
 * (PORT_SUSPEND), and resumed (PORT_RESUME) before its next transfer or
 * pipe open.  Only the devices of applebce_autosuspend_ids (a suspended
 * Touch Bar goes blank).  On the 16,1 a suspended camera port still
 * keeps the camera's LED on.  A port whose listed device was removed is
 * suspended too, and resumed before hubd resets it.  0: off.
 */
/*
 * Off by default: a suspended port did not turn the camera off on the
 * 16,1, and the first sign of both wedges of the T2's USB host was a
 * port command (PORT_SUSPEND) or a control request.
 */
int applebce_autosuspend = 0;
int applebce_autosuspend_ms = 2000;

/*
 * Only these devices are suspended when idle: a suspended T2 port powers
 * its device down, and the Touch Bar (8302 display/keys, 8102 backlight)
 * goes blank, so everything not listed stays awake.  vid << 16 | pid.
 */
uint32_t applebce_autosuspend_ids[8] = {
	0x05ac8514,		/* FaceTime HD camera */
	0x05ac8262,		/* ambient light sensor */
};

/*
 * The time of the last key press on a keyboard behind the T2 (modifier
 * keys alone do not count), for appletp's "disable while typing": the
 * internal keyboard and the trackpad are interfaces of one device, and
 * whichever driver owns the keyboard (hid + usbkbm, or appletb), its
 * reports pass here.  gethrtime(), 0 = none yet.  Any report with a key
 * down sets it (the old interface, kept for older appletp modules).
 */
volatile hrtime_t applebce_last_keypress;

/*
 * The last key presses (applebce_keypress_get()): each key that goes down
 * in a report, with the modifiers then down and when the oldest other key
 * still down went down, so that appletp can tell typing from held keys
 * and shortcuts as libinput does.  A ring under applebce_kp_lock.
 */
kmutex_t applebce_kp_lock;		/* mutex_init in _init */
static applebce_keypress_t applebce_kp[APPLEBCE_KP_RING];
static uint64_t applebce_kp_seq;	/* presses so far */

typedef struct vhu_ep vhu_ep_t;
typedef struct vhu_dev vhu_dev_t;

/* What a queued event points at: an endpoint's IN/OUT queue or its timer */
typedef enum {
	VH_H_IN,
	VH_H_OUT,
	VH_H_TIMEOUT,
	VH_H_ABORTED,		/* an abort's flush is done */
	VH_H_RESET,		/* reset the endpoint after an error */
	VH_H_SCAN,		/* root hub: look for port changes */
	VH_H_IDLE,		/* suspend idle devices' ports */
	VH_H_WAKE		/* resume a device's port */
} vhu_hkind_t;

typedef struct vhu_h {
	vhu_ep_t	*h_ep;
	vhu_hkind_t	h_kind;
	vhu_dev_t	*h_dev;		/* VH_H_WAKE */
} vhu_h_t;

typedef enum {
	XS_IDLE = 0,
	XS_SETUP_WAIT,		/* control: waiting for the T2 to ask */
	XS_SETUP,		/* control: setup packet posted */
	XS_DATA_IN,		/* IN buffer posted */
	XS_DATA_OUT_WAIT,	/* OUT: waiting for the T2 to ask */
	XS_DATA_OUT,		/* OUT data posted */
	XS_STATUS_WAIT		/* control: waiting for the status */
} vhu_xs_t;

typedef struct vhu_req {
	struct vhu_req	*vr_next;
	usb_opaque_t	vr_req;
} vhu_req_t;

/* A bulk IN request on the T2 (vhu_bin_*()) */
typedef struct vhu_bin {
	usb_bulk_req_t	*bi_req;
	size_t		bi_len;
	bce_dma_t	bi_buf;		/* its own buffer: several in flight */
	boolean_t	bi_posted;	/* on the T2's queue (not taken back) */
} vhu_bin_t;

struct vhu_ep {
	vhu_dev_t		*ve_dev;
	uint8_t			ve_addr;	/* bEndpointAddress */
	uint8_t			ve_type;	/* USB_EP_ATTR_* */
	uint16_t		ve_maxp;
	usba_pipe_handle_data_t	*ve_ph;
	usb_ep_descr_t		ve_ed;		/* as created */
	boolean_t		ve_stale;	/* recreate at open; vu_lock */

	bce_cq_t		*ve_cq;
	bce_sq_t		*ve_sq_in;
	bce_sq_t		*ve_sq_out;
	vhu_h_t			ve_h_in, ve_h_out, ve_h_tmo;
	vhu_h_t			ve_h_abt, ve_h_rst;
	bce_dma_t		ve_setup;
	bce_dma_t		ve_buf;

	kmutex_t		ve_lock;
	vhu_xs_t		ve_xs;
	usb_opaque_t		ve_cur;		/* the request in flight */
	size_t			ve_len;		/* its data length */
	size_t			ve_off;		/* OUT: bytes posted so far */
	size_t			ve_done;	/* OUT: bytes completed */
	boolean_t		ve_in;		/* its data direction */
	boolean_t		ve_status_early; /* status before data done */
	uint16_t		ve_status;	/* the T2's control status */
	uint_t			ve_fw_req;	/* T2 requests not yet used */
	uint64_t		ve_fw_len;	/* bytes the last one asked */
	boolean_t		ve_aborting;
	boolean_t		ve_paused;	/* by the T2 */
	boolean_t		ve_reset;	/* reset before the next one */
	boolean_t		ve_halting;	/* abort or reset under way */
	uint_t			ve_nin;		/* IN completions (debug) */
	boolean_t		ve_kbd;		/* a boot keyboard's IN ep */
	uint8_t			ve_kbd_keys[6];	/* keys down in its last report */
	hrtime_t		ve_kbd_down[6];	/* when each went down */
	boolean_t		ve_fnkbd;	/* the internal keyboard's */
	boolean_t		ve_fn;		/* its Fn key is down */
	uint8_t			ve_kbd_raw[6];	/* its last keys as sent */
	uint8_t			ve_fn_from[6];	/* keys down with an Fn */
	uint8_t			ve_fn_to[6];	/* meaning, and that one */
	usb_cr_t		ve_abort_cr;
	timeout_id_t		ve_tid;
	vhu_req_t		*ve_qhead, *ve_qtail;
	usb_intr_req_t		*ve_poll;	/* IN polling: the original */
	boolean_t		ve_stop_poll;

	/*
	 * Bulk IN: up to VHU_BIN_MAX requests on the T2, oldest first (the
	 * T2 completes them in order); ve_cur is not used.
	 */
	boolean_t		ve_bin;
	vhu_bin_t		ve_bins[VHU_BIN_MAX];
	uint_t			ve_bin_head, ve_bin_n;
	usb_opaque_t		ve_bin_abort;	/* to take back; NULL: all */
	usb_opaque_t		ve_tid_req;	/* the request ve_tid is for */
	boolean_t		ve_stalled;	/* the T2 said so: reset it */
};

typedef enum {
	VD_ACTIVE = 0,
	VD_SUSPENDING,
	VD_SUSPENDED,
	VD_RESUMING
} vhu_pstate_t;

struct vhu_dev {
	struct vhu		*vd_vhu;
	uint_t			vd_port;
	uint8_t			vd_id;		/* the T2's device id */
	usba_device_t		*vd_ud;
	vhu_ep_t		*vd_ep[VHU_NEP];

	/* selective suspend; vu_lock */
	vhu_pstate_t		vd_pstate;
	uint_t			vd_nopen;	/* pipes open but ep 0 */
	uint_t			vd_inflight;	/* requests not yet ended */
	clock_t			vd_last;	/* last activity (lbolt) */
	boolean_t		vd_wake_posted;
	boolean_t		vd_nosusp;	/* the T2 refused it */
	vhu_h_t			vd_h_wake;
};

typedef struct vhu {
	bce_vhci_t		*vu_vh;
	dev_info_t		*vu_dip;
	usba_hcdi_ops_t		*vu_ops;
	ddi_dma_attr_t		vu_dma_attr;
	kmutex_t		vu_lock;	/* devices, root hub state */
	vhu_dev_t		*vu_dev[256];	/* by the T2's id */
	vhu_dev_t		*vu_dev_port[BCE_VMAX_PORTS + 1];

	/* root hub */
	usb_dev_descr_t		vu_rh_dev;
	usba_pipe_handle_data_t	*vu_rh_intr_ph;
	usb_intr_req_t		*vu_rh_intr_req;
	uint16_t		vu_sw_chg[BCE_VMAX_PORTS + 1];
	boolean_t		vu_sw_en[BCE_VMAX_PORTS + 1];
	boolean_t		vu_pwr[BCE_VMAX_PORTS + 1];
	uint64_t		vu_last_st[BCE_VMAX_PORTS + 1];
	uint32_t		vu_rh_pending;	/* changes not yet reported */
	vhu_h_t			vu_h_scan;

	/* selective suspend */
	kcondvar_t		vu_cv;		/* a vd_pstate changed */
	vhu_h_t			vu_h_idle;
	timeout_id_t		vu_idle_tid;
	boolean_t		vu_stopping;
	boolean_t		vu_hub_susp[BCE_VMAX_PORTS + 1]; /* by hubd */
	boolean_t		vu_empty_susp[BCE_VMAX_PORTS + 1]; /* no dev */
	boolean_t		vu_bound;
} vhu_t;

#define	VHU_DIP(vu)	((vu)->vu_dip)

/* The root hub's configuration: one interface, the status change pipe */
static uchar_t vhu_rh_conf[] = {
	0x09, USB_DESCR_TYPE_CFG, 0x19, 0x00, 0x01, 0x01, 0x00, 0x40, 0x00,
	0x09, USB_DESCR_TYPE_IF, 0x00, 0x00, 0x01, USB_CLASS_HUB, 0x00, 0x00,
	    0x00,
	/* wMaxPacketSize 2: a bit per port, ports 1 to 15 */
	0x07, USB_DESCR_TYPE_EP, USB_EP_DIR_IN | 1, USB_EP_ATTR_INTR, 0x02,
	    0x00, 0xff
};

static vhu_t *
vhu_from_ud(usba_device_t *ud)
{
	applebce_t *ab = applebce_from_dip(ud->usb_root_hub_dip);
	bce_vhci_t *vh = ab != NULL ? (bce_vhci_t *)ab->ab_vhci : NULL;

	return (vh != NULL ? vh->vh_usba : NULL);
}

static boolean_t
vhu_is_root(usba_pipe_handle_data_t *ph)
{
	return (ph->p_usba_device->usb_addr == ROOT_HUB_ADDR);
}

static void vhu_dev_wake(vhu_t *, vhu_dev_t *);
static void vhu_port_unsusp(vhu_t *, uint_t);
static boolean_t vhu_dev_gate(vhu_dev_t *);
static void vhu_dev_account(vhu_dev_t *, int);

/*
 * The root hub
 */

/* The T2's port status in USB 2.0 hub terms */
static void
vhu_rh_port_status(vhu_t *vu, uint_t port, uint64_t st, uint16_t *psp,
    uint16_t *csp)
{
	uint16_t ps = 0, cs;

	if (st & BCE_VPS_CONNECT)
		ps |= PORT_STATUS_CCS | PORT_STATUS_HSDA;
	if ((st & BCE_VPS_ENABLE) || vu->vu_sw_en[port])
		ps |= PORT_STATUS_PES;
	/*
	 * Suspend as hubd asked for it: the T2's suspend bits also show for
	 * our own selective suspend (and on active ports at power-on), which
	 * hubd must not see.
	 */
	if (vu->vu_hub_susp[port])
		ps |= PORT_STATUS_PSS;
	if (st & BCE_VPS_OVERCURRENT)
		ps |= PORT_STATUS_POCI;
	if (st & BCE_VPS_RESET)
		ps |= PORT_STATUS_PRS;
	if (vu->vu_pwr[port])
		ps |= PORT_STATUS_PPS;
	if ((st & BCE_VPS_CONNECT) == 0)
		ps &= ~PORT_STATUS_PES;

	cs = vu->vu_sw_chg[port];
	if (st & BCE_VPS_C_CONNECT)
		cs |= PORT_CHANGE_CSC;
	*psp = ps;
	*csp = cs;
}

/* Tell hubd which ports changed (the status change pipe) */
static void
vhu_rh_notify(vhu_t *vu, uint32_t mask)
{
	usb_intr_req_t *req, *new;
	usba_pipe_handle_data_t *ph;
	mblk_t *mp;
	uint16_t m16 = LE_16((uint16_t)mask);

	if (mask == 0)
		return;
	mutex_enter(&vu->vu_lock);
	if ((req = vu->vu_rh_intr_req) == NULL) {
		/* hubd is not polling yet: report it when it starts */
		vu->vu_rh_pending |= mask;
		mutex_exit(&vu->vu_lock);
		return;
	}
	mask |= vu->vu_rh_pending;
	vu->vu_rh_pending = 0;
	m16 = LE_16((uint16_t)mask);
	ph = vu->vu_rh_intr_ph;
	new = usba_hcdi_dup_intr_req(ph->p_dip, req, req->intr_len, 0);
	if (new == NULL) {
		vu->vu_rh_intr_req = NULL;
		mutex_exit(&vu->vu_lock);
		usba_hcdi_cb(ph, (usb_opaque_t)req, USB_CR_NO_RESOURCES);
		return;
	}
	mutex_enter(&ph->p_mutex);
	ph->p_req_count++;
	mutex_exit(&ph->p_mutex);
	mp = new->intr_data;
	bcopy(&m16, mp->b_wptr, MIN(sizeof (m16), (size_t)MBLKSIZE(mp)));
	mp->b_wptr += sizeof (m16);
	mutex_exit(&vu->vu_lock);
	usba_hcdi_cb(ph, (usb_opaque_t)new, USB_CR_OK);
}

/*
 * Task queue: every port with a change the T2 or we keep goes to hubd.
 * Run when hubd starts polling the status change pipe, because hubd
 * learns of devices that were there before it attached only that way.
 */
static void
vhu_rh_scan(vhu_t *vu)
{
	bce_vhci_t *vh = vu->vu_vh;
	uint32_t mask = 0;
	uint64_t st;
	uint16_t ps, cs;
	uint_t port;

	for (port = 1; port <= vh->vh_nports; port++) {
		if ((vh->vh_port_mask & (1U << port)) == 0 ||
		    vh_cmd(vh, BCE_VCMD_PORT_STATUS, port, 0, &st) != 0)
			continue;
		mutex_enter(&vu->vu_lock);
		vhu_rh_port_status(vu, port, st, &ps, &cs);
		mutex_exit(&vu->vu_lock);
		if (cs != 0)
			mask |= 1U << port;
	}
	vhu_rh_notify(vu, mask);
}

void
vhu_port_change(bce_vhci_t *vh, uint_t port, uint64_t st)
{
	vhu_t *vu = vh->vh_usba;

	if (vu == NULL || port == 0 || port > vh->vh_nports)
		return;
	if ((st & BCE_VPS_CONNECT) == 0) {
		mutex_enter(&vu->vu_lock);
		vu->vu_sw_en[port] = B_FALSE;
		mutex_exit(&vu->vu_lock);
	}
	vhu_rh_notify(vu, 1U << port);
}

static int
vhu_rh_port_feature(vhu_t *vu, usb_ctrl_req_t *r)
{
	bce_vhci_t *vh = vu->vu_vh;
	uint_t port = r->ctrl_wIndex & 0xff;
	boolean_t set = (r->ctrl_bRequest == USB_REQ_SET_FEATURE);
	uint64_t st;
	uint16_t cmd = 0;

	if (port == 0 || port > vh->vh_nports ||
	    (vh->vh_port_mask & (1U << port)) == 0)
		return (USB_CR_UNSPECIFIED_ERR);

	switch (r->ctrl_wValue) {
	case CFS_PORT_RESET:
		if (!set)
			return (USB_CR_NOT_SUPPORTED);
		if (vu->vu_dev_port[port] != NULL) {
			dev_err(VHU_DIP(vu), CE_CONT, "?port %u: reset with "
			    "device %u still there\n", port,
			    vu->vu_dev_port[port]->vd_id);
		}
		vhu_port_unsusp(vu, port);
		/* param2: the reference drivers pass the feature number */
		if (vh_cmd(vh, BCE_VCMD_PORT_RESET, port, CFS_PORT_RESET,
		    NULL) != 0)
			return (USB_CR_DEV_NOT_RESP);
		mutex_enter(&vu->vu_lock);
		vu->vu_sw_chg[port] |= PORT_CHANGE_PRSC;
		vu->vu_sw_en[port] = B_TRUE;
		mutex_exit(&vu->vu_lock);
		return (USB_CR_OK);
	case CFS_PORT_POWER:
		cmd = set ? BCE_VCMD_PORT_POWER_ON : BCE_VCMD_PORT_POWER_OFF;
		break;
	case CFS_PORT_SUSPEND: {
		vhu_dev_t *vd;

		mutex_enter(&vu->vu_lock);
		vu->vu_hub_susp[port] = set;
		if (!set)
			vu->vu_sw_chg[port] |= PORT_CHANGE_PSSC;
		vd = vu->vu_dev_port[port];
		mutex_exit(&vu->vu_lock);
		if (!set) {
			/* resumes our own suspend too */
			vhu_port_unsusp(vu, port);
			if (vd != NULL)
				vhu_dev_wake(vu, vd);
		}
		cmd = set ? BCE_VCMD_PORT_SUSPEND : BCE_VCMD_PORT_RESUME;
		break;
	}
	case CFS_PORT_ENABLE:
		if (set)
			return (USB_CR_OK);
		mutex_enter(&vu->vu_lock);
		vu->vu_sw_en[port] = B_FALSE;
		mutex_exit(&vu->vu_lock);
		cmd = BCE_VCMD_PORT_DISABLE;
		break;
	case CFS_C_PORT_CONNECTION:
		if (set)
			return (USB_CR_NOT_SUPPORTED);
		(void) vh_cmd(vh, BCE_VCMD_PORT_STATUS, port,
		    BCE_VPS_C_CONNECT, &st);
		return (USB_CR_OK);
	case CFS_C_PORT_RESET:
	case CFS_C_PORT_ENABLE:
	case CFS_C_PORT_SUSPEND:
	case CFS_C_PORT_OVER_CURRENT:
		if (set)
			return (USB_CR_NOT_SUPPORTED);
		mutex_enter(&vu->vu_lock);
		vu->vu_sw_chg[port] &= ~(r->ctrl_wValue == CFS_C_PORT_RESET ?
		    PORT_CHANGE_PRSC : r->ctrl_wValue == CFS_C_PORT_ENABLE ?
		    PORT_CHANGE_PESC : r->ctrl_wValue == CFS_C_PORT_SUSPEND ?
		    PORT_CHANGE_PSSC : PORT_CHANGE_OCIC);
		mutex_exit(&vu->vu_lock);
		return (USB_CR_OK);
	default:
		dev_err(VHU_DIP(vu), CE_CONT, "?root hub: %s feature %u on "
		    "port %u not supported\n", set ? "set" : "clear",
		    r->ctrl_wValue, port);
		return (USB_CR_NOT_SUPPORTED);
	}
	if (vh_cmd(vh, cmd, port, 0, NULL) != 0)
		return (USB_CR_DEV_NOT_RESP);
	if (cmd == BCE_VCMD_PORT_POWER_ON || cmd == BCE_VCMD_PORT_POWER_OFF) {
		mutex_enter(&vu->vu_lock);
		vu->vu_pwr[port] = (cmd == BCE_VCMD_PORT_POWER_ON);
		mutex_exit(&vu->vu_lock);
	}
	return (USB_CR_OK);
}

static int
vhu_rh_ctrl(vhu_t *vu, usba_pipe_handle_data_t *ph, usb_ctrl_req_t *r)
{
	bce_vhci_t *vh = vu->vu_vh;
	mblk_t *mp = r->ctrl_data;
	int cr = USB_CR_OK;
	uint_t port;
	uint64_t st;
	uint16_t ps, cs;
	uint8_t d[16];
	size_t n = 0;

	bzero(d, sizeof (d));
	switch (r->ctrl_bmRequestType) {
	case HUB_GET_DEVICE_STATUS_TYPE:
		d[0] = USB_DEV_SLF_PWRD_STATUS;
		n = 2;
		break;
	case HUB_HANDLE_PORT_FEATURE_TYPE:
		if (r->ctrl_bRequest == USB_REQ_SET_FEATURE ||
		    r->ctrl_bRequest == USB_REQ_CLEAR_FEATURE)
			cr = vhu_rh_port_feature(vu, r);
		else
			cr = USB_CR_NOT_SUPPORTED;
		break;
	case HUB_GET_PORT_STATUS_TYPE:
		port = r->ctrl_wIndex & 0xff;
		if (port == 0 || port > vh->vh_nports) {
			cr = USB_CR_UNSPECIFIED_ERR;
			break;
		}
		if ((vh->vh_port_mask & (1U << port)) == 0) {
			st = 0;
		} else if (vh_cmd(vh, BCE_VCMD_PORT_STATUS, port, 0, &st) !=
		    0) {
			cr = USB_CR_DEV_NOT_RESP;
			break;
		}
		mutex_enter(&vu->vu_lock);
		vhu_rh_port_status(vu, port, st, &ps, &cs);
		if (applebce_debug && port <= BCE_VMAX_PORTS &&
		    vu->vu_last_st[port] != (st | (uint64_t)cs << 48)) {
			vu->vu_last_st[port] = st | (uint64_t)cs << 48;
			dev_err(VHU_DIP(vu), CE_CONT, "?root hub port %u: T2 "
			    "0x%llx -> status 0x%x change 0x%x\n", port,
			    (u_longlong_t)st, ps, cs);
		}
		mutex_exit(&vu->vu_lock);
		d[0] = ps & 0xff;
		d[1] = ps >> 8;
		d[2] = cs & 0xff;
		d[3] = cs >> 8;
		n = 4;
		break;
	case HUB_CLASS_REQ_TYPE:
		if (r->ctrl_bRequest == USB_REQ_GET_STATUS) {
			n = 4;		/* no hub-wide status */
		} else if (r->ctrl_bRequest == USB_REQ_GET_DESCR) {
			/* USB 2.0 hub descriptor, two bitmap bytes each */
			d[0] = 11;
			d[1] = ROOT_HUB_DESCRIPTOR_TYPE;
			d[2] = (uint8_t)vh->vh_nports;
			d[3] = HUB_CHARS_INDIVIDUAL_PORT_POWER |
			    HUB_CHARS_NO_OVER_CURRENT;
			d[4] = 0;
			d[5] = HUB_DEFAULT_POPG;
			d[6] = 0;
			d[7] = 0xfe;	/* every port: not removable */
			d[8] = 0xff;
			d[9] = 0xff;	/* power control mask */
			d[10] = 0xff;
			n = 11;
		} else {
			cr = USB_CR_NOT_SUPPORTED;
		}
		break;
	case HUB_HANDLE_HUB_FEATURE_TYPE:
		break;		/* nothing to set or clear on the hub */
	default:
		dev_err(VHU_DIP(vu), CE_CONT, "?root hub: request type 0x%x "
		    "request 0x%x not supported\n", r->ctrl_bmRequestType,
		    r->ctrl_bRequest);
		cr = USB_CR_NOT_SUPPORTED;
		break;
	}
	if (cr == USB_CR_OK && n != 0 && mp != NULL) {
		n = MIN(n, r->ctrl_wLength);
		n = MIN(n, (size_t)(mp->b_datap->db_lim - mp->b_wptr));
		bcopy(d, mp->b_wptr, n);
		mp->b_wptr += n;
	}
	usba_hcdi_cb(ph, (usb_opaque_t)r, cr);

	/* after a reset, hubd waits for the reset change */
	if (cr == USB_CR_OK &&
	    r->ctrl_bmRequestType == HUB_HANDLE_PORT_FEATURE_TYPE &&
	    r->ctrl_bRequest == USB_REQ_SET_FEATURE &&
	    r->ctrl_wValue == CFS_PORT_RESET)
		vhu_rh_notify(vu, 1U << (r->ctrl_wIndex & 0xff));
	return (USB_SUCCESS);
}

/*
 * Endpoints: queues and the T2's endpoint objects
 */
static uint32_t
vhu_ep_p1(vhu_ep_t *ep)
{
	return (BCE_VEP_P1(ep->ve_dev->vd_id, ep->ve_addr));
}

static void
vhu_ep_sqcb(bce_sq_t *sq, void *arg)
{
	vhu_h_t *h = arg;

	/* interrupt context: the task queue takes the completions */
	vh_ev_post(h->h_ep->ve_dev->vd_vhu->vu_vh, VQ_XFER, NULL, h);
}

static void vhu_ep_free(vhu_t *, vhu_ep_t *);
static void vhu_idle_scan(vhu_t *);

/*
 * Is endpoint `ea' in a HID boot keyboard interface (class 3, protocol
 * 1) of the device's active configuration?  From the raw descriptors.
 */
static boolean_t
vhu_is_kbd_ep(usba_device_t *ud, uint8_t ea)
{
	const uchar_t *d;
	uint_t len, off = 0, ndx;
	boolean_t kbd = B_FALSE;

	if (ud == NULL || ud->usb_cfg_array == NULL)
		return (B_FALSE);
	ndx = ud->usb_active_cfg_ndx;
	if (ndx >= ud->usb_cfg_array_length || ud->usb_cfg_array_len == NULL ||
	    ndx >= ud->usb_cfg_array_len_length)
		return (B_FALSE);
	d = ud->usb_cfg_array[ndx];
	len = ud->usb_cfg_array_len[ndx];
	while (d != NULL && off + 2 <= len && d[off] >= 2) {
		if (d[off + 1] == USB_DESCR_TYPE_IF && off + 8 <= len)
			kbd = d[off + 5] == 3 && d[off + 7] == 1;
		else if (d[off + 1] == USB_DESCR_TYPE_EP && off + 3 <= len &&
		    d[off + 2] == ea)
			return (kbd);
		off += d[off];
	}
	return (B_FALSE);
}

/* a key usage of the boot report's key array: not "none" or an error */
#define	VHU_KEY(u)	((u) > 3 && ((u) < 0xe0 || (u) > 0xe7))

/*
 * appletb's Fn function (applebce_fn_register()) and the other listeners
 * (applebce_fn_add()), under applebce_kp_lock
 */
static applebce_fn_cb_t applebce_fn_cb;
static applebce_fn_cb_t applebce_fn_more[APPLEBCE_FN_LISTENERS];

void
applebce_fn_register(applebce_fn_cb_t cb)
{
	mutex_enter(&applebce_kp_lock);
	applebce_fn_cb = cb;
	mutex_exit(&applebce_kp_lock);
}

int
applebce_fn_add(applebce_fn_cb_t cb)
{
	uint_t i;
	int rv = ENOSPC;

	mutex_enter(&applebce_kp_lock);
	for (i = 0; i < APPLEBCE_FN_LISTENERS; i++) {
		if (applebce_fn_more[i] == NULL) {
			applebce_fn_more[i] = cb;
			rv = 0;
			break;
		}
	}
	mutex_exit(&applebce_kp_lock);
	return (rv);
}

void
applebce_fn_remove(applebce_fn_cb_t cb)
{
	uint_t i;

	mutex_enter(&applebce_kp_lock);
	for (i = 0; i < APPLEBCE_FN_LISTENERS; i++) {
		if (applebce_fn_more[i] == cb)
			applebce_fn_more[i] = NULL;
	}
	mutex_exit(&applebce_kp_lock);
}

/* a device of the Mac's internal keyboard (Linux appletb-kbd's test) */
static boolean_t
vhu_is_internal_kbd(usba_device_t *ud)
{
	return (ud != NULL && ud->usb_product_str != NULL &&
	    strstr(ud->usb_product_str, "Internal Keyboard") != NULL);
}

uint_t
applebce_keypress_get(uint64_t after, applebce_keypress_t *kp, uint_t max)
{
	uint64_t s, first;
	uint_t n = 0;

	mutex_enter(&applebce_kp_lock);
	first = applebce_kp_seq > APPLEBCE_KP_RING ?
	    applebce_kp_seq - APPLEBCE_KP_RING + 1 : 1;
	if (applebce_kp_seq > max && applebce_kp_seq - max + 1 > first)
		first = applebce_kp_seq - max + 1;
	for (s = MAX(after + 1, first); s <= applebce_kp_seq && n < max; s++)
		kp[n++] = applebce_kp[s % APPLEBCE_KP_RING];
	mutex_exit(&applebce_kp_lock);
	return (n);
}

/*
 * The Fn combinations of the internal keyboard, as Linux hid-apple's
 * macbookpro_dedicated_esc_fn_keys (the T2 MacBook Pros with Esc) without
 * the digit row, which the Touch Bar gives as F1-F12 while Fn is down:
 * Fn+Backspace = Delete, Fn+Return = Insert, Fn+Up/Down = Page Up/Down,
 * Fn+Left/Right = Home/End.  0 in /etc/system passes the keys unchanged.
 */
int applebce_fn_keys = 1;

static uint8_t
vhu_fn_key(uint8_t u)
{
	switch (u) {
	case 0x2a:	return (0x4c);	/* Backspace: Delete */
	case 0x28:	return (0x49);	/* Return: Insert */
	case 0x52:	return (0x4b);	/* Up: Page Up */
	case 0x51:	return (0x4e);	/* Down: Page Down */
	case 0x50:	return (0x4a);	/* Left: Home */
	case 0x4f:	return (0x4d);	/* Right: End */
	default:	return (u);
	}
}

/*
 * Rewrite the six keys of an internal keyboard report in place (ep->ve_lock
 * held, ep->ve_fn already this report's).  A key's Fn meaning is chosen
 * when it goes down, as hid-apple's pressed_fn: it stays while the key is
 * held even if Fn is let go first, so its release matches its press, and
 * a key already down when Fn goes down keeps its own meaning.
 */
static void
vhu_kbd_fn(vhu_ep_t *ep, uint8_t *keys)
{
	uint8_t raw[6], from[6], to[6];
	uint_t i, j, n = 0;

	/* error rollover (too many keys): pass it on, keep the state */
	for (i = 0; i < 6; i++) {
		if (keys[i] == 1)
			return;
	}
	bcopy(keys, raw, sizeof (raw));
	bzero(from, sizeof (from));
	bzero(to, sizeof (to));
	for (i = 0; i < 6; i++) {
		uint8_t k = raw[i], t = k;
		boolean_t held = B_FALSE, mapped = B_FALSE;

		if (!VHU_KEY(k))
			continue;
		for (j = 0; j < 6; j++) {
			if (ep->ve_fn_from[j] == k) {
				t = ep->ve_fn_to[j];
				mapped = B_TRUE;
			}
			if (ep->ve_kbd_raw[j] == k)
				held = B_TRUE;
		}
		if (!mapped && !held && ep->ve_fn && applebce_fn_keys)
			t = vhu_fn_key(k);
		if (t != k) {
			from[n] = k;
			to[n++] = t;
			keys[i] = t;
		}
	}
	bcopy(raw, ep->ve_kbd_raw, sizeof (raw));
	bcopy(from, ep->ve_fn_from, sizeof (from));
	bcopy(to, ep->ve_fn_to, sizeof (to));
}

/*
 * A keyboard report (ep->ve_lock held): the keys that went down since the
 * endpoint's last report are presses; keys that stay down (held, or the
 * keyboard sending the same report again) are not.  The internal
 * keyboard's Fn combinations are rewritten here, before the client
 * (usbkbm, hid) gets the report.
 */
static void
vhu_kbd_report(vhu_ep_t *ep, uint8_t *r, size_t len)
{
	uint8_t keys[6], mods;
	hrtime_t down[6], now = gethrtime(), held;
	applebce_keypress_t *kp;
	uint_t first, i, j;
	boolean_t any = B_FALSE;

	/* boot report: mods, reserved, 6 keys; with a report id one more */
	if (len == 8)
		first = 2;
	else if (len >= 9)
		first = 3;
	else
		return;
	mods = r[first - 2];
	/* the internal keyboard's Fn: the byte after the six keys */
	if (ep->ve_fnkbd && len >= first + 7 &&
	    (r[first + 6] != 0) != ep->ve_fn) {
		uint_t l;

		ep->ve_fn = r[first + 6] != 0;
		mutex_enter(&applebce_kp_lock);
		if (applebce_fn_cb != NULL)
			applebce_fn_cb(ep->ve_fn);
		for (l = 0; l < APPLEBCE_FN_LISTENERS; l++) {
			if (applebce_fn_more[l] != NULL)
				applebce_fn_more[l](ep->ve_fn);
		}
		mutex_exit(&applebce_kp_lock);
	}
	if (ep->ve_fnkbd && len >= first + 6)
		vhu_kbd_fn(ep, &r[first]);
	for (i = 0; i < 6; i++) {
		keys[i] = first + i < len ? r[first + i] : 0;
		down[i] = 0;
		if (keys[i] > 1 && (keys[i] < 0xe0 || keys[i] > 0xe7))
			any = B_TRUE;
		if (!VHU_KEY(keys[i]))
			continue;
		for (j = 0; j < 6; j++) {
			if (ep->ve_kbd_keys[j] == keys[i])
				down[i] = ep->ve_kbd_down[j];
		}
	}
	if (any)
		applebce_last_keypress = now;
	for (i = 0; i < 6; i++) {
		if (!VHU_KEY(keys[i]) || down[i] != 0)
			continue;
		/* a press: the oldest other key down (not pressed now) */
		held = 0;
		for (j = 0; j < 6; j++) {
			if (j != i && down[j] != 0 &&
			    (held == 0 || down[j] < held))
				held = down[j];
		}
		mutex_enter(&applebce_kp_lock);
		kp = &applebce_kp[++applebce_kp_seq % APPLEBCE_KP_RING];
		kp->akp_seq = applebce_kp_seq;
		kp->akp_time = now;
		kp->akp_usage = keys[i];
		kp->akp_mods = mods;
		kp->akp_held = held;
		mutex_exit(&applebce_kp_lock);
	}
	for (i = 0; i < 6; i++) {
		ep->ve_kbd_keys[i] = VHU_KEY(keys[i]) ? keys[i] : 0;
		ep->ve_kbd_down[i] = VHU_KEY(keys[i]) ?
		    (down[i] != 0 ? down[i] : now) : 0;
	}
}

static vhu_ep_t *
vhu_ep_create(vhu_dev_t *vd, const usb_ep_descr_t *ed)
{
	vhu_t *vu = vd->vd_vhu;
	bce_vhci_t *vh = vu->vu_vh;
	applebce_t *ab = vh->vh_ab;
	vhu_ep_t *ep;
	uint8_t type = ed->bmAttributes & USB_EP_ATTR_MASK;
	uint16_t mps = LE_16(ed->wMaxPacketSize);
	boolean_t in, out;
	char name[BCE_QUEUE_NAME_MAX + 1];
	uint64_t p2;
	int ret;

	ep = kmem_zalloc(sizeof (*ep), KM_SLEEP);
	ep->ve_dev = vd;
	ep->ve_addr = (type == USB_EP_ATTR_CONTROL) ? 0 :
	    ed->bEndpointAddress;
	ep->ve_type = type;
	ep->ve_ed = *ed;
	ep->ve_maxp = mps & 0x7ff;
	ep->ve_kbd = type == USB_EP_ATTR_INTR &&
	    (ed->bEndpointAddress & USB_EP_DIR_IN) &&
	    vhu_is_kbd_ep(vd->vd_ud, ed->bEndpointAddress);
	ep->ve_fnkbd = ep->ve_kbd && vhu_is_internal_kbd(vd->vd_ud);
	ep->ve_bin = type == USB_EP_ATTR_BULK &&
	    (ed->bEndpointAddress & USB_EP_DIR_IN);
	mutex_init(&ep->ve_lock, NULL, MUTEX_DRIVER, NULL);
	ep->ve_h_in.h_ep = ep->ve_h_out.h_ep = ep->ve_h_tmo.h_ep = ep;
	ep->ve_h_abt.h_ep = ep->ve_h_rst.h_ep = ep;
	ep->ve_h_in.h_kind = VH_H_IN;
	ep->ve_h_out.h_kind = VH_H_OUT;
	ep->ve_h_tmo.h_kind = VH_H_TIMEOUT;
	ep->ve_h_abt.h_kind = VH_H_ABORTED;
	ep->ve_h_rst.h_kind = VH_H_RESET;

	in = (type == USB_EP_ATTR_CONTROL) ||
	    (ed->bEndpointAddress & USB_EP_DIR_IN);
	out = (type == USB_EP_ATTR_CONTROL) ||
	    !(ed->bEndpointAddress & USB_EP_DIR_IN);

	if ((ep->ve_cq = bce_cq_create(ab, 2 * VHU_EP_QLEN)) == NULL)
		goto fail;
	if (in) {
		(void) snprintf(name, sizeof (name), "VHC1-%u-%02x",
		    vd->vd_id, USB_EP_DIR_IN | (ep->ve_addr & USB_EP_NUM_MASK));
		if ((ep->ve_sq_in = bce_sq_create(ab, ep->ve_cq, name,
		    VHU_EP_QLEN, B_FALSE, vhu_ep_sqcb, &ep->ve_h_in)) == NULL)
			goto fail;
	}
	if (out) {
		(void) snprintf(name, sizeof (name), "VHC1-%u-%02x",
		    vd->vd_id, ep->ve_addr & USB_EP_NUM_MASK);
		if ((ep->ve_sq_out = bce_sq_create(ab, ep->ve_cq, name,
		    VHU_EP_QLEN, B_TRUE, vhu_ep_sqcb, &ep->ve_h_out)) == NULL)
			goto fail;
	}
	if (type == USB_EP_ATTR_CONTROL &&
	    bce_dma_alloc(ab, &ep->ve_setup, VHU_SETUP_LEN) != 0)
		goto fail;

	/*
	 * Visible before ENDPOINT_CREATE: the T2 asks for endpoint 0's
	 * first setup packet right after it.
	 */
	mutex_enter(&vu->vu_lock);
	vd->vd_ep[(ep->ve_addr & USB_EP_NUM_MASK) == 0 ? 0 :
	    VHU_EP_IDX(ep->ve_addr)] = ep;
	mutex_exit(&vu->vu_lock);

	/*
	 * The burst field is the bytes per (micro)frame: wMaxPacketSize
	 * times the transactions per microframe (bits 12:11, plus one).
	 * A new endpoint is active; no SET_STATE needed.
	 */
	p2 = BCE_VEP_P2(type,
	    type == USB_EP_ATTR_BULK ? BCE_VBULK_ACTIVE_POW2 : 0,
	    type == USB_EP_ATTR_INTR && ed->bInterval > 0 ?
	    ed->bInterval - 1 : 0, ep->ve_maxp,
	    (uint32_t)ep->ve_maxp * (((mps >> 11) & 0x3) + 1));
	if ((ret = vh_cmd(vh, BCE_VCMD_EP_CREATE, vhu_ep_p1(ep), p2,
	    NULL)) != 0) {
		dev_err(VHU_DIP(vu), CE_WARN, "!device %u endpoint 0x%x: "
		    "create failed (%d)", vd->vd_id, ep->ve_addr, ret);
		goto fail;
	}
	dev_err(VHU_DIP(vu), CE_CONT, "?device %u (port %u) endpoint 0x%x "
	    "type %u maxp %u\n", vd->vd_id, vd->vd_port, ed->bEndpointAddress,
	    type, ep->ve_maxp);
	return (ep);

fail:
	mutex_enter(&vu->vu_lock);
	if (vd->vd_ep[(ep->ve_addr & USB_EP_NUM_MASK) == 0 ? 0 :
	    VHU_EP_IDX(ep->ve_addr)] == ep)
		vd->vd_ep[(ep->ve_addr & USB_EP_NUM_MASK) == 0 ? 0 :
		    VHU_EP_IDX(ep->ve_addr)] = NULL;
	mutex_exit(&vu->vu_lock);
	vhu_ep_free(vu, ep);
	return (NULL);
}

/*
 * Wait for everything queued: recovery tasks first (they post events),
 * then the event task queue.
 */
static void
vhu_tq_drain(bce_vhci_t *vh)
{
	ddi_taskq_wait(vh->vh_rtq);
	ddi_taskq_wait(vh->vh_tq);
}

/* The queues and memory of an endpoint the T2 no longer uses */
static void
vhu_ep_free(vhu_t *vu, vhu_ep_t *ep)
{
	applebce_t *ab = vu->vu_vh->vh_ab;
	uint_t i;

	if (ep->ve_sq_in != NULL)
		bce_sq_destroy(ab, ep->ve_sq_in);
	if (ep->ve_sq_out != NULL)
		bce_sq_destroy(ab, ep->ve_sq_out);
	if (ep->ve_cq != NULL)
		bce_cq_destroy(ab, ep->ve_cq);
	ep->ve_sq_in = ep->ve_sq_out = NULL;
	ep->ve_cq = NULL;
	/* events still queued for this endpoint run before it goes */
	vhu_tq_drain(vu->vu_vh);
	bce_dma_free(&ep->ve_setup);
	bce_dma_free(&ep->ve_buf);
	for (i = 0; i < VHU_BIN_MAX; i++)
		bce_dma_free(&ep->ve_bins[i].bi_buf);
	mutex_destroy(&ep->ve_lock);
	kmem_free(ep, sizeof (*ep));
}

/*
 * Transfers
 */
static void vhu_reset_post(vhu_ep_t *);
static void vhu_xfer_start(vhu_ep_t *);
static void vhu_bin_start(vhu_ep_t *);
static void vhu_bin_aborted(vhu_ep_t *);
static void vhu_drain(vhu_ep_t *, bce_sq_t *);
static void vhu_ep_halt(vhu_ep_t *);
static void vhu_halt_task(void *);

static mblk_t *
vhu_req_data(vhu_ep_t *ep, usb_opaque_t req)
{
	switch (ep->ve_type) {
	case USB_EP_ATTR_CONTROL:
		return (((usb_ctrl_req_t *)req)->ctrl_data);
	case USB_EP_ATTR_BULK:
		return (((usb_bulk_req_t *)req)->bulk_data);
	case USB_EP_ATTR_INTR:
		return (((usb_intr_req_t *)req)->intr_data);
	default:
		return (NULL);
	}
}

static int
vhu_buf_ensure(vhu_ep_t *ep, size_t len)
{
	applebce_t *ab = ep->ve_dev->vd_vhu->vu_vh->vh_ab;

	if (len == 0 || ep->ve_buf.bd_len >= len)
		return (0);
	bce_dma_free(&ep->ve_buf);
	return (bce_dma_alloc(ab, &ep->ve_buf, MAX(len, 512)));
}

static int
vhu_post(bce_sq_t *sq, uint64_t pa, size_t len)
{
	bce_sqe_t *e;

	if (bce_sq_reserve(sq, 0) != 0)
		return (EAGAIN);
	e = bce_sq_fill(sq);
	e->bs_addr = pa;
	e->bs_len = len;
	bce_sq_ring(sq);
	return (0);
}

/*
 * Ask the T2 for IN data: the request on the host asynchronous queue,
 * then the buffer on the endpoint's IN queue (both reserved first, so
 * neither goes out alone).  Every endpoint's requests go on the
 * asynchronous queue, as in the reference drivers.
 */
static int
vhu_post_in_buf(vhu_ep_t *ep, bce_dma_t *buf, size_t len)
{
	bce_vhci_t *vh = ep->ve_dev->vd_vhu->vu_vh;
	bce_sqe_t *e;
	bce_vmsg_t m;
	int ret;

	if (bce_sq_reserve(ep->ve_sq_in, 0) != 0)
		return (EAGAIN);
	(void) ddi_dma_sync(buf->bd_dmah, 0, 0, DDI_DMA_SYNC_FORDEV);
	bzero(&m, sizeof (m));
	m.bv_cmd = BCE_VCMD_TRANSFER_REQUEST;
	m.bv_param1 = vhu_ep_p1(ep);
	m.bv_param2 = len;
	if ((ret = vh_mq_write(vh, VQ_ASYNC, &m)) != 0) {
		bce_sq_unreserve(ep->ve_sq_in);
		return (ret);
	}
	e = bce_sq_fill(ep->ve_sq_in);
	e->bs_addr = buf->bd_pa;
	e->bs_len = len;
	bce_sq_ring(ep->ve_sq_in);
	return (0);
}

static int
vhu_post_in(vhu_ep_t *ep)
{
	return (vhu_post_in_buf(ep, &ep->ve_buf, ep->ve_len));
}

/* OUT data the T2 asked for: at most what it asked, from ve_off on */
static int
vhu_post_out(vhu_ep_t *ep)
{
	size_t n = ep->ve_len - ep->ve_off;
	int ret;

	if (ep->ve_fw_len != 0)
		n = MIN(n, ep->ve_fw_len);
	(void) ddi_dma_sync(ep->ve_buf.bd_dmah, 0, 0, DDI_DMA_SYNC_FORDEV);
	if ((ret = vhu_post(ep->ve_sq_out, ep->ve_buf.bd_pa + ep->ve_off,
	    n)) == 0)
		ep->ve_off += n;
	return (ret);
}

static void
vhu_tmo(void *arg)
{
	vhu_ep_t *ep = arg;

	vh_ev_post(ep->ve_dev->vd_vhu->vu_vh, VQ_XFER, NULL, &ep->ve_h_tmo);
}

static usb_cr_t
vhu_vst_cr(uint16_t st)
{
	switch (st) {
	case BCE_VST_SUCCESS:
		return (USB_CR_OK);
	case BCE_VST_STALL:
		return (USB_CR_STALL);
	case BCE_VST_OVERRUN:
		return (USB_CR_DATA_OVERRUN);
	case BCE_VST_ABORT:
		return (USB_CR_FLUSHED);
	default:
		return (USB_CR_DEV_NOT_RESP);
	}
}

/*
 * End the request in flight.  Called with ve_lock, which is dropped
 * around the callback.  A control transfer that timed out or got no
 * answer leaves endpoint 0 in doubt on the T2: the task queue
 * resets it before the next request starts (vhu_ep_reset_task()).
 */
static void
vhu_finish(vhu_ep_t *ep, usb_cr_t cr, size_t got)
{
	usba_pipe_handle_data_t *ph = ep->ve_ph;
	usb_opaque_t req = ep->ve_cur;
	timeout_id_t tid = ep->ve_tid;
	mblk_t *mp;

	ASSERT(MUTEX_HELD(&ep->ve_lock));
	if (applebce_debug && req != NULL &&
	    ep->ve_type == USB_EP_ATTR_CONTROL) {
		dev_err(VHU_DIP(ep->ve_dev->vd_vhu), CE_CONT, "?device %u: "
		    "control done, cr %d, %lu bytes\n", ep->ve_dev->vd_id, cr,
		    (ulong_t)got);
	}
	if (req != NULL && req != (usb_opaque_t)ep->ve_poll)
		vhu_dev_account(ep->ve_dev, -1);
	ep->ve_tid = 0;
	ep->ve_cur = NULL;
	ep->ve_xs = XS_IDLE;
	ep->ve_aborting = B_FALSE;
	ep->ve_status_early = B_FALSE;

	/*
	 * A protocol stall of endpoint 0 ends with the next setup packet
	 * (the 16,1's T2 refuses ENDPOINT_RESET for it: status 2, seen on
	 * the internal keyboard's LED SET_REPORT).  A timeout is a cancel,
	 * as the reference's (pause, flush, active: vhu_abort_cur()), with
	 * no ENDPOINT_RESET after it; only a failed completion resets.
	 */
	if (ep->ve_type == USB_EP_ATTR_CONTROL && cr == USB_CR_DEV_NOT_RESP &&
	    !ep->ve_reset) {
		ep->ve_reset = B_TRUE;
		vhu_reset_post(ep);
	}

	if (req != NULL && ep->ve_poll != NULL &&
	    req == (usb_opaque_t)ep->ve_poll) {
		usb_intr_req_t *poll = ep->ve_poll;

		/* periodic IN: hand the client a copy, keep polling */
		if (cr == USB_CR_OK && applebce_debug && ep->ve_nin++ < 3) {
			dev_err(VHU_DIP(ep->ve_dev->vd_vhu), CE_CONT, "?device "
			    "%u endpoint 0x%x: interrupt IN, %lu bytes\n",
			    ep->ve_dev->vd_id, ep->ve_addr, (ulong_t)got);
		}
		if (cr == USB_CR_OK && !ep->ve_stop_poll) {
			usb_intr_req_t *new = usba_hcdi_dup_intr_req(
			    ph->p_dip, poll, poll->intr_len, 0);

			if (new != NULL) {
				mp = new->intr_data;
				got = MIN(got, (size_t)MBLKSIZE(mp));
				(void) ddi_dma_sync(ep->ve_buf.bd_dmah, 0, got,
				    DDI_DMA_SYNC_FORKERNEL);
				bcopy(ep->ve_buf.bd_va, mp->b_wptr, got);
				if (ep->ve_kbd)
					vhu_kbd_report(ep, mp->b_wptr, got);
				mp->b_wptr += got;
				mutex_enter(&ph->p_mutex);
				ph->p_req_count++;
				mutex_exit(&ph->p_mutex);
				mutex_exit(&ep->ve_lock);
				if (tid != 0)
					(void) untimeout(tid);
				usba_hcdi_cb(ph, (usb_opaque_t)new, USB_CR_OK);
				mutex_enter(&ep->ve_lock);
				vhu_xfer_start(ep);
				return;
			}
			cr = USB_CR_NO_RESOURCES;
		}
		/* polling ends: the original goes back */
		ep->ve_poll = NULL;
		ep->ve_stop_poll = B_FALSE;
		if (cr == USB_CR_OK || cr == USB_CR_FLUSHED)
			cr = USB_CR_STOPPED_POLLING;
	} else if (req != NULL && cr == USB_CR_OK && ep->ve_in &&
	    (mp = vhu_req_data(ep, req)) != NULL) {
		got = MIN(got, (size_t)(mp->b_datap->db_lim - mp->b_wptr));
		(void) ddi_dma_sync(ep->ve_buf.bd_dmah, 0, got,
		    DDI_DMA_SYNC_FORKERNEL);
		bcopy(ep->ve_buf.bd_va, mp->b_wptr, got);
		mp->b_wptr += got;
	}
	mutex_exit(&ep->ve_lock);
	if (tid != 0)
		(void) untimeout(tid);
	if (req != NULL && ph != NULL)
		usba_hcdi_cb(ph, req, cr);
	mutex_enter(&ep->ve_lock);
	vhu_xfer_start(ep);
}

/*
 * Start the next request, if the endpoint is idle and may run: not while
 * an abort or a reset works on the T2's side, nor while the T2 paused it.
 */
static void
vhu_xfer_start(vhu_ep_t *ep)
{
	usb_opaque_t req;
	vhu_req_t *q;
	mblk_t *mp;
	uint_t tmo = 0;
	int ret = 0;

	ASSERT(MUTEX_HELD(&ep->ve_lock));
	if (ep->ve_bin) {
		vhu_bin_start(ep);
		return;
	}
	if (ep->ve_cur != NULL || ep->ve_ph == NULL || ep->ve_halting ||
	    ep->ve_reset || ep->ve_paused)
		return;
	if (ep->ve_qhead == NULL && ep->ve_poll == NULL)
		return;
	/* a suspended port is resumed first (task queue), then we go on */
	if (!vhu_dev_gate(ep->ve_dev))
		return;
	if ((q = ep->ve_qhead) != NULL) {
		ep->ve_qhead = q->vr_next;
		if (ep->ve_qhead == NULL)
			ep->ve_qtail = NULL;
		req = q->vr_req;
		kmem_free(q, sizeof (*q));
	} else if (ep->ve_poll != NULL) {
		if (ep->ve_stop_poll) {
			ep->ve_cur = (usb_opaque_t)ep->ve_poll;
			vhu_finish(ep, USB_CR_STOPPED_POLLING, 0);
			return;
		}
		req = (usb_opaque_t)ep->ve_poll;
	} else {
		return;
	}

	ep->ve_cur = req;
	ep->ve_status_early = B_FALSE;
	ep->ve_off = 0;
	ep->ve_done = 0;
	switch (ep->ve_type) {
	case USB_EP_ATTR_CONTROL: {
		usb_ctrl_req_t *r = (usb_ctrl_req_t *)req;
		uint8_t *s = (uint8_t *)ep->ve_setup.bd_va;

		s[0] = r->ctrl_bmRequestType;
		s[1] = r->ctrl_bRequest;
		s[2] = r->ctrl_wValue & 0xff;
		s[3] = r->ctrl_wValue >> 8;
		s[4] = r->ctrl_wIndex & 0xff;
		s[5] = r->ctrl_wIndex >> 8;
		s[6] = r->ctrl_wLength & 0xff;
		s[7] = r->ctrl_wLength >> 8;
		ep->ve_len = r->ctrl_wLength;
		ep->ve_in = (r->ctrl_bmRequestType & USB_DEV_REQ_DEV_TO_HOST) !=
		    0;
		tmo = r->ctrl_timeout != 0 ? r->ctrl_timeout :
		    VHU_CTRL_TIMEOUT;
		if (applebce_debug) {
			dev_err(VHU_DIP(ep->ve_dev->vd_vhu), CE_CONT, "?device "
			    "%u: control %02x %02x %04x %04x %u%s\n",
			    ep->ve_dev->vd_id, s[0], s[1], r->ctrl_wValue,
			    r->ctrl_wIndex, r->ctrl_wLength,
			    ep->ve_fw_req > 0 ? "" : " (waits for the T2)");
		}
		break;
	}
	case USB_EP_ATTR_BULK: {
		usb_bulk_req_t *r = (usb_bulk_req_t *)req;

		ep->ve_len = r->bulk_len;
		ep->ve_in = (ep->ve_addr & USB_EP_DIR_IN) != 0;
		tmo = r->bulk_timeout;
		break;
	}
	case USB_EP_ATTR_INTR: {
		usb_intr_req_t *r = (usb_intr_req_t *)req;

		if (ep->ve_addr & USB_EP_DIR_IN) {
			/*
			 * The length the client asks for (hid: one packet;
			 * appletp: a whole multitouch frame, several
			 * packets): the T2 ends the transfer at a short
			 * packet, as the reference drivers rely on.
			 */
			ep->ve_len = r->intr_len != 0 ?
			    MIN(r->intr_len, VHU_BULK_MAX) : ep->ve_maxp;
		} else {
			ep->ve_len = r->intr_data != NULL ?
			    MBLKL(r->intr_data) : 0;
		}
		ep->ve_in = (ep->ve_addr & USB_EP_DIR_IN) != 0;
		if (req != (usb_opaque_t)ep->ve_poll)
			tmo = r->intr_timeout;
		break;
	}
	default:
		vhu_finish(ep, USB_CR_NOT_SUPPORTED, 0);
		return;
	}

	if (vhu_buf_ensure(ep, ep->ve_len) != 0) {
		vhu_finish(ep, USB_CR_NO_RESOURCES, 0);
		return;
	}
	if (!ep->ve_in && ep->ve_len != 0 &&
	    (mp = vhu_req_data(ep, req)) != NULL) {
		size_t n = MIN(MBLKL(mp), ep->ve_len);

		bcopy(mp->b_rptr, ep->ve_buf.bd_va, n);
		ep->ve_len = n;
	}

	if (ep->ve_type == USB_EP_ATTR_CONTROL) {
		/* the T2 asks for the setup packet */
		if (ep->ve_fw_req > 0) {
			ep->ve_fw_req--;
			(void) ddi_dma_sync(ep->ve_setup.bd_dmah, 0, 0,
			    DDI_DMA_SYNC_FORDEV);
			ret = vhu_post(ep->ve_sq_out, ep->ve_setup.bd_pa,
			    VHU_SETUP_LEN);
			ep->ve_xs = XS_SETUP;
		} else {
			ep->ve_xs = XS_SETUP_WAIT;
		}
	} else if (ep->ve_in) {
		ret = vhu_post_in(ep);
		ep->ve_xs = XS_DATA_IN;
	} else if (ep->ve_len == 0) {
		vhu_finish(ep, USB_CR_OK, 0);
		return;
	} else if (ep->ve_fw_req > 0) {
		ep->ve_fw_req--;
		ret = vhu_post_out(ep);
		ep->ve_xs = XS_DATA_OUT;
	} else {
		ep->ve_xs = XS_DATA_OUT_WAIT;
	}
	if (ret != 0) {
		vhu_finish(ep, USB_CR_NO_RESOURCES, 0);
		return;
	}
	if (tmo != 0)
		ep->ve_tid = timeout(vhu_tmo, ep, drv_usectohz(tmo * 1000000));
}

/*
 * Bulk IN with several requests on the T2 (ve_bin), as the reference's
 * transfer queues: up to VHU_BIN_MAX requests posted at once, each with
 * its own buffer; the T2 completes them in order, so a completion belongs
 * to the oldest posted one.  When the T2 pauses the endpoint, the flush
 * takes the posted ones back (aborted completions: no longer posted);
 * when it makes it active again, they are posted again, oldest first,
 * after the completions so far are taken in (bce_vhci_urb_resume()).
 * Called with ve_lock.
 */

/* Post every request taken back (pause, abort), oldest first */
static void
vhu_bin_repost(vhu_ep_t *ep)
{
	vhu_bin_t *b;
	uint_t i;

	ASSERT(MUTEX_HELD(&ep->ve_lock));
	for (i = 0; i < ep->ve_bin_n; i++) {
		b = &ep->ve_bins[(ep->ve_bin_head + i) % VHU_BIN_MAX];
		if (b->bi_posted)
			continue;
		if (b->bi_buf.bd_len < b->bi_len) {
			bce_dma_free(&b->bi_buf);
			if (bce_dma_alloc(ep->ve_dev->vd_vhu->vu_vh->vh_ab,
			    &b->bi_buf, MAX(b->bi_len, 512)) != 0)
				return;
		}
		if (vhu_post_in_buf(ep, &b->bi_buf, b->bi_len) != 0) {
			/* the queue is full: the next start tries again */
			dev_err(VHU_DIP(ep->ve_dev->vd_vhu), CE_CONT, "?device "
			    "%u endpoint 0x%x: request not posted again\n",
			    ep->ve_dev->vd_id, ep->ve_addr);
			return;
		}
		b->bi_posted = B_TRUE;
	}
}

/* The timeout of the oldest request, if it has one and none is set */
static void
vhu_bin_timer(vhu_ep_t *ep)
{
	usb_bulk_req_t *r;

	ASSERT(MUTEX_HELD(&ep->ve_lock));
	if (ep->ve_tid != 0 || ep->ve_bin_n == 0)
		return;
	r = ep->ve_bins[ep->ve_bin_head].bi_req;
	if (r->bulk_timeout == 0)
		return;
	ep->ve_tid_req = (usb_opaque_t)r;
	ep->ve_tid = timeout(vhu_tmo, ep,
	    drv_usectohz((clock_t)r->bulk_timeout * 1000000));
}

/*
 * End the oldest request with cr (got bytes in its buffer); ve_lock is
 * dropped around the callback.  start: post more afterwards.
 */
static void
vhu_bin_finish(vhu_ep_t *ep, usb_cr_t cr, size_t got, boolean_t start)
{
	usba_pipe_handle_data_t *ph = ep->ve_ph;
	vhu_bin_t *b = &ep->ve_bins[ep->ve_bin_head];
	usb_bulk_req_t *r = b->bi_req;
	timeout_id_t tid = 0;
	mblk_t *mp;

	ASSERT(MUTEX_HELD(&ep->ve_lock));
	ASSERT(ep->ve_bin_n > 0);
	if (cr == USB_CR_OK && (mp = r->bulk_data) != NULL) {
		got = MIN(got, MIN(b->bi_len,
		    (size_t)(mp->b_datap->db_lim - mp->b_wptr)));
		(void) ddi_dma_sync(b->bi_buf.bd_dmah, 0, got,
		    DDI_DMA_SYNC_FORKERNEL);
		bcopy(b->bi_buf.bd_va, mp->b_wptr, got);
		mp->b_wptr += got;
	}
	b->bi_req = NULL;
	b->bi_posted = B_FALSE;
	ep->ve_bin_head = (ep->ve_bin_head + 1) % VHU_BIN_MAX;
	ep->ve_bin_n--;
	if (ep->ve_tid_req == (usb_opaque_t)r) {
		tid = ep->ve_tid;
		ep->ve_tid = 0;
		ep->ve_tid_req = NULL;
	}
	vhu_dev_account(ep->ve_dev, -1);
	mutex_exit(&ep->ve_lock);
	if (tid != 0)
		(void) untimeout(tid);
	if (ph != NULL)
		usba_hcdi_cb(ph, (usb_opaque_t)r, cr);
	mutex_enter(&ep->ve_lock);
	if (start)
		vhu_bin_start(ep);
}

/*
 * Post queued requests while fewer than VHU_BIN_MAX are on the T2: not
 * while it paused the endpoint, nor while an abort or reset works on it.
 */
static void
vhu_bin_start(vhu_ep_t *ep)
{
	applebce_t *ab = ep->ve_dev->vd_vhu->vu_vh->vh_ab;
	vhu_req_t *q;
	vhu_bin_t *b;
	usb_bulk_req_t *r;
	int ret;

	ASSERT(MUTEX_HELD(&ep->ve_lock));
	if (ep->ve_ph == NULL || ep->ve_halting || ep->ve_reset ||
	    ep->ve_paused || ep->ve_aborting)
		return;
	vhu_bin_repost(ep);
	while (ep->ve_bin_n < VHU_BIN_MAX && (q = ep->ve_qhead) != NULL) {
		/* a suspended port is resumed first (task queue) */
		if (!vhu_dev_gate(ep->ve_dev))
			break;
		ep->ve_qhead = q->vr_next;
		if (ep->ve_qhead == NULL)
			ep->ve_qtail = NULL;
		r = (usb_bulk_req_t *)q->vr_req;
		kmem_free(q, sizeof (*q));
		if (r->bulk_len == 0) {
			/* nothing to ask the T2 for */
			vhu_dev_account(ep->ve_dev, -1);
			mutex_exit(&ep->ve_lock);
			usba_hcdi_cb(ep->ve_ph, (usb_opaque_t)r, USB_CR_OK);
			mutex_enter(&ep->ve_lock);
			if (ep->ve_ph == NULL || ep->ve_halting ||
			    ep->ve_reset || ep->ve_paused || ep->ve_aborting)
				return;
			continue;
		}

		b = &ep->ve_bins[(ep->ve_bin_head + ep->ve_bin_n) %
		    VHU_BIN_MAX];
		b->bi_req = r;
		b->bi_len = r->bulk_len;
		b->bi_posted = B_FALSE;
		ep->ve_bin_n++;
		ret = 0;
		if (b->bi_buf.bd_len < MAX(b->bi_len, 512)) {
			bce_dma_free(&b->bi_buf);
			ret = bce_dma_alloc(ab, &b->bi_buf,
			    MAX(b->bi_len, 512));
		}
		if (ret == 0)
			ret = vhu_post_in_buf(ep, &b->bi_buf, b->bi_len);
		if (ret == 0) {
			b->bi_posted = B_TRUE;
			continue;
		}
		/*
		 * Not posted (no memory, a full queue): if it is the only
		 * one, it ends now; else it waits for its turn (repost)
		 * behind the ones on the T2.
		 */
		if (ep->ve_bin_n == 1) {
			vhu_bin_finish(ep, USB_CR_NO_RESOURCES, 0, B_FALSE);
			if (ep->ve_ph == NULL || ep->ve_halting ||
			    ep->ve_reset || ep->ve_paused || ep->ve_aborting)
				return;
			continue;
		}
		break;
	}
	vhu_bin_timer(ep);
}

/* One completion of the IN queue: it is the oldest posted request's */
static void
vhu_bin_compl(vhu_ep_t *ep, const bce_done_t *dn)
{
	vhu_bin_t *b = NULL;
	uint_t i;

	ASSERT(MUTEX_HELD(&ep->ve_lock));
	for (i = 0; i < ep->ve_bin_n; i++) {
		b = &ep->ve_bins[(ep->ve_bin_head + i) % VHU_BIN_MAX];
		if (b->bi_posted)
			break;
	}
	if (i == ep->ve_bin_n) {
		dev_err(VHU_DIP(ep->ve_dev->vd_vhu), CE_CONT, "?device %u "
		    "endpoint 0x%x: completion status %u with nothing "
		    "posted\n", ep->ve_dev->vd_id, ep->ve_addr,
		    dn->bdn_status);
		return;
	}
	if (dn->bdn_status == BCE_CQE_ABORTED) {
		/* a flush took it back: posted again on resume */
		b->bi_posted = B_FALSE;
		return;
	}
	if (i != 0) {
		/* an older one was taken back and this one completed */
		dev_err(VHU_DIP(ep->ve_dev->vd_vhu), CE_CONT, "?device %u "
		    "endpoint 0x%x: completion out of order\n",
		    ep->ve_dev->vd_id, ep->ve_addr);
		b->bi_posted = B_FALSE;
		return;
	}
	if (dn->bdn_status != BCE_CQE_SUCCESS) {
		dev_err(VHU_DIP(ep->ve_dev->vd_vhu), CE_CONT, "?device %u "
		    "endpoint 0x%x: completion status %u\n",
		    ep->ve_dev->vd_id, ep->ve_addr, dn->bdn_status);
		vhu_bin_finish(ep, dn->bdn_status == BCE_CQE_OVERRUN ?
		    USB_CR_DATA_OVERRUN : USB_CR_DEV_NOT_RESP, 0, B_TRUE);
		return;
	}
	vhu_bin_finish(ep, USB_CR_OK, (size_t)dn->bdn_size, B_TRUE);
}

/*
 * Take back request `req' (NULL: every one) with cr, as the reference's
 * cancel: pause the endpoint, flush, active again (vhu_ep_halt()), then
 * vhu_bin_aborted() ends it and posts the others again.  wait: here and
 * now (never from the task queue); else the halt runs on vh_rtq.
 */
static void
vhu_bin_abort(vhu_ep_t *ep, usb_opaque_t req, usb_cr_t cr, boolean_t wait)
{
	bce_vhci_t *vh = ep->ve_dev->vd_vhu->vu_vh;

	ASSERT(MUTEX_HELD(&ep->ve_lock));
	if (ep->ve_aborting || ep->ve_bin_n == 0)
		return;
	ep->ve_aborting = B_TRUE;
	ep->ve_abort_cr = cr;
	ep->ve_bin_abort = req;
	ep->ve_halting = B_TRUE;
	if (!wait && ddi_taskq_dispatch(vh->vh_rtq, vhu_halt_task, ep,
	    DDI_NOSLEEP) == DDI_SUCCESS)
		return;
	mutex_exit(&ep->ve_lock);
	vhu_ep_halt(ep);
	if (wait)
		vhu_tq_drain(vh);
	mutex_enter(&ep->ve_lock);
	ep->ve_halting = B_FALSE;
	if (wait)
		vhu_bin_aborted(ep);
	else
		vh_ev_post(vh, VQ_XFER, NULL, &ep->ve_h_abt);
}

/* The halt of vhu_bin_abort() is done: end what it took back */
static void
vhu_bin_aborted(vhu_ep_t *ep)
{
	usb_opaque_t req = ep->ve_bin_abort;
	usb_cr_t cr = ep->ve_abort_cr;
	uint_t n;

	ASSERT(MUTEX_HELD(&ep->ve_lock));
	vhu_drain(ep, ep->ve_sq_in);
	if (!ep->ve_aborting) {
		vhu_bin_start(ep);
		return;
	}
	/* nothing new goes out while they end */
	ep->ve_halting = B_TRUE;
	if (req == NULL) {
		for (n = ep->ve_bin_n; n > 0 && ep->ve_bin_n > 0; n--)
			vhu_bin_finish(ep, cr, 0, B_FALSE);
	} else if (ep->ve_bin_n > 0 &&
	    ep->ve_bins[ep->ve_bin_head].bi_req == (usb_bulk_req_t *)req &&
	    !ep->ve_bins[ep->ve_bin_head].bi_posted) {
		vhu_bin_finish(ep, cr, 0, B_FALSE);
	}
	ep->ve_halting = B_FALSE;
	ep->ve_aborting = B_FALSE;
	ep->ve_bin_abort = NULL;
	vhu_bin_start(ep);
}

static int
vhu_xfer_queue(vhu_ep_t *ep, usb_opaque_t req, usb_flags_t fl)
{
	vhu_req_t *q = kmem_zalloc(sizeof (*q), (fl & USB_FLAGS_SLEEP) ?
	    KM_SLEEP : KM_NOSLEEP);

	if (q == NULL)
		return (USB_NO_RESOURCES);
	q->vr_req = req;
	mutex_enter(&ep->ve_lock);
	vhu_dev_account(ep->ve_dev, 1);
	if (ep->ve_qtail != NULL)
		ep->ve_qtail->vr_next = q;
	else
		ep->ve_qhead = q;
	ep->ve_qtail = q;
	vhu_xfer_start(ep);
	mutex_exit(&ep->ve_lock);
	return (USB_SUCCESS);
}

/*
 * Take back what is posted on the endpoint's queues, as the reference
 * drivers do: pause the endpoint on the T2, flush its queues (the posted
 * entries complete as aborted), and make it active again unless the T2
 * itself paused it.  T2 requests not yet used are dropped (the T2 asks
 * again).  No ve_lock held; ve_halting keeps new requests off meanwhile.
 */
static void
vhu_ep_halt(vhu_ep_t *ep)
{
	vhu_t *vu = ep->ve_dev->vd_vhu;
	bce_vhci_t *vh = vu->vu_vh;
	boolean_t paused;

	(void) vh_cmd(vh, BCE_VCMD_EP_SET_STATE, vhu_ep_p1(ep),
	    BCE_VEP_PAUSED, NULL);
	if (ep->ve_sq_in != NULL)
		(void) bce_sq_flush(vh->vh_ab, ep->ve_sq_in);
	if (ep->ve_sq_out != NULL)
		(void) bce_sq_flush(vh->vh_ab, ep->ve_sq_out);
	mutex_enter(&ep->ve_lock);
	paused = ep->ve_paused;
	ep->ve_fw_req = 0;
	mutex_exit(&ep->ve_lock);
	if (!paused) {
		(void) vh_cmd(vh, BCE_VCMD_EP_SET_STATE, vhu_ep_p1(ep),
		    BCE_VEP_ACTIVE, NULL);
	}
}

/* vh_rtq: an abort's halt; its end goes back to the event task queue */
static void
vhu_halt_task(void *arg)
{
	vhu_ep_t *ep = arg;
	bce_vhci_t *vh = ep->ve_dev->vd_vhu->vu_vh;

	vhu_ep_halt(ep);
	mutex_enter(&ep->ve_lock);
	ep->ve_halting = B_FALSE;
	vh_ev_post(vh, VQ_XFER, NULL, &ep->ve_h_abt);
	mutex_exit(&ep->ve_lock);
}

static void vhu_ep_reset_task(vhu_ep_t *);

static void
vhu_reset_task(void *arg)
{
	vhu_ep_reset_task(arg);
}

/* the endpoint reset runs on vh_rtq (event queue if that fails) */
static void
vhu_reset_post(vhu_ep_t *ep)
{
	bce_vhci_t *vh = ep->ve_dev->vd_vhu->vu_vh;

	if (ddi_taskq_dispatch(vh->vh_rtq, vhu_reset_task, ep,
	    DDI_NOSLEEP) != DDI_SUCCESS)
		vh_ev_post(vh, VQ_XFER, NULL, &ep->ve_h_rst);
}

/*
 * Stop the request in flight with cr.  Nothing posted to the T2: it ends
 * here.  Otherwise the endpoint is halted and the aborted completion ends
 * it (vhu_xfer_done()); wait: also wait for that (never from the task
 * queue), else a check event ends it if no completion came.
 */
static void
vhu_abort_cur(vhu_ep_t *ep, usb_cr_t cr, boolean_t wait)
{
	bce_vhci_t *vh = ep->ve_dev->vd_vhu->vu_vh;

	ASSERT(MUTEX_HELD(&ep->ve_lock));
	if (ep->ve_cur == NULL || ep->ve_aborting)
		return;
	if (ep->ve_xs == XS_SETUP_WAIT || ep->ve_xs == XS_DATA_OUT_WAIT ||
	    ep->ve_xs == XS_STATUS_WAIT) {
		vhu_finish(ep, cr, 0);
		return;
	}
	ep->ve_aborting = B_TRUE;
	ep->ve_abort_cr = cr;
	ep->ve_halting = B_TRUE;
	/* from the event task queue: the halt's commands go to vh_rtq */
	if (!wait && ddi_taskq_dispatch(vh->vh_rtq, vhu_halt_task, ep,
	    DDI_NOSLEEP) == DDI_SUCCESS)
		return;
	mutex_exit(&ep->ve_lock);
	vhu_ep_halt(ep);
	if (wait)
		vhu_tq_drain(vh);
	mutex_enter(&ep->ve_lock);
	ep->ve_halting = B_FALSE;
	if (wait && ep->ve_cur != NULL && ep->ve_aborting)
		vhu_finish(ep, cr, 0);
	else if (!wait)
		vh_ev_post(vh, VQ_XFER, NULL, &ep->ve_h_abt);
	else
		vhu_xfer_start(ep);
}

/* Every request of the endpoint ends with cr (pipe close, reset) */
static void
vhu_abort_all(vhu_ep_t *ep, usb_cr_t cr)
{
	usba_pipe_handle_data_t *ph = ep->ve_ph;
	vhu_req_t *q;

	mutex_enter(&ep->ve_lock);
	if (ep->ve_poll != NULL)
		ep->ve_stop_poll = B_TRUE;
	/* the queued requests first, so the abort starts none of them */
	while ((q = ep->ve_qhead) != NULL) {
		ep->ve_qhead = q->vr_next;
		vhu_dev_account(ep->ve_dev, -1);
		mutex_exit(&ep->ve_lock);
		usba_hcdi_cb(ph, q->vr_req, cr);
		kmem_free(q, sizeof (*q));
		mutex_enter(&ep->ve_lock);
	}
	ep->ve_qtail = NULL;
	if (ep->ve_bin) {
		/* an abort under way (timeout) ends first, then all of them */
		while (ep->ve_bin_n > 0) {
			if (ep->ve_aborting) {
				mutex_exit(&ep->ve_lock);
				vhu_tq_drain(ep->ve_dev->vd_vhu->vu_vh);
				mutex_enter(&ep->ve_lock);
				continue;
			}
			vhu_bin_abort(ep, NULL, cr, B_TRUE);
		}
	} else {
		vhu_abort_cur(ep, cr, B_TRUE);
	}
	if (ep->ve_poll != NULL && ep->ve_cur == NULL) {
		usb_intr_req_t *poll = ep->ve_poll;

		ep->ve_poll = NULL;
		ep->ve_stop_poll = B_FALSE;
		mutex_exit(&ep->ve_lock);
		usba_hcdi_cb(ph, (usb_opaque_t)poll, USB_CR_STOPPED_POLLING);
		mutex_enter(&ep->ve_lock);
	}
	mutex_exit(&ep->ve_lock);
}

/* Task queue: endpoint 0 after a failed control transfer */
static void
vhu_ep_reset_task(vhu_ep_t *ep)
{
	bce_vhci_t *vh = ep->ve_dev->vd_vhu->vu_vh;
	boolean_t paused;

	mutex_enter(&ep->ve_lock);
	if (!ep->ve_reset || ep->ve_cur != NULL || ep->ve_bin_n != 0) {
		mutex_exit(&ep->ve_lock);
		return;
	}
	ep->ve_halting = B_TRUE;
	paused = ep->ve_paused;
	mutex_exit(&ep->ve_lock);

	if (ep->ve_sq_in != NULL)
		(void) bce_sq_flush(vh->vh_ab, ep->ve_sq_in);
	if (ep->ve_sq_out != NULL)
		(void) bce_sq_flush(vh->vh_ab, ep->ve_sq_out);
	(void) vh_cmd(vh, BCE_VCMD_EP_RESET, vhu_ep_p1(ep), 0, NULL);
	if (!paused) {
		(void) vh_cmd(vh, BCE_VCMD_EP_SET_STATE, vhu_ep_p1(ep),
		    BCE_VEP_ACTIVE, NULL);
	}

	mutex_enter(&ep->ve_lock);
	ep->ve_fw_req = 0;
	ep->ve_reset = B_FALSE;
	ep->ve_stalled = B_FALSE;
	ep->ve_halting = B_FALSE;
	vhu_xfer_start(ep);
	mutex_exit(&ep->ve_lock);
}

/* After the data stage: the transfer ends, or waits for the T2's status */
static void
vhu_data_done(vhu_ep_t *ep, size_t got)
{
	ASSERT(MUTEX_HELD(&ep->ve_lock));
	if (ep->ve_type != USB_EP_ATTR_CONTROL) {
		vhu_finish(ep, USB_CR_OK, got);
	} else if (ep->ve_status_early) {
		vhu_finish(ep, vhu_vst_cr(ep->ve_status), got);
	} else {
		ep->ve_len = got;
		ep->ve_xs = XS_STATUS_WAIT;
	}
}

/* One completion of the endpoint's IN or OUT queue */
static void
vhu_xfer_compl(vhu_ep_t *ep, const bce_done_t *dn)
{
	ASSERT(MUTEX_HELD(&ep->ve_lock));
	if (ep->ve_bin) {
		vhu_bin_compl(ep, dn);
		return;
	}
	if (dn->bdn_status == BCE_CQE_ABORTED) {
		/* a flush: ends only a request being aborted */
		if (ep->ve_cur != NULL && ep->ve_aborting)
			vhu_finish(ep, ep->ve_abort_cr, 0);
		return;
	}
	if (ep->ve_cur == NULL || ep->ve_aborting)
		return;
	if (dn->bdn_status != BCE_CQE_SUCCESS) {
		dev_err(VHU_DIP(ep->ve_dev->vd_vhu), CE_CONT, "?device %u "
		    "endpoint 0x%x: completion status %u\n",
		    ep->ve_dev->vd_id, ep->ve_addr, dn->bdn_status);
		vhu_finish(ep, dn->bdn_status == BCE_CQE_OVERRUN ?
		    USB_CR_DATA_OVERRUN : USB_CR_DEV_NOT_RESP, 0);
		return;
	}
	switch (ep->ve_xs) {
	case XS_SETUP:
		if (ep->ve_len == 0) {
			if (ep->ve_status_early)
				vhu_finish(ep, vhu_vst_cr(ep->ve_status), 0);
			else
				ep->ve_xs = XS_STATUS_WAIT;
		} else if (ep->ve_in) {
			ep->ve_xs = XS_DATA_IN;
			if (vhu_post_in(ep) != 0)
				vhu_finish(ep, USB_CR_NO_RESOURCES, 0);
		} else if (ep->ve_fw_req > 0) {
			ep->ve_fw_req--;
			ep->ve_xs = XS_DATA_OUT;
			if (vhu_post_out(ep) != 0)
				vhu_finish(ep, USB_CR_NO_RESOURCES, 0);
		} else {
			ep->ve_xs = XS_DATA_OUT_WAIT;
		}
		break;
	case XS_DATA_IN:
		vhu_data_done(ep, (size_t)dn->bdn_size);
		break;
	case XS_DATA_OUT:
		ep->ve_done += (size_t)dn->bdn_size;
		if (ep->ve_off < ep->ve_len && ep->ve_done < ep->ve_len) {
			/* more to send: the T2 asks for each part */
			if (ep->ve_fw_req > 0) {
				ep->ve_fw_req--;
				if (vhu_post_out(ep) != 0)
					vhu_finish(ep, USB_CR_NO_RESOURCES, 0);
			} else {
				ep->ve_xs = XS_DATA_OUT_WAIT;
			}
			break;
		}
		vhu_data_done(ep, ep->ve_done);
		break;
	default:
		dev_err(VHU_DIP(ep->ve_dev->vd_vhu), CE_CONT, "?device %u "
		    "endpoint 0x%x: completion in state %d\n",
		    ep->ve_dev->vd_id, ep->ve_addr, ep->ve_xs);
		break;
	}
}

static void
vhu_drain(vhu_ep_t *ep, bce_sq_t *sq)
{
	bce_done_t dn;

	ASSERT(MUTEX_HELD(&ep->ve_lock));
	if (sq == NULL)
		return;
	while (bce_sq_next_done(sq, &dn)) {
		bce_sq_release(sq);
		vhu_xfer_compl(ep, &dn);
	}
}

/* Completions on an endpoint's queue, its timer, its checks (task queue) */
void
vhu_xfer_done(bce_vhci_t *vh, void *arg)
{
	vhu_h_t *h = arg;
	vhu_ep_t *ep = h->h_ep;

	switch (h->h_kind) {
	case VH_H_SCAN:
		if (vh->vh_usba != NULL)
			vhu_rh_scan(vh->vh_usba);
		return;
	case VH_H_IDLE:
		if (vh->vh_usba != NULL)
			vhu_idle_scan(vh->vh_usba);
		return;
	case VH_H_WAKE:
		if (vh->vh_usba != NULL)
			vhu_dev_wake(vh->vh_usba, h->h_dev);
		return;
	case VH_H_RESET:
		vhu_ep_reset_task(ep);
		return;
	case VH_H_TIMEOUT:
		mutex_enter(&ep->ve_lock);
		if (ep->ve_bin && ep->ve_tid != 0 && ep->ve_bin_n > 0 &&
		    (usb_opaque_t)ep->ve_bins[ep->ve_bin_head].bi_req ==
		    ep->ve_tid_req) {
			ep->ve_tid = 0;
			dev_err(VHU_DIP(ep->ve_dev->vd_vhu), CE_CONT, "?device "
			    "%u endpoint 0x%x: bulk IN timeout\n",
			    ep->ve_dev->vd_id, ep->ve_addr);
			vhu_bin_abort(ep, ep->ve_tid_req, USB_CR_TIMEOUT,
			    B_FALSE);
		} else if (!ep->ve_bin && ep->ve_cur != NULL &&
		    ep->ve_tid != 0) {
			ep->ve_tid = 0;
			dev_err(VHU_DIP(ep->ve_dev->vd_vhu), CE_CONT, "?device "
			    "%u endpoint 0x%x: timeout in state %d\n",
			    ep->ve_dev->vd_id, ep->ve_addr, ep->ve_xs);
			vhu_abort_cur(ep, USB_CR_TIMEOUT, B_FALSE);
		}
		mutex_exit(&ep->ve_lock);
		return;
	case VH_H_ABORTED:
		/* the flush is done: what it aborted ends now at the latest */
		mutex_enter(&ep->ve_lock);
		if (ep->ve_bin) {
			vhu_bin_aborted(ep);
			mutex_exit(&ep->ve_lock);
			return;
		}
		vhu_drain(ep, ep->ve_sq_in);
		vhu_drain(ep, ep->ve_sq_out);
		if (ep->ve_cur != NULL && ep->ve_aborting)
			vhu_finish(ep, ep->ve_abort_cr, 0);
		else
			vhu_xfer_start(ep);
		mutex_exit(&ep->ve_lock);
		return;
	case VH_H_IN:
	case VH_H_OUT:
		mutex_enter(&ep->ve_lock);
		vhu_drain(ep, h->h_kind == VH_H_IN ? ep->ve_sq_in :
		    ep->ve_sq_out);
		mutex_exit(&ep->ve_lock);
		return;
	}
}

static vhu_ep_t *
vhu_ep_lookup(vhu_t *vu, uint32_t p1)
{
	vhu_dev_t *vd;
	uint8_t ea = BCE_VEP_P1_EP(p1);
	vhu_ep_t *ep = NULL;

	mutex_enter(&vu->vu_lock);
	if ((vd = vu->vu_dev[BCE_VEP_P1_DEV(p1)]) != NULL)
		ep = vd->vd_ep[(ea & USB_EP_NUM_MASK) == 0 ? 0 :
		    VHU_EP_IDX(ea)];
	mutex_exit(&vu->vu_lock);
	return (ep);
}

/* The T2's transfer messages (task queue) */
void
vhu_usb_event(bce_vhci_t *vh, vq_kind_t k, const bce_vmsg_t *m)
{
	vhu_t *vu = vh->vh_usba;
	vhu_ep_t *ep;
	uint16_t cmd = m->bv_cmd;

	if (cmd & BCE_VMSG_REPLY) {
		/* the T2's answer to our TRANSFER_REQUEST */
		if (m->bv_status != BCE_VST_SUCCESS) {
			dev_err(VHU_DIP(vu), CE_CONT, "?transfer request for "
			    "endpoint 0x%x: status %u\n", m->bv_param1,
			    m->bv_status);
		}
		return;
	}
	if ((ep = vhu_ep_lookup(vu, m->bv_param1)) == NULL) {
		dev_err(VHU_DIP(vu), CE_CONT, "?transfer message 0x%x for "
		    "unknown endpoint 0x%x\n", cmd, m->bv_param1);
		return;
	}
	mutex_enter(&ep->ve_lock);
	if (cmd == BCE_VCMD_TRANSFER_REQUEST) {
		if (ep->ve_sq_out == NULL) {
			/* not for an IN-only endpoint */
		} else if (ep->ve_xs == XS_SETUP_WAIT && !ep->ve_halting) {
			(void) ddi_dma_sync(ep->ve_setup.bd_dmah, 0, 0,
			    DDI_DMA_SYNC_FORDEV);
			ep->ve_xs = XS_SETUP;
			if (vhu_post(ep->ve_sq_out, ep->ve_setup.bd_pa,
			    VHU_SETUP_LEN) != 0)
				vhu_finish(ep, USB_CR_NO_RESOURCES, 0);
		} else if (ep->ve_xs == XS_DATA_OUT_WAIT && !ep->ve_halting) {
			ep->ve_fw_len = m->bv_param2;
			ep->ve_xs = XS_DATA_OUT;
			if (vhu_post_out(ep) != 0)
				vhu_finish(ep, USB_CR_NO_RESOURCES, 0);
		} else {
			/* kept for the next stage or request */
			ep->ve_fw_len = m->bv_param2;
			ep->ve_fw_req++;
		}
	} else if (cmd == BCE_VCMD_CTRL_XFER_STATUS) {
		usb_cr_t cr = vhu_vst_cr(m->bv_status);

		if (ep->ve_cur == NULL || ep->ve_aborting) {
			dev_err(VHU_DIP(vu), CE_CONT, "?endpoint 0x%x: "
			    "control status %u with nothing in flight\n",
			    m->bv_param1, m->bv_status);
		} else if (ep->ve_xs == XS_STATUS_WAIT ||
		    ep->ve_xs == XS_SETUP_WAIT ||
		    ep->ve_xs == XS_DATA_OUT_WAIT) {
			vhu_finish(ep, cr, ep->ve_xs == XS_STATUS_WAIT ?
			    ep->ve_len : 0);
		} else if (cr != USB_CR_OK) {
			/* a stall during a stage: take back what is posted */
			vhu_abort_cur(ep, cr, B_FALSE);
		} else {
			ep->ve_status = m->bv_status;
			ep->ve_status_early = B_TRUE;
		}
	}
	mutex_exit(&ep->ve_lock);
}

/*
 * The T2 asks to pause or resume an endpoint (ENDPOINT_REQUEST_STATE), or
 * tells that it stalled (ENDPOINT_SET_STATE).  Task queue; the answer
 * goes back on the host system queue.
 */
uint16_t
vhu_ep_request_state(bce_vhci_t *vh, const bce_vmsg_t *m)
{
	vhu_t *vu = vh->vh_usba;
	vhu_ep_t *ep = vhu_ep_lookup(vu, m->bv_param1);

	/* routine for a streaming endpoint: debug only, as the reference */
	if (applebce_debug || m->bv_cmd == BCE_VCMD_EP_SET_STATE) {
		dev_err(VHU_DIP(vu), CE_CONT, "?endpoint 0x%x: the T2 %s "
		    "state %llu\n", m->bv_param1,
		    m->bv_cmd == BCE_VCMD_EP_SET_STATE ? "sets" : "asks for",
		    (u_longlong_t)m->bv_param2);
	}
	if (ep == NULL)
		return (BCE_VST_BAD_ARGUMENT);

	if (m->bv_cmd == BCE_VCMD_EP_SET_STATE) {
		if (m->bv_param2 != BCE_VEP_STALLED)
			return (BCE_VST_BAD_ARGUMENT);
		mutex_enter(&ep->ve_lock);
		ep->ve_stalled = B_TRUE;
		if (!ep->ve_reset) {
			ep->ve_reset = B_TRUE;
			vhu_reset_post(ep);
		}
		if (ep->ve_bin)
			vhu_bin_abort(ep, NULL, USB_CR_STALL, B_FALSE);
		else
			vhu_abort_cur(ep, USB_CR_STALL, B_FALSE);
		mutex_exit(&ep->ve_lock);
		return (BCE_VST_SUCCESS);
	}

	switch (m->bv_param2) {
	case BCE_VEP_PAUSED:
		mutex_enter(&ep->ve_lock);
		ep->ve_paused = B_TRUE;
		ep->ve_halting = B_TRUE;
		mutex_exit(&ep->ve_lock);
		(void) vh_cmd(vh, BCE_VCMD_EP_SET_STATE, vhu_ep_p1(ep),
		    BCE_VEP_PAUSED, NULL);
		if (ep->ve_sq_in != NULL)
			(void) bce_sq_flush(vh->vh_ab, ep->ve_sq_in);
		if (ep->ve_sq_out != NULL)
			(void) bce_sq_flush(vh->vh_ab, ep->ve_sq_out);
		mutex_enter(&ep->ve_lock);
		ep->ve_halting = B_FALSE;
		ep->ve_fw_req = 0;
		mutex_exit(&ep->ve_lock);
		return (BCE_VST_SUCCESS);
	case BCE_VEP_ACTIVE:
		(void) vh_cmd(vh, BCE_VCMD_EP_SET_STATE, vhu_ep_p1(ep),
		    BCE_VEP_ACTIVE, NULL);
		mutex_enter(&ep->ve_lock);
		ep->ve_paused = B_FALSE;
		/*
		 * Bulk IN: the completions so far first (those the flush
		 * aborted are no longer posted), then vhu_xfer_start() posts
		 * them again, oldest first, and more up to VHU_BIN_MAX.
		 */
		if (ep->ve_bin)
			vhu_drain(ep, ep->ve_sq_in);
		/* an IN transfer the pause took back goes out again */
		if (ep->ve_cur != NULL && !ep->ve_aborting &&
		    ep->ve_xs == XS_DATA_IN && vhu_post_in(ep) != 0)
			vhu_finish(ep, USB_CR_NO_RESOURCES, 0);
		vhu_xfer_start(ep);
		mutex_exit(&ep->ve_lock);
		return (BCE_VST_SUCCESS);
	default:
		return (BCE_VST_BAD_ARGUMENT);
	}
}

/*
 * Selective suspend (applebce_autosuspend)
 */

/* A request begins (+1) or ends (-1); the caller holds the ep's ve_lock */
static void
vhu_dev_account(vhu_dev_t *vd, int d)
{
	vhu_t *vu = vd->vd_vhu;

	mutex_enter(&vu->vu_lock);
	if (d > 0)
		vd->vd_inflight++;
	else if (vd->vd_inflight > 0)
		vd->vd_inflight--;
	vd->vd_last = ddi_get_lbolt();
	mutex_exit(&vu->vu_lock);
}

/*
 * May the device's transfers go to the T2?  If its port is suspended,
 * the task queue is asked to resume it (vhu_dev_wake() then starts the
 * waiting transfers); while a suspend is under way, its end does that.
 */
static boolean_t
vhu_dev_gate(vhu_dev_t *vd)
{
	vhu_t *vu = vd->vd_vhu;
	boolean_t go, post = B_FALSE;

	mutex_enter(&vu->vu_lock);
	go = (vd->vd_pstate == VD_ACTIVE);
	if (vd->vd_pstate == VD_SUSPENDED && !vd->vd_wake_posted) {
		vd->vd_wake_posted = B_TRUE;
		post = B_TRUE;
	}
	mutex_exit(&vu->vu_lock);
	if (post)
		vh_ev_post(vu->vu_vh, VQ_XFER, NULL, &vd->vd_h_wake);
	return (go);
}

/* Start what waits on the device's endpoints */
static void
vhu_dev_kick(vhu_dev_t *vd)
{
	int i;

	for (i = 0; i < VHU_NEP; i++) {
		vhu_ep_t *ep = vd->vd_ep[i];

		if (ep == NULL)
			continue;
		mutex_enter(&ep->ve_lock);
		vhu_xfer_start(ep);
		mutex_exit(&ep->ve_lock);
	}
}

/*
 * Resume the device's port if we suspended it.  Kernel thread context
 * (pipe open, device fini, the task queue).
 */
static void
vhu_dev_wake(vhu_t *vu, vhu_dev_t *vd)
{
	int ret;

	mutex_enter(&vu->vu_lock);
	vd->vd_wake_posted = B_FALSE;
	while (vd->vd_pstate == VD_SUSPENDING || vd->vd_pstate == VD_RESUMING)
		cv_wait(&vu->vu_cv, &vu->vu_lock);
	if (vd->vd_pstate != VD_SUSPENDED) {
		mutex_exit(&vu->vu_lock);
		vhu_dev_kick(vd);
		return;
	}
	vd->vd_pstate = VD_RESUMING;
	mutex_exit(&vu->vu_lock);

	ret = vh_cmd(vu->vu_vh, BCE_VCMD_PORT_RESUME, vd->vd_port, 0, NULL);
	/* resume recovery, as USB 2.0 asks of the host (TRSMRCY 10 ms) */
	delay(drv_usectohz(20000));
	if (applebce_debug) {
		dev_err(VHU_DIP(vu), CE_CONT, "?port %u: device %u resumed "
		    "(%d)\n", vd->vd_port, vd->vd_id, ret);
	}

	mutex_enter(&vu->vu_lock);
	vd->vd_pstate = VD_ACTIVE;
	vd->vd_last = ddi_get_lbolt();
	cv_broadcast(&vu->vu_cv);
	mutex_exit(&vu->vu_lock);
	vhu_dev_kick(vd);
}

/* Resume a port we suspended because its device went away */
static void
vhu_port_unsusp(vhu_t *vu, uint_t port)
{
	boolean_t was;

	if (port > BCE_VMAX_PORTS)
		return;
	mutex_enter(&vu->vu_lock);
	was = vu->vu_empty_susp[port];
	vu->vu_empty_susp[port] = B_FALSE;
	mutex_exit(&vu->vu_lock);
	if (was)
		(void) vh_cmd(vu->vu_vh, BCE_VCMD_PORT_RESUME, port, 0, NULL);
}

static boolean_t
vhu_may_suspend(vhu_dev_t *vd)
{
	usb_dev_descr_t *dd = vd->vd_ud != NULL ? vd->vd_ud->usb_dev_descr :
	    NULL;
	uint32_t id;
	uint_t i;

	if (dd == NULL)
		return (B_FALSE);
	id = ((uint32_t)dd->idVendor << 16) | dd->idProduct;
	for (i = 0; i < sizeof (applebce_autosuspend_ids) /
	    sizeof (applebce_autosuspend_ids[0]); i++) {
		if (applebce_autosuspend_ids[i] != 0 &&
		    applebce_autosuspend_ids[i] == id)
			return (B_TRUE);
	}
	return (B_FALSE);
}

/* Task queue, every second: suspend the ports of idle devices */
static void
vhu_idle_scan(vhu_t *vu)
{
	bce_vhci_t *vh = vu->vu_vh;
	clock_t now = ddi_get_lbolt();
	clock_t idle = drv_usectohz((clock_t)applebce_autosuspend_ms * 1000);
	uint_t port;

	for (port = 1; applebce_autosuspend &&
	    port <= MIN(vh->vh_nports, BCE_VMAX_PORTS); port++) {
		vhu_dev_t *vd;
		boolean_t again;
		int ret;

		mutex_enter(&vu->vu_lock);
		vd = vu->vu_dev_port[port];
		if (vd == NULL || vd->vd_pstate != VD_ACTIVE || vd->vd_nosusp ||
		    !vhu_may_suspend(vd) ||
		    vd->vd_nopen != 0 || vd->vd_inflight != 0 ||
		    now - vd->vd_last < idle || vu->vu_hub_susp[port] ||
		    vu->vu_stopping) {
			mutex_exit(&vu->vu_lock);
			continue;
		}
		vd->vd_pstate = VD_SUSPENDING;
		mutex_exit(&vu->vu_lock);

		ret = vh_cmd(vh, BCE_VCMD_PORT_SUSPEND, port, 0, NULL);

		mutex_enter(&vu->vu_lock);
		if (ret == 0) {
			vd->vd_pstate = VD_SUSPENDED;
		} else {
			vd->vd_pstate = VD_ACTIVE;
			vd->vd_nosusp = B_TRUE;
		}
		again = (vd->vd_inflight != 0 || vd->vd_nopen != 0);
		cv_broadcast(&vu->vu_cv);
		mutex_exit(&vu->vu_lock);
		if (applebce_debug || ret != 0) {
			dev_err(VHU_DIP(vu), CE_CONT, "?port %u: device %u idle, "
			    "%s\n", port, vd->vd_id, ret == 0 ? "suspended" :
			    "suspend refused, stays on");
		}
		/* transfers that came meanwhile */
		if (ret == 0 && again)
			vhu_dev_wake(vu, vd);
		else if (ret != 0)
			vhu_dev_kick(vd);
	}
}

static void
vhu_idle_tick(void *arg)
{
	vhu_t *vu = arg;

	mutex_enter(&vu->vu_lock);
	vu->vu_idle_tid = 0;
	if (!vu->vu_stopping) {
		vh_ev_post(vu->vu_vh, VQ_XFER, NULL, &vu->vu_h_idle);
		vu->vu_idle_tid = timeout(vhu_idle_tick, vu,
		    drv_usectohz(1000000));
	}
	mutex_exit(&vu->vu_lock);
}

/*
 * HCDI entry points
 */
static int
vhu_pm_support(dev_info_t *dip)
{
	return (USB_FAILURE);
}

static int
vhu_device_init(usba_device_t *ud, usb_port_t port, void **privp)
{
	vhu_t *vu = vhu_from_ud(ud);
	vhu_dev_t *vd;
	usb_ep_descr_t ep0;
	uint64_t r;
	int ret;

	if (vu == NULL)
		return (USB_FAILURE);
	vhu_port_unsusp(vu, port);
	if ((ret = vh_cmd(vu->vu_vh, BCE_VCMD_DEVICE_CREATE, port, 0, &r)) !=
	    0) {
		dev_err(VHU_DIP(vu), CE_WARN, "!port %u: device create failed "
		    "(%d)", port, ret);
		return (USB_FAILURE);
	}
	vd = kmem_zalloc(sizeof (*vd), KM_SLEEP);
	vd->vd_vhu = vu;
	vd->vd_port = port;
	vd->vd_id = (uint8_t)r;
	vd->vd_ud = ud;
	vd->vd_pstate = VD_ACTIVE;
	vd->vd_last = ddi_get_lbolt();
	vd->vd_h_wake.h_kind = VH_H_WAKE;
	vd->vd_h_wake.h_dev = vd;

	bzero(&ep0, sizeof (ep0));
	ep0.bLength = USB_EP_DESCR_SIZE;
	ep0.bDescriptorType = USB_DESCR_TYPE_EP;
	ep0.bmAttributes = USB_EP_ATTR_CONTROL;
	ep0.wMaxPacketSize = LE_16(ud->usb_dev_descr != NULL &&
	    ud->usb_dev_descr->bMaxPacketSize0 != 0 ?
	    ud->usb_dev_descr->bMaxPacketSize0 : 64);
	mutex_enter(&vu->vu_lock);
	vu->vu_dev[vd->vd_id] = vd;
	if (port <= BCE_VMAX_PORTS)
		vu->vu_dev_port[port] = vd;
	mutex_exit(&vu->vu_lock);
	if ((vd->vd_ep[0] = vhu_ep_create(vd, &ep0)) == NULL) {
		mutex_enter(&vu->vu_lock);
		vu->vu_dev[vd->vd_id] = NULL;
		if (port <= BCE_VMAX_PORTS)
			vu->vu_dev_port[port] = NULL;
		mutex_exit(&vu->vu_lock);
		(void) vh_cmd(vu->vu_vh, BCE_VCMD_DEVICE_DESTROY, vd->vd_id, 0,
		    NULL);
		kmem_free(vd, sizeof (*vd));
		return (USB_FAILURE);
	}
	dev_err(VHU_DIP(vu), CE_CONT, "?port %u: device %u\n", port,
	    vd->vd_id);
	*privp = vd;
	return (USB_SUCCESS);
}

static void
vhu_ep_destroy(vhu_t *vu, vhu_ep_t *ep)
{
	vhu_abort_all(ep, USB_CR_FLUSHED);
	(void) vh_cmd(vu->vu_vh, BCE_VCMD_EP_DESTROY, vhu_ep_p1(ep), 0, NULL);
	vhu_ep_free(vu, ep);
}

static void
vhu_device_fini(usba_device_t *ud, void *priv)
{
	vhu_dev_t *vd = priv;
	vhu_t *vu;
	int i;

	if (vd == NULL)
		return;
	vu = vd->vd_vhu;
	/* the T2 tears down an awake device */
	vhu_dev_wake(vu, vd);
	for (i = VHU_NEP - 1; i >= 0; i--) {
		if (vd->vd_ep[i] != NULL) {
			vhu_ep_destroy(vu, vd->vd_ep[i]);
			vd->vd_ep[i] = NULL;
		}
	}
	mutex_enter(&vu->vu_lock);
	vu->vu_dev[vd->vd_id] = NULL;
	if (vd->vd_port <= BCE_VMAX_PORTS &&
	    vu->vu_dev_port[vd->vd_port] == vd)
		vu->vu_dev_port[vd->vd_port] = NULL;
	mutex_exit(&vu->vu_lock);
	/* nothing queued may point at the device any more */
	vhu_tq_drain(vu->vu_vh);
	(void) vh_cmd(vu->vu_vh, BCE_VCMD_DEVICE_DESTROY, vd->vd_id, 0, NULL);
	dev_err(VHU_DIP(vu), CE_CONT, "?port %u: device %u removed\n",
	    vd->vd_port, vd->vd_id);

	/*
	 * A port left without its device (cfgadm disconnect, a failed
	 * enumeration) is suspended, so the T2 powers the device down; it
	 * is resumed before hubd resets it again.
	 */
	if (applebce_autosuspend && vd->vd_port <= BCE_VMAX_PORTS &&
	    vhu_may_suspend(vd)) {
		boolean_t susp;

		mutex_enter(&vu->vu_lock);
		susp = !vu->vu_stopping && !vu->vu_empty_susp[vd->vd_port] &&
		    vu->vu_dev_port[vd->vd_port] == NULL;
		if (susp)
			vu->vu_empty_susp[vd->vd_port] = B_TRUE;
		mutex_exit(&vu->vu_lock);
		if (susp && vh_cmd(vu->vu_vh, BCE_VCMD_PORT_SUSPEND,
		    vd->vd_port, 0, NULL) != 0) {
			mutex_enter(&vu->vu_lock);
			vu->vu_empty_susp[vd->vd_port] = B_FALSE;
			mutex_exit(&vu->vu_lock);
		}
	}
	kmem_free(vd, sizeof (*vd));
}

static int
vhu_device_address(usba_device_t *ud)
{
	return (USB_SUCCESS);	/* the T2 assigns the address */
}

static int
vhu_hub_update(usba_device_t *ud, uint8_t nports, uint8_t ttt)
{
	return (USB_SUCCESS);
}

/* An endpoint created for this descriptor (same alternate setting) */
static boolean_t
vhu_ep_same(const vhu_ep_t *ep, const usb_ep_descr_t *ed)
{
	return (ep->ve_ed.bEndpointAddress == ed->bEndpointAddress &&
	    ep->ve_ed.bmAttributes == ed->bmAttributes &&
	    ep->ve_ed.wMaxPacketSize == ed->wMaxPacketSize &&
	    ep->ve_ed.bInterval == ed->bInterval);
}

static int
vhu_pipe_open(usba_pipe_handle_data_t *ph, usb_flags_t fl)
{
	vhu_t *vu = vhu_from_ud(ph->p_usba_device);
	vhu_dev_t *vd;
	vhu_ep_t *ep;
	uint_t idx;
	boolean_t busy;

	if (vu == NULL)
		return (USB_FAILURE);
	if (vhu_is_root(ph))
		return (USB_SUCCESS);	/* emulated */

	if ((vd = usba_hcdi_get_device_private(ph->p_usba_device)) == NULL)
		return (USB_FAILURE);
	if ((ph->p_ep.bmAttributes & USB_EP_ATTR_MASK) == USB_EP_ATTR_ISOCH)
		return (USB_NOT_SUPPORTED);
	idx = (ph->p_ep.bEndpointAddress & USB_EP_NUM_MASK) == 0 ? 0 :
	    VHU_EP_IDX(ph->p_ep.bEndpointAddress);
	if (idx != 0) {
		/* an open pipe keeps the device awake */
		mutex_enter(&vu->vu_lock);
		vd->vd_nopen++;
		mutex_exit(&vu->vu_lock);
		vhu_dev_wake(vu, vd);
	}
	/*
	 * An endpoint stays on the T2 after its pipe closes (see
	 * vhu_pipe_close()); a pipe of another alternate setting at the
	 * same address, or one after SET_INTERFACE or SET_CONFIGURATION
	 * (vhu_ep_mark_stale()), replaces it.
	 */
	if (idx != 0 && (ep = vd->vd_ep[idx]) != NULL) {
		mutex_enter(&ep->ve_lock);
		busy = ep->ve_ph != NULL;
		mutex_exit(&ep->ve_lock);
		mutex_enter(&vu->vu_lock);
		if (!busy && (ep->ve_stale || !vhu_ep_same(ep, &ph->p_ep)))
			vd->vd_ep[idx] = NULL;
		else
			ep = NULL;		/* kept (or open) */
		mutex_exit(&vu->vu_lock);
		if (ep != NULL)
			vhu_ep_destroy(vu, ep);
	}
	if ((ep = vd->vd_ep[idx]) == NULL &&
	    (ep = vhu_ep_create(vd, &ph->p_ep)) != NULL)
		vd->vd_ep[idx] = ep;
	if (ep != NULL) {
		mutex_enter(&ep->ve_lock);
		if (ep->ve_ph != NULL) {
			mutex_exit(&ep->ve_lock);
			ep = NULL;
		}
	}
	if (ep == NULL) {
		if (idx != 0) {
			mutex_enter(&vu->vu_lock);
			vd->vd_nopen--;
			vd->vd_last = ddi_get_lbolt();
			mutex_exit(&vu->vu_lock);
		}
		return (USB_FAILURE);
	}
	ep->ve_ph = ph;
	mutex_exit(&ep->ve_lock);
	ph->p_hcd_private = (usb_opaque_t)ep;
	return (USB_SUCCESS);
}

static int
vhu_pipe_close(usba_pipe_handle_data_t *ph, usb_flags_t fl)
{
	vhu_t *vu = vhu_from_ud(ph->p_usba_device);
	vhu_ep_t *ep = (vhu_ep_t *)ph->p_hcd_private;
	vhu_dev_t *vd;

	if (vu == NULL)
		return (USB_FAILURE);
	if (vhu_is_root(ph)) {
		usb_intr_req_t *req = NULL;

		mutex_enter(&vu->vu_lock);
		if (vu->vu_rh_intr_ph == ph) {
			req = vu->vu_rh_intr_req;
			vu->vu_rh_intr_req = NULL;
			vu->vu_rh_intr_ph = NULL;
		}
		mutex_exit(&vu->vu_lock);
		if (req != NULL)
			usba_hcdi_cb(ph, (usb_opaque_t)req,
			    USB_CR_PIPE_CLOSING);
		return (USB_SUCCESS);
	}
	if (ep == NULL)
		return (USB_SUCCESS);
	vhu_abort_all(ep, USB_CR_PIPE_CLOSING);
	mutex_enter(&ep->ve_lock);
	ep->ve_ph = NULL;
	mutex_exit(&ep->ve_lock);
	ph->p_hcd_private = NULL;

	/*
	 * The endpoint stays on the T2 until the device goes (or another
	 * alternate setting or configuration replaces it), as with the
	 * reference: Linux drops endpoints only for a new configuration or
	 * alternate setting, never when a driver lets go of the interface.
	 * The T2 asks for an OUT endpoint's next data (TRANSFER_REQUEST)
	 * once, when it is ready, and not again for an endpoint created
	 * anew with the same address: after appletbfb's detach (CLRD, then
	 * pipe close) its request came for a destroyed endpoint, and every
	 * later attach timed out on the first bulk OUT.  A request that
	 * comes now is kept (ve_fw_req) for the next open.
	 */
	vd = ep->ve_dev;
	if (ep != vd->vd_ep[0]) {
		mutex_enter(&vu->vu_lock);
		if (vd->vd_nopen > 0)
			vd->vd_nopen--;
		vd->vd_last = ddi_get_lbolt();
		mutex_exit(&vu->vu_lock);
	}
	return (USB_SUCCESS);
}

static int
vhu_pipe_reset(usba_pipe_handle_data_t *ph, usb_flags_t fl)
{
	vhu_t *vu = vhu_from_ud(ph->p_usba_device);
	vhu_ep_t *ep = (vhu_ep_t *)ph->p_hcd_private;
	boolean_t stalled;

	if (vu == NULL)
		return (USB_FAILURE);
	if (vhu_is_root(ph) || ep == NULL)
		return (USB_SUCCESS);
	vhu_abort_all(ep, USB_CR_FLUSHED);
	mutex_enter(&ep->ve_lock);
	ep->ve_halting = B_TRUE;
	stalled = ep->ve_stalled || ep->ve_reset;
	mutex_exit(&ep->ve_lock);
	/*
	 * As the reference (bce_vhci_endpoint_reset(): only a stalled
	 * queue is reset): ENDPOINT_RESET only after a stall; else the
	 * abort above (pause, flush, active) is the whole reset.  The T2
	 * refuses it for an endpoint that did not stall (status 2, at every
	 * usbvc stream stop).
	 */
	if (stalled) {
		(void) vh_cmd(vu->vu_vh, BCE_VCMD_EP_RESET, vhu_ep_p1(ep), 0,
		    NULL);
	}
	(void) vh_cmd(vu->vu_vh, BCE_VCMD_EP_SET_STATE, vhu_ep_p1(ep),
	    BCE_VEP_ACTIVE, NULL);
	mutex_enter(&ep->ve_lock);
	ep->ve_halting = B_FALSE;
	ep->ve_reset = B_FALSE;
	ep->ve_stalled = B_FALSE;
	ep->ve_paused = B_FALSE;
	vhu_xfer_start(ep);
	mutex_exit(&ep->ve_lock);
	return (USB_SUCCESS);
}

static void
vhu_pipe_reset_data_toggle(usba_pipe_handle_data_t *ph)
{
}

/*
 * SET_INTERFACE or SET_CONFIGURATION on endpoint 0: Linux drops the
 * endpoints of the old setting and adds those of the new one
 * (usb_hcd_alloc_bandwidth(): ENDPOINT_DESTROY, ENDPOINT_CREATE), so the
 * T2 starts them afresh.  The closed endpoints of that interface (of
 * every interface, for a configuration) are created anew at their next
 * pipe open; usbvc closes its stream pipe before SET_INTERFACE(alt 0).
 */
static void
vhu_ep_mark_stale(vhu_dev_t *vd, const usb_ctrl_req_t *r)
{
	usba_device_t *ud = vd->vd_ud;
	boolean_t all;
	int ifno = -1;
	size_t off;

	if (r->ctrl_bmRequestType == (USB_DEV_REQ_HOST_TO_DEV |
	    USB_DEV_REQ_TYPE_STANDARD | USB_DEV_REQ_RCPT_IF) &&
	    r->ctrl_bRequest == USB_REQ_SET_IF)
		all = B_FALSE;
	else if (r->ctrl_bmRequestType == (USB_DEV_REQ_HOST_TO_DEV |
	    USB_DEV_REQ_TYPE_STANDARD | USB_DEV_REQ_RCPT_DEV) &&
	    r->ctrl_bRequest == USB_REQ_SET_CFG)
		all = B_TRUE;
	else
		return;
	if (ud == NULL || ud->usb_cfg == NULL)
		return;
	/* the endpoints of the current configuration, by interface */
	for (off = 0; off + 2 <= ud->usb_cfg_length &&
	    ud->usb_cfg[off] >= 2; off += ud->usb_cfg[off]) {
		const uchar_t *d = &ud->usb_cfg[off];
		vhu_ep_t *ep;

		if (off + d[0] > ud->usb_cfg_length)
			break;
		if (d[1] == USB_DESCR_TYPE_IF && d[0] >= 3) {
			ifno = d[2];
			continue;
		}
		if (d[1] != USB_DESCR_TYPE_EP || d[0] < 3 ||
		    (d[2] & USB_EP_NUM_MASK) == 0 ||
		    (!all && ifno != (r->ctrl_wIndex & 0xff)))
			continue;
		mutex_enter(&vd->vd_vhu->vu_lock);
		if ((ep = vd->vd_ep[VHU_EP_IDX(d[2])]) != NULL)
			ep->ve_stale = B_TRUE;
		mutex_exit(&vd->vd_vhu->vu_lock);
	}
}

static int
vhu_ctrl_xfer(usba_pipe_handle_data_t *ph, usb_ctrl_req_t *r, usb_flags_t fl)
{
	vhu_t *vu = vhu_from_ud(ph->p_usba_device);
	vhu_ep_t *ep = (vhu_ep_t *)ph->p_hcd_private;

	if (vu == NULL)
		return (USB_FAILURE);
	if (vhu_is_root(ph))
		return (vhu_rh_ctrl(vu, ph, r));
	if (ep == NULL)
		return (USB_FAILURE);
	if (ep == ep->ve_dev->vd_ep[0])
		vhu_ep_mark_stale(ep->ve_dev, r);
	return (vhu_xfer_queue(ep, (usb_opaque_t)r, fl));
}

static int
vhu_bulk_size(usba_device_t *ud, size_t *size)
{
	*size = VHU_BULK_MAX;
	return (USB_SUCCESS);
}

static int
vhu_bulk_xfer(usba_pipe_handle_data_t *ph, usb_bulk_req_t *r, usb_flags_t fl)
{
	vhu_ep_t *ep = (vhu_ep_t *)ph->p_hcd_private;

	if (ep == NULL || r->bulk_len > VHU_BULK_MAX)
		return (USB_FAILURE);
	return (vhu_xfer_queue(ep, (usb_opaque_t)r, fl));
}

static int
vhu_intr_xfer(usba_pipe_handle_data_t *ph, usb_intr_req_t *r, usb_flags_t fl)
{
	vhu_t *vu = vhu_from_ud(ph->p_usba_device);
	vhu_ep_t *ep = (vhu_ep_t *)ph->p_hcd_private;

	if (vu == NULL)
		return (USB_FAILURE);
	if (vhu_is_root(ph)) {
		/* the root hub's status change pipe */
		mutex_enter(&vu->vu_lock);
		if (vu->vu_rh_intr_req != NULL) {
			mutex_exit(&vu->vu_lock);
			return (USB_BUSY);
		}
		vu->vu_rh_intr_ph = ph;
		vu->vu_rh_intr_req = r;
		mutex_exit(&vu->vu_lock);
		/* hubd now polls: tell it what changed so far */
		vh_ev_post(vu->vu_vh, VQ_XFER, NULL, &vu->vu_h_scan);
		return (USB_SUCCESS);
	}
	if (ep == NULL)
		return (USB_FAILURE);
	if ((ph->p_ep.bEndpointAddress & USB_EP_DIR_IN) &&
	    !(r->intr_attributes & USB_ATTRS_ONE_XFER)) {
		mutex_enter(&ep->ve_lock);
		if (ep->ve_poll != NULL) {
			mutex_exit(&ep->ve_lock);
			return (USB_BUSY);
		}
		ep->ve_poll = r;
		ep->ve_stop_poll = B_FALSE;
		vhu_xfer_start(ep);
		mutex_exit(&ep->ve_lock);
		return (USB_SUCCESS);
	}
	return (vhu_xfer_queue(ep, (usb_opaque_t)r, fl));
}

static int
vhu_stop_intr_polling(usba_pipe_handle_data_t *ph, usb_flags_t fl)
{
	vhu_t *vu = vhu_from_ud(ph->p_usba_device);
	vhu_ep_t *ep = (vhu_ep_t *)ph->p_hcd_private;
	usb_intr_req_t *poll;

	if (vu == NULL)
		return (USB_FAILURE);
	if (vhu_is_root(ph)) {
		mutex_enter(&vu->vu_lock);
		poll = vu->vu_rh_intr_req;
		vu->vu_rh_intr_req = NULL;
		mutex_exit(&vu->vu_lock);
		if (poll != NULL)
			usba_hcdi_cb(ph, (usb_opaque_t)poll,
			    USB_CR_STOPPED_POLLING);
		return (USB_SUCCESS);
	}
	if (ep == NULL)
		return (USB_FAILURE);
	mutex_enter(&ep->ve_lock);
	if (ep->ve_poll == NULL) {
		mutex_exit(&ep->ve_lock);
		return (USB_SUCCESS);
	}
	ep->ve_stop_poll = B_TRUE;
	if (ep->ve_cur == (usb_opaque_t)ep->ve_poll)
		vhu_abort_cur(ep, USB_CR_STOPPED_POLLING, B_TRUE);
	if (ep->ve_poll != NULL && ep->ve_cur == NULL) {
		poll = ep->ve_poll;
		ep->ve_poll = NULL;
		ep->ve_stop_poll = B_FALSE;
		mutex_exit(&ep->ve_lock);
		usba_hcdi_cb(ph, (usb_opaque_t)poll, USB_CR_STOPPED_POLLING);
		return (USB_SUCCESS);
	}
	mutex_exit(&ep->ve_lock);
	return (USB_SUCCESS);
}

static int
vhu_isoc_xfer(usba_pipe_handle_data_t *ph, usb_isoc_req_t *r, usb_flags_t fl)
{
	return (USB_NOT_SUPPORTED);
}

static int
vhu_stop_isoc_polling(usba_pipe_handle_data_t *ph, usb_flags_t fl)
{
	return (USB_NOT_SUPPORTED);
}

static int
vhu_frame_number(usba_device_t *ud, usb_frame_number_t *fn)
{
	return (USB_NOT_SUPPORTED);
}

static int
vhu_max_isoc_pkts(usba_device_t *ud, uint_t *n)
{
	return (USB_NOT_SUPPORTED);
}

/* Polled (debugger) console: not supported */
static int
vhu_con_in_init(usba_pipe_handle_data_t *ph, uchar_t **buf,
    usb_console_info_impl_t *ci)
{
	return (USB_NOT_SUPPORTED);
}

static int
vhu_con_info(usb_console_info_impl_t *ci)
{
	return (USB_NOT_SUPPORTED);
}

static int
vhu_con_read(usb_console_info_impl_t *ci, uint_t *n)
{
	return (USB_NOT_SUPPORTED);
}

static int
vhu_con_out_init(usba_pipe_handle_data_t *ph, usb_console_info_impl_t *ci)
{
	return (USB_NOT_SUPPORTED);
}

static int
vhu_con_write(usb_console_info_impl_t *ci, uchar_t *buf, uint_t n,
    uint_t *written)
{
	return (USB_NOT_SUPPORTED);
}

/*
 * Registration
 */
int
vhu_attach(bce_vhci_t *vh)
{
	applebce_t *ab = vh->vh_ab;
	usba_hcdi_register_args_t hreg;
	usba_hcdi_ops_t *ops;
	vhu_t *vu;

	vu = kmem_zalloc(sizeof (*vu), KM_SLEEP);
	vu->vu_vh = vh;
	vu->vu_dip = ab->ab_dip;
	mutex_init(&vu->vu_lock, NULL, MUTEX_DRIVER, NULL);
	vu->vu_dma_attr = ab->ab_dma_attr;
	vu->vu_h_scan.h_kind = VH_H_SCAN;
	vu->vu_h_idle.h_kind = VH_H_IDLE;
	cv_init(&vu->vu_cv, NULL, CV_DRIVER, NULL);
	{
		uint_t port;

		/* bce_vhci_attach() powered every port of the mask */
		for (port = 1; port <= MIN(vh->vh_nports, BCE_VMAX_PORTS);
		    port++)
			vu->vu_pwr[port] = (vh->vh_port_mask &
			    (1U << port)) != 0;
	}

	ops = usba_alloc_hcdi_ops();
	ops->usba_hcdi_ops_version = HCDI_OPS_VERSION;
	ops->usba_hcdi_dip = ab->ab_dip;
	ops->usba_hcdi_pm_support = vhu_pm_support;
	ops->usba_hcdi_pipe_open = vhu_pipe_open;
	ops->usba_hcdi_pipe_close = vhu_pipe_close;
	ops->usba_hcdi_pipe_reset = vhu_pipe_reset;
	ops->usba_hcdi_pipe_reset_data_toggle = vhu_pipe_reset_data_toggle;
	ops->usba_hcdi_pipe_ctrl_xfer = vhu_ctrl_xfer;
	ops->usba_hcdi_bulk_transfer_size = vhu_bulk_size;
	ops->usba_hcdi_pipe_bulk_xfer = vhu_bulk_xfer;
	ops->usba_hcdi_pipe_intr_xfer = vhu_intr_xfer;
	ops->usba_hcdi_pipe_stop_intr_polling = vhu_stop_intr_polling;
	ops->usba_hcdi_pipe_isoc_xfer = vhu_isoc_xfer;
	ops->usba_hcdi_pipe_stop_isoc_polling = vhu_stop_isoc_polling;
	ops->usba_hcdi_get_current_frame_number = vhu_frame_number;
	ops->usba_hcdi_get_max_isoc_pkts = vhu_max_isoc_pkts;
	ops->usba_hcdi_console_input_init = vhu_con_in_init;
	ops->usba_hcdi_console_input_fini = vhu_con_info;
	ops->usba_hcdi_console_input_enter = vhu_con_info;
	ops->usba_hcdi_console_read = vhu_con_read;
	ops->usba_hcdi_console_input_exit = vhu_con_info;
	ops->usba_hcdi_console_output_init = vhu_con_out_init;
	ops->usba_hcdi_console_output_fini = vhu_con_info;
	ops->usba_hcdi_console_output_enter = vhu_con_info;
	ops->usba_hcdi_console_write = vhu_con_write;
	ops->usba_hcdi_console_output_exit = vhu_con_info;
	ops->usba_hcdi_device_init = vhu_device_init;
	ops->usba_hcdi_device_fini = vhu_device_fini;
	ops->usba_hcdi_device_address = vhu_device_address;
	ops->usba_hcdi_hub_update = vhu_hub_update;

	bzero(&hreg, sizeof (hreg));
	hreg.usba_hcdi_register_version = HCDI_REGISTER_VERSION;
	hreg.usba_hcdi_register_dip = ab->ab_dip;
	hreg.usba_hcdi_register_ops = ops;
	hreg.usba_hcdi_register_dma_attr = &vu->vu_dma_attr;
	hreg.usba_hcdi_register_iblock_cookie =
	    (ddi_iblock_cookie_t)(uintptr_t)ab->ab_intr_pri;
	if (usba_hcdi_register(&hreg, 0) != DDI_SUCCESS) {
		dev_err(ab->ab_dip, CE_WARN, "!usba_hcdi_register failed");
		usba_free_hcdi_ops(ops);
		cv_destroy(&vu->vu_cv);
		mutex_destroy(&vu->vu_lock);
		kmem_free(vu, sizeof (*vu));
		return (EIO);
	}
	vu->vu_ops = ops;

	/* the root hub: USB 2.0, as ehci's */
	vu->vu_rh_dev.bLength = USB_DEV_DESCR_SIZE;
	vu->vu_rh_dev.bDescriptorType = USB_DESCR_TYPE_DEV;
	vu->vu_rh_dev.bcdUSB = 0x200;
	vu->vu_rh_dev.bDeviceClass = USB_CLASS_HUB;
	vu->vu_rh_dev.bDeviceProtocol = 0x01;
	vu->vu_rh_dev.bMaxPacketSize0 = 64;
	vu->vu_rh_dev.idVendor = 0x106b;
	vu->vu_rh_dev.idProduct = 0x1801;
	vu->vu_rh_dev.bNumConfigurations = 1;

	vh->vh_usba = vu;
	if (usba_hubdi_bind_root_hub(ab->ab_dip, vhu_rh_conf,
	    sizeof (vhu_rh_conf), &vu->vu_rh_dev) != USB_SUCCESS) {
		dev_err(ab->ab_dip, CE_WARN, "!root hub bind failed");
		vh->vh_usba = NULL;
		usba_hcdi_unregister(ab->ab_dip);
		usba_free_hcdi_ops(ops);
		cv_destroy(&vu->vu_cv);
		mutex_destroy(&vu->vu_lock);
		kmem_free(vu, sizeof (*vu));
		return (EIO);
	}
	vu->vu_bound = B_TRUE;
	mutex_enter(&vu->vu_lock);
	vu->vu_idle_tid = timeout(vhu_idle_tick, vu, drv_usectohz(1000000));
	mutex_exit(&vu->vu_lock);
	dev_err(ab->ab_dip, CE_CONT, "?USB host controller registered, root "
	    "hub with %u ports\n", vh->vh_nports);
	return (0);
}

int
vhu_detach(bce_vhci_t *vh)
{
	vhu_t *vu = vh->vh_usba;
	dev_info_t *dip = vh->vh_ab->ab_dip;
	timeout_id_t tid;

	if (vu == NULL)
		return (0);
	if (vu->vu_bound && usba_hubdi_unbind_root_hub(dip) != USB_SUCCESS)
		return (EBUSY);
	vu->vu_bound = B_FALSE;
	mutex_enter(&vu->vu_lock);
	vu->vu_stopping = B_TRUE;
	tid = vu->vu_idle_tid;
	vu->vu_idle_tid = 0;
	mutex_exit(&vu->vu_lock);
	if (tid != 0)
		(void) untimeout(tid);
	vhu_tq_drain(vh);
	usba_hcdi_unregister(dip);
	usba_free_hcdi_ops(vu->vu_ops);
	vh->vh_usba = NULL;
	cv_destroy(&vu->vu_cv);
	mutex_destroy(&vu->vu_lock);
	kmem_free(vu, sizeof (*vu));
	return (0);
}
