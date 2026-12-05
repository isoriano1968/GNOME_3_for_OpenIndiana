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
 * Generates the tables of ../src/bwfm_srom12_tbl.h (after its licence
 * and #defines) from Broadcom's bcmsrom_tbl.h and bcmsrom_fmt.h
 * (bcmdhd, $Id: bcmsrom_tbl.h 553564 2015-04-30 $).  In a directory
 * with those two files, an empty sbpcmcia.h, and a wlioctl.h that
 * defines the WL_CHAN_FREQ_RANGE_*, HNBU_* and OTP_* names bcmsrom_tbl.h
 * uses (any value; only pci_sromvars and perpath_pci_sromvars are read):
 *
 *	cc -I. -w -o gen gen_srom12_tbl.c && ./gen
 */
#include <stdio.h>
#include <stdint.h>
typedef uint32_t uint32;
typedef uint16_t uint16;
typedef uint8_t uint8;
#include "bcmsrom_tbl.h"

static void
dump(const char *tn, const sromvar_t *t, int rev)
{
	uint32 sr = 1u << rev;
	const sromvar_t *s;

	(void) printf("static const struct bwfm_sromvar %s[] = {\n", tn);
	for (s = t; s->name != NULL; s++) {
		if ((s->revmask & sr) == 0 || (s->flags & SRFL_NOVAR))
			continue;
		for (;;) {
			(void) printf("\t{ \"%s\", 0x%03x, %u, 0x%04x },\n",
			    s->name, s->flags, s->off, s->mask);
			if (!(s->flags & SRFL_MORE))
				break;
			s++;
		}
	}
	(void) printf("\t{ NULL, 0, 0, 0 }\n};\n");
}

int
main(void)
{
	dump("bwfm_srom12_vars", pci_sromvars, 12);
	dump("bwfm_srom12_pathvars", perpath_pci_sromvars, 12);
	return (0);
}
