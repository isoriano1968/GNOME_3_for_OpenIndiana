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

#ifndef _ATOPCASE_IO_H
#define	_ATOPCASE_IO_H

/*
 * atopcase(4D) settings on /dev/atopcase/ctl, read and written with
 * I_STR ioctls (atopcasectl(8)).  Reading needs nothing; writing needs
 * sys_devices (as opening the keyboard).  A setting of -1 in a SET
 * request leaves it unchanged.
 */

#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define	ATOPCASE_IOC			(('a' << 16) | ('c' << 8))
#define	ATOPCASE_IOC_GET		(ATOPCASE_IOC | 1)
#define	ATOPCASE_IOC_SET		(ATOPCASE_IOC | 2)

#define	ATOPCASE_SETTINGS_VERS		1

typedef struct atopcase_settings {
	uint32_t	ast_vers;
	int32_t		ast_multitouch;	/* trackpad in raw (multitouch) mode */
	int32_t		ast_tap;	/* tap to click */
	int32_t		ast_natural;	/* natural (content) scrolling */
	int32_t		ast_twofinger;	/* two-finger click/tap: right */
	int32_t		ast_ctrl_click;	/* Ctrl + click: right */
	int32_t		ast_speed;	/* pointer speed 1-10 */
	int32_t		ast_scroll_speed; /* scroll speed 1-10 */
	int32_t		ast_palm;	/* ignore contacts wider, 0 = off */
	int32_t		ast_iso_swap;	/* swap ISO keys ^ and < (0x35/0x64) */
	int32_t		ast_backlight;	/* keyboard backlight 0-100 */
	int32_t		ast_horiz;	/* horizontal two-finger scrolling */
	int32_t		ast_spare[7];
} atopcase_settings_t;

#ifdef __cplusplus
}
#endif

#endif /* _ATOPCASE_IO_H */
