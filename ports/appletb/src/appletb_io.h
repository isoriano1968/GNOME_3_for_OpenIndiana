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

#ifndef _APPLETB_IO_H
#define	_APPLETB_IO_H

/*
 * appletb(4D) settings on /dev/appletb/ctl (ioctl(2) on the character
 * node), the same on the T1 Macs (2016-2017) and the T2 Macs (2018-2020).
 * A setting of -1 in a SET request leaves it unchanged.  Used by
 * appletbctl(8), the Mac Input settings app and the idle agent.
 */

#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define	APPLETB_IOC			(('a' << 16) | ('t' << 8))
#define	APPLETB_IOC_GET			(APPLETB_IOC | 1)
#define	APPLETB_IOC_SET			(APPLETB_IOC | 2)

/*
 * 2: ats_kbd_bl, ats_kbd_bl_max (23512.8); a SET of version 1 leaves the
 * keyboard backlight alone (its fields were spare, sent as 0).
 */
#define	APPLETB_SETTINGS_VERS		2
#define	APPLETB_SETTINGS_VERS1		1

/* ats_mode: what the bar shows */
#define	APPLETB_MODE_ESC		0	/* Esc only */
#define	APPLETB_MODE_FN			1	/* Esc, F1-F12 */
#define	APPLETB_MODE_SPCL		2	/* brightness, media, volume */
#define	APPLETB_MODE_OFF		3

/* ats_bright: the backlight */
#define	APPLETB_BRIGHT_OFF		0
#define	APPLETB_BRIGHT_DIM		1
#define	APPLETB_BRIGHT_ON		2

/*
 * ats_kbd_bl: the keyboard backlight of the T2 Macs (the 8102 device's
 * keyboard backlight interface, Linux hid-apple's magic backlight,
 * "apple::kbd_backlight" / ":white:kbd_backlight"), 0 (off) to
 * ats_kbd_bl_max; ats_kbd_bl_max is GET only, 0 without one (present bit
 * 2).  The T1 Macs' keyboard backlight is atopcase(4D)'s.
 */
typedef struct appletb_settings {
	uint32_t	ats_vers;
	int32_t		ats_mode;
	int32_t		ats_bright;
	int32_t		ats_present;	/* GET: bit 0 mode, bit 1 backlight, */
					/* bit 2 keyboard backlight */
	int32_t		ats_kbd_bl;
	int32_t		ats_kbd_bl_max;
	int32_t		ats_spare[2];
} appletb_settings_t;

#ifdef __cplusplus
}
#endif

#endif /* _APPLETB_IO_H */
