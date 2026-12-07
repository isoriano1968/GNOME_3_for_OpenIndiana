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

#ifndef _APPLETB_FN_H
#define	_APPLETB_FN_H

/*
 * The Fn state of the Mac's internal keyboard, for appletbfb (which links
 * against drv/appletb): appletb holds the keyboard driver's Fn function
 * (applebce on the T2 Macs, atopcase on the T1 Macs) and passes every
 * change on.  appletb_fn_add() returns 0, ENOSPC or ENOENT (no Fn
 * function); no call of cb runs after appletb_fn_remove(cb) returns.
 */
#include <sys/types.h>
#include <sys/sunddi.h>

extern int appletb_fn_add(dev_info_t *, boolean_t, void (*)(boolean_t));
extern void appletb_fn_remove(void (*)(boolean_t));

#endif /* _APPLETB_FN_H */
