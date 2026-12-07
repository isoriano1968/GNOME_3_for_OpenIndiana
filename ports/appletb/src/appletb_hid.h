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

#ifndef _APPLETB_HID_H
#define	_APPLETB_HID_H

#include <sys/types.h>

/* HID report types, as in SET_REPORT's wValue */
#define	REPORT_INPUT		1
#define	REPORT_OUTPUT		2
#define	REPORT_FEATURE		3

typedef struct appletb_field {
	boolean_t	af_found;
	uint8_t		af_rid;
	uint8_t		af_type;	/* REPORT_* */
} appletb_field_t;

extern boolean_t appletb_find_usage(const uint8_t *, size_t, uint32_t,
    uint32_t, appletb_field_t *);
extern uint_t appletb_report_layout(const uint8_t *, size_t, uint8_t,
    uint8_t, uint32_t, int *, uint_t *);
extern uint_t appletb_report_max(const uint8_t *, size_t, uint8_t);
extern uint32_t appletb_app_usage(const uint8_t *, size_t);
extern boolean_t appletb_key_allowed(uint32_t);
extern uint_t appletb_report_field(const uint8_t *, size_t, uint8_t, uint8_t,
    uint_t, uint_t *, uint_t *, int32_t *);

#endif /* _APPLETB_HID_H */
