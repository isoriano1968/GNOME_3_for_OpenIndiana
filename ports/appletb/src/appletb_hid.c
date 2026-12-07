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
 * HID report descriptor lookups shared by appletb (the Touch Bar's mode,
 * keys and backlight) and appletbfb (the Touch Bar display's digitizer).
 * Plain functions of a descriptor buffer: the port's userland unit test
 * (files/appletb_hid_test.c) builds the block between the markers.
 */

#include <sys/types.h>
#include <sys/systm.h>
#include <sys/sysmacros.h>
#include "appletb_hid.h"

/* appletb hid lookup: begin (also built by the port's userland unit test) */

/*
 * Find, in a report descriptor, the report (id, type) of the first main
 * item that carries usage `usage' inside the application collection
 * `app' (0: any application collection).  Returns B_TRUE when found.
 */
boolean_t
appletb_find_usage(const uint8_t *d, size_t len, uint32_t app, uint32_t usage,
    appletb_field_t *af)
{
#define	ATB_MAX_DEPTH	16
#define	ATB_MAX_USAGES	32
	uint32_t page = 0, usages[ATB_MAX_USAGES], coll[ATB_MAX_DEPTH];
	uint32_t umin = 0, umax = 0;
	uint_t nusages = 0, depth = 0, i;
	boolean_t range = B_FALSE;
	uint8_t rid = 0;
	size_t off = 0;

	bzero(af, sizeof (*af));
	while (off < len) {
		uint8_t pfx = d[off++];
		uint_t size = pfx & 0x3, type = (pfx >> 2) & 0x3;
		uint_t tag = pfx >> 4;
		uint32_t v = 0;

		if (pfx == 0xfe) {		/* long item */
			if (off + 2 > len)
				break;
			off += 2 + d[off];
			continue;
		}
		if (size == 3)
			size = 4;
		if (off + size > len)
			break;
		for (i = 0; i < size; i++)
			v |= (uint32_t)d[off + i] << (8 * i);
		off += size;

		if (type == 1) {			/* global */
			if (tag == 0x0)
				page = v;
			else if (tag == 0x8)
				rid = v & 0xff;
			continue;
		}
		if (type == 2) {			/* local */
			uint32_t full = size == 4 ? v : (page << 16) | v;

			if (tag == 0x0 && nusages < ATB_MAX_USAGES)
				usages[nusages++] = full;
			else if (tag == 0x1) {
				umin = full;
				range = B_TRUE;
			} else if (tag == 0x2) {
				umax = full;
				range = B_TRUE;
			}
			continue;
		}
		if (type != 0)
			continue;

		/* main items */
		switch (tag) {
		case 0xa:				/* collection */
			if (depth < ATB_MAX_DEPTH)
				coll[depth] = nusages > 0 ? usages[0] : 0;
			depth++;
			break;
		case 0xc:				/* end collection */
			if (depth > 0)
				depth--;
			break;
		case 0x8:				/* input */
		case 0x9:				/* output */
		case 0xb: {				/* feature */
			boolean_t hit = B_FALSE;

			if (depth == 0 || (app != 0 && coll[0] != app))
				break;
			for (i = 0; i < nusages; i++) {
				if (usages[i] == usage)
					hit = B_TRUE;
			}
			if (range && usage >= umin && usage <= umax)
				hit = B_TRUE;
			if (hit) {
				af->af_found = B_TRUE;
				af->af_rid = rid;
				af->af_type = tag == 0x8 ? REPORT_INPUT :
				    tag == 0x9 ? REPORT_OUTPUT :
				    REPORT_FEATURE;
				return (B_TRUE);
			}
			break;
		}
		}
		nusages = 0;
		range = B_FALSE;
		umin = umax = 0;
	}
	return (B_FALSE);
#undef	ATB_MAX_DEPTH
#undef	ATB_MAX_USAGES
}

/*
 * The layout of report (type, rid): its length in bits, and the bit
 * offset and size of the first field that carries `usage' (pos -1 when
 * none).  The report id byte, if any, is not counted.
 */
uint_t
appletb_report_layout(const uint8_t *d, size_t len, uint8_t rtype,
    uint8_t want_rid, uint32_t usage, int *pos, uint_t *fsize)
{
#define	ATB_MAX_USAGES	32
	uint32_t page = 0, usages[ATB_MAX_USAGES], umin = 0, umax = 0;
	uint32_t rsize = 0, rcount = 0;
	uint_t nusages = 0, bits = 0, i;
	boolean_t range = B_FALSE;
	uint8_t rid = 0;
	size_t off = 0;

	*pos = -1;
	*fsize = 0;
	while (off < len) {
		uint8_t pfx = d[off++];
		uint_t size = pfx & 0x3, type = (pfx >> 2) & 0x3;
		uint_t tag = pfx >> 4;
		uint32_t v = 0;

		if (pfx == 0xfe) {
			if (off + 2 > len)
				break;
			off += 2 + d[off];
			continue;
		}
		if (size == 3)
			size = 4;
		if (off + size > len)
			break;
		for (i = 0; i < size; i++)
			v |= (uint32_t)d[off + i] << (8 * i);
		off += size;
		if (type == 1) {
			if (tag == 0x0)
				page = v;
			else if (tag == 0x7)
				rsize = v;
			else if (tag == 0x8)
				rid = v & 0xff;
			else if (tag == 0x9)
				rcount = v;
			continue;
		}
		if (type == 2) {
			uint32_t full = size == 4 ? v : (page << 16) | v;

			if (tag == 0x0 && nusages < ATB_MAX_USAGES)
				usages[nusages++] = full;
			else if (tag == 0x1) {
				umin = full;
				range = B_TRUE;
			} else if (tag == 0x2) {
				umax = full;
				range = B_TRUE;
			}
			continue;
		}
		if (type == 0 && (tag == 0x8 || tag == 0x9 || tag == 0xb)) {
			uint8_t t = tag == 0x8 ? REPORT_INPUT :
			    tag == 0x9 ? REPORT_OUTPUT : REPORT_FEATURE;

			if (t == rtype && rid == want_rid) {
				for (i = 0; i < rcount && *pos < 0; i++) {
					uint32_t u = nusages > 0 ?
					    usages[MIN(i, nusages - 1)] :
					    range ? umin + i : 0;

					if (u == usage || (range &&
					    usage >= umin && usage <= umax &&
					    nusages == 0 && umin + i == usage)) {
						*pos = (int)(bits + i * rsize);
						*fsize = rsize;
					}
				}
				bits += rsize * rcount;
			}
		}
		if (type == 0) {
			nusages = 0;
			range = B_FALSE;
			umin = umax = 0;
		}
	}
	return (bits);
#undef	ATB_MAX_USAGES
}


/*
 * The longest report of type rtype, in bytes, the report id byte
 * included when the descriptor uses report ids (what usbhid asks of an
 * interrupt IN transfer); 0 when the descriptor has none.
 */
uint_t
appletb_report_max(const uint8_t *d, size_t len, uint8_t rtype)
{
#define	ATB_MAX_RIDS	256
	uint32_t rsize = 0, rcount = 0;
	uint32_t bits[ATB_MAX_RIDS];
	boolean_t ids = B_FALSE;
	uint_t i, best = 0;
	uint8_t rid = 0;
	size_t off = 0;

	bzero(bits, sizeof (bits));
	while (off < len) {
		uint8_t pfx = d[off++];
		uint_t size = pfx & 0x3, type = (pfx >> 2) & 0x3;
		uint_t tag = pfx >> 4;
		uint32_t v = 0;

		if (pfx == 0xfe) {
			if (off + 2 > len)
				break;
			off += 2 + d[off];
			continue;
		}
		if (size == 3)
			size = 4;
		if (off + size > len)
			break;
		for (i = 0; i < size; i++)
			v |= (uint32_t)d[off + i] << (8 * i);
		off += size;
		if (type == 1) {
			if (tag == 0x7)
				rsize = v;
			else if (tag == 0x8) {
				rid = v & 0xff;
				ids = B_TRUE;
			} else if (tag == 0x9)
				rcount = v;
			continue;
		}
		if (type == 0 && (tag == 0x8 || tag == 0x9 || tag == 0xb)) {
			uint8_t t = tag == 0x8 ? REPORT_INPUT :
			    tag == 0x9 ? REPORT_OUTPUT : REPORT_FEATURE;

			if (t == rtype)
				bits[rid] += rsize * rcount;
		}
	}
	for (i = 0; i < ATB_MAX_RIDS; i++) {
		uint_t n = (bits[i] + 7) / 8;

		if (n > 0 && n + (ids ? 1 : 0) > best)
			best = n + (ids ? 1 : 0);
	}
	return (best);
#undef	ATB_MAX_RIDS
}

/*
 * The usage of the first top-level (application) collection: what a HID
 * interface is (Linux hid_device collection[0].usage).  0 when none.
 */
uint32_t
appletb_app_usage(const uint8_t *d, size_t len)
{
	uint32_t page = 0, usage = 0;
	uint_t i;
	size_t off = 0;

	while (off < len) {
		uint8_t pfx = d[off++];
		uint_t size = pfx & 0x3, type = (pfx >> 2) & 0x3;
		uint_t tag = pfx >> 4;
		uint32_t v = 0;

		if (pfx == 0xfe) {
			if (off + 2 > len)
				break;
			off += 2 + d[off];
			continue;
		}
		if (size == 3)
			size = 4;
		if (off + size > len)
			break;
		for (i = 0; i < size; i++)
			v |= (uint32_t)d[off + i] << (8 * i);
		off += size;
		if (type == 1 && tag == 0x0)
			page = v;
		else if (type == 2 && tag == 0x0 && usage == 0)
			usage = size == 4 ? v : (page << 16) | v;
		else if (type == 0 && tag == 0xa)
			return (usage);
		else if (type == 0)
			usage = 0;
	}
	return (0);
}

/*
 * Field `idx' (the idx-th main item with usages, as Linux's
 * report->field[idx]; padding is no field) of
 * report (type, rid): the bit offset and size of its first element and
 * its logical maximum.  Returns the report length in bits (without the
 * id byte), 0 when the report has no such field.
 */
uint_t
appletb_report_field(const uint8_t *d, size_t len, uint8_t rtype,
    uint8_t want_rid, uint_t idx, uint_t *pos, uint_t *fsize, int32_t *lmax)
{
	uint32_t rsize = 0, rcount = 0;
	int32_t lmaxv = 0;
	uint_t bits = 0, n = 0, i;
	boolean_t found = B_FALSE, used = B_FALSE;
	uint8_t rid = 0;
	size_t off = 0;

	while (off < len) {
		uint8_t pfx = d[off++];
		uint_t size = pfx & 0x3, type = (pfx >> 2) & 0x3;
		uint_t tag = pfx >> 4;
		uint32_t v = 0;

		if (pfx == 0xfe) {
			if (off + 2 > len)
				break;
			off += 2 + d[off];
			continue;
		}
		if (size == 3)
			size = 4;
		if (off + size > len)
			break;
		for (i = 0; i < size; i++)
			v |= (uint32_t)d[off + i] << (8 * i);
		off += size;
		if (type == 1) {
			if (tag == 0x2) {		/* logical maximum */
				if (size == 1)
					lmaxv = (int8_t)v;
				else if (size == 2)
					lmaxv = (int16_t)v;
				else
					lmaxv = (int32_t)v;
			} else if (tag == 0x7)
				rsize = v;
			else if (tag == 0x8)
				rid = v & 0xff;
			else if (tag == 0x9)
				rcount = v;
			continue;
		}
		if (type == 2 && tag <= 0x2) {		/* usage, min, max */
			used = B_TRUE;
			continue;
		}
		if (type == 0 && (tag == 0x8 || tag == 0x9 || tag == 0xb)) {
			uint8_t t = tag == 0x8 ? REPORT_INPUT :
			    tag == 0x9 ? REPORT_OUTPUT : REPORT_FEATURE;

			/* a main item without usages is padding, no field */
			if (t == rtype && rid == want_rid) {
				if (used && n == idx && rcount > 0) {
					*pos = bits;
					*fsize = rsize;
					*lmax = lmaxv;
					found = B_TRUE;
				}
				if (used)
					n++;
				bits += rsize * rcount;
			}
		}
		if (type == 0)
			used = B_FALSE;
	}
	return (found ? bits : 0);
}

/*
 * The keys /dev/appletb/keys takes (appletb_io.h): Esc, F1-F12 and what
 * the special-keys mode sends (appletb_kbd.c, appletb_spcl_map()).
 */
boolean_t
appletb_key_allowed(uint32_t u)
{
	return (u == 0x29 ||			/* Esc */
	    (u >= 0x3a && u <= 0x45) ||		/* F1-F12 */
	    (u >= 0x7f && u <= 0x81) ||		/* mute, volume up/down */
	    (u >= 0xa5 && u <= 0xa8) ||		/* brightness, kbd light */
	    u == 0xe8 || u == 0xea || u == 0xeb);	/* media */
}

/* appletb hid lookup: end */
