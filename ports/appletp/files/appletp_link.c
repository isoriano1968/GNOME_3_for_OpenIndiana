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
 * devfsadm(8) link module for appletp(4D): /dev/appletp/mouse (the T2
 * Mac's trackpad as a relative VUID mouse, read by Xorg through
 * 60-appletp-trackpad.conf).  As ports/atopcase/files/atopcase_link.c.
 */

#include <string.h>
#include <devfsadm.h>

static int
appletp_link(di_minor_t minor, di_node_t node)
{
	const char *name = di_minor_name(minor);

	if (name == NULL || strcmp(name, "mouse") != 0)
		return (DEVFSADM_CONTINUE);
	/* one trackpad per Mac: the first instance is the link */
	if (di_instance(node) != 0)
		return (DEVFSADM_CONTINUE);
	(void) devfsadm_mklink("appletp/mouse", node, minor, 0);
	return (DEVFSADM_CONTINUE);
}

static devfsadm_create_t appletp_cbt[] = {
	{ "mouse", "ddi_mouse", "appletp",
	    TYPE_EXACT | DRV_EXACT, ILEVEL_0, appletp_link,
	},
};

DEVFSADM_CREATE_INIT_V0(appletp_cbt);

static devfsadm_remove_t appletp_remove_cbt[] = {
	{ "mouse", "^appletp/mouse$", RM_ALWAYS | RM_PRE | RM_HOT,
	    ILEVEL_0, devfsadm_rm_all
	},
};

DEVFSADM_REMOVE_INIT_V0(appletp_remove_cbt);
