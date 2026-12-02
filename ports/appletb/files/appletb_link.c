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
 * devfsadm(8) link module for appletb(4D): /dev/appletb/ctl, the Touch
 * Bar's settings.  Every appletb instance has a ctl node and each one
 * reaches all Touch Bar devices (the T2 has two), so the link names any of
 * them.  As ports/atopcase/files/atopcase_link.c.
 */

#include <string.h>
#include <devfsadm.h>

static int
appletb_link(di_minor_t minor, di_node_t node)
{
	const char *name = di_minor_name(minor);

	if (name != NULL && strcmp(name, "ctl") == 0)
		(void) devfsadm_mklink("appletb/ctl", node, minor, 0);
	return (DEVFSADM_CONTINUE);
}

static devfsadm_create_t appletb_cbt[] = {
	{ "pseudo", "ddi_pseudo", "appletb",
	    TYPE_EXACT | DRV_EXACT, ILEVEL_0, appletb_link,
	},
};

DEVFSADM_CREATE_INIT_V0(appletb_cbt);

static devfsadm_remove_t appletb_remove_cbt[] = {
	{ "pseudo", "^appletb/ctl$", RM_ALWAYS | RM_PRE | RM_HOT,
	    ILEVEL_0, devfsadm_rm_all
	},
};

DEVFSADM_REMOVE_INIT_V0(appletb_remove_cbt);
