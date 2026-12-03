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
 *
 * The keyboard STREAMS code follows our atopcase(4D) (ports/atopcase,
 * atopcase_kbd.c), which follows illumos' kb8042 and usbkbm (CDDL,
 * Copyright Sun Microsystems / Oracle).
 */

/*
 * appletb's STREAMS side.
 *
 * The keys of the T2 Macs' Touch Bar (USB 05ac:8302, interface 0): the
 * same interface takes the Touch Bar's mode report, so appletb binds it
 * instead of hid(4D) and is the keyboard itself, as Linux's
 * hid-appletb-kbd is (GPL-2.0, from the t2linux work; studied as a
 * hardware description only, no code of it is copied).  The minor node is
 * DDI_NT_KEYBOARD: /etc/dacf.conf's ddi_keyboard rule links it under
 * conskbd, as atopcase's.  The Touch Bar sends keyboard reports with
 * Esc and F1-F12 in every mode; in the special-keys mode (media icons)
 * the volume keys become the keyboard page's Mute/Volume Down/Volume Up
 * (0x7f, 0x81, 0x80), which X (sun_type6_usb) and GNOME take as the
 * volume keys; the other media icons have no keyboard-page usage and
 * give nothing.
 *
 * /dev/appletb/ctl: the settings (appletb_io.h), as transparent or
 * I_STR ioctls.
 */

#include <sys/types.h>
#include <sys/errno.h>
#include <sys/stream.h>
#include <sys/strsun.h>
#include <sys/stropts.h>
#include <sys/kmem.h>
#include <sys/kbio.h>
#include <sys/policy.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/file.h>
#include <sys/taskq.h>
#include "appletb.h"

extern struct keyboard *kbtrans_usbkb_maptab_init(void);
extern void kbtrans_usbkb_maptab_fini(struct keyboard **);
extern keymap_entry_t kbtrans_keycode_usb2pc(int);

static struct keyboard *appletb_keyindex;
static uint_t appletb_keyindex_refs;
static kmutex_t appletb_keyindex_lock;
static int appletb_ctl_marker;

#define	REPORT_OUTPUT	2
#define	U_ERRORROLLOVER	0x01
#define	U_RETURN	0x28
#define	U_BACKSPACE	0x2a
#define	U_INSERT	0x49
#define	U_HOME		0x4a
#define	U_PGUP		0x4b
#define	U_DELETE	0x4c
#define	U_END		0x4d
#define	U_PGDN		0x4e
#define	U_RIGHT		0x4f
#define	U_LEFT		0x50
#define	U_DOWN		0x51
#define	U_UP		0x52
#define	U_F1		0x3a
#define	U_F10		0x43
#define	U_F11		0x44
#define	U_F12		0x45
#define	U_MUTE		0x7f
#define	U_VOLUP		0x80
#define	U_VOLDOWN	0x81

static const struct {
	uint8_t	bit;
	uint8_t	usage;
} appletb_mods[] = {
	{ 0x01, 224 }, { 0x02, 225 }, { 0x04, 226 }, { 0x08, 227 },
	{ 0x10, 228 }, { 0x20, 229 }, { 0x40, 230 }, { 0x80, 231 },
};

/* special-keys mode: what a key becomes (0: nothing) */
static uint8_t
appletb_spcl_map(uint8_t u)
{
	switch (u) {
	case U_F10:	return (U_MUTE);
	case U_F11:	return (U_VOLDOWN);
	case U_F12:	return (U_VOLUP);
	default:
		return (u >= U_F1 && u < U_F10 ? 0 : u);
	}
}

/* the internal keyboard's Fn layer (as atopcase's, the usual Apple keys) */
int appletb_fn_layer = 1;

static uint8_t
appletb_fn_map(uint8_t u)
{
	switch (u) {
	case U_BACKSPACE:	return (U_DELETE);
	case U_RETURN:		return (U_INSERT);
	case U_LEFT:		return (U_HOME);
	case U_RIGHT:		return (U_END);
	case U_UP:		return (U_PGUP);
	case U_DOWN:		return (U_PGDN);
	default:		return (u);
	}
}

static void
appletb_key(appletb_kbd_t *kb, int key, enum keystate state)
{
	if (kb->ak_vkbd_type == KB_PC)
		key = kbtrans_keycode_usb2pc(key);
	kbtrans_streams_key(kb->ak_kbtrans, key, state);
}

/*
 * a report: modifiers by bit, keys against the previous report; the
 * internal keyboard's Fn state follows the six keys (byte 8)
 */
static void
appletb_unpack(appletb_kbd_t *kb, const uint8_t *rep, size_t len)
{
	uint8_t mods = rep[0];
	boolean_t fn = kb->ak_internal && len > 2 + APPLETB_KBD_NKEYS &&
	    rep[2 + APPLETB_KBD_NKEYS] != 0;
	const uint8_t *keys = rep + 2;
	uint8_t emit[APPLETB_KBD_NKEYS];
	int i, j, m;

	for (i = 0; i < APPLETB_KBD_NKEYS; i++)
		if (keys[i] != U_ERRORROLLOVER)
			break;
	if (i == APPLETB_KBD_NKEYS)
		return;
	if (kb->ak_internal && fn != kb->ak_fn) {
		/* the Touch Bar switches while Fn is held (from a task) */
		kb->ak_fn = fn;
		appletb_fn_held = fn;
		appletb_apply_async();
	}
	for (m = 0; m < sizeof (appletb_mods) / sizeof (appletb_mods[0]);
	    m++) {
		uint8_t bit = appletb_mods[m].bit;

		if ((mods & bit) != (kb->ak_last_mods & bit))
			appletb_key(kb, appletb_mods[m].usage,
			    (mods & bit) ? KEY_PRESSED : KEY_RELEASED);
	}
	kb->ak_last_mods = mods;
	for (j = 0; j < APPLETB_KBD_NKEYS; j++) {
		if (kb->ak_last_raw[j] == 0)
			continue;
		for (i = 0; i < APPLETB_KBD_NKEYS; i++)
			if (keys[i] == kb->ak_last_raw[j])
				break;
		if (i == APPLETB_KBD_NKEYS && kb->ak_last_emit[j] != 0)
			appletb_key(kb, kb->ak_last_emit[j], KEY_RELEASED);
	}
	for (i = 0; i < APPLETB_KBD_NKEYS; i++) {
		emit[i] = 0;
		if (keys[i] == 0 || keys[i] == U_ERRORROLLOVER)
			continue;
		for (j = 0; j < APPLETB_KBD_NKEYS; j++)
			if (keys[i] == kb->ak_last_raw[j])
				break;
		if (j < APPLETB_KBD_NKEYS) {
			emit[i] = kb->ak_last_emit[j];	/* still held */
			continue;
		}
		if (keys[i] >= 224 && keys[i] <= 231)
			continue;
		if (kb->ak_internal)
			emit[i] = fn && appletb_fn_layer ?
			    appletb_fn_map(keys[i]) : keys[i];
		else
			emit[i] = appletb_effective_mode() ==
			    APPLETB_MODE_SPCL ? appletb_spcl_map(keys[i]) :
			    keys[i];
		if (emit[i] != 0)
			appletb_key(kb, emit[i], KEY_PRESSED);
	}
	for (i = 0; i < APPLETB_KBD_NKEYS; i++) {
		kb->ak_last_raw[i] = keys[i];
		kb->ak_last_emit[i] = emit[i];
	}
}

static void
appletb_intr_cb(usb_pipe_handle_t ph, usb_intr_req_t *req)
{
	appletb_t *atb = (appletb_t *)req->intr_client_private;
	appletb_kbd_t *kb = &atb->atb_kbd;
	mblk_t *mp = req->intr_data;
	const uint8_t *r = mp != NULL ? mp->b_rptr : NULL;
	size_t len = mp != NULL ? MBLKL(mp) : 0;

	if (kb->ak_nlog < 3 && len > 0) {
		kb->ak_nlog++;
		dev_err(atb->atb_dip, CE_CONT, "?key report %lu bytes: %02x "
		    "%02x %02x %02x\n", (ulong_t)len, r[0],
		    len > 1 ? r[1] : 0, len > 2 ? r[2] : 0,
		    len > 3 ? r[3] : 0);
	}
	if (kb->ak_rid != 0 && len > 0) {
		if (r[0] != kb->ak_rid)
			len = 0;	/* another report: not keys */
		r++;
		len = len > 0 ? len - 1 : 0;
	}
	if (len >= 2 + APPLETB_KBD_NKEYS) {
		mutex_enter(&kb->ak_lock);
		if (kb->ak_open && kb->ak_kbtrans != NULL)
			appletb_unpack(kb, r, len);
		mutex_exit(&kb->ak_lock);
	}
	usb_free_intr_req(req);
}

static void
appletb_intr_exc_cb(usb_pipe_handle_t ph, usb_intr_req_t *req)
{
	appletb_t *atb = (appletb_t *)req->intr_client_private;

	if (req->intr_completion_reason != USB_CR_STOPPED_POLLING &&
	    req->intr_completion_reason != USB_CR_PIPE_CLOSING)
		dev_err(atb->atb_dip, CE_CONT, "?touch bar keys: polling "
		    "stopped (cr %d)\n", req->intr_completion_reason);
	usb_free_intr_req(req);
}

static int
appletb_kbd_poll(appletb_t *atb)
{
	appletb_kbd_t *kb = &atb->atb_kbd;
	usb_pipe_policy_t pol;
	usb_intr_req_t *req;

	bzero(&pol, sizeof (pol));
	pol.pp_max_async_reqs = 1;
	if (usb_pipe_open(atb->atb_dip, &kb->ak_ep, &pol, USB_FLAGS_SLEEP,
	    &kb->ak_ph) != USB_SUCCESS)
		return (EIO);
	if ((req = usb_alloc_intr_req(atb->atb_dip, 0, USB_FLAGS_SLEEP)) ==
	    NULL)
		goto fail;
	req->intr_client_private = (usb_opaque_t)atb;
	req->intr_attributes = USB_ATTRS_SHORT_XFER_OK | USB_ATTRS_AUTOCLEARING;
	req->intr_len = kb->ak_ep.wMaxPacketSize;
	req->intr_cb = appletb_intr_cb;
	req->intr_exc_cb = appletb_intr_exc_cb;
	if (usb_pipe_intr_xfer(kb->ak_ph, req, USB_FLAGS_SLEEP) !=
	    USB_SUCCESS) {
		usb_free_intr_req(req);
		goto fail;
	}
	return (0);
fail:
	usb_pipe_close(atb->atb_dip, kb->ak_ph, USB_FLAGS_SLEEP, NULL, NULL);
	kb->ak_ph = NULL;
	return (EIO);
}

static void
appletb_kbd_stop(appletb_t *atb)
{
	appletb_kbd_t *kb = &atb->atb_kbd;

	if (kb->ak_ph == NULL)
		return;
	usb_pipe_stop_intr_polling(kb->ak_ph, USB_FLAGS_SLEEP);
	usb_pipe_close(atb->atb_dip, kb->ak_ph, USB_FLAGS_SLEEP, NULL, NULL);
	kb->ak_ph = NULL;
}

/*
 * The T2's Touch Bar backlight device (8102): Linux's hid-appletb-bl
 * opens its HID device, so usbhid keeps its interrupt IN endpoint polled
 * for as long as the driver runs.  Do the same and drop what comes (the
 * first reports are logged): a T2 whose reports nobody reads may fill
 * its queues.
 */
static void
appletb_drain_cb(usb_pipe_handle_t ph, usb_intr_req_t *req)
{
	appletb_t *atb = (appletb_t *)req->intr_client_private;
	mblk_t *mp = req->intr_data;

	if (atb->atb_kbd.ak_nlog < 3 && mp != NULL && MBLKL(mp) > 0) {
		atb->atb_kbd.ak_nlog++;
		dev_err(atb->atb_dip, CE_CONT, "?backlight device report, "
		    "%lu bytes: %02x %02x %02x\n", (ulong_t)MBLKL(mp),
		    mp->b_rptr[0], MBLKL(mp) > 1 ? mp->b_rptr[1] : 0,
		    MBLKL(mp) > 2 ? mp->b_rptr[2] : 0);
	}
	usb_free_intr_req(req);
}

int
appletb_drain_start(appletb_t *atb)
{
	appletb_kbd_t *kb = &atb->atb_kbd;
	usb_ep_data_t *epd;
	usb_intr_req_t *req;
	usb_pipe_policy_t pol;

	epd = usb_lookup_ep_data(atb->atb_dip, atb->atb_dev_data,
	    atb->atb_own_if, 0, 0, USB_EP_ATTR_INTR, USB_EP_DIR_IN);
	if (epd == NULL)
		return (ENODEV);
	kb->ak_ep = epd->ep_descr;
	bzero(&pol, sizeof (pol));
	pol.pp_max_async_reqs = 1;
	if (usb_pipe_open(atb->atb_dip, &kb->ak_ep, &pol, USB_FLAGS_SLEEP,
	    &kb->ak_ph) != USB_SUCCESS)
		return (EIO);
	if ((req = usb_alloc_intr_req(atb->atb_dip, 0, USB_FLAGS_SLEEP)) ==
	    NULL)
		goto fail;
	req->intr_client_private = (usb_opaque_t)atb;
	req->intr_attributes = USB_ATTRS_SHORT_XFER_OK | USB_ATTRS_AUTOCLEARING;
	req->intr_len = kb->ak_ep.wMaxPacketSize;
	req->intr_cb = appletb_drain_cb;
	req->intr_exc_cb = appletb_intr_exc_cb;
	if (usb_pipe_intr_xfer(kb->ak_ph, req, USB_FLAGS_SLEEP) !=
	    USB_SUCCESS) {
		usb_free_intr_req(req);
		goto fail;
	}
	return (0);
fail:
	usb_pipe_close(atb->atb_dip, kb->ak_ph, USB_FLAGS_SLEEP, NULL, NULL);
	kb->ak_ph = NULL;
	return (EIO);
}

void
appletb_drain_stop(appletb_t *atb)
{
	appletb_kbd_stop(atb);
}

/* --- kbtrans callbacks: LEDs on the internal keyboard, no polled input --- */

static void
appletb_led_task(void *arg)
{
	appletb_t *atb = arg;
	appletb_kbd_t *kb = &atb->atb_kbd;
	uint8_t buf[16];
	uint_t hdr = kb->ak_led_rid != 0 ? 1 : 0;
	uint_t n = (kb->ak_led_bits + 7) / 8;
	int leds = kb->ak_leds, bits = 0, i;

	if (kb->ak_led_pos < 0 || n == 0 || hdr + n > sizeof (buf))
		return;
	if (leds & LED_NUM_LOCK)
		bits |= 1;
	if (leds & LED_CAPS_LOCK)
		bits |= 2;
	if (leds & LED_SCROLL_LOCK)
		bits |= 4;
	bzero(buf, sizeof (buf));
	buf[0] = kb->ak_led_rid;
	for (i = 0; i < 3; i++) {
		uint_t bit = kb->ak_led_pos + i;

		if ((bits & (1 << i)) && bit < n * 8)
			buf[hdr + bit / 8] |= 1 << (bit % 8);
	}
	if (appletb_send_report(atb, atb->atb_own_if, REPORT_OUTPUT,
	    kb->ak_led_rid, buf, hdr + n) != 0)
		dev_err(atb->atb_dip, CE_CONT, "?keyboard LEDs not set\n");
}

static void
appletb_setled(struct kbtrans_hardware *hw, int leds)
{
	appletb_t *atb = (appletb_t *)hw;
	appletb_kbd_t *kb = &atb->atb_kbd;

	/* kbtrans may hold locks: the USB request goes from a task */
	if (!kb->ak_internal || kb->ak_led_pos < 0)
		return;
	kb->ak_leds = leds;
	(void) taskq_dispatch(system_taskq, appletb_led_task, atb, TQ_NOSLEEP);
}

static void
appletb_polled_setled(struct kbtrans_hardware *hw, int leds)
{
}

static boolean_t
appletb_keycheck(struct kbtrans_hardware *hw, kbtrans_key_t *key,
    enum keystate *state)
{
	return (B_FALSE);
}

static struct kbtrans_callbacks appletb_callbacks = {
	appletb_setled,
	appletb_polled_setled,
	appletb_keycheck,
};

static boolean_t
appletb_polled_ischar(cons_polledio_arg_t arg)
{
	return (B_FALSE);
}

static int
appletb_polled_getchar(cons_polledio_arg_t arg)
{
	return (-1);
}

/* --- STREAMS --- */

static int
appletb_sopen(queue_t *qp, dev_t *devp, int flag, int sflag, cred_t *credp)
{
	minor_t m = getminor(*devp);
	appletb_t *atb = appletb_from_minor(m);
	appletb_kbd_t *kb;
	int err;

	if (atb == NULL || sflag != 0)
		return (ENXIO);
	if (qp->q_ptr != NULL)
		return (0);
	if (APPLETB_MINOR_IS_CTL(m)) {
		qp->q_ptr = WR(qp)->q_ptr = &appletb_ctl_marker;
		qprocson(qp);
		return (0);
	}
	kb = &atb->atb_kbd;
	if (!kb->ak_present)
		return (ENXIO);
	if (secpolicy_console(credp) != 0)
		return (EPERM);
	mutex_enter(&kb->ak_lock);
	if (kb->ak_open) {
		mutex_exit(&kb->ak_lock);
		return (EBUSY);
	}
	mutex_exit(&kb->ak_lock);

	qp->q_ptr = WR(qp)->q_ptr = atb;
	err = kbtrans_streams_init(qp, sflag, (struct kbtrans_hardware *)atb,
	    &appletb_callbacks, &kb->ak_kbtrans, 0, 0);
	if (err != 0) {
		qp->q_ptr = WR(qp)->q_ptr = NULL;
		return (err);
	}
	kbtrans_streams_set_keyboard(kb->ak_kbtrans, KB_USB,
	    appletb_keyindex);
	kb->ak_polledio.cons_polledio_version = CONSPOLLEDIO_V1;
	kb->ak_polledio.cons_polledio_argument = (cons_polledio_arg_t)atb;
	kb->ak_polledio.cons_polledio_putchar = NULL;
	kb->ak_polledio.cons_polledio_getchar = appletb_polled_getchar;
	kb->ak_polledio.cons_polledio_ischar = appletb_polled_ischar;
	kb->ak_polledio.cons_polledio_enter = NULL;
	kb->ak_polledio.cons_polledio_exit = NULL;
	kb->ak_polledio.cons_polledio_setled = NULL;
	kb->ak_polledio.cons_polledio_keycheck = NULL;
	qprocson(qp);

	mutex_enter(&kb->ak_lock);
	kb->ak_rq = qp;
	kb->ak_open = B_TRUE;
	kb->ak_last_mods = 0;
	bzero(kb->ak_last_raw, sizeof (kb->ak_last_raw));
	bzero(kb->ak_last_emit, sizeof (kb->ak_last_emit));
	mutex_exit(&kb->ak_lock);
	kbtrans_streams_enable(kb->ak_kbtrans);

	if (appletb_kbd_poll(atb) != 0)
		dev_err(atb->atb_dip, CE_WARN, "!touch bar keys: cannot poll");
	return (0);
}

static int
appletb_sclose(queue_t *qp, int flag, cred_t *credp)
{
	appletb_t *atb;
	appletb_kbd_t *kb;
	struct kbtrans *kbt;

	if (qp->q_ptr == &appletb_ctl_marker) {
		qprocsoff(qp);
		qp->q_ptr = WR(qp)->q_ptr = NULL;
		return (0);
	}
	atb = qp->q_ptr;
	kb = &atb->atb_kbd;
	appletb_kbd_stop(atb);
	mutex_enter(&kb->ak_lock);
	kb->ak_open = B_FALSE;
	kb->ak_rq = NULL;
	kbt = kb->ak_kbtrans;
	kb->ak_kbtrans = NULL;
	mutex_exit(&kb->ak_lock);
	if (kbt != NULL)
		(void) kbtrans_streams_fini(kbt);
	qprocsoff(qp);
	qp->q_ptr = WR(qp)->q_ptr = NULL;
	return (0);
}

/* the keyboard's console ioctls (as atopcase's) */
static void
appletb_kbd_ioctl(appletb_kbd_t *kb, queue_t *qp, mblk_t *mp)
{
	struct iocblk *iocp = (struct iocblk *)mp->b_rptr;
	mblk_t *datap;
	int err, tmp;

	switch (iocp->ioc_cmd) {
	case CONSOPENPOLLEDIO:
		if ((err = miocpullup(mp, sizeof (struct cons_polledio *))) !=
		    0) {
			miocnak(qp, mp, 0, err);
			return;
		}
		*(struct cons_polledio **)mp->b_cont->b_rptr = &kb->ak_polledio;
		mp->b_datap->db_type = M_IOCACK;
		iocp->ioc_error = 0;
		qreply(qp, mp);
		return;
	case CONSCLOSEPOLLEDIO:
	case CONSSETABORTENABLE:
	case KIOCCMD:
		miocack(qp, mp, 0, 0);
		return;
	case CONSSETKBDTYPE:
		if ((err = miocpullup(mp, sizeof (int))) != 0) {
			miocnak(qp, mp, 0, err);
			return;
		}
		tmp = *(int *)mp->b_cont->b_rptr;
		if (tmp != KB_PC && tmp != KB_USB) {
			miocnak(qp, mp, 0, EINVAL);
			return;
		}
		kb->ak_vkbd_type = tmp;
		miocack(qp, mp, 0, 0);
		return;
	case KIOCLAYOUT:
		if ((datap = allocb(sizeof (int), BPRI_HI)) == NULL) {
			miocnak(qp, mp, 0, ENOMEM);
			return;
		}
		*(int *)datap->b_wptr = kb->ak_layout;
		datap->b_wptr += sizeof (int);
		if (mp->b_cont != NULL)
			freemsg(mp->b_cont);
		mp->b_cont = datap;
		iocp->ioc_count = sizeof (int);
		mp->b_datap->db_type = M_IOCACK;
		iocp->ioc_error = 0;
		qreply(qp, mp);
		return;
	case KIOCSLAYOUT:
		if (iocp->ioc_count != TRANSPARENT) {
			miocnak(qp, mp, 0, EINVAL);
			return;
		}
		kb->ak_layout = (int)*(intptr_t *)mp->b_cont->b_rptr;
		miocack(qp, mp, 0, 0);
		return;
	default:
		miocnak(qp, mp, 0, EINVAL);
		return;
	}
}

/* /dev/appletb/ctl: GET and SET, I_STR or transparent */
#define	ATB_COPYIN	((void *)(uintptr_t)1)

static void
appletb_ctl_reply(queue_t *qp, mblk_t *mp, boolean_t transp)
{
	appletb_settings_t st;
	mblk_t *datap;

	(void) appletb_ctl_get(&st);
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
}

static void
appletb_ctl_ioctl(queue_t *qp, mblk_t *mp)
{
	struct iocblk *iocp = (struct iocblk *)mp->b_rptr;
	boolean_t transp = iocp->ioc_count == TRANSPARENT;
	int err;

	switch (iocp->ioc_cmd) {
	case APPLETB_IOC_GET:
		appletb_ctl_reply(qp, mp, transp);
		return;
	case APPLETB_IOC_SET:
		if (transp) {
			mcopyin(mp, ATB_COPYIN, sizeof (appletb_settings_t),
			    NULL);
			qreply(qp, mp);
			return;
		}
		if ((err = miocpullup(mp, sizeof (appletb_settings_t))) != 0) {
			miocnak(qp, mp, 0, err);
			return;
		}
		err = appletb_ctl_set((appletb_settings_t *)mp->b_cont->b_rptr);
		if (err != 0)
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
appletb_ctl_iocdata(queue_t *qp, mblk_t *mp)
{
	struct copyresp *csp = (struct copyresp *)mp->b_rptr;
	appletb_settings_t st;
	int err;

	if (csp->cp_rval != 0) {
		freemsg(mp);
		return;
	}
	if (csp->cp_private != ATB_COPYIN) {
		miocack(qp, mp, 0, 0);		/* our copyout is done */
		return;
	}
	if ((err = miocpullup(mp, sizeof (st))) != 0) {
		miocnak(qp, mp, 0, err);
		return;
	}
	bcopy(mp->b_cont->b_rptr, &st, sizeof (st));
	csp->cp_private = NULL;
	err = appletb_ctl_set(&st);
	if (err != 0)
		miocnak(qp, mp, 0, err);
	else
		miocack(qp, mp, 0, 0);
}

static int
appletb_wsrv(queue_t *qp)
{
	appletb_t *atb = qp->q_ptr;
	boolean_t ctl = (qp->q_ptr == &appletb_ctl_marker);
	mblk_t *mp;

	while ((mp = getq(qp)) != NULL) {
		if (!ctl && atb->atb_kbd.ak_kbtrans != NULL &&
		    kbtrans_streams_message(atb->atb_kbd.ak_kbtrans, mp) ==
		    KBTRANS_MESSAGE_HANDLED)
			continue;
		switch (mp->b_datap->db_type) {
		case M_IOCTL:
			if (ctl)
				appletb_ctl_ioctl(qp, mp);
			else
				appletb_kbd_ioctl(&atb->atb_kbd, qp, mp);
			continue;
		case M_IOCDATA:
			if (ctl)
				appletb_ctl_iocdata(qp, mp);
			else
				miocnak(qp, mp, 0, EINVAL);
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
appletb_rsrv(queue_t *qp)
{
	mblk_t *mp;

	while ((mp = getq(qp)) != NULL)
		freemsg(mp);
	return (0);
}

static struct module_info appletb_minfo = {
	.mi_idnum = 0x6174,
	.mi_idname = "appletb",
	.mi_minpsz = 0,
	.mi_maxpsz = 64,
	.mi_hiwat = 256,
	.mi_lowat = 128
};

static struct qinit appletb_rinit = {
	.qi_putp = NULL,
	.qi_srvp = appletb_rsrv,
	.qi_qopen = appletb_sopen,
	.qi_qclose = appletb_sclose,
	.qi_minfo = &appletb_minfo,
};

static struct qinit appletb_winit = {
	.qi_putp = putq,
	.qi_srvp = appletb_wsrv,
	.qi_qopen = appletb_sopen,
	.qi_qclose = appletb_sclose,
	.qi_minfo = &appletb_minfo,
};

struct streamtab appletb_str_info = {
	.st_rdinit = &appletb_rinit,
	.st_wrinit = &appletb_winit,
	.st_muxrinit = NULL,
	.st_muxwinit = NULL
};

/*
 * At attach, on the T2's Touch Bar keyboard interface: its interrupt IN
 * endpoint, its input report id, and the keyboard node.
 */
int
appletb_kbd_setup(appletb_t *atb)
{
	appletb_kbd_t *kb = &atb->atb_kbd;
	usb_ep_data_t *epd;

	epd = usb_lookup_ep_data(atb->atb_dip, atb->atb_dev_data,
	    atb->atb_own_if, 0, 0, USB_EP_ATTR_INTR, USB_EP_DIR_IN);
	if (epd == NULL)
		return (ENODEV);
	kb->ak_ep = epd->ep_descr;
	/* ak_rid: set by appletb_find_touchbar() (the modifiers' report) */
	mutex_init(&kb->ak_lock, NULL, MUTEX_DRIVER, NULL);
	kb->ak_vkbd_type = KB_USB;
	kb->ak_layout = KBTRANS_USBKB_DEFAULT_LAYOUT;
	mutex_enter(&appletb_keyindex_lock);
	if (appletb_keyindex_refs++ == 0)
		appletb_keyindex = kbtrans_usbkb_maptab_init();
	mutex_exit(&appletb_keyindex_lock);
	kb->ak_present = B_TRUE;
	if (ddi_create_minor_node(atb->atb_dip, "keyboard", S_IFCHR,
	    APPLETB_MINOR_KBD(atb->atb_inst), DDI_NT_KEYBOARD, 0) !=
	    DDI_SUCCESS) {
		appletb_kbd_fini(atb);
		return (EIO);
	}
	return (0);
}

void
appletb_kbd_fini(appletb_t *atb)
{
	appletb_kbd_t *kb = &atb->atb_kbd;

	if (!kb->ak_present)
		return;
	kb->ak_present = B_FALSE;
	mutex_enter(&appletb_keyindex_lock);
	if (--appletb_keyindex_refs == 0)
		kbtrans_usbkb_maptab_fini(&appletb_keyindex);
	mutex_exit(&appletb_keyindex_lock);
	mutex_destroy(&kb->ak_lock);
}

void
appletb_kbd_modinit(void)
{
	mutex_init(&appletb_keyindex_lock, NULL, MUTEX_DRIVER, NULL);
}

void
appletb_kbd_modfini(void)
{
	mutex_destroy(&appletb_keyindex_lock);
}

int
appletb_kbd_busy(appletb_t *atb)
{
	return (atb->atb_kbd.ak_present && atb->atb_kbd.ak_open);
}
