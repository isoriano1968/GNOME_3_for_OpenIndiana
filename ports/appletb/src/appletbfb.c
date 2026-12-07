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
 * appletbfb: the Touch Bar of the T2 MacBook Pros (2018-2020) and of the
 * T1 MacBook Pros (2016-2017) as a display that the host draws, and its
 * digitizer.
 *
 * The Touch Bar device behind the T2 (USB 05ac:8302, through applebce)
 * has two configurations.  In the first (the default) it has one HID
 * interface: the T2 draws Esc/F-keys or the media keys itself and sends
 * them as key presses (appletb).  In the second it has two (seen on the
 * MacBookPro16,1): interface 0, a HID digitizer (multitouch, the Touch
 * Bar's surface), and interface 1, a display of class 0x10 (audio/video) with a
 * bulk OUT and a bulk IN endpoint, over which the host sends whole
 * pictures.  Linux drives the second configuration with appletbdrm (a
 * DRM driver, drivers/gpu/drm/tiny/appletbdrm.c, 6.15) and hid-multitouch
 * (MT_CLS_APPLE_TOUCHBAR); the tiny-dfr daemon draws the keys and reads
 * the touches.  This driver is the illumos counterpart of both, as one
 * small character driver with an instance per interface:
 *
 *   display (class 0x10, interface 1): /dev/appletb/display.
 *     At attach, as appletbdrm's probe: GET_INFORMATION (the first
 *     answer may be REDY: read again), SIGNAL_READINESS, CLEAR_DISPLAY.
 *     APPLETBFB_IOC_FLUSH sends one rectangle (appletbdrm's
 *     flush_damage: one bulk OUT transfer, then the UPDATE_COMPLETE
 *     answer with the same timestamp); APPLETBFB_IOC_CLEAR, the last
 *     close and detach clear the bar (appletbdrm's atomic_disable and
 *     shutdown: the picture persists otherwise).  One opener at a time
 *     (a DRM master).
 *   touch (HID, interface 0): /dev/appletb/touch.  The
 *     interrupt IN endpoint is polled from attach on, as usbhid keeps a
 *     bound HID device open; every input report becomes an event record
 *     for read(2)/poll(2), with the report descriptor
 *     (APPLETBFB_IOC_RDESC) for parsing it.  At attach the digitizer's
 *     mode features are set as hid-multitouch's mt_set_modes() does
 *     (input mode 3 = touchpad application, latency normal, surface and
 *     button switch on).  The Fn key's state (applebce_fn_add()) is an
 *     event too: the daemon's Fn layer, as tiny-dfr's.
 *
 * Why not a DRM driver as on Linux: on illumos the T2 devices are USBA
 * clients (applebce is a USBA host controller), while the DRM KMS stack
 * (illumos-drm's linuxkpi) has no USB device model; and a DRM card for a
 * 2170x60 strip would be one more KMS device for Xorg and the session to
 * probe and skip.  The daemon needs exactly a framebuffer, a flush and the
 * touches, which a character device gives without either.
 *
 * Only the second configuration has these interfaces; appletb-display(8)
 * selects it through cfgadm's usb_config (persistent in
 * /etc/usb/config_map.conf), as Linux's tiny-dfr udev rule writes
 * bConfigurationValue 2.  The role follows the interface class, not its
 * number.  That configuration has no keyboard interface: the T2 sends no
 * key presses while the host draws the bar.
 *
 * The protocol encoding is in appletbfb_proto.c (unit tested on the
 * build host); the Linux sources were a hardware description only.
 *
 * The T1 (23512.10): the Apple T1 "iBridge" (USB 05ac:8600) has the same
 * display and digitizer in its second configuration (bConfigurationValue
 * 2, cfgadm configuration index 1), as interfaces 3 (class 0x10, bulk OUT
 * 0x02, bulk IN 0x85) and 2 (the digitizer, interrupt IN 0x83, ten
 * fingers, X 0-32767, Y 0-127, 52-byte reports without a report id, no
 * feature reports), next to the camera (0, 1), a CDC-NCM link (4, 5), the
 * light sensor interface (6, appletb) and the Secure Enclave (7).  As
 * the T1 patch of appletbdrm (github.com/Seborider/mbp-t1-touchbar,
 * tested on a MacBookPro13,2; a hardware description only) the display
 * speaks the T2's protocol with three differences, all taken only when
 * the device is the 8600:
 *   - both bulk endpoints get CLEAR_FEATURE(ENDPOINT_HALT) before the
 *     first GET_INFORMATION (the pipes may be halted or hold a stale
 *     transfer of an earlier configuration);
 *   - every answer is preceded by a 16-byte preamble transfer: an IN
 *     transfer of another length than the expected answer is read over,
 *     up to ATBFB_T1_ATTEMPTS transfers per answer;
 *   - UPDATE_COMPLETE carries the previous frame's timestamp, so it is
 *     not compared.
 * And the panel stays dark until the host replays the wake requests
 * macOS sends (atbfb_t1_activate(), after the display's set-up; which of
 * them are needed is not known, appletbfb_t1_activate selects them).
 * The Fn state comes from atopcase(4D), the T1 Macs' SPI keyboard.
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
#include <sys/file.h>
#include <sys/poll.h>
#include <sys/uio.h>
#include <sys/cred.h>
#include <sys/usb/usba.h>

#include "appletbfb_io.h"
#include "appletbfb_proto.h"
#include "appletb_hid.h"

#define	ATBFB_CLASS_AV		0x10	/* USB_CLASS_AUDIO_VIDEO */
#define	ATBFB_CLASS_HID		3
#define	ATBFB_TIMEOUT		1	/* s, appletbdrm's 1000 ms */

#define	HID_REQ_SET_REPORT	0x09
#define	HID_DESCR_REPORT	0x22

/* Digitizer usages, (page << 16) | usage */
#define	USAGE_DG_TOUCHPAD	0x000d0005
#define	USAGE_DG_TRANSDUCER_IDX	0x000d0038
#define	USAGE_DG_INPUTMODE	0x000d0052
#define	USAGE_DG_SURFACESWITCH	0x000d0057
#define	USAGE_DG_BUTTONSWITCH	0x000d0058
#define	USAGE_DG_LATENCYMODE	0x000d0060

#define	ATBFB_INPUTMODE_TOUCHPAD	3	/* hid-multitouch's value */

#define	ATBFB_ROLE_DISPLAY	1
#define	ATBFB_ROLE_TOUCH	2

#define	ATBFB_NEV		128	/* touch event ring */

#define	ATBFB_VID		0x05ac
#define	ATBFB_PID_T1		0x8600	/* the T1 iBridge */
#define	ATBFB_T1_ATTEMPTS	8	/* IN transfers per answer */
#define	ATBFB_T1_IN_MAX		512	/* a high-speed bulk packet */

/*
 * The T1 wake requests, as macOS sends them (the T1 patch's
 * touchbar-activate, frames 904-909 of a MacBookPro13,2 capture), one bit
 * each, all on by default (/etc/system "set appletbfb:appletbfb_t1_activate
 * = 0x..." to find out which are needed), sent in this order (the order
 * of touchbar-activate, panel power included):
 *   0x1  class request 0x8a (CDC-NCM SET_CRC_MODE, value 0) to the
 *        CDC-NCM control interface (4);
 *   0x2  SET_REPORT feature report 3, 03 02 f4 01 and 11 zero bytes, to
 *        the light sensor interface (6);
 *   0x10 the panel on: the light sensor interface's display report
 *        (usage 0xff120021, feature report 2 on the MacBookPro14,3) as
 *        appletb sends it, { id, 1, 1, 0 ... } (11 bytes);
 *   0x4  SET_FEATURE(DEVICE_REMOTE_WAKEUP) to the device;
 *   0x8  SET_INTERFACE alternate setting 1 of the CDC-NCM data interface
 *        (5).
 * They go at attach and, for those that did not go then, again when the
 * display is opened (23512.11; the drawing daemon opens it once the
 * session runs, every interface's driver has attached by then).  The
 * detach undoes 0x8 and 0x4 (alternate setting 0, CLEAR_FEATURE), as
 * macOS does before sleep.
 */
#define	ATBFB_T1_ACT_CRC	0x1
#define	ATBFB_T1_ACT_REPORT	0x2
#define	ATBFB_T1_ACT_WAKEUP	0x4
#define	ATBFB_T1_ACT_ALT	0x8
#define	ATBFB_T1_ACT_PANEL	0x10
int appletbfb_t1_activate = 0x1f;

#define	CDC_CLASS_COMM		0x02
#define	CDC_SUBCLASS_NCM	0x0d
#define	CDC_CLASS_DATA		0x0a
#define	CDC_REQ_SET_CRC_MODE	0x8a
#define	USAGE_APPLE_APP		0xff120001	/* light sensor interface */
#define	USAGE_TB_DISP		0xff120021	/* its display state */
#define	ATBFB_T1_PANEL_LEN	11		/* appletb's T1 report */
#define	ATBFB_T1_REPORT_ID	3
#define	ATBFB_T1_REPORT_LEN	15

typedef struct atbfb {
	dev_info_t		*fb_dip;
	int			fb_inst;
	int			fb_role;
	usb_client_dev_data_t	*fb_dev_data;
	kmutex_t		fb_lock;
	kcondvar_t		fb_cv;
	boolean_t		fb_open;
	boolean_t		fb_gone;	/* disconnected */
	boolean_t		fb_t1;		/* the T1 iBridge (8600) */
	int			fb_t1_done;	/* wake requests that went */
	int			fb_t1_data_if;	/* CDC-NCM data, -1 none */

	/* display */
	usb_pipe_handle_t	fb_out_ph;
	usb_pipe_handle_t	fb_in_ph;
	boolean_t		fb_busy;	/* a transfer is running */
	uint32_t		fb_dev_w;	/* 2170 */
	uint32_t		fb_dev_h;	/* 60 */
	uint8_t			*fb_row;	/* one row of user pixels */
	size_t			fb_rowlen;

	/* touch */
	usb_ep_descr_t		fb_ep;
	usb_pipe_handle_t	fb_intr_ph;
	uint8_t			*fb_rdesc;
	size_t			fb_rdesc_len;
	uint_t			fb_inlen;
	appletbfb_event_t	*fb_ev;		/* ring of ATBFB_NEV */
	uint_t			fb_ev_head;	/* next to read */
	uint_t			fb_ev_count;
	uint32_t		fb_ev_seq;
	boolean_t		fb_ev_lost;
	struct pollhead		fb_ph;
	uint_t			fb_nlog;
	boolean_t		fb_fn_reg;
} atbfb_t;

static void *atbfb_statep;

/* the touch instance that receives applebce's Fn (one Touch Bar) */
static kmutex_t atbfb_fn_lock;
static atbfb_t *atbfb_fn_inst;

static int atbfb_get_rdesc_if(atbfb_t *, int, mblk_t **);

/* minors: one per instance, named after its role */
#define	ATBFB_MINOR(i)		((minor_t)(i))

/*
 * Bulk transfers on the display interface (one at a time: fb_busy).
 */
/*
 * A bulk OUT request of len bytes, its data block ready for the caller
 * to fill (usb_alloc_bulk_req() sleeps for the memory: a whole frame is
 * 382 KB).
 */
static usb_bulk_req_t *
atbfb_out_req(atbfb_t *fb, size_t len)
{
	return (usb_alloc_bulk_req(fb->fb_dip, len, USB_FLAGS_SLEEP));
}

/* send a filled request (its data's b_wptr moved past the data); frees it */
static int
atbfb_bulk_out(atbfb_t *fb, usb_bulk_req_t *req)
{
	size_t len = MBLKL(req->bulk_data);
	int rv;

	req->bulk_len = len;
	req->bulk_timeout = ATBFB_TIMEOUT;
	req->bulk_attributes = 0;
	rv = usb_pipe_bulk_xfer(fb->fb_out_ph, req, USB_FLAGS_SLEEP);
	if (rv != USB_SUCCESS) {
		dev_err(fb->fb_dip, CE_CONT, "?bulk OUT of %lu bytes: rv %d "
		    "cr %d\n", (ulong_t)len, rv, req->bulk_completion_reason);
		usb_free_bulk_req(req);
		return (EIO);
	}
	usb_free_bulk_req(req);
	return (0);
}

/* one bulk IN transfer of at most len bytes; *mpp holds what came */
static int
atbfb_bulk_in(atbfb_t *fb, size_t len, mblk_t **mpp)
{
	usb_bulk_req_t *req;
	int rv;

	*mpp = NULL;
	/*
	 * The T1 may send a transfer of another length than the answer
	 * (its preamble, a stale answer): room for one whole packet, so a
	 * longer one is read and passed over, not a babble error
	 */
	if (fb->fb_t1)
		len = MAX(len, ATBFB_T1_IN_MAX);
	if ((req = usb_alloc_bulk_req(fb->fb_dip, len, USB_FLAGS_SLEEP)) ==
	    NULL)
		return (ENOMEM);
	req->bulk_len = len;
	req->bulk_timeout = ATBFB_TIMEOUT;
	req->bulk_attributes = USB_ATTRS_SHORT_XFER_OK;
	rv = usb_pipe_bulk_xfer(fb->fb_in_ph, req, USB_FLAGS_SLEEP);
	if (rv != USB_SUCCESS) {
		dev_err(fb->fb_dip, CE_CONT, "?bulk IN of %lu bytes: rv %d "
		    "cr %d\n", (ulong_t)len, rv, req->bulk_completion_reason);
		usb_free_bulk_req(req);
		return (EIO);
	}
	*mpp = req->bulk_data;
	req->bulk_data = NULL;
	usb_free_bulk_req(req);
	if (*mpp == NULL)
		return (EIO);
	return (0);
}

/*
 * appletbdrm_read_response(): an answer of exactly len bytes with message
 * msg; one REDY before it is read over (the device's first answer after
 * the configuration is set).  The T1: transfers of another length (the
 * 16-byte preamble before every answer) are read over too, up to
 * ATBFB_T1_ATTEMPTS transfers in all.  The caller frees *mpp on success.
 */
static int
atbfb_read_response(atbfb_t *fb, size_t len, uint32_t msg, mblk_t **mpp)
{
	boolean_t ready_seen = B_FALSE;
	mblk_t *mp;
	uint32_t got;
	uint_t n = 0;
	int rv;

	for (;;) {
		if ((rv = atbfb_bulk_in(fb, len, &mp)) != 0)
			return (rv);
		n++;
		if (fb->fb_t1 && MBLKL(mp) != len) {
			if (fb->fb_nlog < 6) {
				fb->fb_nlog++;
				dev_err(fb->fb_dip, CE_CONT, "?T1: %lu byte "
				    "transfer read over (answer %lu bytes)\n",
				    (ulong_t)MBLKL(mp), (ulong_t)len);
			}
			freemsg(mp);
			if (n >= ATBFB_T1_ATTEMPTS) {
				dev_err(fb->fb_dip, CE_CONT, "?T1: no answer "
				    "of %lu bytes in %u transfers\n",
				    (ulong_t)len, n);
				return (EBADMSG);
			}
			continue;
		}
		got = atbfb_response_msg(mp->b_rptr, MBLKL(mp));
		if (got == ATBFB_MSG_REDY && !ready_seen) {
			ready_seen = B_TRUE;
			freemsg(mp);
			continue;
		}
		break;
	}
	if (got == ATBFB_MSG_REDY) {
		dev_err(fb->fb_dip, CE_CONT, "?unexpected readiness signal\n");
		freemsg(mp);
		return (EINTR);
	}
	if (MBLKL(mp) != len) {
		dev_err(fb->fb_dip, CE_CONT, "?answer of %lu bytes, expected "
		    "%lu\n", (ulong_t)MBLKL(mp), (ulong_t)len);
		freemsg(mp);
		return (EBADMSG);
	}
	if (got != msg) {
		dev_err(fb->fb_dip, CE_CONT, "?answer 0x%08x, expected "
		    "0x%08x\n", got, msg);
		freemsg(mp);
		return (EIO);
	}
	*mpp = mp;
	return (0);
}

static int
atbfb_send_simple(atbfb_t *fb, uint32_t msg)
{
	usb_bulk_req_t *req;
	mblk_t *mp;

	if ((req = atbfb_out_req(fb, ATBFB_SIMPLE_LEN)) == NULL)
		return (ENOMEM);
	mp = req->bulk_data;
	atbfb_simple_request(mp->b_wptr, msg);
	mp->b_wptr += ATBFB_SIMPLE_LEN;
	return (atbfb_bulk_out(fb, req));
}

/* take and release the display's transfer slot */
static int
atbfb_enter(atbfb_t *fb)
{
	mutex_enter(&fb->fb_lock);
	while (fb->fb_busy) {
		if (cv_wait_sig(&fb->fb_cv, &fb->fb_lock) == 0) {
			mutex_exit(&fb->fb_lock);
			return (EINTR);
		}
	}
	if (fb->fb_gone) {
		mutex_exit(&fb->fb_lock);
		return (ENXIO);
	}
	fb->fb_busy = B_TRUE;
	mutex_exit(&fb->fb_lock);
	return (0);
}

static void
atbfb_exit(atbfb_t *fb)
{
	mutex_enter(&fb->fb_lock);
	fb->fb_busy = B_FALSE;
	cv_broadcast(&fb->fb_cv);
	mutex_exit(&fb->fb_lock);
}

static int
atbfb_clear(atbfb_t *fb)
{
	int rv;

	if ((rv = atbfb_enter(fb)) != 0)
		return (rv);
	rv = atbfb_send_simple(fb, ATBFB_MSG_CLRD);
	atbfb_exit(fb);
	return (rv);
}

/* appletbdrm_flush_damage() for one rectangle */
static int
atbfb_flush(atbfb_t *fb, const appletbfb_flush_t *af, int mode)
{
	uint32_t fbw = fb->fb_dev_h, fbh = fb->fb_dev_w;
	uint64_t ts;
	size_t size;
	usb_bulk_req_t *req;
	mblk_t *mp, *resp;
	uint8_t *dst;
	uint32_t r;
	int rv, e;

	if (af->af_w == 0 || af->af_h == 0 || af->af_x >= fbw ||
	    af->af_y >= fbh || af->af_w > fbw - af->af_x ||
	    af->af_h > fbh - af->af_y || af->af_stride < af->af_w * 4)
		return (EINVAL);
	size = atbfb_update_size(af->af_w, af->af_h);
	if ((rv = atbfb_enter(fb)) != 0)
		return (rv);
	if ((req = atbfb_out_req(fb, size)) == NULL) {
		atbfb_exit(fb);
		return (ENOMEM);
	}
	mp = req->bulk_data;
	ts = (uint64_t)gethrtime();
	atbfb_update_build(mp->b_wptr, size, af->af_x, af->af_y, af->af_w,
	    af->af_h, fb->fb_dev_h, ts);
	dst = atbfb_update_pixels(mp->b_wptr);
	for (r = 0; r < af->af_h; r++) {
		uintptr_t src = (uintptr_t)af->af_pixels +
		    (uintptr_t)r * af->af_stride;

		if (ddi_copyin((void *)src, fb->fb_row, af->af_w * 4,
		    mode) != 0) {
			usb_free_bulk_req(req);
			atbfb_exit(fb);
			return (EFAULT);
		}
		atbfb_xrgb_to_bar(dst, fb->fb_row, af->af_w);
		dst += af->af_w * 3;
	}
	mp->b_wptr += size;
	if ((rv = atbfb_bulk_out(fb, req)) == 0 &&
	    (rv = atbfb_read_response(fb, ATBFB_UPD_RESP_LEN,
	    ATBFB_MSG_UDCL, &resp)) == 0) {
		e = atbfb_check_update(resp->b_rptr, MBLKL(resp), ts);
		/* the T1 answers with the previous frame's timestamp */
		if (fb->fb_t1 && e == ATBFB_E_STAMP)
			e = 0;
		if (e != 0) {
			/* appletbdrm logs it and goes on */
			dev_err(fb->fb_dip, CE_CONT, "?update answer: check "
			    "%d\n", e);
		}
		freemsg(resp);
	}
	atbfb_exit(fb);
	return (rv);
}

/* appletbdrm_probe()'s exchange; fills fb_dev_w/h */
static int
atbfb_display_init(atbfb_t *fb)
{
	usb_ep_data_t *in, *out;
	usb_pipe_policy_t pol;
	mblk_t *mp;
	int rv, e;

	in = usb_lookup_ep_data(fb->fb_dip, fb->fb_dev_data,
	    fb->fb_dev_data->dev_curr_if, 0, 0, USB_EP_ATTR_BULK,
	    USB_EP_DIR_IN);
	out = usb_lookup_ep_data(fb->fb_dip, fb->fb_dev_data,
	    fb->fb_dev_data->dev_curr_if, 0, 0, USB_EP_ATTR_BULK,
	    USB_EP_DIR_OUT);
	if (in == NULL || out == NULL) {
		dev_err(fb->fb_dip, CE_WARN, "display interface without bulk "
		    "endpoints");
		return (ENODEV);
	}
	bzero(&pol, sizeof (pol));
	pol.pp_max_async_reqs = 1;
	if (usb_pipe_open(fb->fb_dip, &out->ep_descr, &pol, USB_FLAGS_SLEEP,
	    &fb->fb_out_ph) != USB_SUCCESS)
		return (EIO);
	if (usb_pipe_open(fb->fb_dip, &in->ep_descr, &pol, USB_FLAGS_SLEEP,
	    &fb->fb_in_ph) != USB_SUCCESS) {
		usb_pipe_close(fb->fb_dip, fb->fb_out_ph, USB_FLAGS_SLEEP,
		    NULL, NULL);
		fb->fb_out_ph = NULL;
		return (EIO);
	}
	/*
	 * The T1: both endpoints out of a halt and back to DATA0 on both
	 * sides before the first transfer (appletbdrm's T1 usb_clear_halt();
	 * the pipes were just opened, so the host's toggles are DATA0 too)
	 */
	if (fb->fb_t1) {
		if (usb_clr_feature(fb->fb_dip, USB_DEV_REQ_RCPT_EP,
		    USB_EP_HALT, out->ep_descr.bEndpointAddress,
		    USB_FLAGS_SLEEP, NULL, NULL) != USB_SUCCESS)
			dev_err(fb->fb_dip, CE_CONT, "?T1: bulk OUT 0x%02x: "
			    "no CLEAR_FEATURE(HALT)\n",
			    out->ep_descr.bEndpointAddress);
		if (usb_clr_feature(fb->fb_dip, USB_DEV_REQ_RCPT_EP,
		    USB_EP_HALT, in->ep_descr.bEndpointAddress,
		    USB_FLAGS_SLEEP, NULL, NULL) != USB_SUCCESS)
			dev_err(fb->fb_dip, CE_CONT, "?T1: bulk IN 0x%02x: "
			    "no CLEAR_FEATURE(HALT)\n",
			    in->ep_descr.bEndpointAddress);
	}
	{
		size_t max = 0;

		if (usb_pipe_get_max_bulk_transfer_size(fb->fb_dip, &max) !=
		    USB_SUCCESS || max < atbfb_update_size(60, 2170)) {
			dev_err(fb->fb_dip, CE_WARN, "host controller bulk "
			    "limit %lu bytes: a whole frame does not fit "
			    "(applebce 23512.5 or later)", (ulong_t)max);
			rv = ENOTSUP;
			goto fail;
		}
	}

	if ((rv = atbfb_send_simple(fb, ATBFB_MSG_GINF)) != 0 ||
	    (rv = atbfb_read_response(fb, ATBFB_INFO_LEN, ATBFB_MSG_GINF,
	    &mp)) != 0) {
		dev_err(fb->fb_dip, CE_WARN, "no display information (%d)",
		    rv);
		goto fail;
	}
	e = atbfb_parse_info(mp->b_rptr, MBLKL(mp), &fb->fb_dev_w,
	    &fb->fb_dev_h);
	freemsg(mp);
	if (e != 0 || fb->fb_dev_w == 0 || fb->fb_dev_h == 0 ||
	    fb->fb_dev_w > 4096 || fb->fb_dev_h > 256) {
		dev_err(fb->fb_dip, CE_WARN, "display information not "
		    "understood (check %d, %ux%u)", e, fb->fb_dev_w,
		    fb->fb_dev_h);
		rv = EINVAL;
		goto fail;
	}
	if ((rv = atbfb_send_simple(fb, ATBFB_MSG_REDY)) != 0) {
		dev_err(fb->fb_dip, CE_WARN, "readiness not signalled (%d)",
		    rv);
		goto fail;
	}
	if ((rv = atbfb_send_simple(fb, ATBFB_MSG_CLRD)) != 0) {
		dev_err(fb->fb_dip, CE_WARN, "display not cleared (%d)", rv);
		goto fail;
	}
	fb->fb_rowlen = (size_t)fb->fb_dev_h * 4;
	fb->fb_row = kmem_alloc(fb->fb_rowlen, KM_SLEEP);
	dev_err(fb->fb_dip, CE_CONT, "?display %ux%u (framebuffer %ux%u)\n",
	    fb->fb_dev_w, fb->fb_dev_h, fb->fb_dev_h, fb->fb_dev_w);
	return (0);
fail:
	usb_pipe_close(fb->fb_dip, fb->fb_in_ph, USB_FLAGS_SLEEP, NULL, NULL);
	usb_pipe_close(fb->fb_dip, fb->fb_out_ph, USB_FLAGS_SLEEP, NULL,
	    NULL);
	fb->fb_in_ph = fb->fb_out_ph = NULL;
	return (rv);
}

/*
 * The T1's wake requests (appletbfb_t1_activate)
 */
static int
atbfb_ctrl_out(atbfb_t *fb, uchar_t type, uchar_t req, uint16_t value,
    uint16_t index, const uint8_t *data, uint16_t len)
{
	usb_ctrl_setup_t setup;
	usb_cr_t cr = USB_CR_OK;
	usb_cb_flags_t cbf;
	mblk_t *mp = NULL;
	int rv;

	if (len > 0) {
		if ((mp = allocb(len, BPRI_HI)) == NULL)
			return (ENOMEM);
		bcopy(data, mp->b_wptr, len);
		mp->b_wptr += len;
	}
	bzero(&setup, sizeof (setup));
	setup.bmRequestType = type;
	setup.bRequest = req;
	setup.wValue = value;
	setup.wIndex = index;
	setup.wLength = len;
	rv = usb_pipe_ctrl_xfer_wait(fb->fb_dev_data->dev_default_ph, &setup,
	    &mp, &cr, &cbf, 0);
	freemsg(mp);
	if (rv != USB_SUCCESS) {
		dev_err(fb->fb_dip, CE_CONT, "?T1: request 0x%02x/0x%02x "
		    "value 0x%x index %u: rv %d cr %d\n", type, req, value,
		    index, rv, cr);
		return (EIO);
	}
	return (0);
}

/*
 * The interfaces of the T1's second configuration that the wake requests
 * go to, by their class (not by number): the CDC-NCM control and data
 * interfaces and the light sensor interface (HID with the display state
 * usage 0xff120021 in application 0xff120001; its first application
 * collection is the sensor page's 0x00200041, so the usage is looked up,
 * as appletb does: 23512.10 took the first application and missed it).
 * -1 where there is none; *panel: the display state field.
 */
static void
atbfb_t1_find(atbfb_t *fb, int *ncm, int *data, int *als,
    appletb_field_t *panel)
{
	usb_cfg_data_t *cfg = fb->fb_dev_data->dev_curr_cfg;
	uint_t i;

	*ncm = *data = *als = -1;
	bzero(panel, sizeof (*panel));
	for (i = 0; i < cfg->cfg_n_if; i++) {
		usb_if_data_t *ifd = &cfg->cfg_if[i];
		usb_if_descr_t *id;
		mblk_t *mp;

		if (ifd->if_n_alt == 0 || ifd->if_alt == NULL)
			continue;
		id = &ifd->if_alt[0].altif_descr;
		if (id->bInterfaceClass == CDC_CLASS_COMM &&
		    id->bInterfaceSubClass == CDC_SUBCLASS_NCM && *ncm < 0)
			*ncm = id->bInterfaceNumber;
		else if (id->bInterfaceClass == CDC_CLASS_DATA &&
		    ifd->if_n_alt > 1 && *data < 0)
			*data = id->bInterfaceNumber;
		else if (id->bInterfaceClass == ATBFB_CLASS_HID && *als < 0 &&
		    atbfb_get_rdesc_if(fb, id->bInterfaceNumber, &mp) == 0) {
			if (appletb_find_usage(mp->b_rptr, MBLKL(mp),
			    USAGE_APPLE_APP, USAGE_TB_DISP, panel))
				*als = id->bInterfaceNumber;
			freemsg(mp);
		}
	}
}

/*
 * As macOS on wake: without these the panel stays dark while frames are
 * sent and answered.  At attach (after the display's set-up) and at open,
 * each time only the requests that have not gone yet; each is tried once
 * per call, a failure is logged and the next one still goes.  The
 * alternate setting is a plain SET_INTERFACE on the default pipe: no
 * driver has the CDC-NCM data interface (usb_set_alt_if() is for the
 * interface's own driver) and none of its endpoints is open, as Linux's
 * activation claims it through usbfs only to send this.
 */
static void
atbfb_t1_activate(atbfb_t *fb)
{
	static const uint8_t report[ATBFB_T1_REPORT_LEN] = {
		ATBFB_T1_REPORT_ID, 0x02, 0xf4, 0x01
	};
	uint8_t panel[ATBFB_T1_PANEL_LEN];
	int want = appletbfb_t1_activate & ~fb->fb_t1_done;
	int ncm, data, als;
	appletb_field_t pf;

	if (want == 0)
		return;
	atbfb_t1_find(fb, &ncm, &data, &als, &pf);
	dev_err(fb->fb_dip, CE_CONT, "?T1: wake requests 0x%x: CDC-NCM %d, "
	    "data %d, light sensor %d (display report %u)\n", want, ncm, data,
	    als, pf.af_rid);
	if ((want & ATBFB_T1_ACT_CRC) && ncm >= 0 &&
	    atbfb_ctrl_out(fb, USB_DEV_REQ_HOST_TO_DEV |
	    USB_DEV_REQ_TYPE_CLASS | USB_DEV_REQ_RCPT_IF,
	    CDC_REQ_SET_CRC_MODE, 0, (uint16_t)ncm, NULL, 0) == 0)
		fb->fb_t1_done |= ATBFB_T1_ACT_CRC;
	if ((want & ATBFB_T1_ACT_REPORT) && als >= 0 &&
	    atbfb_ctrl_out(fb, USB_DEV_REQ_HOST_TO_DEV |
	    USB_DEV_REQ_TYPE_CLASS | USB_DEV_REQ_RCPT_IF,
	    HID_REQ_SET_REPORT, (REPORT_FEATURE << 8) | ATBFB_T1_REPORT_ID,
	    (uint16_t)als, report, sizeof (report)) == 0)
		fb->fb_t1_done |= ATBFB_T1_ACT_REPORT;
	if ((want & ATBFB_T1_ACT_PANEL) && als >= 0 && pf.af_found) {
		bzero(panel, sizeof (panel));
		panel[0] = pf.af_rid;
		panel[1] = 1;
		panel[2] = 1;			/* on */
		if (atbfb_ctrl_out(fb, USB_DEV_REQ_HOST_TO_DEV |
		    USB_DEV_REQ_TYPE_CLASS | USB_DEV_REQ_RCPT_IF,
		    HID_REQ_SET_REPORT, (pf.af_type << 8) | pf.af_rid,
		    (uint16_t)als, panel, sizeof (panel)) == 0)
			fb->fb_t1_done |= ATBFB_T1_ACT_PANEL;
	}
	if ((want & ATBFB_T1_ACT_WAKEUP) &&
	    atbfb_ctrl_out(fb, USB_DEV_REQ_HOST_TO_DEV |
	    USB_DEV_REQ_TYPE_STANDARD | USB_DEV_REQ_RCPT_DEV,
	    USB_REQ_SET_FEATURE, USB_DEV_REMOTE_WAKEUP, 0, NULL, 0) == 0)
		fb->fb_t1_done |= ATBFB_T1_ACT_WAKEUP;
	if ((want & ATBFB_T1_ACT_ALT) && data >= 0 &&
	    atbfb_ctrl_out(fb, USB_DEV_REQ_HOST_TO_DEV |
	    USB_DEV_REQ_TYPE_STANDARD | USB_DEV_REQ_RCPT_IF,
	    USB_REQ_SET_IF, 1, (uint16_t)data, NULL, 0) == 0) {
		fb->fb_t1_done |= ATBFB_T1_ACT_ALT;
		fb->fb_t1_data_if = data;
	}
	dev_err(fb->fb_dip, CE_CONT, "?T1: wake requests sent: 0x%x of 0x%x\n",
	    fb->fb_t1_done, appletbfb_t1_activate);
}

/* macOS's sleep counterpart, at detach: alternate setting 0, no wakeup */
static void
atbfb_t1_deactivate(atbfb_t *fb)
{
	if ((fb->fb_t1_done & ATBFB_T1_ACT_ALT) && fb->fb_t1_data_if >= 0)
		(void) atbfb_ctrl_out(fb, USB_DEV_REQ_HOST_TO_DEV |
		    USB_DEV_REQ_TYPE_STANDARD | USB_DEV_REQ_RCPT_IF,
		    USB_REQ_SET_IF, 0, (uint16_t)fb->fb_t1_data_if, NULL, 0);
	if (fb->fb_t1_done & ATBFB_T1_ACT_WAKEUP)
		(void) atbfb_ctrl_out(fb, USB_DEV_REQ_HOST_TO_DEV |
		    USB_DEV_REQ_TYPE_STANDARD | USB_DEV_REQ_RCPT_DEV,
		    USB_REQ_CLEAR_FEATURE, USB_DEV_REMOTE_WAKEUP, 0, NULL, 0);
	fb->fb_t1_done = 0;
}

/*
 * The touch event ring
 */
static void
atbfb_ev_put(atbfb_t *fb, uint16_t type, const uint8_t *d, size_t len)
{
	appletbfb_event_t *ev;

	ASSERT(MUTEX_HELD(&fb->fb_lock));
	if (fb->fb_ev_count == ATBFB_NEV) {
		/* drop the oldest */
		fb->fb_ev_head = (fb->fb_ev_head + 1) % ATBFB_NEV;
		fb->fb_ev_count--;
		fb->fb_ev_lost = B_TRUE;
	}
	if (fb->fb_ev_lost && type != APPLETBFB_EV_LOST &&
	    fb->fb_ev_count < ATBFB_NEV - 1) {
		fb->fb_ev_lost = B_FALSE;
		atbfb_ev_put(fb, APPLETBFB_EV_LOST, NULL, 0);
	}
	ev = &fb->fb_ev[(fb->fb_ev_head + fb->fb_ev_count) % ATBFB_NEV];
	bzero(ev, sizeof (*ev));
	ev->ae_type = type;
	ev->ae_len = (uint16_t)MIN(len, APPLETBFB_EV_DATA);
	ev->ae_seq = ++fb->fb_ev_seq;
	ev->ae_time = (uint64_t)gethrtime();
	if (d != NULL)
		bcopy(d, ev->ae_data, ev->ae_len);
	fb->fb_ev_count++;
}

static void
atbfb_ev_wake(atbfb_t *fb)
{
	cv_broadcast(&fb->fb_cv);
	mutex_exit(&fb->fb_lock);
	pollwakeup(&fb->fb_ph, POLLIN | POLLRDNORM);
	mutex_enter(&fb->fb_lock);
}

/*
 * The Fn function: applebce's (its task queue, applebce_kp_lock held) on
 * the T2, atopcase's (its soft interrupt, atopcase_fn_lock held) on the T1
 */
static void
atbfb_fn_changed(boolean_t held)
{
	uint8_t v = held ? 1 : 0;
	atbfb_t *fb;

	mutex_enter(&atbfb_fn_lock);
	if ((fb = atbfb_fn_inst) != NULL) {
		mutex_enter(&fb->fb_lock);
		if (fb->fb_open) {
			atbfb_ev_put(fb, APPLETBFB_EV_FN, &v, 1);
			atbfb_ev_wake(fb);
		}
		mutex_exit(&fb->fb_lock);
	}
	mutex_exit(&atbfb_fn_lock);
}

static ddi_modhandle_t atbfb_bce_mod;
typedef int (*atbfb_fn_add_t)(void (*)(boolean_t));
typedef void (*atbfb_fn_rm_t)(void (*)(boolean_t));
static atbfb_fn_rm_t atbfb_fn_rm;

static void
atbfb_fn_attach(atbfb_t *fb)
{
	atbfb_fn_add_t add;
	int err;

	mutex_enter(&atbfb_fn_lock);
	if (atbfb_fn_inst != NULL) {
		mutex_exit(&atbfb_fn_lock);
		return;
	}
	atbfb_fn_inst = fb;
	mutex_exit(&atbfb_fn_lock);

	/*
	 * The internal keyboard's driver: applebce on a T2 Mac, atopcase
	 * (23512.3 and later: atopcase_fn_add()) on a T1 Mac
	 */
	if ((atbfb_bce_mod = ddi_modopen(fb->fb_t1 ? "drv/atopcase" :
	    "drv/applebce", KRTLD_MODE_FIRST, &err)) == NULL)
		goto none;
	add = (atbfb_fn_add_t)ddi_modsym(atbfb_bce_mod, fb->fb_t1 ?
	    "atopcase_fn_add" : "applebce_fn_add", &err);
	atbfb_fn_rm = (atbfb_fn_rm_t)ddi_modsym(atbfb_bce_mod, fb->fb_t1 ?
	    "atopcase_fn_remove" : "applebce_fn_remove", &err);
	if (add == NULL || atbfb_fn_rm == NULL || add(atbfb_fn_changed) != 0) {
		(void) ddi_modclose(atbfb_bce_mod);
		atbfb_bce_mod = NULL;
		atbfb_fn_rm = NULL;
		goto none;
	}
	fb->fb_fn_reg = B_TRUE;
	return;
none:
	dev_err(fb->fb_dip, CE_CONT, "?no Fn listener in %s: no Fn "
	    "events\n", fb->fb_t1 ? "atopcase (23512.3 or later)" :
	    "applebce (23512.5 or later)");
	mutex_enter(&atbfb_fn_lock);
	atbfb_fn_inst = NULL;
	mutex_exit(&atbfb_fn_lock);
}

static void
atbfb_fn_detach(atbfb_t *fb)
{
	if (!fb->fb_fn_reg)
		return;
	atbfb_fn_rm(atbfb_fn_changed);		/* no call after this */
	(void) ddi_modclose(atbfb_bce_mod);
	atbfb_bce_mod = NULL;
	atbfb_fn_rm = NULL;
	fb->fb_fn_reg = B_FALSE;
	mutex_enter(&atbfb_fn_lock);
	atbfb_fn_inst = NULL;
	mutex_exit(&atbfb_fn_lock);
}

static void
atbfb_intr_cb(usb_pipe_handle_t ph, usb_intr_req_t *req)
{
	atbfb_t *fb = (atbfb_t *)req->intr_client_private;
	mblk_t *mp = req->intr_data;
	size_t len = mp != NULL ? MBLKL(mp) : 0;

	if (len > 0) {
		if (fb->fb_nlog < 3) {
			fb->fb_nlog++;
			dev_err(fb->fb_dip, CE_CONT, "?touch report %lu bytes: "
			    "%02x %02x %02x %02x\n", (ulong_t)len,
			    mp->b_rptr[0], len > 1 ? mp->b_rptr[1] : 0,
			    len > 2 ? mp->b_rptr[2] : 0,
			    len > 3 ? mp->b_rptr[3] : 0);
		}
		mutex_enter(&fb->fb_lock);
		if (fb->fb_open) {
			atbfb_ev_put(fb, APPLETBFB_EV_REPORT, mp->b_rptr,
			    len);
			atbfb_ev_wake(fb);
		}
		mutex_exit(&fb->fb_lock);
	}
	usb_free_intr_req(req);
}

static void
atbfb_intr_exc_cb(usb_pipe_handle_t ph, usb_intr_req_t *req)
{
	atbfb_t *fb = (atbfb_t *)req->intr_client_private;

	if (req->intr_completion_reason != USB_CR_STOPPED_POLLING &&
	    req->intr_completion_reason != USB_CR_PIPE_CLOSING)
		dev_err(fb->fb_dip, CE_CONT, "?touch polling stopped (cr "
		    "%d)\n", req->intr_completion_reason);
	usb_free_intr_req(req);
}

/* GET_DESCRIPTOR(report) of HID interface ifno; the caller frees *mpp */
static int
atbfb_get_rdesc_if(atbfb_t *fb, int ifno, mblk_t **mpp)
{
	usb_ctrl_setup_t setup;
	usb_cr_t cr;
	usb_cb_flags_t cbf;
	mblk_t *mp = NULL;

	*mpp = NULL;
	bzero(&setup, sizeof (setup));
	setup.bmRequestType = USB_DEV_REQ_DEV_TO_HOST |
	    USB_DEV_REQ_TYPE_STANDARD | USB_DEV_REQ_RCPT_IF;
	setup.bRequest = USB_REQ_GET_DESCR;
	setup.wValue = HID_DESCR_REPORT << 8;
	setup.wIndex = (uint16_t)ifno;
	setup.wLength = APPLETBFB_RDESC_MAX;
	setup.attrs = USB_ATTRS_SHORT_XFER_OK;
	if (usb_pipe_ctrl_xfer_wait(fb->fb_dev_data->dev_default_ph, &setup,
	    &mp, &cr, &cbf, 0) != USB_SUCCESS || mp == NULL ||
	    MBLKL(mp) == 0) {
		freemsg(mp);
		return (EIO);
	}
	*mpp = mp;
	return (0);
}

/* GET_DESCRIPTOR(report) of our interface */
static int
atbfb_get_rdesc(atbfb_t *fb)
{
	mblk_t *mp;

	if (atbfb_get_rdesc_if(fb, fb->fb_dev_data->dev_curr_if, &mp) != 0)
		return (EIO);
	fb->fb_rdesc_len = MBLKL(mp);
	fb->fb_rdesc = kmem_alloc(fb->fb_rdesc_len, KM_SLEEP);
	bcopy(mp->b_rptr, fb->fb_rdesc, fb->fb_rdesc_len);
	freemsg(mp);
	return (0);
}

/*
 * hid-multitouch's mt_set_modes() at probe: in every feature report the
 * fields input mode (3 for a touchpad application), latency mode
 * (normal, 0), surface switch and button switch (1) get their values and
 * the report is sent with SET_REPORT; other fields of the report are 0,
 * as Linux holds them without a GET_REPORT.  The Touch Bar has no contact
 * maximum feature (hid-multitouch's comment), so none is set.
 */
static void
atbfb_set_modes(atbfb_t *fb)
{
	static const struct {
		uint32_t	usage;
		uint32_t	value;
	} modes[] = {
		{ USAGE_DG_INPUTMODE,		ATBFB_INPUTMODE_TOUCHPAD },
		{ USAGE_DG_LATENCYMODE,		0 },
		{ USAGE_DG_SURFACESWITCH,	1 },
		{ USAGE_DG_BUTTONSWITCH,	1 },
	};
	const uint8_t *d = fb->fb_rdesc;
	size_t dlen = fb->fb_rdesc_len;
	uint_t i, j, k;

	for (i = 0; i < sizeof (modes) / sizeof (modes[0]); i++) {
		appletb_field_t f;
		uint8_t buf[64];
		uint_t bits, size, len;
		int pos;
		usb_ctrl_setup_t setup;
		usb_cr_t cr;
		usb_cb_flags_t cbf;
		mblk_t *mp;
		boolean_t done = B_FALSE;

		if (!appletb_find_usage(d, dlen, 0, modes[i].usage, &f) ||
		    f.af_type != REPORT_FEATURE)
			continue;
		/* one SET_REPORT per report: earlier usages of it handled it */
		for (j = 0; j < i; j++) {
			appletb_field_t g;

			if (appletb_find_usage(d, dlen, 0, modes[j].usage,
			    &g) && g.af_type == REPORT_FEATURE &&
			    g.af_rid == f.af_rid)
				done = B_TRUE;
		}
		if (done)
			continue;
		bits = appletb_report_layout(d, dlen, REPORT_FEATURE, f.af_rid,
		    modes[i].usage, &pos, &size);
		len = (bits + 7) / 8 + (f.af_rid != 0 ? 1 : 0);
		if (len == 0 || len > sizeof (buf))
			continue;
		bzero(buf, sizeof (buf));
		if (f.af_rid != 0)
			buf[0] = f.af_rid;
		for (k = i; k < sizeof (modes) / sizeof (modes[0]); k++) {
			appletb_field_t g;
			uint_t b, gsize;
			int gpos;

			if (!appletb_find_usage(d, dlen, 0, modes[k].usage,
			    &g) || g.af_type != REPORT_FEATURE ||
			    g.af_rid != f.af_rid)
				continue;
			(void) appletb_report_layout(d, dlen, REPORT_FEATURE,
			    f.af_rid, modes[k].usage, &gpos, &gsize);
			if (gpos < 0)
				continue;
			for (b = 0; b < gsize && b < 32; b++) {
				uint_t bit = (uint_t)gpos + b +
				    (f.af_rid != 0 ? 8 : 0);

				if ((modes[k].value >> b) & 1)
					buf[bit / 8] |= 1 << (bit % 8);
			}
		}
		if ((mp = allocb(len, BPRI_HI)) == NULL)
			continue;
		/* with a report id the fields follow its byte (bit 8 on) */
		bcopy(buf, mp->b_wptr, len);
		mp->b_wptr += len;
		bzero(&setup, sizeof (setup));
		setup.bmRequestType = USB_DEV_REQ_HOST_TO_DEV |
		    USB_DEV_REQ_TYPE_CLASS | USB_DEV_REQ_RCPT_IF;
		setup.bRequest = HID_REQ_SET_REPORT;
		setup.wValue = (REPORT_FEATURE << 8) | f.af_rid;
		setup.wIndex = (uint16_t)fb->fb_dev_data->dev_curr_if;
		setup.wLength = (uint16_t)len;
		if (usb_pipe_ctrl_xfer_wait(fb->fb_dev_data->dev_default_ph,
		    &setup, &mp, &cr, &cbf, 0) != USB_SUCCESS)
			dev_err(fb->fb_dip, CE_CONT, "?mode feature report %u: "
			    "cr %d\n", f.af_rid, cr);
		else
			dev_err(fb->fb_dip, CE_CONT, "?mode feature report %u "
			    "set (%u bytes)\n", f.af_rid, len);
		freemsg(mp);
	}
}

static int
atbfb_touch_init(atbfb_t *fb)
{
	usb_ep_data_t *epd;
	usb_pipe_policy_t pol;
	usb_intr_req_t *req;
	appletb_field_t f;

	if (atbfb_get_rdesc(fb) != 0) {
		dev_err(fb->fb_dip, CE_WARN, "digitizer: no report "
		    "descriptor");
		return (EIO);
	}
	/* hid-multitouch's probe test for the Touch Bar */
	if (!appletb_find_usage(fb->fb_rdesc, fb->fb_rdesc_len,
	    USAGE_DG_TOUCHPAD, USAGE_DG_TRANSDUCER_IDX, &f) ||
	    f.af_type != REPORT_INPUT) {
		dev_err(fb->fb_dip, CE_WARN, "HID interface %d (%lu byte "
		    "descriptor) is not the Touch Bar digitizer",
		    fb->fb_dev_data->dev_curr_if, (ulong_t)fb->fb_rdesc_len);
		return (ENODEV);
	}
	fb->fb_inlen = appletb_report_max(fb->fb_rdesc, fb->fb_rdesc_len,
	    REPORT_INPUT);
	if ((epd = usb_lookup_ep_data(fb->fb_dip, fb->fb_dev_data,
	    fb->fb_dev_data->dev_curr_if, 0, 0, USB_EP_ATTR_INTR,
	    USB_EP_DIR_IN)) == NULL) {
		dev_err(fb->fb_dip, CE_WARN, "digitizer without interrupt IN");
		return (ENODEV);
	}
	fb->fb_ep = epd->ep_descr;
	fb->fb_inlen = MAX(fb->fb_inlen, fb->fb_ep.wMaxPacketSize);
	fb->fb_inlen = MIN(fb->fb_inlen, APPLETBFB_EV_DATA);
	fb->fb_ev = kmem_zalloc(sizeof (appletbfb_event_t) * ATBFB_NEV,
	    KM_SLEEP);
	atbfb_set_modes(fb);

	/* polled from now on, as usbhid's open device */
	bzero(&pol, sizeof (pol));
	pol.pp_max_async_reqs = 1;
	if (usb_pipe_open(fb->fb_dip, &fb->fb_ep, &pol, USB_FLAGS_SLEEP,
	    &fb->fb_intr_ph) != USB_SUCCESS)
		return (EIO);
	if ((req = usb_alloc_intr_req(fb->fb_dip, 0, USB_FLAGS_SLEEP)) ==
	    NULL)
		goto fail;
	req->intr_client_private = (usb_opaque_t)fb;
	req->intr_attributes = USB_ATTRS_SHORT_XFER_OK | USB_ATTRS_AUTOCLEARING;
	req->intr_len = fb->fb_inlen;
	req->intr_cb = atbfb_intr_cb;
	req->intr_exc_cb = atbfb_intr_exc_cb;
	if (usb_pipe_intr_xfer(fb->fb_intr_ph, req, USB_FLAGS_SLEEP) !=
	    USB_SUCCESS) {
		usb_free_intr_req(req);
		goto fail;
	}
	atbfb_fn_attach(fb);
	dev_err(fb->fb_dip, CE_CONT, "?digitizer: %lu byte descriptor, "
	    "reports up to %u bytes\n", (ulong_t)fb->fb_rdesc_len,
	    fb->fb_inlen);
	return (0);
fail:
	usb_pipe_close(fb->fb_dip, fb->fb_intr_ph, USB_FLAGS_SLEEP, NULL,
	    NULL);
	fb->fb_intr_ph = NULL;
	return (EIO);
}

/*
 * Character entry points
 */
static atbfb_t *
atbfb_get(dev_t dev)
{
	return (ddi_get_soft_state(atbfb_statep, (int)getminor(dev)));
}

static int
atbfb_open(dev_t *devp, int flag, int otyp, cred_t *cr)
{
	atbfb_t *fb = atbfb_get(*devp);

	if (otyp != OTYP_CHR)
		return (EINVAL);
	if (fb == NULL)
		return (ENXIO);
	mutex_enter(&fb->fb_lock);
	if (fb->fb_gone) {
		mutex_exit(&fb->fb_lock);
		return (ENXIO);
	}
	if (fb->fb_open) {
		mutex_exit(&fb->fb_lock);
		return (EBUSY);			/* one client */
	}
	fb->fb_open = B_TRUE;
	fb->fb_ev_head = fb->fb_ev_count = 0;
	fb->fb_ev_lost = B_FALSE;
	mutex_exit(&fb->fb_lock);
	/* the T1: the wake requests that did not go at attach */
	if (fb->fb_t1 && fb->fb_role == ATBFB_ROLE_DISPLAY &&
	    atbfb_enter(fb) == 0) {
		atbfb_t1_activate(fb);
		atbfb_exit(fb);
	}
	return (0);
}

static int
atbfb_close(dev_t dev, int flag, int otyp, cred_t *cr)
{
	atbfb_t *fb = atbfb_get(dev);

	if (fb == NULL)
		return (ENXIO);
	if (fb->fb_role == ATBFB_ROLE_DISPLAY && !fb->fb_gone)
		(void) atbfb_clear(fb);
	mutex_enter(&fb->fb_lock);
	fb->fb_open = B_FALSE;
	fb->fb_ev_count = 0;
	mutex_exit(&fb->fb_lock);
	return (0);
}

static int
atbfb_read(dev_t dev, struct uio *uio, cred_t *cr)
{
	atbfb_t *fb = atbfb_get(dev);
	appletbfb_event_t ev;
	int rv = 0;
	boolean_t any = B_FALSE;

	if (fb == NULL)
		return (ENXIO);
	if (fb->fb_role != ATBFB_ROLE_TOUCH)
		return (ENOTSUP);
	if (uio->uio_resid < sizeof (ev))
		return (EINVAL);
	mutex_enter(&fb->fb_lock);
	while (fb->fb_ev_count == 0) {
		if (fb->fb_gone) {
			mutex_exit(&fb->fb_lock);
			return (ENXIO);
		}
		if (uio->uio_fmode & (FNDELAY | FNONBLOCK)) {
			mutex_exit(&fb->fb_lock);
			return (EAGAIN);
		}
		if (cv_wait_sig(&fb->fb_cv, &fb->fb_lock) == 0) {
			mutex_exit(&fb->fb_lock);
			return (EINTR);
		}
	}
	while (fb->fb_ev_count > 0 && uio->uio_resid >= sizeof (ev)) {
		ev = fb->fb_ev[fb->fb_ev_head];
		fb->fb_ev_head = (fb->fb_ev_head + 1) % ATBFB_NEV;
		fb->fb_ev_count--;
		mutex_exit(&fb->fb_lock);
		rv = uiomove(&ev, sizeof (ev), UIO_READ, uio);
		mutex_enter(&fb->fb_lock);
		if (rv != 0)
			break;
		any = B_TRUE;
	}
	mutex_exit(&fb->fb_lock);
	return (any ? 0 : rv);
}

static int
atbfb_chpoll(dev_t dev, short events, int anyyet, short *reventsp,
    struct pollhead **phpp)
{
	atbfb_t *fb = atbfb_get(dev);
	short rev = 0;

	if (fb == NULL)
		return (ENXIO);
	mutex_enter(&fb->fb_lock);
	if (fb->fb_role == ATBFB_ROLE_TOUCH && fb->fb_ev_count > 0)
		rev |= events & (POLLIN | POLLRDNORM);
	if (fb->fb_gone)
		rev |= POLLHUP;
	mutex_exit(&fb->fb_lock);
	*reventsp = rev;
	if ((rev == 0 && !anyyet) || (events & POLLET))
		*phpp = &fb->fb_ph;
	return (0);
}

static int
atbfb_ioctl(dev_t dev, int cmd, intptr_t arg, int mode, cred_t *cr,
    int *rvalp)
{
	atbfb_t *fb = atbfb_get(dev);

	if (fb == NULL)
		return (ENXIO);
	switch (cmd) {
	case APPLETBFB_IOC_INFO: {
		appletbfb_info_t ai;

		bzero(&ai, sizeof (ai));
		ai.ai_vers = APPLETBFB_VERS;
		if (fb->fb_role == ATBFB_ROLE_DISPLAY) {
			ai.ai_width = fb->fb_dev_h;
			ai.ai_height = fb->fb_dev_w;
			ai.ai_dev_width = fb->fb_dev_w;
			ai.ai_dev_height = fb->fb_dev_h;
			ai.ai_bpp = ATBFB_BPP;
		}
		if (ddi_copyout(&ai, (void *)arg, sizeof (ai), mode) != 0)
			return (EFAULT);
		return (0);
	}
	case APPLETBFB_IOC_FLUSH: {
		appletbfb_flush_t af;

		if (fb->fb_role != ATBFB_ROLE_DISPLAY)
			return (ENOTTY);
		if (ddi_copyin((void *)arg, &af, sizeof (af), mode) != 0)
			return (EFAULT);
		return (atbfb_flush(fb, &af, mode));
	}
	case APPLETBFB_IOC_CLEAR:
		if (fb->fb_role != ATBFB_ROLE_DISPLAY)
			return (ENOTTY);
		return (atbfb_clear(fb));
	case APPLETBFB_IOC_RDESC: {
		appletbfb_rdesc_t *ar;
		int rv = 0;

		if (fb->fb_role != ATBFB_ROLE_TOUCH)
			return (ENOTTY);
		ar = kmem_zalloc(sizeof (*ar), KM_SLEEP);
		ar->ar_len = (uint32_t)fb->fb_rdesc_len;
		bcopy(fb->fb_rdesc, ar->ar_desc, fb->fb_rdesc_len);
		if (ddi_copyout(ar, (void *)arg, sizeof (*ar), mode) != 0)
			rv = EFAULT;
		kmem_free(ar, sizeof (*ar));
		return (rv);
	}
	default:
		return (ENOTTY);
	}
}

/*
 * Hotplug: the Touch Bar goes with its configuration change or a T2
 * reset; clients see ENXIO/POLLHUP and reopen the new instance.
 */
static int
atbfb_disconnect(dev_info_t *dip)
{
	atbfb_t *fb = ddi_get_soft_state(atbfb_statep, ddi_get_instance(dip));

	if (fb == NULL)
		return (USB_SUCCESS);
	mutex_enter(&fb->fb_lock);
	fb->fb_gone = B_TRUE;
	cv_broadcast(&fb->fb_cv);
	mutex_exit(&fb->fb_lock);
	pollwakeup(&fb->fb_ph, POLLHUP);
	return (USB_SUCCESS);
}

static int
atbfb_reconnect(dev_info_t *dip)
{
	atbfb_t *fb = ddi_get_soft_state(atbfb_statep, ddi_get_instance(dip));

	if (fb == NULL)
		return (USB_SUCCESS);
	mutex_enter(&fb->fb_lock);
	fb->fb_gone = B_FALSE;
	mutex_exit(&fb->fb_lock);
	return (USB_SUCCESS);
}

static void
atbfb_teardown(atbfb_t *fb)
{
	if (fb->fb_intr_ph != NULL) {
		usb_pipe_stop_intr_polling(fb->fb_intr_ph, USB_FLAGS_SLEEP);
		usb_pipe_close(fb->fb_dip, fb->fb_intr_ph, USB_FLAGS_SLEEP,
		    NULL, NULL);
		fb->fb_intr_ph = NULL;
	}
	atbfb_fn_detach(fb);
	if (fb->fb_in_ph != NULL)
		usb_pipe_close(fb->fb_dip, fb->fb_in_ph, USB_FLAGS_SLEEP, NULL,
		    NULL);
	if (fb->fb_out_ph != NULL)
		usb_pipe_close(fb->fb_dip, fb->fb_out_ph, USB_FLAGS_SLEEP,
		    NULL, NULL);
	fb->fb_in_ph = fb->fb_out_ph = NULL;
	if (fb->fb_row != NULL)
		kmem_free(fb->fb_row, fb->fb_rowlen);
	if (fb->fb_rdesc != NULL)
		kmem_free(fb->fb_rdesc, fb->fb_rdesc_len);
	if (fb->fb_ev != NULL)
		kmem_free(fb->fb_ev, sizeof (appletbfb_event_t) * ATBFB_NEV);
	fb->fb_row = NULL;
	fb->fb_rdesc = NULL;
	fb->fb_ev = NULL;
}

static int
atbfb_attach(dev_info_t *dip, ddi_attach_cmd_t cmd)
{
	int instance = ddi_get_instance(dip);
	usb_if_descr_t *id;
	atbfb_t *fb;
	int rv;

	switch (cmd) {
	case DDI_ATTACH:
		break;
	case DDI_RESUME:
		return (DDI_SUCCESS);
	default:
		return (DDI_FAILURE);
	}
	if (ddi_soft_state_zalloc(atbfb_statep, instance) != DDI_SUCCESS)
		return (DDI_FAILURE);
	fb = ddi_get_soft_state(atbfb_statep, instance);
	fb->fb_dip = dip;
	fb->fb_inst = instance;
	if (usb_client_attach(dip, USBDRV_VERSION, 0) != USB_SUCCESS) {
		ddi_soft_state_free(atbfb_statep, instance);
		return (DDI_FAILURE);
	}
	if (usb_get_dev_data(dip, &fb->fb_dev_data, USB_PARSE_LVL_ALL, 0) !=
	    USB_SUCCESS || fb->fb_dev_data->dev_curr_cfg == NULL) {
		usb_client_detach(dip, NULL);
		ddi_soft_state_free(atbfb_statep, instance);
		return (DDI_FAILURE);
	}
	mutex_init(&fb->fb_lock, NULL, MUTEX_DRIVER,
	    fb->fb_dev_data->dev_iblock_cookie);
	cv_init(&fb->fb_cv, NULL, CV_DRIVER, NULL);
	fb->fb_t1 = fb->fb_dev_data->dev_descr != NULL &&
	    fb->fb_dev_data->dev_descr->idVendor == ATBFB_VID &&
	    fb->fb_dev_data->dev_descr->idProduct == ATBFB_PID_T1;
	fb->fb_t1_data_if = -1;

	id = NULL;
	{
		usb_cfg_data_t *cfg = fb->fb_dev_data->dev_curr_cfg;
		uint_t i;

		for (i = 0; i < cfg->cfg_n_if; i++) {
			usb_if_data_t *ifd = &cfg->cfg_if[i];

			if (ifd->if_n_alt > 0 && ifd->if_alt != NULL &&
			    ifd->if_alt[0].altif_descr.bInterfaceNumber ==
			    fb->fb_dev_data->dev_curr_if)
				id = &ifd->if_alt[0].altif_descr;
		}
	}
	if (id != NULL && id->bInterfaceClass == ATBFB_CLASS_AV) {
		fb->fb_role = ATBFB_ROLE_DISPLAY;
		rv = atbfb_display_init(fb);
		if (rv == 0 && fb->fb_t1)
			atbfb_t1_activate(fb);
	} else if (id != NULL && id->bInterfaceClass == ATBFB_CLASS_HID) {
		fb->fb_role = ATBFB_ROLE_TOUCH;
		rv = atbfb_touch_init(fb);
	} else {
		dev_err(dip, CE_WARN, "interface %d of class 0x%x: neither "
		    "the Touch Bar display nor its digitizer",
		    fb->fb_dev_data->dev_curr_if,
		    id != NULL ? id->bInterfaceClass : 0);
		rv = ENODEV;
	}
	if (rv != 0 || ddi_create_minor_node(dip,
	    fb->fb_role == ATBFB_ROLE_DISPLAY ? "display" : "touch", S_IFCHR,
	    ATBFB_MINOR(instance), DDI_PSEUDO, 0) != DDI_SUCCESS) {
		if (fb->fb_t1_done != 0)
			atbfb_t1_deactivate(fb);
		atbfb_teardown(fb);
		cv_destroy(&fb->fb_cv);
		mutex_destroy(&fb->fb_lock);
		usb_client_detach(dip, fb->fb_dev_data);
		ddi_soft_state_free(atbfb_statep, instance);
		return (DDI_FAILURE);
	}
	if (usb_register_hotplug_cbs(dip, atbfb_disconnect,
	    atbfb_reconnect) != USB_SUCCESS)
		dev_err(dip, CE_NOTE, "!no hotplug callbacks");
	ddi_report_dev(dip);
	return (DDI_SUCCESS);
}

static int
atbfb_detach(dev_info_t *dip, ddi_detach_cmd_t cmd)
{
	int instance = ddi_get_instance(dip);
	atbfb_t *fb = ddi_get_soft_state(atbfb_statep, instance);

	switch (cmd) {
	case DDI_DETACH:
		break;
	case DDI_SUSPEND:
		return (DDI_SUCCESS);
	default:
		return (DDI_FAILURE);
	}
	if (fb == NULL)
		return (DDI_FAILURE);
	mutex_enter(&fb->fb_lock);
	if (fb->fb_open) {
		mutex_exit(&fb->fb_lock);
		return (DDI_FAILURE);
	}
	mutex_exit(&fb->fb_lock);
	/* appletbdrm's shutdown: the picture would persist */
	if (fb->fb_role == ATBFB_ROLE_DISPLAY && !fb->fb_gone) {
		(void) atbfb_clear(fb);
		if (fb->fb_t1_done != 0)
			atbfb_t1_deactivate(fb);
	}
	usb_unregister_hotplug_cbs(dip);
	ddi_remove_minor_node(dip, NULL);
	atbfb_teardown(fb);
	cv_destroy(&fb->fb_cv);
	mutex_destroy(&fb->fb_lock);
	usb_client_detach(dip, fb->fb_dev_data);
	ddi_soft_state_free(atbfb_statep, instance);
	return (DDI_SUCCESS);
}

static int
atbfb_getinfo(dev_info_t *dip, ddi_info_cmd_t cmd, void *arg, void **resp)
{
	atbfb_t *fb;

	switch (cmd) {
	case DDI_INFO_DEVT2DEVINFO:
		fb = atbfb_get((dev_t)arg);
		if (fb == NULL)
			return (DDI_FAILURE);
		*resp = fb->fb_dip;
		return (DDI_SUCCESS);
	case DDI_INFO_DEVT2INSTANCE:
		*resp = (void *)(uintptr_t)getminor((dev_t)arg);
		return (DDI_SUCCESS);
	default:
		return (DDI_FAILURE);
	}
}

static struct cb_ops atbfb_cb_ops = {
	.cb_open = atbfb_open,
	.cb_close = atbfb_close,
	.cb_strategy = nodev,
	.cb_print = nodev,
	.cb_dump = nodev,
	.cb_read = atbfb_read,
	.cb_write = nodev,
	.cb_ioctl = atbfb_ioctl,
	.cb_devmap = nodev,
	.cb_mmap = nodev,
	.cb_segmap = nodev,
	.cb_chpoll = atbfb_chpoll,
	.cb_prop_op = ddi_prop_op,
	.cb_str = NULL,
	.cb_flag = D_MP,
	.cb_rev = CB_REV,
	.cb_aread = nodev,
	.cb_awrite = nodev
};

static struct dev_ops atbfb_dev_ops = {
	.devo_rev = DEVO_REV,
	.devo_refcnt = 0,
	.devo_getinfo = atbfb_getinfo,
	.devo_identify = nulldev,
	.devo_probe = nulldev,
	.devo_attach = atbfb_attach,
	.devo_detach = atbfb_detach,
	.devo_reset = nodev,
	.devo_cb_ops = &atbfb_cb_ops,
	.devo_bus_ops = NULL,
	.devo_power = NULL,
	.devo_quiesce = ddi_quiesce_not_needed
};

static struct modldrv atbfb_modldrv = {
	.drv_modops = &mod_driverops,
	.drv_linkinfo = "Apple Touch Bar display (T1, T2)",
	.drv_dev_ops = &atbfb_dev_ops
};

static struct modlinkage atbfb_modlinkage = {
	.ml_rev = MODREV_1,
	.ml_linkage = { &atbfb_modldrv, NULL }
};

int
_init(void)
{
	int rv;

	if ((rv = ddi_soft_state_init(&atbfb_statep, sizeof (atbfb_t), 1)) !=
	    0)
		return (rv);
	mutex_init(&atbfb_fn_lock, NULL, MUTEX_DRIVER, NULL);
	if ((rv = mod_install(&atbfb_modlinkage)) != 0) {
		mutex_destroy(&atbfb_fn_lock);
		ddi_soft_state_fini(&atbfb_statep);
	}
	return (rv);
}

int
_fini(void)
{
	int rv;

	if ((rv = mod_remove(&atbfb_modlinkage)) == 0) {
		mutex_destroy(&atbfb_fn_lock);
		ddi_soft_state_fini(&atbfb_statep);
	}
	return (rv);
}

int
_info(struct modinfo *modinfop)
{
	return (mod_info(&atbfb_modlinkage, modinfop));
}
