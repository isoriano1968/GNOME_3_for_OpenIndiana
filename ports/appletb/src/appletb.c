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
 * appletb: the Touch Bar of the MacBook Pro 2016-2017 (MacBookPro13,2-3,
 * 14,2-3), behind the Apple T1 "iBridge" (USB 05ac:8600).
 *
 * In its default configuration (1) the iBridge has four interfaces: two
 * for the FaceTime camera and two HID interfaces, the Touch Bar and the
 * ambient light sensor.  The Touch Bar's key presses are ordinary HID
 * keyboard reports (Esc, F1-F12), which hid(4D) and usbkbm(4M) already
 * deliver to the console keyboard.  What no generic driver does is to turn
 * the bar on and choose what it shows: without that it stays dark, or
 * offers only Esc.  Two requests on the default pipe do it (protocol facts
 * from the Linux apple-ib-tb driver, used as a reference only):
 *
 *   mode:    bmRequestType 0x40 (host-to-device, vendor, device),
 *            bRequest SET_REPORT (0x09), wValue (report type << 8) | report
 *            id of the output report that holds usage 0x00ff0004 in the
 *            keyboard application collection, wIndex the Touch Bar
 *            interface, one data byte: 0 Esc only, 1 F1-F12, 2 special
 *            (brightness, media, volume), 3 off.
 *   display: a class SET_REPORT (0x21) to the Touch Bar interface for the
 *            report holding usage 0xff120021 (collection 0xff120001):
 *            { report id, 1, state, 0 ... } (11 bytes); state 1 on, 2 dim,
 *            4 off.
 *
 * This driver binds to the other HID interface (the light sensor, which
 * nothing else uses), so hid keeps the Touch Bar interface and its keys.
 * It finds the Touch Bar interface by reading the report descriptors of
 * the iBridge's HID interfaces, sends both requests at attach, after a
 * resume and after a reconnect, and does nothing else.  USBA does not
 * restrict wIndex or the recipient of a control request, so an interface
 * driver can address its sibling interface on the shared default pipe.
 *
 * Tunables (/etc/system "set appletb:appletb_mode = 1"):
 *   appletb_mode     0-3 as above, default 2 (special keys, as Linux
 *                    appletb-kbd).
 *   appletb_fntoggle 1 (default): on the T2 Macs Fn held shows the other
 *                    of F-keys and special keys (the Fn state comes from
 *                    applebce, which sees the internal keyboard's reports;
 *                    hid keeps that keyboard).
 */

#define	USBDRV_MAJOR_VER	2
#define	USBDRV_MINOR_VER	0

#include <sys/types.h>
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/kmem.h>
#include <sys/conf.h>
#include <sys/modctl.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/sysmacros.h>
#include <sys/strsun.h>
#include <sys/usb/usba.h>
#include <sys/file.h>
#include <sys/taskq.h>

#include "appletb_io.h"

/* the display states the bar knows; dim differs between T1 and T2 */
#define	APPLETB_DISP_ON		1
#define	APPLETB_DISP_DIM_T1	2
#define	APPLETB_DISP_DIM_T2	3
#define	APPLETB_DISP_OFF	4

/*
 * The settings of every Touch Bar on the system (one per Mac): set at
 * boot from /etc/system ("set appletb:appletb_mode = 2"), changed at run
 * time through /dev/appletb/ctl.
 */
int appletb_mode = APPLETB_MODE_SPCL;	/* Linux appletb-kbd's default */
int appletb_bright = APPLETB_BRIGHT_ON;

/* HID class */
#define	APPLETB_HID_CLASS	3
#define	HID_REQ_SET_REPORT	0x09
#define	HID_DESCR_REPORT	0x22
#define	APPLETB_RDESC_MAX	2048

/* Usages, (page << 16) | usage */
#define	USAGE_GD_KEYBOARD	0x00010006	/* application collection */
#define	USAGE_TB_MODE		0x00ff0004
#define	USAGE_APPLE_APP		0xff120001	/* application collection */
#define	USAGE_TB_DISP		0xff120021
#define	USAGE_KBD_LCTRL		0x000700e0

#define	APPLETB_DISP_REPORT_LEN	11

/* HID report types for wValue */
#define	REPORT_INPUT		1
#define	REPORT_OUTPUT		2
#define	REPORT_FEATURE		3

#include "appletb.h"

static void *appletb_statep;

/* the attached instances: a setting goes to all of them */
#define	APPLETB_MAXINST		4
static kmutex_t appletb_glock;
static appletb_t *appletb_inst[APPLETB_MAXINST];

/* appletb hid lookup: begin (also built by the port's userland unit test) */

/*
 * Find, in a report descriptor, the report (id, type) of the first main
 * item that carries usage `usage' inside the application collection
 * `app'.  Returns B_TRUE when found.
 */
static boolean_t
appletb_find_usage(const uint8_t *d, size_t len, uint32_t app, uint32_t usage,
    appletb_field_t *af)
{
#define	ATB_MAX_DEPTH	16
#define	ATB_MAX_USAGES	32
	uint32_t page = 0, usages[ATB_MAX_USAGES], coll[ATB_MAX_DEPTH];
	uint32_t umin = 0, umax = 0;
	uint_t nusages = 0, depth = 0, i;
	boolean_t range = B_FALSE;
	uint8_t rid = 0;
	size_t off = 0;

	bzero(af, sizeof (*af));
	while (off < len) {
		uint8_t pfx = d[off++];
		uint_t size = pfx & 0x3, type = (pfx >> 2) & 0x3;
		uint_t tag = pfx >> 4;
		uint32_t v = 0;

		if (pfx == 0xfe) {		/* long item */
			if (off + 2 > len)
				break;
			off += 2 + d[off];
			continue;
		}
		if (size == 3)
			size = 4;
		if (off + size > len)
			break;
		for (i = 0; i < size; i++)
			v |= (uint32_t)d[off + i] << (8 * i);
		off += size;

		if (type == 1) {			/* global */
			if (tag == 0x0)
				page = v;
			else if (tag == 0x8)
				rid = v & 0xff;
			continue;
		}
		if (type == 2) {			/* local */
			uint32_t full = size == 4 ? v : (page << 16) | v;

			if (tag == 0x0 && nusages < ATB_MAX_USAGES)
				usages[nusages++] = full;
			else if (tag == 0x1) {
				umin = full;
				range = B_TRUE;
			} else if (tag == 0x2) {
				umax = full;
				range = B_TRUE;
			}
			continue;
		}
		if (type != 0)
			continue;

		/* main items */
		switch (tag) {
		case 0xa:				/* collection */
			if (depth < ATB_MAX_DEPTH)
				coll[depth] = nusages > 0 ? usages[0] : 0;
			depth++;
			break;
		case 0xc:				/* end collection */
			if (depth > 0)
				depth--;
			break;
		case 0x8:				/* input */
		case 0x9:				/* output */
		case 0xb: {				/* feature */
			boolean_t hit = B_FALSE;

			if (depth == 0 || coll[0] != app)
				break;
			for (i = 0; i < nusages; i++) {
				if (usages[i] == usage)
					hit = B_TRUE;
			}
			if (range && usage >= umin && usage <= umax)
				hit = B_TRUE;
			if (hit) {
				af->af_found = B_TRUE;
				af->af_rid = rid;
				af->af_type = tag == 0x8 ? REPORT_INPUT :
				    tag == 0x9 ? REPORT_OUTPUT :
				    REPORT_FEATURE;
				return (B_TRUE);
			}
			break;
		}
		}
		nusages = 0;
		range = B_FALSE;
		umin = umax = 0;
	}
	return (B_FALSE);
#undef	ATB_MAX_DEPTH
#undef	ATB_MAX_USAGES
}

/*
 * The layout of report (type, rid): its length in bits, and the bit
 * offset and size of the first field that carries `usage' (pos -1 when
 * none).  The report id byte, if any, is not counted.
 */
static uint_t
appletb_report_layout(const uint8_t *d, size_t len, uint8_t rtype,
    uint8_t want_rid, uint32_t usage, int *pos, uint_t *fsize)
{
#define	ATB_MAX_USAGES	32
	uint32_t page = 0, usages[ATB_MAX_USAGES], umin = 0, umax = 0;
	uint32_t rsize = 0, rcount = 0;
	uint_t nusages = 0, bits = 0, i;
	boolean_t range = B_FALSE;
	uint8_t rid = 0;
	size_t off = 0;

	*pos = -1;
	*fsize = 0;
	while (off < len) {
		uint8_t pfx = d[off++];
		uint_t size = pfx & 0x3, type = (pfx >> 2) & 0x3;
		uint_t tag = pfx >> 4;
		uint32_t v = 0;

		if (pfx == 0xfe) {
			if (off + 2 > len)
				break;
			off += 2 + d[off];
			continue;
		}
		if (size == 3)
			size = 4;
		if (off + size > len)
			break;
		for (i = 0; i < size; i++)
			v |= (uint32_t)d[off + i] << (8 * i);
		off += size;
		if (type == 1) {
			if (tag == 0x0)
				page = v;
			else if (tag == 0x7)
				rsize = v;
			else if (tag == 0x8)
				rid = v & 0xff;
			else if (tag == 0x9)
				rcount = v;
			continue;
		}
		if (type == 2) {
			uint32_t full = size == 4 ? v : (page << 16) | v;

			if (tag == 0x0 && nusages < ATB_MAX_USAGES)
				usages[nusages++] = full;
			else if (tag == 0x1) {
				umin = full;
				range = B_TRUE;
			} else if (tag == 0x2) {
				umax = full;
				range = B_TRUE;
			}
			continue;
		}
		if (type == 0 && (tag == 0x8 || tag == 0x9 || tag == 0xb)) {
			uint8_t t = tag == 0x8 ? REPORT_INPUT :
			    tag == 0x9 ? REPORT_OUTPUT : REPORT_FEATURE;

			if (t == rtype && rid == want_rid) {
				for (i = 0; i < rcount && *pos < 0; i++) {
					uint32_t u = nusages > 0 ?
					    usages[MIN(i, nusages - 1)] :
					    range ? umin + i : 0;

					if (u == usage || (range &&
					    usage >= umin && usage <= umax &&
					    nusages == 0 && umin + i == usage)) {
						*pos = (int)(bits + i * rsize);
						*fsize = rsize;
					}
				}
				bits += rsize * rcount;
			}
		}
		if (type == 0) {
			nusages = 0;
			range = B_FALSE;
			umin = umax = 0;
		}
	}
	return (bits);
#undef	ATB_MAX_USAGES
}

/* appletb hid lookup: end */

/* GET_DESCRIPTOR(report) of interface `ifno'; the caller frees *mpp. */
static int
appletb_get_rdesc(appletb_t *atb, int ifno, mblk_t **mpp)
{
	usb_ctrl_setup_t setup;
	usb_cr_t cr;
	usb_cb_flags_t cbf;

	bzero(&setup, sizeof (setup));
	setup.bmRequestType = USB_DEV_REQ_DEV_TO_HOST |
	    USB_DEV_REQ_TYPE_STANDARD | USB_DEV_REQ_RCPT_IF;
	setup.bRequest = USB_REQ_GET_DESCR;
	setup.wValue = HID_DESCR_REPORT << 8;
	setup.wIndex = (uint16_t)ifno;
	setup.wLength = APPLETB_RDESC_MAX;
	setup.attrs = USB_ATTRS_SHORT_XFER_OK;
	*mpp = NULL;
	if (usb_pipe_ctrl_xfer_wait(atb->atb_dev_data->dev_default_ph, &setup,
	    mpp, &cr, &cbf, 0) != USB_SUCCESS) {
		if (*mpp != NULL) {
			freemsg(*mpp);
			*mpp = NULL;
		}
		return (EIO);
	}
	return (*mpp != NULL ? 0 : EIO);
}

#define	USAGE_TB_AUX1		0xff120020

/* the layout of a found report, from the descriptor */
static void
appletb_layout(const uint8_t *d, size_t len, const appletb_field_t *af,
    uint32_t usage, appletb_report_t *ar)
{
	ar->ar_type = af->af_type;
	ar->ar_rid = af->af_rid;
	ar->ar_bits = appletb_report_layout(d, len, af->af_type, af->af_rid,
	    usage, &ar->ar_pos, &ar->ar_size);
	(void) appletb_report_layout(d, len, af->af_type, af->af_rid,
	    USAGE_TB_AUX1, &ar->ar_aux, &ar->ar_auxsize);
}

/*
 * Look at every HID interface of the current configuration for the Touch
 * Bar's mode report (the T1's Touch Bar interface; the T2's 8302 keyboard
 * interface) and its display report (the T1's same interface; the T2's
 * 8102 backlight device).
 */
static void
appletb_find_touchbar(appletb_t *atb)
{
	usb_cfg_data_t *cfg = atb->atb_dev_data->dev_curr_cfg;
	uint_t i;

	atb->atb_tb_if = -1;
	atb->atb_disp_if = -1;
	if (cfg == NULL)
		return;
	for (i = 0; i < cfg->cfg_n_if; i++) {
		usb_if_data_t *ifd = &cfg->cfg_if[i];
		usb_if_descr_t *id;
		appletb_field_t mode, disp;
		mblk_t *mp;

		if (ifd->if_n_alt == 0 || ifd->if_alt == NULL)
			continue;
		id = &ifd->if_alt[0].altif_descr;
		if (id->bInterfaceClass != APPLETB_HID_CLASS)
			continue;
		if (appletb_get_rdesc(atb, id->bInterfaceNumber, &mp) != 0) {
			dev_err(atb->atb_dip, CE_NOTE, "!interface %u: no "
			    "report descriptor", id->bInterfaceNumber);
			continue;
		}
		(void) appletb_find_usage(mp->b_rptr, MBLKL(mp),
		    USAGE_GD_KEYBOARD, USAGE_TB_MODE, &mode);
		(void) appletb_find_usage(mp->b_rptr, MBLKL(mp),
		    USAGE_APPLE_APP, USAGE_TB_DISP, &disp);
		dev_err(atb->atb_dip, CE_CONT, "?interface %u: report "
		    "descriptor %lu bytes%s%s\n", id->bInterfaceNumber,
		    (ulong_t)MBLKL(mp), mode.af_found ? ", touch bar mode" : "",
		    disp.af_found ? ", touch bar display" : "");
		if (mode.af_found && atb->atb_tb_if < 0) {
			appletb_field_t keys;

			atb->atb_tb_if = id->bInterfaceNumber;
			atb->atb_mode = mode;
			/* the keys' input report (the modifiers are in it) */
			if (appletb_find_usage(mp->b_rptr, MBLKL(mp),
			    USAGE_GD_KEYBOARD, USAGE_KBD_LCTRL, &keys) &&
			    keys.af_type == REPORT_INPUT)
				atb->atb_kbd.ak_rid = keys.af_rid;
			appletb_layout(mp->b_rptr, MBLKL(mp), &mode,
			    USAGE_TB_MODE, &atb->atb_mode_rep);
		}
		if (disp.af_found && atb->atb_disp_if < 0) {
			atb->atb_disp_if = id->bInterfaceNumber;
			atb->atb_disp = disp;
			appletb_layout(mp->b_rptr, MBLKL(mp), &disp,
			    USAGE_TB_DISP, &atb->atb_disp_rep);
		}
		freemsg(mp);
	}
}

/*
 * One class or vendor SET_REPORT on the default pipe.  One try, as
 * usbhid sends it: no retry after a stall (a stalled endpoint 0 needs an
 * ENDPOINT_RESET that the T2 refuses).  usbhid gives its control URBs no
 * time limit (it unlinks one only when the next request comes 5 s
 * later); the T2 may take long on a Touch Bar display request, so the
 * request gets appletb_ctrl_timeout seconds instead of the host
 * controller's 5 s default, after which applebce cancels it.
 */
int appletb_ctrl_timeout = 30;

static int
appletb_xfer_out(appletb_t *atb, uchar_t bmRequestType, uint16_t wValue,
    int ifno, const uint8_t *data, uint16_t len)
{
	usb_ctrl_req_t *req;
	usb_cr_t cr;
	int rv;

	if ((req = usb_alloc_ctrl_req(atb->atb_dip, len, USB_FLAGS_SLEEP)) ==
	    NULL)
		return (ENOMEM);
	bcopy(data, req->ctrl_data->b_wptr, len);
	req->ctrl_data->b_wptr += len;
	req->ctrl_bmRequestType = bmRequestType;
	req->ctrl_bRequest = HID_REQ_SET_REPORT;
	req->ctrl_wValue = wValue;
	req->ctrl_wIndex = (uint16_t)ifno;
	req->ctrl_wLength = len;
	req->ctrl_timeout = appletb_ctrl_timeout;
	req->ctrl_attributes = USB_ATTRS_AUTOCLEARING;
	rv = usb_pipe_ctrl_xfer(atb->atb_dev_data->dev_default_ph, req,
	    USB_FLAGS_SLEEP);
	cr = req->ctrl_completion_reason;
	usb_free_ctrl_req(req);
	if (rv == USB_SUCCESS)
		return (0);
	dev_err(atb->atb_dip, CE_CONT, "?SET_REPORT 0x%x to interface %d: "
	    "cr %d\n", wValue, ifno, cr);
	return (EIO);
}

/* put `v' into the report buffer (after the id byte) at bit pos */
static void
appletb_setbits(uint8_t *buf, uint_t pos, uint_t size, uint32_t v)
{
	uint_t i;

	for (i = 0; i < size && i < 32; i++) {
		uint_t bit = pos + i;

		if (v & (1U << i))
			buf[bit / 8] |= 1 << (bit % 8);
		else
			buf[bit / 8] &= ~(1 << (bit % 8));
	}
}

/* interrupt OUT: the request is done once queued; free it when it ends */
static void
appletb_out_done(usb_pipe_handle_t ph, usb_intr_req_t *req)
{
	usb_free_intr_req(req);
}

/*
 * An output report as usbhid (Linux) sends it: on the interface's
 * interrupt OUT endpoint when it has one, else a class SET_REPORT on
 * the default pipe.  Feature reports always go on the default pipe.
 */
int
appletb_send_report(appletb_t *atb, int ifno, uint8_t rtype, uint8_t rid,
    const uint8_t *buf, uint16_t len)
{
	usb_intr_req_t *req;

	if (rtype == REPORT_OUTPUT && ifno == atb->atb_own_if &&
	    atb->atb_out_ph != NULL) {
		if ((req = usb_alloc_intr_req(atb->atb_dip, len,
		    USB_FLAGS_SLEEP)) == NULL)
			return (ENOMEM);
		bcopy(buf, req->intr_data->b_wptr, len);
		req->intr_data->b_wptr += len;
		req->intr_len = len;
		req->intr_attributes = USB_ATTRS_AUTOCLEARING;
		req->intr_timeout = 2;
		req->intr_cb = appletb_out_done;
		req->intr_exc_cb = appletb_out_done;
		if (usb_pipe_intr_xfer(atb->atb_out_ph, req, USB_FLAGS_SLEEP) !=
		    USB_SUCCESS) {
			usb_free_intr_req(req);
			return (EIO);
		}
		return (0);
	}
	return (appletb_xfer_out(atb, USB_DEV_REQ_HOST_TO_DEV |
	    USB_DEV_REQ_TYPE_CLASS | USB_DEV_REQ_RCPT_IF,
	    (rtype << 8) | rid, ifno, buf, len));
}

/*
 * A report with one value set (and the T2 display's auxiliary field set
 * to 1); the layout comes from the descriptor.  ENOTSUP when the layout
 * is unknown.
 */
static int
appletb_send_field(appletb_t *atb, int ifno, const appletb_report_t *ar,
    uint32_t v)
{
	uint8_t buf[64];
	uint_t n, hdr = ar->ar_rid != 0 ? 1 : 0;

	n = (ar->ar_bits + 7) / 8;
	if (ar->ar_pos < 0 || n == 0 || hdr + n > sizeof (buf))
		return (ENOTSUP);
	bzero(buf, sizeof (buf));
	buf[0] = ar->ar_rid;
	if (ar->ar_aux >= 0)
		appletb_setbits(buf + hdr, ar->ar_aux, ar->ar_auxsize, 1);
	appletb_setbits(buf + hdr, ar->ar_pos, ar->ar_size, v);
	return (appletb_send_report(atb, ifno, ar->ar_type, ar->ar_rid, buf,
	    hdr + n));
}

/*
 * The mode in force: the setting, or while Fn is held on the internal
 * keyboard the other of function keys and special keys (macOS, Linux
 * hid-appletb-kbd fntoggle).  The Fn state comes from applebce, which
 * sees the internal keyboard's reports (hid keeps that keyboard).
 */
volatile boolean_t appletb_fn_held;
int appletb_fntoggle = 1;

/* applebce's Fn function (from its task queue, applebce's lock held) */
static void
appletb_fn_changed(boolean_t fn)
{
	if (fn == appletb_fn_held)
		return;
	appletb_fn_held = fn;
	if (appletb_fntoggle && (appletb_mode == APPLETB_MODE_FN ||
	    appletb_mode == APPLETB_MODE_SPCL))
		appletb_apply_async();
}

/*
 * applebce_fn_register() of drv/applebce, looked up when a T2 Touch Bar
 * attaches (applebce is its host controller, so it is loaded then); T1
 * Macs have no applebce, so appletb does not link against it.
 */
static ddi_modhandle_t appletb_bce_mod;
typedef void (*appletb_fn_reg_t)(void (*)(boolean_t));
static appletb_fn_reg_t appletb_fn_reg;

static void
appletb_fn_attach(appletb_t *atb)
{
	int err;

	if (appletb_fn_reg == NULL) {
		if ((appletb_bce_mod = ddi_modopen("drv/applebce",
		    KRTLD_MODE_FIRST, &err)) == NULL) {
			dev_err(atb->atb_dip, CE_CONT, "?no applebce: Fn "
			    "does not switch the touch bar\n");
			return;
		}
		appletb_fn_reg = (appletb_fn_reg_t)ddi_modsym(appletb_bce_mod,
		    "applebce_fn_register", &err);
		if (appletb_fn_reg == NULL) {
			dev_err(atb->atb_dip, CE_CONT, "?applebce without "
			    "applebce_fn_register: Fn does not switch the "
			    "touch bar\n");
			(void) ddi_modclose(appletb_bce_mod);
			appletb_bce_mod = NULL;
			return;
		}
	}
	appletb_fn_reg(appletb_fn_changed);
	atb->atb_fn_reg = B_TRUE;
}

static void
appletb_fn_detach(appletb_t *atb)
{
	if (!atb->atb_fn_reg)
		return;
	atb->atb_fn_reg = B_FALSE;
	appletb_fn_reg(NULL);	/* no call after this returns */
	appletb_fn_reg = NULL;
	(void) ddi_modclose(appletb_bce_mod);
	appletb_bce_mod = NULL;
	appletb_fn_held = B_FALSE;
}

int
appletb_effective_mode(void)
{
	int m = appletb_mode;

	if (appletb_fn_held && appletb_fntoggle) {
		if (m == APPLETB_MODE_FN)
			m = APPLETB_MODE_SPCL;
		else if (m == APPLETB_MODE_SPCL)
			m = APPLETB_MODE_FN;
	}
	return (m);
}

/*
 * Set the display and the mode as the settings say; only what differs
 * from what was last sent (force: both, after attach, resume, reconnect).
 * An Fn press or release thus sends one request, the mode, as Linux
 * appletb-kbd does; the display goes only when the brightness changes.
 */
static void
appletb_apply(appletb_t *atb, boolean_t force)
{
	uint8_t disp[APPLETB_DISP_REPORT_LEN];
	uint8_t mode = (uint8_t)appletb_effective_mode();
	uint8_t state;
	int ret;

	switch (appletb_bright) {
	case APPLETB_BRIGHT_OFF:
		state = APPLETB_DISP_OFF;
		break;
	case APPLETB_BRIGHT_DIM:
		state = atb->atb_t2 ? APPLETB_DISP_DIM_T2 : APPLETB_DISP_DIM_T1;
		break;
	default:
		state = APPLETB_DISP_ON;
		break;
	}

	mutex_enter(&atb->atb_lock);
	if (atb->atb_disp_if >= 0 && (force || atb->atb_sent_state != state)) {
		if (atb->atb_t2) {
			ret = appletb_send_field(atb, atb->atb_disp_if,
			    &atb->atb_disp_rep, state);
		} else {
			/* the T1's 11-byte display report */
			bzero(disp, sizeof (disp));
			disp[0] = atb->atb_disp.af_rid;
			disp[1] = 1;
			disp[2] = state;
			ret = appletb_xfer_out(atb, USB_DEV_REQ_HOST_TO_DEV |
			    USB_DEV_REQ_TYPE_CLASS | USB_DEV_REQ_RCPT_IF,
			    (atb->atb_disp.af_type << 8) | atb->atb_disp.af_rid,
			    atb->atb_disp_if, disp, sizeof (disp));
		}
		atb->atb_sent_state = ret == 0 ? state : -1;
		if (ret != 0)
			dev_err(atb->atb_dip, CE_WARN, "!cannot set the touch "
			    "bar display to %u (%d)", state, ret);
	}
	if (atb->atb_tb_if >= 0 && (force || atb->atb_sent_mode != mode)) {
		if (atb->atb_t2) {
			/* the T2: the mode output report, as usbhid sends it */
			ret = appletb_send_field(atb, atb->atb_tb_if,
			    &atb->atb_mode_rep, mode);
		} else {
			/* the T1: a vendor request with the mode byte */
			ret = appletb_xfer_out(atb, USB_DEV_REQ_HOST_TO_DEV |
			    USB_DEV_REQ_TYPE_VENDOR | USB_DEV_REQ_RCPT_DEV,
			    (atb->atb_mode.af_type << 8) | atb->atb_mode.af_rid,
			    atb->atb_tb_if, &mode, 1);
		}
		atb->atb_sent_mode = ret == 0 ? mode : -1;
		if (ret != 0)
			dev_err(atb->atb_dip, CE_WARN, "!cannot set the touch "
			    "bar mode to %d (%d)", mode, ret);
	}
	mutex_exit(&atb->atb_lock);
}

static boolean_t appletb_apply_queued;

/* Every attached instance, after a setting changed */
void
appletb_apply_all(void)
{
	appletb_t *list[APPLETB_MAXINST];
	uint_t i, n = 0;

	mutex_enter(&appletb_glock);
	for (i = 0; i < APPLETB_MAXINST; i++) {
		if (appletb_inst[i] != NULL)
			list[n++] = appletb_inst[i];
	}
	/* detach waits for appletb_glock: the instances stay meanwhile */
	for (i = 0; i < n; i++)
		appletb_apply(list[i], B_FALSE);
	mutex_exit(&appletb_glock);
}

static void
appletb_apply_task(void *arg)
{
	mutex_enter(&appletb_glock);
	appletb_apply_queued = B_FALSE;
	mutex_exit(&appletb_glock);
	appletb_apply_all();
}

/*
 * The settings (appletb_kbd.c's STREAMS code serves /dev/appletb/ctl)
 */
appletb_t *
appletb_from_minor(minor_t m)
{
	return (ddi_get_soft_state(appletb_statep, APPLETB_MINOR_INST(m)));
}

int
appletb_ctl_get(appletb_settings_t *st)
{
	uint_t i;

	bzero(st, sizeof (*st));
	st->ats_vers = APPLETB_SETTINGS_VERS;
	st->ats_mode = appletb_mode;
	st->ats_bright = appletb_bright;
	mutex_enter(&appletb_glock);
	for (i = 0; i < APPLETB_MAXINST; i++) {
		if (appletb_inst[i] == NULL)
			continue;
		if (appletb_inst[i]->atb_tb_if >= 0)
			st->ats_present |= 1;
		if (appletb_inst[i]->atb_disp_if >= 0)
			st->ats_present |= 2;
	}
	mutex_exit(&appletb_glock);
	return (0);
}

int
appletb_ctl_set(const appletb_settings_t *st)
{
	if (st->ats_vers != APPLETB_SETTINGS_VERS ||
	    (st->ats_mode != -1 && (st->ats_mode < APPLETB_MODE_ESC ||
	    st->ats_mode > APPLETB_MODE_OFF)) ||
	    (st->ats_bright != -1 && (st->ats_bright < APPLETB_BRIGHT_OFF ||
	    st->ats_bright > APPLETB_BRIGHT_ON)))
		return (EINVAL);
	if (st->ats_mode != -1)
		appletb_mode = st->ats_mode;
	if (st->ats_bright != -1)
		appletb_bright = st->ats_bright;
	appletb_apply_async();
	return (0);
}

/*
 * Apply the settings from a task: the USB requests may take a while, and
 * the callers are a STREAMS service procedure (ioctl) or a USB callback
 * (Fn).  One pending task does all.
 */
void
appletb_apply_async(void)
{
	mutex_enter(&appletb_glock);
	if (!appletb_apply_queued) {
		appletb_apply_queued = B_TRUE;
		if (taskq_dispatch(system_taskq, appletb_apply_task, NULL,
		    TQ_NOSLEEP) == TASKQID_INVALID)
			appletb_apply_queued = B_FALSE;
	}
	mutex_exit(&appletb_glock);
}

static int
appletb_getinfo(dev_info_t *dip, ddi_info_cmd_t cmd, void *arg,
    void **result)
{
	minor_t m = getminor((dev_t)arg);
	appletb_t *atb;

	switch (cmd) {
	case DDI_INFO_DEVT2DEVINFO:
		if ((atb = appletb_from_minor(m)) == NULL)
			return (DDI_FAILURE);
		*result = atb->atb_dip;
		return (DDI_SUCCESS);
	case DDI_INFO_DEVT2INSTANCE:
		*result = (void *)(uintptr_t)APPLETB_MINOR_INST(m);
		return (DDI_SUCCESS);
	default:
		return (DDI_FAILURE);
	}
}

static int
appletb_reconnect(dev_info_t *dip)
{
	appletb_t *atb = ddi_get_soft_state(appletb_statep,
	    ddi_get_instance(dip));

	if (atb != NULL)
		appletb_apply(atb, B_TRUE);
	return (USB_SUCCESS);
}

static int
appletb_disconnect(dev_info_t *dip)
{
	return (USB_SUCCESS);
}

/*
 * 05ac:1281 is Apple's recovery-mode (DFU) device.  "CPID:8002" in its
 * serial string makes it the T1.  The T1 has no firmware of its own: the
 * Mac's boot firmware loads it (EFI/APPLE/EMBEDDEDOS on the internal disk's
 * EFI partition) at every power-on.  When that is missing, for instance
 * after the partition was recreated, the T1 stays in recovery mode and
 * offers no Touch Bar, camera or light sensor.
 */
#define	APPLETB_VID		0x05ac
#define	APPLETB_PID_RECOVERY	0x1281
#define	APPLETB_PID_T2_KBD	0x8302	/* T2: Touch Bar display + keys */
#define	APPLETB_PID_T2_BL	0x8102	/* T2: Touch Bar backlight */

static boolean_t
appletb_t1_recovery(usb_client_dev_data_t *dd)
{
	usb_dev_descr_t *d = dd->dev_descr;

	return (d != NULL && d->idVendor == APPLETB_VID &&
	    d->idProduct == APPLETB_PID_RECOVERY && dd->dev_serial != NULL &&
	    strstr(dd->dev_serial, "CPID:8002") != NULL);
}

static boolean_t
appletb_is_recovery(usb_client_dev_data_t *dd)
{
	usb_dev_descr_t *d = dd->dev_descr;

	return (d != NULL && d->idVendor == APPLETB_VID &&
	    d->idProduct == APPLETB_PID_RECOVERY);
}

static int
appletb_attach(dev_info_t *dip, ddi_attach_cmd_t cmd)
{
	int instance = ddi_get_instance(dip);
	appletb_t *atb;
	uint_t i;

	switch (cmd) {
	case DDI_ATTACH:
		break;
	case DDI_RESUME:
		if ((atb = ddi_get_soft_state(appletb_statep, instance)) ==
		    NULL)
			return (DDI_FAILURE);
		appletb_apply(atb, B_TRUE);
		return (DDI_SUCCESS);
	default:
		return (DDI_FAILURE);
	}

	if (ddi_soft_state_zalloc(appletb_statep, instance) != DDI_SUCCESS)
		return (DDI_FAILURE);
	atb = ddi_get_soft_state(appletb_statep, instance);
	atb->atb_dip = dip;
	atb->atb_inst = instance;
	atb->atb_tb_if = -1;
	atb->atb_disp_if = -1;
	atb->atb_sent_mode = -1;
	atb->atb_sent_state = -1;

	if (usb_client_attach(dip, USBDRV_VERSION, 0) != USB_SUCCESS) {
		ddi_soft_state_free(appletb_statep, instance);
		return (DDI_FAILURE);
	}
	if (usb_get_dev_data(dip, &atb->atb_dev_data, USB_PARSE_LVL_ALL, 0) !=
	    USB_SUCCESS) {
		usb_client_detach(dip, NULL);
		ddi_soft_state_free(appletb_statep, instance);
		return (DDI_FAILURE);
	}
	/*
	 * A device in recovery mode: nothing to drive.  Say so for the T1
	 * (once per attach attempt), stay silent for any other Apple device
	 * in recovery mode, and do not attach.
	 */
	if (appletb_is_recovery(atb->atb_dev_data)) {
		if (appletb_t1_recovery(atb->atb_dev_data))
			dev_err(dip, CE_WARN, "T1 in recovery mode: Touch Bar "
			    "firmware not running");
		usb_client_detach(dip, atb->atb_dev_data);
		ddi_soft_state_free(appletb_statep, instance);
		return (DDI_FAILURE);
	}

	mutex_init(&atb->atb_lock, NULL, MUTEX_DRIVER,
	    atb->atb_dev_data->dev_iblock_cookie);
	/*
	 * Never auto-detached (as usbhid keeps Linux's Touch Bar devices
	 * open): a detach stops and closes the backlight device's interrupt
	 * pipe and the next attach sends the display again, each costing T2
	 * commands, at any time the module reaper runs.
	 */
	(void) ddi_prop_update_int(DDI_DEV_T_NONE, dip, "ddi-no-autodetach",
	    1);
	atb->atb_own_if = atb->atb_dev_data->dev_curr_if;
	atb->atb_t2 = atb->atb_dev_data->dev_descr != NULL &&
	    atb->atb_dev_data->dev_descr->idVendor == APPLETB_VID &&
	    (atb->atb_dev_data->dev_descr->idProduct == APPLETB_PID_T2_KBD ||
	    atb->atb_dev_data->dev_descr->idProduct == APPLETB_PID_T2_BL);

	/* our interface's interrupt OUT endpoint, for output reports */
	{
		usb_ep_data_t *epo = usb_lookup_ep_data(dip, atb->atb_dev_data,
		    atb->atb_own_if, 0, 0, USB_EP_ATTR_INTR, USB_EP_DIR_OUT);
		usb_pipe_policy_t pol;

		bzero(&pol, sizeof (pol));
		pol.pp_max_async_reqs = 2;
		if (epo != NULL && usb_pipe_open(dip, &epo->ep_descr, &pol,
		    USB_FLAGS_SLEEP, &atb->atb_out_ph) != USB_SUCCESS)
			atb->atb_out_ph = NULL;
		dev_err(dip, CE_CONT, "?interface %d: output reports %s\n",
		    atb->atb_own_if, atb->atb_out_ph != NULL ?
		    "on the interrupt OUT endpoint" : "by SET_REPORT");
	}

	appletb_find_touchbar(atb);
	if (atb->atb_tb_if < 0 && atb->atb_disp_if < 0) {
		dev_err(dip, CE_WARN, "no touch bar interface found");
	} else {
		if (!atb->atb_t2 && atb->atb_tb_if == atb->atb_own_if)
			dev_err(dip, CE_WARN, "bound to the touch bar interface "
			    "itself (%d): its keys do not reach the console; "
			    "the driver alias should name the other HID "
			    "interface", atb->atb_tb_if);
		dev_err(dip, CE_CONT, "?%s touch bar: mode on interface %d "
		    "(report %u type %u, %u bits, field %d/%u), display on "
		    "interface %d (report %u, %u bits, field %d/%u, aux %d)\n",
		    atb->atb_t2 ? "T2" : "T1", atb->atb_tb_if,
		    atb->atb_mode.af_rid, atb->atb_mode.af_type,
		    atb->atb_mode_rep.ar_bits, atb->atb_mode_rep.ar_pos,
		    atb->atb_mode_rep.ar_size, atb->atb_disp_if,
		    atb->atb_disp.af_rid, atb->atb_disp_rep.ar_bits,
		    atb->atb_disp_rep.ar_pos, atb->atb_disp_rep.ar_size,
		    atb->atb_disp_rep.ar_aux);
		appletb_apply(atb, B_TRUE);
	}
	(void) ddi_create_minor_node(dip, "ctl", S_IFCHR,
	    APPLETB_MINOR_CTL(instance), DDI_PSEUDO, 0);
	/* the T2 backlight device: its interrupt IN read, as usbhid does */
	if (atb->atb_t2 && atb->atb_dev_data->dev_descr->idProduct ==
	    APPLETB_PID_T2_BL && appletb_drain_start(atb) != 0)
		dev_err(dip, CE_CONT, "?backlight device: no interrupt IN\n");
	/* the T2 Touch Bar's keys: this driver is their keyboard */
	if (atb->atb_t2 && atb->atb_tb_if >= 0 &&
	    atb->atb_tb_if == atb->atb_own_if &&
	    appletb_kbd_setup(atb) != 0)
		dev_err(dip, CE_WARN, "!touch bar keys: no keyboard node");
	/* the T2 Touch Bar's mode: Fn of the internal keyboard switches it */
	if (atb->atb_t2 && atb->atb_tb_if >= 0)
		appletb_fn_attach(atb);
	mutex_enter(&appletb_glock);
	for (i = 0; i < APPLETB_MAXINST; i++) {
		if (appletb_inst[i] == NULL) {
			appletb_inst[i] = atb;
			break;
		}
	}
	mutex_exit(&appletb_glock);

	if (usb_register_hotplug_cbs(dip, appletb_disconnect,
	    appletb_reconnect) != USB_SUCCESS)
		dev_err(dip, CE_NOTE, "!no reconnect callback");

	ddi_report_dev(dip);
	return (DDI_SUCCESS);
}

static int
appletb_detach(dev_info_t *dip, ddi_detach_cmd_t cmd)
{
	int instance = ddi_get_instance(dip);
	appletb_t *atb = ddi_get_soft_state(appletb_statep, instance);
	uint_t i;

	switch (cmd) {
	case DDI_DETACH:
		break;
	case DDI_SUSPEND:
		return (DDI_SUCCESS);
	default:
		return (DDI_FAILURE);
	}
	if (atb == NULL)
		return (DDI_FAILURE);
	if (appletb_kbd_busy(atb))
		return (DDI_FAILURE);	/* linked under conskbd */
	if (appletb_apply_queued)
		return (DDI_FAILURE);	/* a settings task is pending */

	mutex_enter(&appletb_glock);
	for (i = 0; i < APPLETB_MAXINST; i++) {
		if (appletb_inst[i] == atb)
			appletb_inst[i] = NULL;
	}
	mutex_exit(&appletb_glock);
	appletb_fn_detach(atb);
	ddi_remove_minor_node(dip, NULL);
	if (!atb->atb_kbd.ak_present)
		appletb_drain_stop(atb);
	appletb_kbd_fini(atb);
	if (atb->atb_out_ph != NULL) {
		usb_pipe_close(dip, atb->atb_out_ph, USB_FLAGS_SLEEP, NULL,
		    NULL);
		atb->atb_out_ph = NULL;
	}
	usb_unregister_hotplug_cbs(dip);
	mutex_destroy(&atb->atb_lock);
	usb_client_detach(dip, atb->atb_dev_data);
	ddi_soft_state_free(appletb_statep, instance);
	return (DDI_SUCCESS);
}

static struct cb_ops appletb_cb_ops = {
	.cb_open = nulldev,
	.cb_close = nulldev,
	.cb_strategy = nodev,
	.cb_print = nodev,
	.cb_dump = nodev,
	.cb_read = nodev,
	.cb_write = nodev,
	.cb_ioctl = nodev,
	.cb_devmap = nodev,
	.cb_mmap = nodev,
	.cb_segmap = nodev,
	.cb_chpoll = nochpoll,
	.cb_prop_op = ddi_prop_op,
	.cb_str = &appletb_str_info,
	.cb_flag = D_MP,
	.cb_rev = CB_REV,
	.cb_aread = nodev,
	.cb_awrite = nodev
};

static struct dev_ops appletb_dev_ops = {
	.devo_rev = DEVO_REV,
	.devo_refcnt = 0,
	.devo_getinfo = appletb_getinfo,
	.devo_identify = nulldev,
	.devo_probe = nulldev,
	.devo_attach = appletb_attach,
	.devo_detach = appletb_detach,
	.devo_reset = nodev,
	.devo_cb_ops = &appletb_cb_ops,
	.devo_bus_ops = NULL,
	.devo_power = NULL,
	.devo_quiesce = ddi_quiesce_not_needed
};

static struct modldrv appletb_modldrv = {
	.drv_modops = &mod_driverops,
	.drv_linkinfo = "Apple Touch Bar (T1, T2)",
	.drv_dev_ops = &appletb_dev_ops
};

static struct modlinkage appletb_modlinkage = {
	.ml_rev = MODREV_1,
	.ml_linkage = { &appletb_modldrv, NULL }
};

int
_init(void)
{
	int rv;

	if ((rv = ddi_soft_state_init(&appletb_statep, sizeof (appletb_t),
	    1)) != 0)
		return (rv);
	mutex_init(&appletb_glock, NULL, MUTEX_DRIVER, NULL);
	appletb_kbd_modinit();
	if ((rv = mod_install(&appletb_modlinkage)) != 0) {
		appletb_kbd_modfini();
		mutex_destroy(&appletb_glock);
		ddi_soft_state_fini(&appletb_statep);
	}
	return (rv);
}

int
_fini(void)
{
	int rv;

	if ((rv = mod_remove(&appletb_modlinkage)) == 0) {
		appletb_kbd_modfini();
		mutex_destroy(&appletb_glock);
		ddi_soft_state_fini(&appletb_statep);
	}
	return (rv);
}

int
_info(struct modinfo *modinfop)
{
	return (mod_info(&appletb_modlinkage, modinfop));
}
