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

#ifndef _APPLETBFB_IO_H
#define	_APPLETBFB_IO_H

/*
 * appletbfb(4D): the T2 Touch Bar as a display (/dev/appletb/display)
 * and its digitizer (/dev/appletb/touch), for a drawing daemon such as
 * appletb-dock(8).  The Touch Bar shows them in its second USB
 * configuration only (appletb-display(8) selects it).
 *
 * The display is a framebuffer of ai_width x ai_height pixels in the
 * orientation Linux appletbdrm gives its DRM mode: 60 wide and 2170 high,
 * row 0 at the bar's left end, column ai_width - 1 at its top edge.  A
 * client draws the bar's landscape picture rotated by 90 degrees
 * (landscape (X, Y) is framebuffer (ai_width - 1 - Y, X)) and hands a
 * rectangle of XRGB8888 pixels (the memory layout of a little-endian
 * 32-bit 0xXXRRGGBB, cairo's CAIRO_FORMAT_RGB24/ARGB32 on x86) to
 * APPLETBFB_IOC_FLUSH; the driver converts it to the bar's own format and
 * sends it.  The structures have the same layout in 32- and 64-bit
 * programs.
 *
 * The touch node gives fixed-size appletbfb_event_t records by read(2)
 * and poll(2): the digitizer's raw HID input reports (parsed with its
 * report descriptor, APPLETBFB_IOC_RDESC) and the Fn key's state.
 */

#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define	APPLETBFB_IOC		(('t' << 16) | ('f' << 8))
#define	APPLETBFB_IOC_INFO	(APPLETBFB_IOC | 1)	/* display, touch */
#define	APPLETBFB_IOC_FLUSH	(APPLETBFB_IOC | 2)	/* display */
#define	APPLETBFB_IOC_CLEAR	(APPLETBFB_IOC | 3)	/* display */
#define	APPLETBFB_IOC_RDESC	(APPLETBFB_IOC | 4)	/* touch */

#define	APPLETBFB_VERS		1

typedef struct appletbfb_info {
	uint32_t	ai_vers;
	uint32_t	ai_width;	/* framebuffer: 60 */
	uint32_t	ai_height;	/* framebuffer: 2170 */
	uint32_t	ai_dev_width;	/* as the bar reports it: 2170 */
	uint32_t	ai_dev_height;	/* 60 */
	uint32_t	ai_bpp;		/* the bar's: 24 */
	uint32_t	ai_spare[4];
} appletbfb_info_t;

/* a rectangle of the framebuffer, pixels XRGB8888 from af_pixels on */
typedef struct appletbfb_flush {
	uint32_t	af_x;
	uint32_t	af_y;
	uint32_t	af_w;
	uint32_t	af_h;
	uint32_t	af_stride;	/* bytes from one row to the next */
	uint32_t	af_pad;
	uint64_t	af_pixels;	/* address of pixel (af_x, af_y) */
} appletbfb_flush_t;

#define	APPLETBFB_RDESC_MAX	2048

typedef struct appletbfb_rdesc {
	uint32_t	ar_len;
	uint32_t	ar_pad;
	uint8_t		ar_desc[APPLETBFB_RDESC_MAX];
} appletbfb_rdesc_t;

#define	APPLETBFB_EV_REPORT	1	/* ae_data: an input report */
#define	APPLETBFB_EV_FN		2	/* ae_data[0]: Fn held (1) or not */
#define	APPLETBFB_EV_LOST	3	/* records were lost before this */

#define	APPLETBFB_EV_DATA	256

typedef struct appletbfb_event {
	uint16_t	ae_type;
	uint16_t	ae_len;		/* bytes of ae_data */
	uint32_t	ae_seq;
	uint64_t	ae_time;	/* gethrtime(), ns */
	uint8_t		ae_data[APPLETBFB_EV_DATA];
} appletbfb_event_t;

#ifdef __cplusplus
}
#endif

#endif /* _APPLETBFB_IO_H */
