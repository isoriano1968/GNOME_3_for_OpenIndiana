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
 * atopcase settings node, /dev/atopcase/ctl (minor "ctl"): trackpad
 * gestures, the ISO key swap and the keyboard backlight, read and set by
 * atopcasectl(8) with I_STR ioctls (atopcase_io.h).  Any number of opens;
 * ATOPCASE_IOC_SET needs sys_devices.  The settings are the driver's
 * global tunables, so mdb -kw and /etc/system set the same values.
 */

#include <sys/types.h>
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/stream.h>
#include <sys/strsun.h>
#include <sys/stropts.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/policy.h>
#include <sys/sysmacros.h>

#include "atopcase.h"
#include "atopcase_io.h"

/* q_ptr of a ctl stream */
int atopcase_ctl_marker;

int
atopcase_ctl_open(atopcase_t *sc, queue_t *qp, int sflag)
{
	if (sflag != 0)
		return (EINVAL);
	if (qp->q_ptr != NULL)
		return (0);
	qp->q_ptr = &atopcase_ctl_marker;
	WR(qp)->q_ptr = &atopcase_ctl_marker;
	qprocson(qp);
	return (0);
}

int
atopcase_ctl_close(queue_t *qp)
{
	qprocsoff(qp);
	qp->q_ptr = NULL;
	WR(qp)->q_ptr = NULL;
	return (0);
}

static void
atopcase_ctl_get(atopcase_t *sc, atopcase_settings_t *as)
{
	bzero(as, sizeof (*as));
	as->ast_vers = ATOPCASE_SETTINGS_VERS;
	as->ast_multitouch = sc->as_tpad.at_raw ? 1 : 0;
	as->ast_tap = atopcase_tp_tap;
	as->ast_natural = atopcase_tp_natural;
	as->ast_twofinger = atopcase_tp_twofinger;
	as->ast_ctrl_click = atopcase_ctrl_click;
	as->ast_speed = atopcase_tp_speed;
	as->ast_scroll_speed = atopcase_tp_scroll_speed;
	as->ast_palm = atopcase_tp_palm;
	as->ast_iso_swap = atopcase_iso_swap;
	as->ast_backlight = sc->as_bl_level;
	as->ast_horiz = atopcase_tp_horiz;
}

/* -1 leaves a setting as it is; others are checked against their range */
static int
atopcase_ctl_set(atopcase_t *sc, const atopcase_settings_t *as)
{
#define	CHK(v, lo, hi)	((v) == -1 || ((v) >= (lo) && (v) <= (hi)))
#define	SET(var, v)	do { if ((v) != -1) (var) = (v); } while (0)

	if (as->ast_vers != ATOPCASE_SETTINGS_VERS)
		return (ENOTSUP);
	if (!CHK(as->ast_multitouch, 0, 1) || !CHK(as->ast_tap, 0, 1) || !CHK(as->ast_natural, 0, 1) ||
	    !CHK(as->ast_twofinger, 0, 1) || !CHK(as->ast_ctrl_click, 0, 1) ||
	    !CHK(as->ast_speed, 1, 10) || !CHK(as->ast_scroll_speed, 1, 10) ||
	    !CHK(as->ast_palm, 0, 30000) || !CHK(as->ast_iso_swap, 0, 1) ||
	    !CHK(as->ast_backlight, 0, 100) || !CHK(as->ast_horiz, 0, 1))
		return (EINVAL);

	SET(atopcase_tp_tap, as->ast_tap);
	SET(atopcase_tp_natural, as->ast_natural);
	SET(atopcase_tp_twofinger, as->ast_twofinger);
	SET(atopcase_ctrl_click, as->ast_ctrl_click);
	SET(atopcase_tp_speed, as->ast_speed);
	SET(atopcase_tp_scroll_speed, as->ast_scroll_speed);
	SET(atopcase_tp_palm, as->ast_palm);
	SET(atopcase_iso_swap, as->ast_iso_swap);
	SET(atopcase_tp_horiz, as->ast_horiz);
	if (as->ast_multitouch != -1) {
		atopcase_tp_raw = as->ast_multitouch;
		if ((as->ast_multitouch != 0) != (sc->as_tpad.at_raw != 0))
			atopcase_request_multitouch(sc, as->ast_multitouch != 0);
	}
	if (as->ast_backlight != -1)
		atopcase_request_backlight(sc, as->ast_backlight);
	return (0);
#undef	CHK
#undef	SET
}

static void
atopcase_ctl_ioctl(atopcase_t *sc, queue_t *qp, mblk_t *mp)
{
	struct iocblk *iocp = (struct iocblk *)mp->b_rptr;
	atopcase_settings_t as;
	mblk_t *datap;
	int err;

	if (iocp->ioc_count == TRANSPARENT) {	/* I_STR only */
		miocnak(qp, mp, 0, EINVAL);
		return;
	}

	switch (iocp->ioc_cmd) {
	case ATOPCASE_IOC_GET:
		if ((datap = allocb(sizeof (as), BPRI_HI)) == NULL) {
			miocnak(qp, mp, 0, ENOMEM);
			return;
		}
		atopcase_ctl_get(sc, &as);
		bcopy(&as, datap->b_wptr, sizeof (as));
		datap->b_wptr += sizeof (as);
		if (mp->b_cont != NULL)
			freemsg(mp->b_cont);
		mp->b_cont = datap;
		miocack(qp, mp, sizeof (as), 0);
		return;

	case ATOPCASE_IOC_SET:
		if (secpolicy_console(iocp->ioc_cr) != 0) {
			miocnak(qp, mp, 0, EPERM);
			return;
		}
		if ((err = miocpullup(mp, sizeof (as))) != 0) {
			miocnak(qp, mp, 0, err);
			return;
		}
		bcopy(mp->b_cont->b_rptr, &as, sizeof (as));
		if ((err = atopcase_ctl_set(sc, &as)) != 0) {
			miocnak(qp, mp, 0, err);
			return;
		}
		miocack(qp, mp, 0, 0);
		return;

	default:
		miocnak(qp, mp, 0, EINVAL);
		return;
	}
}

int
atopcase_ctl_wsrv(queue_t *qp)
{
	atopcase_t *sc = atopcase_state;
	mblk_t *mp;

	while ((mp = getq(qp)) != NULL) {
		switch (mp->b_datap->db_type) {
		case M_IOCTL:
			if (sc == NULL)
				miocnak(qp, mp, 0, ENXIO);
			else
				atopcase_ctl_ioctl(sc, qp, mp);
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
