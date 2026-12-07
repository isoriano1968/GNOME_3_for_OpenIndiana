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
 * Userland unit test of appletb_find_usage(): the Makefile cuts the block
 * between "appletb hid lookup: begin" and "end" out of src/appletb_hid.c into
 * build/appletb_hid_lookup.h.  The descriptor is built like the Touch Bar's
 * (the real one, 634 bytes, is to be read on the machine): a keyboard
 * application collection with an input report (id 1) and the mode output
 * report (id 2, usage page 0x00ff usage 4), and a vendor collection
 * 0xff12:0x01 with the display feature report (id 3, usage 0x21) and a
 * 64-bit field as in the real descriptor.
 */

#include <sys/types.h>
#include <stdio.h>
#include <strings.h>
#include <sys/sysmacros.h>

#define	REPORT_INPUT	1
#define	REPORT_OUTPUT	2
#define	REPORT_FEATURE	3

typedef struct appletb_field {
	boolean_t	af_found;
	uint8_t		af_rid;
	uint8_t		af_type;
} appletb_field_t;

#include "appletb_hid_lookup.h"

static int failures, tests;

#define	CHECK(cond)	do {						\
	tests++;							\
	if (!(cond)) {							\
		(void) printf("FAIL line %d: %s\n", __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static const uint8_t tb[] = {
	0x05, 0x01, 0x09, 0x06, 0xa1, 0x01,		/* GD Keyboard app */
	0x85, 0x01,					/* report id 1 */
	0x05, 0x07, 0x19, 0x00, 0x29, 0x65,		/* keys 0-0x65 */
	0x15, 0x00, 0x25, 0x65, 0x75, 0x08, 0x95, 0x06,
	0x81, 0x00,					/* input array */
	0x85, 0x02,					/* report id 2 */
	0x05, 0xff, 0x09, 0x04,				/* 0x00ff:0004 mode */
	0x15, 0x00, 0x25, 0x03, 0x75, 0x08, 0x95, 0x01,
	0x91, 0x02,					/* output */
	0xc0,
	0x06, 0x12, 0xff, 0x09, 0x01, 0xa1, 0x01,	/* 0xff12:0001 app */
	0x85, 0x03,
	0x09, 0x51, 0x75, 0x40, 0x95, 0x01, 0xb1, 0x02,	/* 64-bit field */
	0x09, 0x21, 0x75, 0x08, 0x95, 0x0a, 0xb1, 0x02,	/* display */
	0xc0
};

/*
 * A keyboard-backlight interface as Linux hid-apple's magic backlight
 * expects it (vendor application 0xff00:0x0f; feature reports 1 =
 * brightness and 3 = power, each field 0 = the value and field 1 = the
 * flags and rate), with a padding item between the two fields of report 1.
 */
static const uint8_t kbl[] = {
	0x06, 0x00, 0xff, 0x09, 0x0f, 0xa1, 0x01,	/* 0xff00:000f app */
	0x85, 0x01,					/* report id 1 */
	0x09, 0x01, 0x15, 0x00, 0x26, 0xff, 0x01,	/* max 511 */
	0x75, 0x10, 0x95, 0x01, 0xb1, 0x02,		/* 16-bit value */
	0x75, 0x08, 0x95, 0x01, 0xb1, 0x03,		/* padding */
	0x09, 0x02, 0x26, 0xff, 0x7f,
	0x75, 0x10, 0x95, 0x01, 0xb1, 0x02,		/* flags + rate */
	0x85, 0x03,					/* report id 3 */
	0x09, 0x03, 0x25, 0x01,
	0x75, 0x10, 0x95, 0x01, 0xb1, 0x02,
	0x09, 0x02, 0x26, 0xff, 0x7f,
	0x75, 0x10, 0x95, 0x01, 0xb1, 0x02,
	0xc0
};

int
main(void)
{
	appletb_field_t f;

	CHECK(appletb_find_usage(tb, sizeof (tb), 0x00010006, 0x00ff0004, &f));
	CHECK(f.af_found && f.af_rid == 2 && f.af_type == REPORT_OUTPUT);

	CHECK(appletb_find_usage(tb, sizeof (tb), 0xff120001, 0xff120021, &f));
	CHECK(f.af_found && f.af_rid == 3 && f.af_type == REPORT_FEATURE);

	/* a usage outside the asked collection is not taken */
	CHECK(!appletb_find_usage(tb, sizeof (tb), 0xff120001, 0x00ff0004,
	    &f));
	CHECK(!f.af_found);
	/* keyboard key range: usage 0x0007003a (F1) is in the input array */
	CHECK(appletb_find_usage(tb, sizeof (tb), 0x00010006, 0x0007003a, &f));
	CHECK(f.af_rid == 1 && f.af_type == REPORT_INPUT);
	/* layouts: the mode byte, and the display after a 64-bit field */
	{
		int pos;
		uint_t sz, bits;

		bits = appletb_report_layout(tb, sizeof (tb), REPORT_OUTPUT, 2,
		    0x00ff0004, &pos, &sz);
		CHECK(bits == 8 && pos == 0 && sz == 8);
		bits = appletb_report_layout(tb, sizeof (tb), REPORT_FEATURE,
		    3, 0xff120021, &pos, &sz);
		CHECK(bits == 64 + 80 && pos == 64 && sz == 8);
		bits = appletb_report_layout(tb, sizeof (tb), REPORT_FEATURE,
		    3, 0xff120020, &pos, &sz);
		CHECK(pos == -1);
	}
	/* any application (0): the mode usage is found as well */
	CHECK(appletb_find_usage(tb, sizeof (tb), 0, 0x00ff0004, &f));
	CHECK(f.af_rid == 2 && f.af_type == REPORT_OUTPUT);
	/* longest reports with the id byte: input 1+6, feature 1+8+10 */
	CHECK(appletb_report_max(tb, sizeof (tb), REPORT_INPUT) == 7);
	CHECK(appletb_report_max(tb, sizeof (tb), REPORT_OUTPUT) == 2);
	CHECK(appletb_report_max(tb, sizeof (tb), REPORT_FEATURE) == 19);
	CHECK(appletb_report_max(tb, 0, REPORT_INPUT) == 0);
	/* truncated descriptors: no overrun, not found */
	CHECK(!appletb_find_usage(tb, 25, 0x00010006, 0x00ff0004, &f));
	CHECK(!appletb_find_usage(tb, 0, 0x00010006, 0x00ff0004, &f));

	/* application usages */
	CHECK(appletb_app_usage(tb, sizeof (tb)) == 0x00010006);
	CHECK(appletb_app_usage(kbl, sizeof (kbl)) == 0xff00000f);
	CHECK(appletb_app_usage(kbl, 5) == 0);
	/* magic backlight fields: padding skipped, lengths with it */
	{
		uint_t pos, sz, bits;
		int32_t lmax;

		bits = appletb_report_field(kbl, sizeof (kbl), REPORT_FEATURE,
		    1, 0, &pos, &sz, &lmax);
		CHECK(bits == 40 && pos == 0 && sz == 16 && lmax == 511);
		bits = appletb_report_field(kbl, sizeof (kbl), REPORT_FEATURE,
		    1, 1, &pos, &sz, &lmax);
		CHECK(bits == 40 && pos == 24 && sz == 16 && lmax == 32767);
		bits = appletb_report_field(kbl, sizeof (kbl), REPORT_FEATURE,
		    3, 0, &pos, &sz, &lmax);
		CHECK(bits == 32 && pos == 0 && lmax == 1);
		CHECK(appletb_report_field(kbl, sizeof (kbl), REPORT_FEATURE,
		    1, 2, &pos, &sz, &lmax) == 0);
		CHECK(appletb_report_field(kbl, sizeof (kbl), REPORT_INPUT,
		    1, 0, &pos, &sz, &lmax) == 0);
		CHECK(appletb_report_field(tb, sizeof (tb), REPORT_FEATURE,
		    1, 0, &pos, &sz, &lmax) == 0);
	}

	/* the keys /dev/appletb/keys takes (appletb_key_allowed()) */
	{
		static const uint32_t ok[] = { 0x29, 0x3a, 0x45, 0x7f, 0x80,
		    0x81, 0xa5, 0xa6, 0xa7, 0xa8, 0xe8, 0xea, 0xeb };
		static const uint32_t no[] = { 0, 0x04, 0x28, 0x2a, 0x39,
		    0x46, 0x7e, 0x82, 0xa4, 0xa9, 0xe0, 0xe7, 0xe9, 0xec,
		    0x100, 0x10029 };
		uint_t i;

		for (i = 0; i < sizeof (ok) / sizeof (ok[0]); i++)
			CHECK(appletb_key_allowed(ok[i]));
		for (i = 0; i < sizeof (no) / sizeof (no[0]); i++)
			CHECK(!appletb_key_allowed(no[i]));
	}

	(void) printf("appletb hid lookup: %d tests, %d failures\n", tests,
	    failures);
	return (failures == 0 ? 0 : 1);
}
