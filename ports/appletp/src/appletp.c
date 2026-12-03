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
 * appletp: the internal trackpad of the T2 Macs (2018-2020 MacBook Pro and
 * Air), a USB device behind the T2's virtual host controller (applebce),
 * as a multitouch trackpad.
 *
 * The trackpad is interface 2 (the boot mouse) of the internal keyboard
 * device (05ac:0340 on the MacBookPro16,1).  Left alone it is a plain HID
 * mouse (hid + usbms: motion and the click, nothing more).  A SET_REPORT
 * of feature report 2 with 02 01 switches it to multitouch mode, as the
 * reference drivers do (Linux hid-magicmouse, T2 support; the protocol is
 * the one FreeBSD's bcm5974/wsp calls type 4): input report 2 then
 * carries the HID mouse part (8 bytes), a 38-byte header (the click at
 * byte 31 of the report) and one 30-byte record per contact from byte 46
 * (absolute X and Y with Y upwards, touch area, pressure).  These are the
 * same finger records as the 2015-2017 MacBooks' SPI trackpad, so the
 * gestures are those of our atopcase(4D) driver (ports/atopcase,
 * atopcase_tpad.c, same author), taken over here:
 *
 *   one finger moving          pointer motion
 *   two fingers moving         vertical and horizontal wheel (scrolling)
 *   tap (short, no movement)   left click; two-finger tap right click,
 *                              three-finger tap middle click
 *   click with two fingers     right click
 *   click, move another finger drag: the finger moving most moves
 *
 * The result goes to Xorg as a relative VUID mouse (the events usbms
 * gives) on /dev/appletp/mouse, read with the mouse driver, Protocol
 * "VUID" (an xorg.conf.d snippet in the package); the trackpad is polled
 * only while that node is open.  Settings: the appletp_tp_* variables
 * (appletp.conf / mdb); no protocol code of the reference drivers is used.
 */

#include <sys/types.h>
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/stream.h>
#include <sys/strsun.h>
#include <sys/stropts.h>
#include <sys/kmem.h>
#include <sys/conf.h>
#include <sys/modctl.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/time.h>
#include <sys/vuid_event.h>
#include <sys/vuid_wheel.h>
#include <sys/msio.h>
#include <sys/sysmacros.h>
#include <sys/policy.h>
#define	USBDRV_MAJOR_VER	2
#define	USBDRV_MINOR_VER	0
#include <sys/usb/usba.h>
#include "appletp_io.h"
#include "applebce.h"

/* minors: the mouse and the settings node, per instance */
#define	TP_MINOR_MOUSE(i)	((minor_t)(i) << 1)
#define	TP_MINOR_CTL(i)		(((minor_t)(i) << 1) | 1)
#define	TP_MINOR_INST(m)	((int)((m) >> 1))

static int appletp_ctl_marker;

#define	TP_MODE_RID		0x02	/* feature report: 02 01 multitouch */
#define	TP_REPORT_ID		0x02	/* input report, both modes */
#define	TP_FRAME_MAX		1024	/* bytes asked per interrupt transfer */
#define	TP_MOUSE_LEN		8	/* the HID mouse part */
#define	TP_BUTTON		31	/* clicked, in multitouch mode */
#define	TP_HDR			46	/* mouse part + vendor header */
#define	TP_FINGER_SIZE		30
#define	TP_F_X			4	/* in a finger record */
#define	TP_F_Y			6
#define	TP_F_MAJOR		18	/* touch area, major axis */
#define	TP_MAX			10
#define	TP_NBUTTONS		3

#define	HID_REQ_SET_REPORT	0x09
#define	HID_REQ_SET_PROTOCOL	0x0b
#define	HID_FEATURE_REPORT	3

typedef struct appletp {
	dev_info_t		*tp_dip;
	int			tp_inst;
	usb_client_dev_data_t	*tp_dev_data;
	usb_ep_descr_t		tp_ep;
	uint_t			tp_ifno;
	usb_pipe_handle_t	tp_ph;		/* interrupt IN, while open */
	ddi_taskq_t		*tp_tq;		/* polling restarts */

	kmutex_t		tp_lock;
	boolean_t		tp_open;
	boolean_t		tp_closing;
	queue_t			*tp_rq;
	int			tp_format;	/* VUID_NATIVE/FIRM_EVENT */
	ushort_t		tp_vuidaddr;
	boolean_t		tp_wheel_enabled;
	boolean_t		tp_mt;		/* multitouch mode is on */
	uint_t			tp_buttons;	/* mouse mode: last state */
	uint_t			tp_nlog;	/* reports logged since open */

	/* multitouch gestures, as atopcase_tpad.c */
	uint_t			tp_nprev;	/* contacts in the last frame */
	int32_t			tp_px[TP_MAX];
	int32_t			tp_py[TP_MAX];
	int32_t			tp_remx, tp_remy;	/* pointer remainders */
	int32_t			tp_scrx, tp_scry;	/* scroll accumulators */
	hrtime_t		tp_settle;	/* no motion before this */
	hrtime_t		tp_touch_start;
	uint_t			tp_touch_maxf;
	int32_t			tp_touch_dist;	/* furthest from the start */
	int32_t			tp_touch_x0, tp_touch_y0;
	boolean_t		tp_touch_clicked;
	boolean_t		tp_touch_dwt;	/* typing: no motion, scroll */
	boolean_t		tp_touch_typed;	/* began while typing: no tap */
	uint64_t		tp_kb_seq;	/* last key press looked at */
	hrtime_t		tp_kb_until;	/* typing until then */
	hrtime_t		tp_kb_last;	/* the last typing key press */
	int32_t			tp_touch_major;	/* widest contact (log) */
	boolean_t		tp_btn_down;	/* the pad is pressed */
	ushort_t		tp_click_vuid;	/* MS_* of that press */
	timeout_id_t		tp_tap_tid;	/* the tap's release, later */
	ushort_t		tp_tap_vuid;
} appletp_t;

static void *appletp_state;

/*
 * Settings, as atopcase's (atopcase_tp_*).  The T2 trackpads have the
 * same resolution in X and Y (the 16,1's: about 96 raw units per mm), so
 * one divisor serves both axes.
 */
int appletp_tp_mt = 1;			/* switch to multitouch mode */
int appletp_tp_tap = 1;
int appletp_tp_natural = 1;
int appletp_tp_twofinger = 1;
int appletp_tp_speed = 5;		/* 1-10 */
int appletp_tp_scroll_speed = 5;	/* 1-10 */
/*
 * Palm: a contact wider (touch_major, raw) than the threshold is no
 * finger.  appletp_tp_palm 0 off, 1 on with appletp_tp_palm_major, more
 * than 1 the threshold itself (the Mac Input setting).
 */
int appletp_tp_palm = 0;
int appletp_tp_palm_major = 2000;	/* NOT calibrated for the T2 pads */
/*
 * Calibration: the next appletp_palm_log touches are logged when they
 * end (contacts, widest touch_major, where they began, how long), to find
 * the thresholds for fingers, thumbs and palms on this pad:
 *   echo "appletp_palm_log/W 0t40" | mdb -kw
 */
int appletp_palm_log = 0;
int appletp_tp_horiz = 1;
int appletp_tp_tap_ms = 250;
int appletp_tp_tap_move = 350;		/* raw units from the start */
int appletp_tp_bottom = 1600;		/* resting-thumb strip: raw Y below */
int appletp_tp_2f_dist = 4500;		/* two-finger click: max distance */
int appletp_tp_settle_ms = 60;		/* after the finger count changes */
int appletp_tp_click_ms = 150;		/* no motion after a press/release */
int appletp_tp_jump = 1000;		/* more in one frame: a mismatch */
int appletp_tp_tap_up_ms = 30;		/* a tap's release, this much later */
int appletp_tp_per = 40;		/* raw units x speed per pixel */
int appletp_debug = 0;
/*
 * Disable while typing, as libinput's dwt (evdev-mt-touchpad.c,
 * tp_keyboard_event and tp_palm_detect_dwt).  The key presses come from
 * applebce, which sees the internal keyboard's reports whoever drives it.
 * Typing is a press of a typewriter key (letters, digits, punctuation,
 * space, Enter, Backspace; not Esc, Tab, Caps Lock, F-keys, arrows, the
 * keypad or modifiers).  The first one starts typing for
 * appletp_tp_dwt_first_ms (200 ms), unless Ctrl, Alt or Cmd is down (a
 * shortcut: Cmd+click, Ctrl+scroll work); each further one within that
 * time keeps it on for appletp_tp_dwt_ms (500 ms, the dwt setting).  A
 * key held down never counts (USB reports a key once when it goes down,
 * no repeat), and neither does a press while another key has been down
 * for appletp_tp_dwt_hold_ms (a game: W held, Space or D pressed).
 * Only a touch that begins while typing is ignored (no motion, scrolling
 * or tap): a finger already on the pad goes on moving the pointer whatever
 * the keys do.  That touch moves again once typing ends if it began after
 * the last key press (a finger put down to point), else (a palm resting
 * while typing) only after it is lifted.  A click of the pad itself always
 * counts.  appletp_tp_dwt_ms 0 = off.
 */
int appletp_tp_dwt_ms = 500;
int appletp_tp_dwt_first_ms = 200;
int appletp_tp_dwt_hold_ms = 200;

/* HID keyboard usages (page 7) that are typing, as libinput's set */
static boolean_t
appletp_typing_key(uint8_t u)
{
	/* a-z, 1-0, Enter, Backspace, Space, - = [ ] \ # ; ' ` , . / */
	return (u >= 0x04 && u <= 0x38 && u != 0x29 /* Esc */ &&
	    u != 0x2b /* Tab */);
}

/* Ctrl, Alt and GUI (Cmd) of the modifier byte; Shift is typing */
#define	TP_KB_SHORTCUT_MODS	0xdd

/* the new key presses into the typing state; typing at now? */
static boolean_t
appletp_typing(appletp_t *sc, hrtime_t now)
{
	applebce_keypress_t kp[APPLEBCE_KP_RING];
	uint_t n, i;

	if (appletp_tp_dwt_ms <= 0)
		return (B_FALSE);
	n = applebce_keypress_get(sc->tp_kb_seq, kp, APPLEBCE_KP_RING);
	for (i = 0; i < n; i++) {
		hrtime_t t = kp[i].akp_time;

		sc->tp_kb_seq = kp[i].akp_seq;
		if (!appletp_typing_key(kp[i].akp_usage))
			continue;
		if (kp[i].akp_held != 0 &&
		    t - kp[i].akp_held >= MSEC2NSEC(appletp_tp_dwt_hold_ms))
			continue;
		if (t >= sc->tp_kb_until) {
			/* the first key: not with a shortcut modifier */
			if (kp[i].akp_mods & TP_KB_SHORTCUT_MODS)
				continue;
			sc->tp_kb_until = t + MSEC2NSEC(MIN(
			    appletp_tp_dwt_first_ms, appletp_tp_dwt_ms));
		} else {
			sc->tp_kb_until = t + MSEC2NSEC(appletp_tp_dwt_ms);
		}
		sc->tp_kb_last = t;
	}
	return (now < sc->tp_kb_until);
}

#define	MT_LE16(p)	((int32_t)(int16_t)((p)[0] | ((p)[1] << 8)))

/*
 * The trackpad's mode: feature report 2, 02 01 multitouch, 02 00 mouse.
 * Kernel thread context.
 */
static int
appletp_set_mode(appletp_t *sc, boolean_t mt)
{
	usb_ctrl_setup_t setup;
	usb_cr_t cr;
	usb_cb_flags_t cbf;
	mblk_t *mp;
	int ret;

	/* report protocol (hid may have left the boot protocol set) */
	bzero(&setup, sizeof (setup));
	setup.bmRequestType = USB_DEV_REQ_HOST_TO_DEV | USB_DEV_REQ_TYPE_CLASS |
	    USB_DEV_REQ_RCPT_IF;
	setup.bRequest = HID_REQ_SET_PROTOCOL;
	setup.wValue = 1;
	setup.wIndex = sc->tp_ifno;
	(void) usb_pipe_ctrl_xfer_wait(sc->tp_dev_data->dev_default_ph, &setup,
	    NULL, &cr, &cbf, 0);

	if ((mp = allocb(2, BPRI_HI)) == NULL)
		return (ENOMEM);
	*mp->b_wptr++ = TP_MODE_RID;
	*mp->b_wptr++ = mt ? 0x01 : 0x00;
	bzero(&setup, sizeof (setup));
	setup.bmRequestType = USB_DEV_REQ_HOST_TO_DEV | USB_DEV_REQ_TYPE_CLASS |
	    USB_DEV_REQ_RCPT_IF;
	setup.bRequest = HID_REQ_SET_REPORT;
	setup.wValue = (HID_FEATURE_REPORT << 8) | TP_MODE_RID;
	setup.wIndex = sc->tp_ifno;
	setup.wLength = 2;
	ret = usb_pipe_ctrl_xfer_wait(sc->tp_dev_data->dev_default_ph, &setup,
	    &mp, &cr, &cbf, 0);
	freemsg(mp);
	if (ret != USB_SUCCESS) {
		dev_err(sc->tp_dip, CE_NOTE, "!cannot switch to %s mode (cr %d)",
		    mt ? "multitouch" : "mouse", cr);
		return (EIO);
	}
	mutex_enter(&sc->tp_lock);
	sc->tp_mt = mt;
	sc->tp_nprev = 0;
	sc->tp_btn_down = B_FALSE;
	sc->tp_buttons = 0;
	mutex_exit(&sc->tp_lock);
	dev_err(sc->tp_dip, CE_CONT, "?%s mode\n", mt ? "multitouch" :
	    "mouse");
	return (0);
}

/*
 * VUID events
 */
static mblk_t *
appletp_event(mblk_t *chain, ushort_t id, uchar_t pair_type, uchar_t pair,
    int value)
{
	mblk_t *mp;
	Firm_event *fe;

	if ((mp = allocb(sizeof (Firm_event), BPRI_HI)) == NULL)
		return (chain);
	fe = (Firm_event *)mp->b_wptr;
	fe->id = id;
	fe->pair_type = pair_type;
	fe->pair = pair;
	fe->value = value;
	uniqtime32(&fe->time);
	mp->b_wptr += sizeof (Firm_event);
	if (chain != NULL)
		linkb(chain, mp);
	return (chain != NULL ? chain : mp);
}

static mblk_t *
appletp_button(appletp_t *sc, mblk_t *chain, ushort_t ms, int down)
{
	return (appletp_event(chain,
	    vuid_id_addr(sc->tp_vuidaddr) | vuid_id_offset(ms),
	    FE_PAIR_NONE, 0, down));
}

static mblk_t *
appletp_motion(appletp_t *sc, mblk_t *chain, int mx, int my)
{
	/* VUID Y is positive upwards */
	if (mx != 0)
		chain = appletp_event(chain, vuid_id_addr(sc->tp_vuidaddr) |
		    vuid_id_offset(LOC_X_DELTA), FE_PAIR_ABSOLUTE,
		    (uchar_t)LOC_X_ABSOLUTE, mx);
	if (my != 0)
		chain = appletp_event(chain, vuid_id_addr(sc->tp_vuidaddr) |
		    vuid_id_offset(LOC_Y_DELTA), FE_PAIR_ABSOLUTE,
		    (uchar_t)LOC_Y_ABSOLUTE, my);
	return (chain);
}

static mblk_t *
appletp_wheel(appletp_t *sc, mblk_t *chain, int which, int value)
{
	if (!sc->tp_wheel_enabled)
		return (chain);
	return (appletp_event(chain,
	    vuid_id_addr(vuid_first(VUID_WHEEL)) | vuid_id_offset(which),
	    FE_PAIR_NONE, 0, value));
}

/* One message per event, as usbms sends them; tp_lock held */
static void
appletp_send(appletp_t *sc, mblk_t *chain)
{
	mblk_t *mp, *next;

	for (mp = chain; mp != NULL; mp = next) {
		next = mp->b_cont;
		mp->b_cont = NULL;
		if (sc->tp_rq != NULL && canputnext(sc->tp_rq))
			putnext(sc->tp_rq, mp);
		else
			freemsg(mp);
	}
}

/* timeout(9F): the release of a tap */
static void
appletp_tap_up(void *arg)
{
	appletp_t *sc = arg;

	mutex_enter(&sc->tp_lock);
	sc->tp_tap_tid = 0;
	if (sc->tp_open)
		appletp_send(sc, appletp_button(sc, NULL, sc->tp_tap_vuid, 0));
	mutex_exit(&sc->tp_lock);
}

/* Raw units to whole steps, keeping the remainder */
static int
appletp_steps(int32_t *acc, int32_t add, int32_t per)
{
	int n;

	*acc += add;
	n = *acc / per;
	*acc -= n * per;
	return (n);
}

/* Mouse mode (the switch failed or is off): the HID mouse part */
static void
appletp_mouse_report(appletp_t *sc, const uint8_t *rep, size_t len)
{
	static const ushort_t vuid[TP_NBUTTONS] = {
		MS_LEFT, MS_RIGHT, MS_MIDDLE
	};
	mblk_t *chain = NULL;
	uint_t buttons, i;

	if (len < 4)
		return;
	buttons = rep[1] & 0x7;
	mutex_enter(&sc->tp_lock);
	if (!sc->tp_open || sc->tp_format != VUID_FIRM_EVENT) {
		sc->tp_buttons = buttons;
		mutex_exit(&sc->tp_lock);
		return;
	}
	for (i = 0; i < TP_NBUTTONS; i++) {
		uint_t bit = 1U << i;

		if (((buttons ^ sc->tp_buttons) & bit) != 0)
			chain = appletp_button(sc, chain, vuid[i],
			    (buttons & bit) != 0);
	}
	sc->tp_buttons = buttons;
	/* HID Y is downwards */
	chain = appletp_motion(sc, chain, (int8_t)rep[2], -(int8_t)rep[3]);
	appletp_send(sc, chain);
	mutex_exit(&sc->tp_lock);
}

/* A multitouch frame: the gestures of atopcase_mt_report() */
static void
appletp_mt_report(appletp_t *sc, const uint8_t *rep, size_t len)
{
	int32_t x[TP_MAX], y[TP_MAX], dx[TP_MAX], dy[TP_MAX];
	int32_t mx, my, best, d;
	uint_t i, j, n = 0, nrec, pick;
	boolean_t btn, matched, typing;
	hrtime_t now = gethrtime();
	mblk_t *chain = NULL;
	int spd, sspd, per, steps;
	int32_t fmajor = 0;

	nrec = (len - TP_HDR) / TP_FINGER_SIZE;
	for (i = 0; i < nrec && n < TP_MAX; i++) {
		const uint8_t *f = rep + TP_HDR + i * TP_FINGER_SIZE;
		int32_t major = MT_LE16(f + TP_F_MAJOR);

		if (major <= 0)
			continue;
		if (major > fmajor)
			fmajor = major;
		if (appletp_tp_palm > 0 && major > (appletp_tp_palm == 1 ?
		    appletp_tp_palm_major : appletp_tp_palm))
			continue;
		x[n] = MT_LE16(f + TP_F_X);
		y[n] = MT_LE16(f + TP_F_Y);
		n++;
	}
	/*
	 * A thumb resting in the bottom strip is no finger while another
	 * contact is on the pad: it must not turn moving into scrolling or
	 * a click into a right click.
	 */
	if (n > 1 && appletp_tp_bottom > 0) {
		uint_t k = 0, up = 0;

		for (i = 0; i < n; i++)
			if (y[i] >= appletp_tp_bottom)
				up++;
		if (up > 0 && up < n) {
			for (i = 0; i < n; i++) {
				if (y[i] < appletp_tp_bottom)
					continue;
				x[k] = x[i];
				y[k] = y[i];
				k++;
			}
			n = k;
		}
	}
	btn = rep[TP_BUTTON] != 0;
	if (appletp_debug > 1) {
		dev_err(sc->tp_dip, CE_CONT, "?mt %lu bytes n %u btn %d x %d "
		    "y %d\n", (ulong_t)len, n, btn, n > 0 ? x[0] : 0,
		    n > 0 ? y[0] : 0);
	}

	/* movement of each contact against the nearest one of last frame */
	mutex_enter(&sc->tp_lock);
	matched = (n > 0 && n == sc->tp_nprev && now >= sc->tp_settle);
	for (i = 0; i < n; i++) {
		dx[i] = dy[i] = 0;
		if (!matched)
			continue;
		best = 0x7fffffff;
		for (j = 0; j < sc->tp_nprev; j++) {
			d = ABS(x[i] - sc->tp_px[j]) + ABS(y[i] - sc->tp_py[j]);
			if (d < best) {
				best = d;
				dx[i] = x[i] - sc->tp_px[j];
				dy[i] = y[i] - sc->tp_py[j];
			}
		}
	}

	if (!sc->tp_open || sc->tp_format != VUID_FIRM_EVENT) {
		sc->tp_btn_down = btn;
		goto save;
	}

	/* disable while typing: a touch that begins while typing */
	typing = appletp_typing(sc, now);
	if (n > 0 && sc->tp_nprev == 0) {
		sc->tp_touch_dwt = typing;
		sc->tp_touch_typed = typing;
	} else if (n > 0 && sc->tp_touch_dwt && !typing &&
	    sc->tp_touch_start > sc->tp_kb_last) {
		sc->tp_touch_dwt = B_FALSE;	/* put down to point */
		sc->tp_remx = sc->tp_remy = 0;
		sc->tp_scrx = sc->tp_scry = 0;
	}

	/* touch start / end: taps */
	if (n > 0 && sc->tp_nprev == 0) {
		sc->tp_touch_major = 0;
		sc->tp_touch_start = now;
		sc->tp_touch_maxf = n;
		sc->tp_touch_dist = 0;
		sc->tp_touch_clicked = btn;
		sc->tp_touch_x0 = x[0];
		sc->tp_touch_y0 = y[0];
	}
	if (n != sc->tp_nprev) {
		sc->tp_settle = now + MSEC2NSEC(appletp_tp_settle_ms);
		sc->tp_remx = sc->tp_remy = 0;
		sc->tp_scrx = sc->tp_scry = 0;
	}
	if (n > sc->tp_touch_maxf)
		sc->tp_touch_maxf = n;
	if (fmajor > sc->tp_touch_major)
		sc->tp_touch_major = fmajor;
	if (n == 0 && sc->tp_nprev > 0 && appletp_palm_log > 0) {
		appletp_palm_log--;
		dev_err(sc->tp_dip, CE_CONT, "?touch: %u contacts, widest %d, "
		    "began at %d,%d, %lld ms, moved %d\n", sc->tp_touch_maxf,
		    sc->tp_touch_major, sc->tp_touch_x0, sc->tp_touch_y0,
		    (long long)((now - sc->tp_touch_start) / 1000000),
		    sc->tp_touch_dist);
	}
	if (n > 0) {
		best = 0x7fffffff;
		for (i = 0; i < n; i++) {
			d = ABS(x[i] - sc->tp_touch_x0) +
			    ABS(y[i] - sc->tp_touch_y0);
			if (d < best)
				best = d;
		}
		if (best > sc->tp_touch_dist)
			sc->tp_touch_dist = best;
	}
	if (n == 0 && sc->tp_nprev > 0 && appletp_tp_tap &&
	    !sc->tp_touch_typed &&
	    !sc->tp_touch_clicked && !sc->tp_btn_down &&
	    sc->tp_touch_dist < appletp_tp_tap_move &&
	    now - sc->tp_touch_start < MSEC2NSEC(appletp_tp_tap_ms)) {
		ushort_t ms = MS_LEFT;

		if (sc->tp_touch_maxf >= 3)
			ms = MS_MIDDLE;
		else if (sc->tp_touch_maxf == 2 && appletp_tp_twofinger)
			ms = MS_RIGHT;
		if (sc->tp_tap_tid == 0) {
			chain = appletp_button(sc, chain, ms, 1);
			sc->tp_tap_vuid = ms;
			sc->tp_tap_tid = timeout(appletp_tap_up, sc,
			    drv_usectohz(appletp_tp_tap_up_ms * 1000));
		}
	}

	/* the click: no motion from the press or release itself */
	if (btn != sc->tp_btn_down) {
		sc->tp_settle = now + MSEC2NSEC(appletp_tp_click_ms);
		sc->tp_remx = sc->tp_remy = 0;
		sc->tp_scrx = sc->tp_scry = 0;
		for (i = 0; i < n; i++)
			dx[i] = dy[i] = 0;
	}
	for (i = 0; i < n; i++) {
		if (appletp_tp_jump > 0 &&
		    ABS(dx[i]) + ABS(dy[i]) > appletp_tp_jump)
			dx[i] = dy[i] = 0;
	}
	if (btn && !sc->tp_btn_down) {
		sc->tp_btn_down = B_TRUE;
		sc->tp_touch_clicked = B_TRUE;
		sc->tp_click_vuid = MS_LEFT;
		if (appletp_tp_twofinger && n == 2 &&
		    ABS(x[0] - x[1]) + ABS(y[0] - y[1]) <= appletp_tp_2f_dist)
			sc->tp_click_vuid = MS_RIGHT;
		chain = appletp_button(sc, chain, sc->tp_click_vuid, 1);
	} else if (!btn && sc->tp_btn_down) {
		sc->tp_btn_down = B_FALSE;
		chain = appletp_button(sc, chain, sc->tp_click_vuid, 0);
	}

	spd = MAX(1, MIN(10, appletp_tp_speed));
	sspd = MAX(1, MIN(10, appletp_tp_scroll_speed));
	/* a touch that began while typing */
	if (sc->tp_touch_dwt) {
		/* no motion or scrolling; buttons above still count */
	} else if (n == 2 && !sc->tp_btn_down) {
		/* scrolling: the mean movement of the two fingers */
		per = 1000 / sspd;
		mx = (dx[0] + dx[1]) / 2;
		my = (dy[0] + dy[1]) / 2;
		/* fingers up (dy > 0): natural scrolls down, wheel -1 */
		steps = appletp_steps(&sc->tp_scry, my, per);
		if (steps != 0)
			chain = appletp_wheel(sc, chain, 0,
			    appletp_tp_natural ? -steps : steps);
		if (appletp_tp_horiz) {
			/* wheel 1: +1 is left (X button 6) */
			steps = appletp_steps(&sc->tp_scrx, mx, per);
			if (steps != 0)
				chain = appletp_wheel(sc, chain, 1,
				    appletp_tp_natural ? steps : -steps);
		}
	} else if (n == 1 || (n >= 2 && sc->tp_btn_down)) {
		/* pointer: the contact that moved most */
		pick = 0;
		for (i = 1; i < n; i++)
			if (ABS(dx[i]) + ABS(dy[i]) >
			    ABS(dx[pick]) + ABS(dy[pick]))
				pick = i;
		per = MAX(1, appletp_tp_per);
		mx = appletp_steps(&sc->tp_remx, dx[pick] * spd, per);
		my = appletp_steps(&sc->tp_remy, dy[pick] * spd, per);
		chain = appletp_motion(sc, chain, mx, my);
	}
	appletp_send(sc, chain);
save:
	sc->tp_nprev = n;
	for (i = 0; i < n; i++) {
		sc->tp_px[i] = x[i];
		sc->tp_py[i] = y[i];
	}
	mutex_exit(&sc->tp_lock);
}

/*
 * Interrupt polling
 */
static void appletp_poll_task(void *);

static void
appletp_intr_cb(usb_pipe_handle_t ph, usb_intr_req_t *req)
{
	appletp_t *sc = (appletp_t *)req->intr_client_private;
	mblk_t *mp = req->intr_data;
	size_t len = mp != NULL ? MBLKL(mp) : 0;

	/* the first reports after each open go to the system log */
	if (sc->tp_nlog < 3) {
		sc->tp_nlog++;
		dev_err(sc->tp_dip, CE_CONT, "?report id 0x%02x, %lu bytes%s\n",
		    len > 0 ? mp->b_rptr[0] : 0, (ulong_t)len,
		    sc->tp_mt ? " (multitouch)" : "");
	}
	if (len > 0 && mp->b_rptr[0] == TP_REPORT_ID) {
		if (sc->tp_mt && len >= TP_HDR)
			appletp_mt_report(sc, mp->b_rptr, len);
		else if (len <= TP_MOUSE_LEN)
			appletp_mouse_report(sc, mp->b_rptr, len);
	}
	usb_free_intr_req(req);
}

static void
appletp_intr_exc_cb(usb_pipe_handle_t ph, usb_intr_req_t *req)
{
	appletp_t *sc = (appletp_t *)req->intr_client_private;
	usb_cr_t cr = req->intr_completion_reason;

	usb_free_intr_req(req);
	if (cr == USB_CR_STOPPED_POLLING || cr == USB_CR_PIPE_CLOSING ||
	    cr == USB_CR_FLUSHED)
		return;
	dev_err(sc->tp_dip, CE_CONT, "?polling stopped (cr %d), restarting\n",
	    cr);
	(void) ddi_taskq_dispatch(sc->tp_tq, appletp_poll_task, sc,
	    DDI_NOSLEEP);
}

static int
appletp_start_polling(appletp_t *sc)
{
	usb_intr_req_t *req;
	int ret;

	if ((req = usb_alloc_intr_req(sc->tp_dip, 0, USB_FLAGS_SLEEP)) ==
	    NULL)
		return (ENOMEM);
	req->intr_client_private = (usb_opaque_t)sc;
	req->intr_attributes = USB_ATTRS_SHORT_XFER_OK | USB_ATTRS_AUTOCLEARING;
	req->intr_len = TP_FRAME_MAX;
	req->intr_cb = appletp_intr_cb;
	req->intr_exc_cb = appletp_intr_exc_cb;
	if ((ret = usb_pipe_intr_xfer(sc->tp_ph, req, USB_FLAGS_SLEEP)) !=
	    USB_SUCCESS) {
		usb_free_intr_req(req);
		dev_err(sc->tp_dip, CE_WARN, "!cannot poll the trackpad (%d)",
		    ret);
		return (EIO);
	}
	return (0);
}

/* Task queue: polling again after an error or a reconnect */
static void
appletp_poll_task(void *arg)
{
	appletp_t *sc = arg;
	boolean_t go;

	mutex_enter(&sc->tp_lock);
	go = sc->tp_open && !sc->tp_closing && sc->tp_ph != NULL;
	mutex_exit(&sc->tp_lock);
	if (!go)
		return;
	if (appletp_tp_mt)
		(void) appletp_set_mode(sc, B_TRUE);
	(void) appletp_start_polling(sc);
}

static int
appletp_reconnect_cb(dev_info_t *dip)
{
	appletp_t *sc = ddi_get_soft_state(appletp_state,
	    ddi_get_instance(dip));

	if (sc != NULL)
		(void) ddi_taskq_dispatch(sc->tp_tq, appletp_poll_task, sc,
		    DDI_SLEEP);
	return (USB_SUCCESS);
}

static int
appletp_disconnect_cb(dev_info_t *dip)
{
	return (USB_SUCCESS);
}

/*
 * The stream: /dev/appletp/mouse
 */
static int
appletp_open(queue_t *qp, dev_t *devp, int flag, int sflag, cred_t *credp)
{
	appletp_t *sc = ddi_get_soft_state(appletp_state,
	    TP_MINOR_INST(getminor(*devp)));
	usb_pipe_policy_t pol;
	int ret;

	if (sc == NULL)
		return (ENXIO);
	if (sflag != 0)
		return (EINVAL);
	if (qp->q_ptr != NULL)
		return (0);
	if (getminor(*devp) & 1) {
		/* the settings node */
		qp->q_ptr = WR(qp)->q_ptr = &appletp_ctl_marker;
		qprocson(qp);
		return (0);
	}

	mutex_enter(&sc->tp_lock);
	if (sc->tp_open || sc->tp_closing) {
		mutex_exit(&sc->tp_lock);
		return (EBUSY);
	}
	sc->tp_open = B_TRUE;
	sc->tp_rq = NULL;
	sc->tp_format = VUID_NATIVE;
	sc->tp_vuidaddr = VKEY_FIRST;
	sc->tp_nprev = 0;
	sc->tp_btn_down = B_FALSE;
	sc->tp_buttons = 0;
	sc->tp_nlog = 0;
	mutex_exit(&sc->tp_lock);

	if (appletp_tp_mt)
		(void) appletp_set_mode(sc, B_TRUE);

	bzero(&pol, sizeof (pol));
	pol.pp_max_async_reqs = 1;
	if ((ret = usb_pipe_open(sc->tp_dip, &sc->tp_ep, &pol,
	    USB_FLAGS_SLEEP, &sc->tp_ph)) != USB_SUCCESS) {
		dev_err(sc->tp_dip, CE_WARN, "!cannot open the interrupt pipe "
		    "(%d)", ret);
		mutex_enter(&sc->tp_lock);
		sc->tp_open = B_FALSE;
		mutex_exit(&sc->tp_lock);
		return (EIO);
	}

	qp->q_ptr = sc;
	WR(qp)->q_ptr = sc;
	qprocson(qp);
	mutex_enter(&sc->tp_lock);
	sc->tp_rq = qp;
	sc->tp_wheel_enabled = B_TRUE;
	mutex_exit(&sc->tp_lock);

	if (appletp_start_polling(sc) != 0) {
		mutex_enter(&sc->tp_lock);
		sc->tp_rq = NULL;
		sc->tp_open = B_FALSE;
		mutex_exit(&sc->tp_lock);
		qprocsoff(qp);
		qp->q_ptr = NULL;
		WR(qp)->q_ptr = NULL;
		usb_pipe_close(sc->tp_dip, sc->tp_ph, USB_FLAGS_SLEEP, NULL,
		    NULL);
		sc->tp_ph = NULL;
		return (EIO);
	}
	return (0);
}

static int
appletp_close(queue_t *qp, int flag, cred_t *credp)
{
	appletp_t *sc = qp->q_ptr;
	timeout_id_t tid;

	if (qp->q_ptr == &appletp_ctl_marker) {
		qprocsoff(qp);
		qp->q_ptr = WR(qp)->q_ptr = NULL;
		return (0);
	}

	mutex_enter(&sc->tp_lock);
	sc->tp_closing = B_TRUE;
	mutex_exit(&sc->tp_lock);

	ddi_taskq_wait(sc->tp_tq);
	usb_pipe_stop_intr_polling(sc->tp_ph, USB_FLAGS_SLEEP);
	usb_pipe_close(sc->tp_dip, sc->tp_ph, USB_FLAGS_SLEEP, NULL, NULL);

	mutex_enter(&sc->tp_lock);
	sc->tp_ph = NULL;
	sc->tp_open = B_FALSE;
	sc->tp_rq = NULL;
	tid = sc->tp_tap_tid;
	sc->tp_tap_tid = 0;
	mutex_exit(&sc->tp_lock);
	if (tid != 0)
		(void) untimeout(tid);

	qprocsoff(qp);
	qp->q_ptr = NULL;
	WR(qp)->q_ptr = NULL;
	mutex_enter(&sc->tp_lock);
	sc->tp_closing = B_FALSE;
	mutex_exit(&sc->tp_lock);
	return (0);
}

/* ioctls, as atopcase's trackpad node (usbms's set) */

/* cp_private of our mcopyin, to tell its M_IOCDATA from an mcopyout's */
#define	TP_COPYIN	((void *)(uintptr_t)1)

static void
appletp_reply(queue_t *qp, mblk_t *mp, const void *data, size_t len,
    boolean_t transp)
{
	mblk_t *datap;

	if ((datap = allocb(len, BPRI_HI)) == NULL) {
		miocnak(qp, mp, 0, ENOMEM);
		return;
	}
	bcopy(data, datap->b_wptr, len);
	datap->b_wptr += len;
	if (transp) {
		mcopyout(mp, NULL, len, NULL, datap);
		qreply(qp, mp);
		return;
	}
	if (mp->b_cont != NULL)
		freemsg(mp->b_cont);
	mp->b_cont = datap;
	miocack(qp, mp, len, 0);
}

static size_t
appletp_insize(int cmd)
{
	switch (cmd) {
	case VUIDSFORMAT:
		return (sizeof (int));
	case VUIDSADDR:
	case VUIDGADDR:
		return (sizeof (Vuid_addr_probe));
	case MSIOSETPARMS:
		return (sizeof (Ms_parms));
	case VUIDGWHEELINFO:
		return (sizeof (wheel_info));
	case VUIDGWHEELSTATE:
	case VUIDSWHEELSTATE:
		return (sizeof (wheel_state));
	case MSIOSRESOLUTION:
		return (sizeof (Ms_screen_resolution));
	default:
		return (0);
	}
}

static void
appletp_do_ioctl(appletp_t *sc, queue_t *qp, mblk_t *mp, int cmd,
    const void *in, boolean_t transp)
{
	int ival;

	switch (cmd) {
	case VUIDSFORMAT:
		ival = *(const int *)in;
		if (ival != VUID_NATIVE && ival != VUID_FIRM_EVENT) {
			miocnak(qp, mp, 0, EINVAL);
			return;
		}
		mutex_enter(&sc->tp_lock);
		sc->tp_format = ival;
		mutex_exit(&sc->tp_lock);
		miocack(qp, mp, 0, 0);
		return;

	case VUIDGFORMAT:
		ival = sc->tp_format;
		appletp_reply(qp, mp, &ival, sizeof (ival), transp);
		return;

	case VUIDSADDR:
	case VUIDGADDR: {
		Vuid_addr_probe ap;

		bcopy(in, &ap, sizeof (ap));
		if (ap.base != VKEY_FIRST) {
			miocnak(qp, mp, 0, ENODEV);
			return;
		}
		if (cmd == VUIDSADDR) {
			sc->tp_vuidaddr = ap.data.next;
			miocack(qp, mp, 0, 0);
		} else {
			ap.data.current = sc->tp_vuidaddr;
			appletp_reply(qp, mp, &ap, sizeof (ap), transp);
		}
		return;
	}

	case MSIOBUTTONS:
		ival = TP_NBUTTONS;
		appletp_reply(qp, mp, &ival, sizeof (ival), transp);
		return;

	case MSIOGETPARMS: {
		Ms_parms parms;

		bzero(&parms, sizeof (parms));
		appletp_reply(qp, mp, &parms, sizeof (parms), transp);
		return;
	}

	case MSIOSETPARMS:
	case MSIOSRESOLUTION:
		miocack(qp, mp, 0, 0);
		return;

	case VUIDGWHEELCOUNT:
		ival = 2;
		appletp_reply(qp, mp, &ival, sizeof (ival), transp);
		return;

	case VUIDGWHEELINFO: {
		wheel_info wi;

		bcopy(in, &wi, sizeof (wi));
		if (wi.vers != VUID_WHEEL_INFO_VERS || wi.id > 1) {
			miocnak(qp, mp, 0, EINVAL);
			return;
		}
		wi.format = wi.id == 0 ? VUID_WHEEL_FORMAT_VERTICAL :
		    VUID_WHEEL_FORMAT_HORIZONTAL;
		appletp_reply(qp, mp, &wi, sizeof (wi), transp);
		return;
	}

	case VUIDGWHEELSTATE:
	case VUIDSWHEELSTATE: {
		wheel_state ws;

		bcopy(in, &ws, sizeof (ws));
		if (ws.vers != VUID_WHEEL_STATE_VERS || ws.id > 1) {
			miocnak(qp, mp, 0, EINVAL);
			return;
		}
		if (cmd == VUIDSWHEELSTATE) {
			mutex_enter(&sc->tp_lock);
			sc->tp_wheel_enabled =
			    (ws.stateflags & VUID_WHEEL_STATE_ENABLED) != 0;
			mutex_exit(&sc->tp_lock);
			miocack(qp, mp, 0, 0);
		} else {
			ws.stateflags = sc->tp_wheel_enabled ?
			    VUID_WHEEL_STATE_ENABLED : 0;
			appletp_reply(qp, mp, &ws, sizeof (ws), transp);
		}
		return;
	}

	default:
		miocnak(qp, mp, 0, EINVAL);
		return;
	}
}

static void
appletp_ioctl(appletp_t *sc, queue_t *qp, mblk_t *mp)
{
	struct iocblk *iocp = (struct iocblk *)mp->b_rptr;
	size_t insize = appletp_insize(iocp->ioc_cmd);
	boolean_t transp = iocp->ioc_count == TRANSPARENT;
	int err;

	if (insize == 0) {
		appletp_do_ioctl(sc, qp, mp, iocp->ioc_cmd, NULL, transp);
		return;
	}
	if (transp) {
		mcopyin(mp, TP_COPYIN, insize, NULL);
		qreply(qp, mp);
		return;
	}
	if ((err = miocpullup(mp, insize)) != 0) {
		miocnak(qp, mp, 0, err);
		return;
	}
	appletp_do_ioctl(sc, qp, mp, iocp->ioc_cmd, mp->b_cont->b_rptr,
	    B_FALSE);
}

static void
appletp_iocdata(appletp_t *sc, queue_t *qp, mblk_t *mp)
{
	struct copyresp *csp = (struct copyresp *)mp->b_rptr;
	size_t insize = appletp_insize(csp->cp_cmd);
	uint8_t in[sizeof (Ms_parms) + sizeof (wheel_info) + 32];
	int err;

	if (csp->cp_rval != 0) {
		freemsg(mp);
		return;
	}
	if (csp->cp_private != TP_COPYIN) {
		miocack(qp, mp, 0, 0);
		return;
	}
	if (insize == 0 || insize > sizeof (in) ||
	    (err = miocpullup(mp, insize)) != 0) {
		miocnak(qp, mp, 0, insize == 0 || insize > sizeof (in) ?
		    EINVAL : err);
		return;
	}
	bcopy(mp->b_cont->b_rptr, in, insize);
	csp->cp_private = NULL;
	appletp_do_ioctl(sc, qp, mp, csp->cp_cmd, in, B_TRUE);
}

/*
 * /dev/appletp/ctl: the settings (appletp_io.h)
 */
#define	TP_CTL_COPYIN	((void *)(uintptr_t)2)

static void
appletp_ctl_get(appletp_settings_t *st)
{
	bzero(st, sizeof (*st));
	st->aps_vers = APPLETP_SETTINGS_VERS;
	st->aps_multitouch = appletp_tp_mt;
	st->aps_tap = appletp_tp_tap;
	st->aps_natural = appletp_tp_natural;
	st->aps_twofinger = appletp_tp_twofinger;
	st->aps_speed = appletp_tp_speed;
	st->aps_scroll_speed = appletp_tp_scroll_speed;
	st->aps_palm = appletp_tp_palm;
	st->aps_horiz = appletp_tp_horiz;
	st->aps_dwt_ms = appletp_tp_dwt_ms;
}

static int
appletp_ctl_set(const appletp_settings_t *st)
{
	if (st->aps_vers != APPLETP_SETTINGS_VERS)
		return (EINVAL);
#define	TP_SET(f, v, lo, hi)	do {					\
	if ((f) != -1) {						\
		if ((f) < (lo) || (f) > (hi))				\
			return (EINVAL);				\
		(v) = (f);						\
	}								\
} while (0)
	TP_SET(st->aps_tap, appletp_tp_tap, 0, 1);
	TP_SET(st->aps_natural, appletp_tp_natural, 0, 1);
	TP_SET(st->aps_twofinger, appletp_tp_twofinger, 0, 1);
	TP_SET(st->aps_speed, appletp_tp_speed, 1, 10);
	TP_SET(st->aps_scroll_speed, appletp_tp_scroll_speed, 1, 10);
	TP_SET(st->aps_palm, appletp_tp_palm, 0, 30000);
	TP_SET(st->aps_horiz, appletp_tp_horiz, 0, 1);
	TP_SET(st->aps_dwt_ms, appletp_tp_dwt_ms, 0, 5000);
	/* multitouch: at the next open of the mouse node */
	TP_SET(st->aps_multitouch, appletp_tp_mt, 0, 1);
#undef	TP_SET
	return (0);
}

static void
appletp_ctl_ioctl(queue_t *qp, mblk_t *mp)
{
	struct iocblk *iocp = (struct iocblk *)mp->b_rptr;
	boolean_t transp = iocp->ioc_count == TRANSPARENT;
	appletp_settings_t st;
	mblk_t *datap;
	int err;

	switch (iocp->ioc_cmd) {
	case APPLETP_IOC_GET:
		appletp_ctl_get(&st);
		if ((datap = allocb(sizeof (st), BPRI_HI)) == NULL) {
			miocnak(qp, mp, 0, ENOMEM);
			return;
		}
		bcopy(&st, datap->b_wptr, sizeof (st));
		datap->b_wptr += sizeof (st);
		if (transp) {
			mcopyout(mp, NULL, sizeof (st), NULL, datap);
			qreply(qp, mp);
			return;
		}
		if (mp->b_cont != NULL)
			freemsg(mp->b_cont);
		mp->b_cont = datap;
		miocack(qp, mp, sizeof (st), 0);
		return;
	case APPLETP_IOC_SET:
		/* the node is world-readable: changes need privilege */
		if (secpolicy_sys_devices(iocp->ioc_cr) != 0) {
			miocnak(qp, mp, 0, EPERM);
			return;
		}
		if (transp) {
			mcopyin(mp, TP_CTL_COPYIN, sizeof (st), NULL);
			qreply(qp, mp);
			return;
		}
		if ((err = miocpullup(mp, sizeof (st))) != 0) {
			miocnak(qp, mp, 0, err);
			return;
		}
		bcopy(mp->b_cont->b_rptr, &st, sizeof (st));
		if ((err = appletp_ctl_set(&st)) != 0)
			miocnak(qp, mp, 0, err);
		else
			miocack(qp, mp, 0, 0);
		return;
	default:
		miocnak(qp, mp, 0, EINVAL);
		return;
	}
}

static void
appletp_ctl_iocdata(queue_t *qp, mblk_t *mp)
{
	struct copyresp *csp = (struct copyresp *)mp->b_rptr;
	appletp_settings_t st;
	int err;

	if (csp->cp_rval != 0) {
		freemsg(mp);
		return;
	}
	if (csp->cp_private != TP_CTL_COPYIN) {
		miocack(qp, mp, 0, 0);
		return;
	}
	if ((err = miocpullup(mp, sizeof (st))) != 0) {
		miocnak(qp, mp, 0, err);
		return;
	}
	bcopy(mp->b_cont->b_rptr, &st, sizeof (st));
	csp->cp_private = NULL;
	if ((err = appletp_ctl_set(&st)) != 0)
		miocnak(qp, mp, 0, err);
	else
		miocack(qp, mp, 0, 0);
}

static int
appletp_wsrv(queue_t *qp)
{
	appletp_t *sc = qp->q_ptr;
	boolean_t ctl = (qp->q_ptr == &appletp_ctl_marker);
	mblk_t *mp;

	while ((mp = getq(qp)) != NULL) {
		switch (mp->b_datap->db_type) {
		case M_IOCTL:
			if (ctl)
				appletp_ctl_ioctl(qp, mp);
			else
				appletp_ioctl(sc, qp, mp);
			continue;
		case M_IOCDATA:
			if (ctl)
				appletp_ctl_iocdata(qp, mp);
			else
				appletp_iocdata(sc, qp, mp);
			continue;
		case M_FLUSH:
			*mp->b_rptr &= ~FLUSHW;
			if (*mp->b_rptr & FLUSHR)
				qreply(qp, mp);
			else
				freemsg(mp);
			continue;
		default:
			freemsg(mp);
			continue;
		}
	}
	return (0);
}

static int
appletp_rsrv(queue_t *qp)
{
	mblk_t *mp;

	while ((mp = getq(qp)) != NULL)
		freemsg(mp);
	return (0);
}

static struct module_info appletp_minfo = {
	.mi_idnum = 0x6170,
	.mi_idname = "appletp",
	.mi_minpsz = 0,
	.mi_maxpsz = 32,
	.mi_hiwat = 256,
	.mi_lowat = 128
};

static struct qinit appletp_rinit = {
	.qi_putp = NULL,
	.qi_srvp = appletp_rsrv,
	.qi_qopen = appletp_open,
	.qi_qclose = appletp_close,
	.qi_minfo = &appletp_minfo,
};

static struct qinit appletp_winit = {
	.qi_putp = putq,
	.qi_srvp = appletp_wsrv,
	.qi_qopen = appletp_open,
	.qi_qclose = appletp_close,
	.qi_minfo = &appletp_minfo,
};

static struct streamtab appletp_str_info = {
	.st_rdinit = &appletp_rinit,
	.st_wrinit = &appletp_winit,
	.st_muxrinit = NULL,
	.st_muxwinit = NULL
};

/*
 * Attach and detach
 */
static void
appletp_teardown(appletp_t *sc)
{
	ddi_remove_minor_node(sc->tp_dip, NULL);
	if (sc->tp_tq != NULL)
		ddi_taskq_destroy(sc->tp_tq);
	if (sc->tp_dev_data != NULL) {
		usb_unregister_hotplug_cbs(sc->tp_dip);
		usb_client_detach(sc->tp_dip, sc->tp_dev_data);
	}
	mutex_destroy(&sc->tp_lock);
	ddi_soft_state_free(appletp_state, sc->tp_inst);
}

static int
appletp_attach(dev_info_t *dip, ddi_attach_cmd_t cmd)
{
	int inst = ddi_get_instance(dip);
	appletp_t *sc;
	usb_ep_data_t *epd;
	char name[32];

	if (cmd != DDI_ATTACH)
		return (DDI_FAILURE);
	if (ddi_soft_state_zalloc(appletp_state, inst) != DDI_SUCCESS)
		return (DDI_FAILURE);
	sc = ddi_get_soft_state(appletp_state, inst);
	sc->tp_dip = dip;
	sc->tp_inst = inst;
	mutex_init(&sc->tp_lock, NULL, MUTEX_DRIVER, NULL);

	if (usb_client_attach(dip, USBDRV_VERSION, 0) != USB_SUCCESS)
		goto fail;
	if (usb_get_dev_data(dip, &sc->tp_dev_data, USB_PARSE_LVL_IF, 0) !=
	    USB_SUCCESS) {
		sc->tp_dev_data = NULL;
		usb_client_detach(dip, NULL);
		goto fail;
	}
	sc->tp_ifno = sc->tp_dev_data->dev_curr_if;
	epd = usb_lookup_ep_data(dip, sc->tp_dev_data, sc->tp_ifno, 0, 0,
	    USB_EP_ATTR_INTR, USB_EP_DIR_IN);
	if (epd == NULL) {
		dev_err(dip, CE_WARN, "!no interrupt IN endpoint");
		goto fail;
	}
	sc->tp_ep = epd->ep_descr;
	if (usb_register_hotplug_cbs(dip, appletp_disconnect_cb,
	    appletp_reconnect_cb) != USB_SUCCESS)
		goto fail;

	(void) snprintf(name, sizeof (name), "appletp%d", inst);
	if ((sc->tp_tq = ddi_taskq_create(dip, name, 1, TASKQ_DEFAULTPRI,
	    0)) == NULL)
		goto fail;
	(void) ddi_create_minor_node(dip, "ctl", S_IFCHR, TP_MINOR_CTL(inst),
	    DDI_PSEUDO, 0);
	if (ddi_create_minor_node(dip, "mouse", S_IFCHR, TP_MINOR_MOUSE(inst),
	    DDI_NT_MOUSE, 0) != DDI_SUCCESS)
		goto fail;

	/* multitouch right away: the mode survives until the next reset */
	if (appletp_tp_mt)
		(void) appletp_set_mode(sc, B_TRUE);
	ddi_report_dev(dip);
	return (DDI_SUCCESS);

fail:
	appletp_teardown(sc);
	return (DDI_FAILURE);
}

static int
appletp_detach(dev_info_t *dip, ddi_detach_cmd_t cmd)
{
	appletp_t *sc = ddi_get_soft_state(appletp_state,
	    ddi_get_instance(dip));

	if (cmd != DDI_DETACH || sc == NULL)
		return (DDI_FAILURE);
	mutex_enter(&sc->tp_lock);
	if (sc->tp_open || sc->tp_closing) {
		mutex_exit(&sc->tp_lock);
		return (DDI_FAILURE);
	}
	mutex_exit(&sc->tp_lock);
	appletp_teardown(sc);
	return (DDI_SUCCESS);
}

static int
appletp_getinfo(dev_info_t *dip, ddi_info_cmd_t cmd, void *arg,
    void **result)
{
	minor_t m = getminor((dev_t)arg);
	appletp_t *sc;

	switch (cmd) {
	case DDI_INFO_DEVT2DEVINFO:
		if ((sc = ddi_get_soft_state(appletp_state,
		    TP_MINOR_INST(m))) == NULL)
			return (DDI_FAILURE);
		*result = sc->tp_dip;
		return (DDI_SUCCESS);
	case DDI_INFO_DEVT2INSTANCE:
		*result = (void *)(uintptr_t)TP_MINOR_INST(m);
		return (DDI_SUCCESS);
	default:
		return (DDI_FAILURE);
	}
}

static struct cb_ops appletp_cb_ops = {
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
	.cb_str = &appletp_str_info,
	.cb_flag = D_MP,
	.cb_rev = CB_REV,
	.cb_aread = nodev,
	.cb_awrite = nodev
};

static struct dev_ops appletp_dev_ops = {
	.devo_rev = DEVO_REV,
	.devo_refcnt = 0,
	.devo_getinfo = appletp_getinfo,
	.devo_identify = nulldev,
	.devo_probe = nulldev,
	.devo_attach = appletp_attach,
	.devo_detach = appletp_detach,
	.devo_reset = nodev,
	.devo_cb_ops = &appletp_cb_ops,
	.devo_bus_ops = NULL,
	.devo_power = NULL,
	.devo_quiesce = ddi_quiesce_not_needed
};

static struct modldrv appletp_modldrv = {
	.drv_modops = &mod_driverops,
	.drv_linkinfo = "Apple T2 Mac trackpad",
	.drv_dev_ops = &appletp_dev_ops
};

static struct modlinkage appletp_modlinkage = {
	.ml_rev = MODREV_1,
	.ml_linkage = { &appletp_modldrv, NULL }
};

int
_init(void)
{
	int ret;

	if ((ret = ddi_soft_state_init(&appletp_state, sizeof (appletp_t),
	    1)) != 0)
		return (ret);
	if ((ret = mod_install(&appletp_modlinkage)) != 0)
		ddi_soft_state_fini(&appletp_state);
	return (ret);
}

int
_fini(void)
{
	int ret;

	if ((ret = mod_remove(&appletp_modlinkage)) == 0)
		ddi_soft_state_fini(&appletp_state);
	return (ret);
}

int
_info(struct modinfo *modinfop)
{
	return (mod_info(&appletp_modlinkage, modinfop));
}
