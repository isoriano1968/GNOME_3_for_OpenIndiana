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

#ifndef _APPLETP_IO_H
#define	_APPLETP_IO_H

/*
 * appletp(4D) settings on /dev/appletp/ctl (ioctl(2), transparent or
 * I_STR).  A setting of -1 in a SET request leaves it unchanged.  The
 * keys of appletpctl(8) are atopcasectl(8)'s, so the Mac Input settings
 * app serves both trackpads alike.
 */

#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define	APPLETP_IOC			(('a' << 16) | ('p' << 8))
#define	APPLETP_IOC_GET			(APPLETP_IOC | 1)
#define	APPLETP_IOC_SET			(APPLETP_IOC | 2)

#define	APPLETP_SETTINGS_VERS		1

typedef struct appletp_settings {
	uint32_t	aps_vers;
	int32_t		aps_multitouch;
	int32_t		aps_tap;
	int32_t		aps_natural;
	int32_t		aps_twofinger;
	int32_t		aps_speed;		/* 1-10 */
	int32_t		aps_scroll_speed;	/* 1-10 */
	int32_t		aps_palm;		/* 0 = off */
	int32_t		aps_horiz;
	int32_t		aps_dwt_ms;		/* disable while typing, 0 off */
	int32_t		aps_spare[6];
} appletp_settings_t;

#ifdef __cplusplus
}
#endif

#endif /* _APPLETP_IO_H */
