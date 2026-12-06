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
 * bwfm_srom.c: the board's SROM (revision 11) or OTP CIS as the NVRAM
 * text the FullMAC firmware takes from the host.  See bwfm_util.h.
 *
 * The BCM43602 of the 2016-2017 MacBook Pros keeps its board data (MAC
 * address, antennas, PA and power tables) in the chip's SROM/OTP, where
 * macOS's split-MAC driver reads it.  The FullMAC firmware does not read
 * it: without a host NVRAM it runs on built-in defaults (MAC address
 * 00:90:4c:0d:f4:3e, no PA calibration).  Broadcom's host drivers turn
 * the SROM into NVRAM variables (initvars_srom_pci); this does the same
 * for revision 11.
 *
 * The layout (variable names, byte offsets, masks) is the "srom 11"
 * block of FreeBSD's sys/dev/bhnd/nvram/nvram_map (ISC licence:
 * Copyright (c) 2015-2016 Landon Fuller, Copyright (C) 2008-2015
 * Broadcom Corporation), itself derived from Broadcom's ISC-licensed
 * SROM tables.  The SROM is little-endian 16-bit words, here as bytes;
 * the last word holds the revision (low byte) and the CRC-8 (high byte,
 * polynomial x^8+x^7+x^6+x^4+x^2+1, as bcma_sprom_crc).
 */

#include <sys/types.h>
#ifdef _KERNEL
#include <sys/systm.h>
#include <sys/sunddi.h>
#else
#include <stdio.h>
#include <string.h>
#endif

#include "bwfm_util.h"

/* Broadcom's SROM table entry (sromvar_t) and flags, for revision 12 */
struct bwfm_sromvar {
	const char	*name;
	uint16_t	flags;
	uint16_t	off;		/* word */
	uint16_t	mask;
};
#define	SRFL_MORE	0x001	/* the value goes on in the next entry */
#define	SRFL_NOFFS	0x002	/* all ones: no value */
#define	SRFL_PRHEX	0x004
#define	SRFL_PRSIGN	0x008
#define	SRFL_CCODE	0x010
#define	SRFL_ETHADDR	0x020	/* three words */
#define	SRFL_LEDDC	0x040
#define	SRFL_NOVAR	0x080
#define	SRFL_ARRAY	0x100	/* an element, not the array's last */

#include "bwfm_srom12_tbl.h"

#define	B8	1
#define	B16	2
#define	B32	4

/* the 2.4 GHz CCK and 40/80 MHz PA tables share the per-core PA words */
#define	SR_ALIAS	0x1

static const struct bwfm_srom_var {
	const char	*sv_name;
	uint16_t	sv_off;		/* byte offset */
	uint8_t		sv_width;	/* B8, B16, B32 */
	uint8_t		sv_count;	/* array elements */
	uint8_t		sv_stride;	/* bytes between elements */
	uint16_t	sv_mask;	/* 0: whole value */
	uint8_t		sv_shift;
	uint8_t		sv_flags;
} bwfm_srom11_vars[] = {
	{ "boardtype", 0x004, B16, 1, 2, 0x0, 0, 0 },
	{ "subvid", 0x006, B16, 1, 2, 0x0, 0, 0 },
	{ "devid", 0x060, B16, 1, 2, 0x0, 0, 0 },
	{ "boardrev", 0x082, B16, 1, 2, 0x0, 0, 0 },
	{ "boardflags", 0x084, B32, 1, 4, 0x0, 0, 0 },
	{ "boardflags2", 0x088, B32, 1, 4, 0x0, 0, 0 },
	{ "boardflags3", 0x08c, B32, 1, 4, 0x0, 0, 0 },
	{ "boardnum", 0x094, B16, 1, 2, 0x0, 0, 0 },
	{ "regrev", 0x098, B8, 1, 1, 0x0, 0, 0 },
	{ "ledbh0", 0x09a, B8, 1, 1, 0x0, 0, 0 },
	{ "ledbh1", 0x09b, B8, 1, 1, 0x0, 0, 0 },
	{ "ledbh2", 0x09c, B8, 1, 1, 0x0, 0, 0 },
	{ "ledbh3", 0x09d, B8, 1, 1, 0x0, 0, 0 },
	{ "leddc", 0x09e, B16, 1, 2, 0x0, 0, 0 },
	{ "aa2g", 0x0a0, B8, 1, 1, 0x0, 0, 0 },
	{ "aa5g", 0x0a1, B8, 1, 1, 0x0, 0, 0 },
	{ "agbg1", 0x0a2, B8, 1, 1, 0x0, 0, 0 },
	{ "agbg0", 0x0a3, B8, 1, 1, 0x0, 0, 0 },
	{ "aga0", 0x0a4, B8, 1, 1, 0x0, 0, 0 },
	{ "agbg2", 0x0a5, B8, 1, 1, 0x0, 0, 0 },
	{ "aga2", 0x0a6, B8, 1, 1, 0x0, 0, 0 },
	{ "aga1", 0x0a7, B8, 1, 1, 0x0, 0, 0 },
	{ "txchain", 0x0a8, B8, 1, 1, 0xf, 0, 0 },
	{ "rxchain", 0x0a8, B8, 1, 1, 0xf0, 4, 0 },
	{ "antswitch", 0x0a9, B8, 1, 1, 0x0, 0, 0 },
	{ "epagain2g", 0x0aa, B8, 1, 1, 0xe, 1, 0 },
	{ "tssiposslope2g", 0x0aa, B8, 1, 1, 0x1, 0, 0 },
	{ "pdgain2g", 0x0aa, B16, 1, 2, 0x1f0, 4, 0 },
	{ "papdcap2g", 0x0ab, B8, 1, 1, 0x4, 2, 0 },
	{ "tworangetssi2g", 0x0ab, B8, 1, 1, 0x2, 1, 0 },
	{ "femctrl", 0x0ab, B8, 1, 1, 0xf8, 3, 0 },
	{ "epagain5g", 0x0ac, B8, 1, 1, 0xe, 1, 0 },
	{ "tssiposslope5g", 0x0ac, B8, 1, 1, 0x1, 0, 0 },
	{ "pdgain5g", 0x0ac, B16, 1, 2, 0x1f0, 4, 0 },
	{ "tworangetssi5g", 0x0ad, B8, 1, 1, 0x2, 1, 0 },
	{ "gainctrlsph", 0x0ad, B8, 1, 1, 0xf8, 3, 0 },
	{ "papdcap5g", 0x0ad, B8, 1, 1, 0x4, 2, 0 },
	{ "tempoffset", 0x0ae, B8, 1, 1, 0x0, 0, 0 },
	{ "tempthresh", 0x0af, B8, 1, 1, 0x0, 0, 0 },
	{ "rawtempsense", 0x0b0, B16, 1, 2, 0x1ff, 0, 0 },
	{ "measpower", 0x0b1, B8, 1, 1, 0xfe, 1, 0 },
	{ "tempsense_slope", 0x0b2, B8, 1, 1, 0x0, 0, 0 },
	{ "tempcorrx", 0x0b3, B8, 1, 1, 0xfc, 2, 0 },
	{ "tempsense_option", 0x0b3, B8, 1, 1, 0x3, 0, 0 },
	{ "xtalfreq", 0x0b4, B16, 1, 2, 0x0, 0, 0 },
	{ "phycal_tempdelta", 0x0b8, B8, 1, 1, 0x0, 0, 0 },
	{ "temps_period", 0x0b9, B8, 1, 1, 0xf, 0, 0 },
	{ "temps_hysteresis", 0x0b9, B8, 1, 1, 0xf0, 4, 0 },
	{ "measpower2", 0x0ba, B16, 1, 2, 0x3f80, 7, 0 },
	{ "measpower1", 0x0ba, B8, 1, 1, 0x7f, 0, 0 },
	{ "tssifloor2g", 0x0be, B16, 1, 2, 0x3ff, 0, 0 },
	{ "tssifloor5g", 0x0c0, B16, 4, 2, 0x3ff, 0, 0 },
	{ "pdoffset2g40ma0", 0x0c8, B8, 1, 1, 0xf, 0, 0 },
	{ "pdoffset2g40ma1", 0x0c8, B8, 1, 1, 0xf0, 4, 0 },
	{ "pdoffset2g40mvalid", 0x0c9, B8, 1, 1, 0x80, 7, 0 },
	{ "pdoffset2g40ma2", 0x0c9, B8, 1, 1, 0xf, 0, 0 },
	{ "pdoffset40ma0", 0x0ca, B16, 1, 2, 0x0, 0, 0 },
	{ "pdoffset40ma1", 0x0cc, B16, 1, 2, 0x0, 0, 0 },
	{ "pdoffset40ma2", 0x0ce, B16, 1, 2, 0x0, 0, 0 },
	{ "pdoffset80ma0", 0x0d0, B16, 1, 2, 0x0, 0, 0 },
	{ "pdoffset80ma1", 0x0d2, B16, 1, 2, 0x0, 0, 0 },
	{ "pdoffset80ma2", 0x0d4, B16, 1, 2, 0x0, 0, 0 },
	{ "subband5gver", 0x0d6, B16, 1, 2, 0x0, 0, 0 },
	{ "maxp2ga0", 0x0d8, B8, 1, 1, 0x0, 0, 0 },
	{ "pa2ga0", 0x0da, B16, 3, 2, 0x0, 0, 0 },
	{ "rxgains5gmtrisoa0", 0x0e0, B8, 1, 1, 0x78, 3, 0 },
	{ "rxgains5gmelnagaina0", 0x0e0, B8, 1, 1, 0x7, 0, 0 },
	{ "rxgains5gmtrelnabypa0", 0x0e0, B8, 1, 1, 0x80, 7, 0 },
	{ "rxgains5ghtrisoa0", 0x0e1, B8, 1, 1, 0x78, 3, 0 },
	{ "rxgains5ghelnagaina0", 0x0e1, B8, 1, 1, 0x7, 0, 0 },
	{ "rxgains5ghtrelnabypa0", 0x0e1, B8, 1, 1, 0x80, 7, 0 },
	{ "rxgains2gtrelnabypa0", 0x0e2, B8, 1, 1, 0x80, 7, 0 },
	{ "rxgains2gelnagaina0", 0x0e2, B8, 1, 1, 0x7, 0, 0 },
	{ "rxgains2gtrisoa0", 0x0e2, B8, 1, 1, 0x78, 3, 0 },
	{ "rxgains5gtrelnabypa0", 0x0e3, B8, 1, 1, 0x80, 7, 0 },
	{ "rxgains5gtrisoa0", 0x0e3, B8, 1, 1, 0x78, 3, 0 },
	{ "rxgains5gelnagaina0", 0x0e3, B8, 1, 1, 0x7, 0, 0 },
	{ "maxp5ga0", 0x0e4, B8, 4, 1, 0x0, 0, 0 },
	{ "pa5ga0", 0x0e8, B16, 12, 2, 0x0, 0, 0 },
	{ "maxp2ga1", 0x100, B8, 1, 1, 0x0, 0, 0 },
	{ "pa2gccka0", 0x102, B16, 3, 2, 0x0, 0, SR_ALIAS },
	{ "pa2ga1", 0x102, B16, 3, 2, 0x0, 0, 0 },
	{ "rxgains5gmtrisoa1", 0x108, B8, 1, 1, 0x78, 3, 0 },
	{ "rxgains5gmelnagaina1", 0x108, B8, 1, 1, 0x7, 0, 0 },
	{ "rxgains5gmtrelnabypa1", 0x108, B8, 1, 1, 0x80, 7, 0 },
	{ "rxgains5ghtrisoa1", 0x109, B8, 1, 1, 0x78, 3, 0 },
	{ "rxgains5ghelnagaina1", 0x109, B8, 1, 1, 0x7, 0, 0 },
	{ "rxgains5ghtrelnabypa1", 0x109, B8, 1, 1, 0x80, 7, 0 },
	{ "rxgains2gtrelnabypa1", 0x10a, B8, 1, 1, 0x80, 7, 0 },
	{ "rxgains2gtrisoa1", 0x10a, B8, 1, 1, 0x78, 3, 0 },
	{ "rxgains2gelnagaina1", 0x10a, B8, 1, 1, 0x7, 0, 0 },
	{ "rxgains5gtrisoa1", 0x10b, B8, 1, 1, 0x78, 3, 0 },
	{ "rxgains5gtrelnabypa1", 0x10b, B8, 1, 1, 0x80, 7, 0 },
	{ "rxgains5gelnagaina1", 0x10b, B8, 1, 1, 0x7, 0, 0 },
	{ "maxp5ga1", 0x10c, B8, 4, 1, 0x0, 0, 0 },
	{ "pa5gbw40a0", 0x110, B16, 12, 2, 0x0, 0, SR_ALIAS },
	{ "pa5ga1", 0x110, B16, 12, 2, 0x0, 0, 0 },
	{ "maxp2ga2", 0x128, B8, 1, 1, 0x0, 0, 0 },
	{ "pa2ga2", 0x12a, B16, 3, 2, 0x0, 0, 0 },
	{ "rxgains5gmtrelnabypa2", 0x130, B8, 1, 1, 0x80, 7, 0 },
	{ "rxgains5gmtrisoa2", 0x130, B8, 1, 1, 0x78, 3, 0 },
	{ "rxgains5gmelnagaina2", 0x130, B8, 1, 1, 0x7, 0, 0 },
	{ "rxgains5ghtrisoa2", 0x131, B8, 1, 1, 0x78, 3, 0 },
	{ "rxgains5ghtrelnabypa2", 0x131, B8, 1, 1, 0x80, 7, 0 },
	{ "rxgains5ghelnagaina2", 0x131, B8, 1, 1, 0x7, 0, 0 },
	{ "rxgains2gtrisoa2", 0x132, B8, 1, 1, 0x78, 3, 0 },
	{ "rxgains2gelnagaina2", 0x132, B8, 1, 1, 0x7, 0, 0 },
	{ "rxgains2gtrelnabypa2", 0x132, B8, 1, 1, 0x80, 7, 0 },
	{ "rxgains5gtrisoa2", 0x133, B8, 1, 1, 0x78, 3, 0 },
	{ "rxgains5gtrelnabypa2", 0x133, B8, 1, 1, 0x80, 7, 0 },
	{ "rxgains5gelnagaina2", 0x133, B8, 1, 1, 0x7, 0, 0 },
	{ "maxp5ga2", 0x134, B8, 4, 1, 0x0, 0, 0 },
	{ "pa5ga2", 0x138, B16, 12, 2, 0x0, 0, 0 },
	{ "pa5gbw80a0", 0x138, B16, 12, 2, 0x0, 0, SR_ALIAS },
	{ "pa5gbw4080a0", 0x138, B16, 12, 2, 0x0, 0, SR_ALIAS },
	{ "cckbw202gpo", 0x150, B16, 1, 2, 0x0, 0, 0 },
	{ "cckbw20ul2gpo", 0x152, B16, 1, 2, 0x0, 0, 0 },
	{ "mcsbw202gpo", 0x154, B32, 1, 4, 0x0, 0, 0 },
	{ "mcsbw402gpo", 0x158, B32, 1, 4, 0x0, 0, 0 },
	{ "dot11agofdmhrbw202gpo", 0x15c, B16, 1, 2, 0x0, 0, 0 },
	{ "ofdmlrbw202gpo", 0x15e, B16, 1, 2, 0x0, 0, 0 },
	{ "mcsbw205glpo", 0x160, B32, 1, 4, 0x0, 0, 0 },
	{ "mcsbw405glpo", 0x164, B32, 1, 4, 0x0, 0, 0 },
	{ "mcsbw805glpo", 0x168, B32, 1, 4, 0x0, 0, 0 },
	{ "rpcal2g", 0x16c, B16, 1, 2, 0x0, 0, 0 },
	{ "rpcal5gb0", 0x16e, B16, 1, 2, 0x0, 0, 0 },
	{ "mcsbw205gmpo", 0x170, B32, 1, 4, 0x0, 0, 0 },
	{ "mcsbw405gmpo", 0x174, B32, 1, 4, 0x0, 0, 0 },
	{ "mcsbw805gmpo", 0x178, B32, 1, 4, 0x0, 0, 0 },
	{ "rpcal5gb1", 0x17c, B16, 1, 2, 0x0, 0, 0 },
	{ "rpcal5gb2", 0x17e, B16, 1, 2, 0x0, 0, 0 },
	{ "mcsbw205ghpo", 0x180, B32, 1, 4, 0x0, 0, 0 },
	{ "mcsbw405ghpo", 0x184, B32, 1, 4, 0x0, 0, 0 },
	{ "mcsbw805ghpo", 0x188, B32, 1, 4, 0x0, 0, 0 },
	{ "rpcal5gb3", 0x18c, B16, 1, 2, 0x0, 0, 0 },
	{ "pdoffsetcckma1", 0x18e, B8, 1, 1, 0xf0, 4, 0 },
	{ "pdoffsetcckma0", 0x18e, B8, 1, 1, 0xf, 0, 0 },
	{ "pdoffsetcckma2", 0x18f, B8, 1, 1, 0xf, 0, 0 },
	{ "mcslr5glpo", 0x190, B16, 1, 2, 0xfff, 0, 0 },
	{ "paparambwver", 0x191, B8, 1, 1, 0xf0, 4, 0 },
	{ "mcslr5gmpo", 0x192, B16, 1, 2, 0x0, 0, 0 },
	{ "mcslr5ghpo", 0x194, B16, 1, 2, 0x0, 0, 0 },
	{ "sb20in40hrpo", 0x196, B16, 1, 2, 0x0, 0, 0 },
	{ "sb20in80and160hr5glpo", 0x198, B16, 1, 2, 0x0, 0, 0 },
	{ "sb40and80hr5glpo", 0x19a, B16, 1, 2, 0x0, 0, 0 },
	{ "sb20in80and160hr5gmpo", 0x19c, B16, 1, 2, 0x0, 0, 0 },
	{ "sb40and80hr5gmpo", 0x19e, B16, 1, 2, 0x0, 0, 0 },
	{ "sb20in80and160hr5ghpo", 0x1a0, B16, 1, 2, 0x0, 0, 0 },
	{ "sb40and80hr5ghpo", 0x1a2, B16, 1, 2, 0x0, 0, 0 },
	{ "sb20in40lrpo", 0x1a4, B16, 1, 2, 0x0, 0, 0 },
	{ "sb20in80and160lr5glpo", 0x1a6, B16, 1, 2, 0x0, 0, 0 },
	{ "txidxcap2g", 0x1a8, B16, 1, 2, 0xff0, 4, 0 },
	{ "sb40and80lr5glpo", 0x1a8, B16, 1, 2, 0x0, 0, 0 },
	{ "sb20in80and160lr5gmpo", 0x1aa, B16, 1, 2, 0x0, 0, 0 },
	{ "txidxcap5g", 0x1ac, B16, 1, 2, 0xff0, 4, 0 },
	{ "sb40and80lr5gmpo", 0x1ac, B16, 1, 2, 0x0, 0, 0 },
	{ "sb20in80and160lr5ghpo", 0x1ae, B16, 1, 2, 0x0, 0, 0 },
	{ "sb40and80lr5ghpo", 0x1b0, B16, 1, 2, 0x0, 0, 0 },
	{ "dot11agduphrpo", 0x1b2, B16, 1, 2, 0x0, 0, 0 },
	{ "dot11agduplrpo", 0x1b4, B16, 1, 2, 0x0, 0, 0 },
	{ "sar2g", 0x1ba, B8, 1, 1, 0x0, 0, 0 },
	{ "sar5g", 0x1bb, B8, 1, 1, 0x0, 0, 0 },
	{ "noiselvl2ga0", 0x1bc, B8, 1, 1, 0x1f, 0, 0 },
	{ "noiselvl2ga1", 0x1bc, B16, 1, 2, 0x3e0, 5, 0 },
	{ "noiselvl2ga2", 0x1bd, B8, 1, 1, 0x7c, 2, 0 },
	{ "noiselvl5ga1", 0x1be, B16, 4, 2, 0x3e0, 5, 0 },
	{ "noiselvl5ga0", 0x1be, B8, 4, 2, 0x1f, 0, 0 },
	{ "noiselvl5ga2", 0x1bf, B8, 4, 2, 0x7c, 2, 0 },
	{ "rxgainerr2ga1", 0x1c6, B16, 1, 2, 0x7c0, 6, 0 },
	{ "rxgainerr2ga0", 0x1c6, B8, 1, 1, 0x3f, 0, 0 },
	{ "rxgainerr2ga2", 0x1c7, B8, 1, 1, 0xf8, 3, 0 },
	{ "rxgainerr5ga1", 0x1c8, B16, 4, 2, 0x7c0, 6, 0 },
	{ "rxgainerr5ga0", 0x1c8, B8, 4, 2, 0x3f, 0, 0 },
	{ "rxgainerr5ga2", 0x1c9, B8, 4, 2, 0xf8, 3, 0 },
	{ "eu_edthresh2g", 0x1d0, B8, 1, 1, 0x0, 0, 0 },
	{ "eu_edthresh5g", 0x1d1, B8, 1, 1, 0x0, 0, 0 },
	{ "sromrev", 0x1d2, B8, 1, 1, 0x0, 0, 0 },
};

#define	SROM11_SIG_OFF		0x080
#define	SROM11_SIG		0x0634
#define	SROM11_MACADDR_OFF	0x090
#define	SROM11_CCODE_OFF	0x096
#define	SROM11_PAPARAMBWVER_OFF	0x191

static uint8_t
srom_crc8(const uint8_t *p, size_t len)
{
	uint8_t crc = 0xff;
	size_t i;
	int b;

	for (i = 0; i < len; i++) {
		crc ^= p[i];
		for (b = 0; b < 8; b++)
			crc = (crc & 1) ? (crc >> 1) ^ 0xab : crc >> 1;
	}
	return (crc ^ 0xff);
}

int
bwfm_srom_check(const uint8_t *srom, size_t len)
{
	if (len < 2 || (len & 1) != 0)
		return (-1);
	if (srom_crc8(srom, len - 1) != srom[len - 1])
		return (-1);
	return (srom[len - 2]);
}

/* element i of v, with the variable's first byte at p */
static uint32_t
srom_value_at(const uint8_t *p0, const struct bwfm_srom_var *v, int i)
{
	const uint8_t *p = p0 + i * v->sv_stride;
	uint32_t x;

	switch (v->sv_width) {
	case B8:
		x = p[0];
		break;
	case B16:
		x = p[0] | p[1] << 8;
		break;
	default:
		x = (uint32_t)p[0] | (uint32_t)p[1] << 8 |
		    (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
		break;
	}
	if (v->sv_mask != 0)
		x = (x & v->sv_mask) >> v->sv_shift;
	return (x);
}

static uint32_t
srom_value(const uint8_t *s, const struct bwfm_srom_var *v, int i)
{
	return (srom_value_at(s + v->sv_off, v, i));
}

/* append to buf; returns -1 once it does not fit */
static int
nv_add(char *buf, size_t size, size_t *pos, const char *s)
{
	size_t n = strlen(s);

	if (*pos + n + 1 > size)
		return (-1);
	(void) memcpy(buf + *pos, s, n + 1);
	*pos += n;
	return (0);
}

int
bwfm_srom11_nvram(const uint8_t *s, size_t len, uint16_t vendid,
    char *buf, size_t size, uint8_t *mac)
{
	const struct bwfm_srom_var *v;
	char tmp[96];
	size_t pos = 0, n;
	int alias, i, k;

	if (len != BWFM_SROM11_BYTES || bwfm_srom_check(s, len) != 11 ||
	    (s[SROM11_SIG_OFF] | s[SROM11_SIG_OFF + 1] << 8) != SROM11_SIG)
		return (-1);
	alias = ((s[SROM11_PAPARAMBWVER_OFF] & 0xf0) >> 4) != 0;

	/* the MAC address: big-endian 16-bit words */
	for (i = 0; i < 6; i++)
		mac[i] = s[SROM11_MACADDR_OFF + (i ^ 1)];
	(void) snprintf(tmp, sizeof (tmp),
	    "macaddr=%02x:%02x:%02x:%02x:%02x:%02x\nvendid=0x%x\n",
	    mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], vendid);
	if (nv_add(buf, size, &pos, tmp) != 0)
		return (-1);

	/* the country code: two characters, high byte first */
	if (s[SROM11_CCODE_OFF + 1] >= 0x20 && s[SROM11_CCODE_OFF + 1] < 0x7f &&
	    s[SROM11_CCODE_OFF] >= 0x20 && s[SROM11_CCODE_OFF] < 0x7f) {
		(void) snprintf(tmp, sizeof (tmp), "ccode=%c%c\n",
		    s[SROM11_CCODE_OFF + 1], s[SROM11_CCODE_OFF]);
		if (nv_add(buf, size, &pos, tmp) != 0)
			return (-1);
	}

	for (k = 0; k < sizeof (bwfm_srom11_vars) /
	    sizeof (bwfm_srom11_vars[0]); k++) {
		v = &bwfm_srom11_vars[k];
		if ((v->sv_flags & SR_ALIAS) != 0 && !alias)
			continue;
		(void) snprintf(tmp, sizeof (tmp), "%s=", v->sv_name);
		if (nv_add(buf, size, &pos, tmp) != 0)
			return (-1);
		for (i = 0; i < v->sv_count; i++) {
			n = snprintf(tmp, sizeof (tmp), "%s0x%x",
			    i > 0 ? "," : "", srom_value(s, v, i));
			if (n >= sizeof (tmp) ||
			    nv_add(buf, size, &pos, tmp) != 0)
				return (-1);
		}
		if (nv_add(buf, size, &pos, "\n") != 0)
			return (-1);
	}
	return ((int)pos);
}

/*
 * The CIS: Broadcom keeps board variables as PCMCIA-style tuples
 * ([tag][length][data], CISTPL_END ends the list) in the OTP's software
 * region, its own ones under CISTPL_BRCM_HNBU with the variable's code
 * in the first data byte (srom_parsecis in Broadcom's host drivers,
 * e.g. Linux 2.6.37 drivers/staging/brcm80211/util/bcmsrom.c, ISC
 * licence).  After HNBU_HNBUCIS the list goes on without the
 * CISTPL_BRCM_HNBU tag ([length][code][data]), past one 0xff.  The
 * codes and value layouts are those of Broadcom's sbpcmcia.h and
 * bcmsrom_tbl.h (cis_hnbuvars): "Nname" is an N-byte little-endian
 * value, "N*Mname" an array of M of them; the bit fields of the
 * revision 11 tuples are those of the SROM 11 words above.
 */
#define	CISTPL_NULL		0x00
#define	CISTPL_VERS_1		0x15
#define	CISTPL_MANFID		0x20
#define	CISTPL_FUNCID		0x21
#define	CISTPL_FUNCE		0x22
#define	 CISTPL_FUNCE_LAN_NID	0x04
#define	CISTPL_BRCM_HNBU	0x80
#define	CISTPL_END		0xff

#define	HNBU_SROMREV		0x00
#define	HNBU_CHIPID		0x01
#define	HNBU_BOARDREV		0x02
#define	HNBU_BOARDFLAGS		0x08
#define	HNBU_CCODE		0x0a
#define	HNBU_MACADDR		0x19
#define	HNBU_BOARDTYPE		0x1b
#define	HNBU_LEDDC		0x1c
#define	HNBU_HNBUCIS		0x1d
#define	HNBU_TEMPTHRESH		0x3a
#define	HNBU_UUID		0x3b
#define	HNBU_FEM_CFG		0x58
#define	HNBU_ACRXGAINS_C0	0x67
#define	HNBU_ACRXGAINS_C1	0x68
#define	HNBU_ACRXGAINS_C2	0x69
#define	HNBU_PDOFF_2G		0x6c

static const struct bwfm_cis_var {
	uint8_t		cv_code;
	const char	*cv_params;
} bwfm_cis_vars[] = {
	{ HNBU_SROMREV, "1sromrev" },
	{ 0x06, "1aa2g 1aa5g" },
	{ 0x07, "1ag0 1ag1 1ag2 1ag3" },
	{ 0x09, "1ledbh0 1ledbh1 1ledbh2 1ledbh3 1ledbh4 1ledbh5 1ledbh6 "
	    "1ledbh7 1ledbh8 1ledbh9 1ledbh10 1ledbh11 1ledbh12 1ledbh13 "
	    "1ledbh14 1ledbh15" },
	{ 0x13, "4xtalfreq" },
	{ 0x18, "2boardnum" },
	{ HNBU_BOARDTYPE, "2boardtype" },
	{ 0x21, "1txchain 1rxchain 2antswitch" },
	{ 0x22, "1regrev" },
	{ 0x38, "1elna2g" },
	{ 0x39, "1elna5g" },
	{ 0x41, "2cckbw202gpo 2cckbw20ul2gpo 2cckbw20in802gpo" },
	{ 0x42, "4legofdmbw202gpo 4legofdmbw20ul2gpo" },
	{ 0x43, "4legofdmbw205glpo 4legofdmbw20ul5glpo 4legofdmbw205gmpo "
	    "4legofdmbw20ul5gmpo 4legofdmbw205ghpo 4legofdmbw20ul5ghpo" },
	{ 0x44, "4mcsbw202gpo 4mcsbw20ul2gpo 4mcsbw402gpo 4mcsbw802gpo" },
	{ 0x45, "4mcsbw205glpo 4mcsbw20ul5glpo 4mcsbw405glpo" },
	{ 0x46, "4mcsbw205gmpo 4mcsbw20ul5gmpo 4mcsbw405gmpo" },
	{ 0x47, "4mcsbw205ghpo 4mcsbw20ul5ghpo 4mcsbw405ghpo" },
	{ 0x48, "2mcs32po" },
	{ 0x49, "2legofdm40duppo" },
	{ 0x56, "1muxenab" },
	{ 0x59, "2subband5gver 2maxp2ga0 2*3pa2ga0 1*4maxp5ga0 2*12pa5ga0" },
	{ 0x5a, "2maxp2ga1 2*3pa2ga1 1*4maxp5ga1 2*12pa5ga1" },
	{ 0x5b, "2maxp2ga2 2*3pa2ga2 1*4maxp5ga2 2*12pa5ga2" },
	{ 0x5c, "1measpower 1measpower1 1measpower2 2rawtempsense" },
	{ 0x5d, "2pdoffset40ma0 2pdoffset40ma1 2pdoffset40ma2 "
	    "2pdoffset80ma0 2pdoffset80ma1 2pdoffset80ma2" },
	{ 0x5e, "2dot11agofdmhrbw202gpo 2ofdmlrbw202gpo "
	    "2sb20in40dot11agofdm2gpo 2sb20in80dot11agofdm2gpo "
	    "2sb20in40ofdmlrbw202gpo 2sb20in80ofdmlrbw202gpo" },
	{ 0x5f, "4mcsbw805glpo 4mcsbw1605glpo 4mcsbw805gmpo 4mcsbw1605gmpo "
	    "4mcsbw805ghpo 4mcsbw1605ghpo 2mcslr5glpo 2mcslr5gmpo 2mcslr5ghpo "
	    "4mcsbw80p805glpo 4mcsbw80p805gmpo 4mcsbw80p805ghpo "
	    "4mcsbw80p805gx1po 2mcslr5gx1po 2mcslr5g80p80po 4mcsbw805gx1po "
	    "4mcsbw1605gx1po" },
	{ 0x60, "2sb20in40hrpo 2sb20in80and160hr5glpo 2sb40and80hr5glpo "
	    "2sb20in80and160hr5gmpo 2sb40and80hr5gmpo 2sb20in80and160hr5ghpo "
	    "2sb40and80hr5ghpo 2sb20in40lrpo 2sb20in80and160lr5glpo "
	    "2sb40and80lr5glpo 2sb20in80and160lr5gmpo 2sb40and80lr5gmpo "
	    "2sb20in80and160lr5ghpo 2sb40and80lr5ghpo 4dot11agduphrpo "
	    "4dot11agduplrpo 2sb20in40and80hrpo 2sb20in40and80lrpo "
	    "2sb20in80and160hr5gx1po 2sb20in80and160lr5gx1po "
	    "2sb40and80hr5gx1po 2sb40and80lr5gx1po" },
	{ 0x61, "1noiselvl2ga0 1noiselvl2ga1 1noiselvl2ga2 1*4noiselvl5ga0 "
	    "1*4noiselvl5ga1 1*4noiselvl5ga2" },
	{ 0x62, "1rxgainerr2ga0 1rxgainerr2ga1 1rxgainerr2ga2 "
	    "1*4rxgainerr5ga0 1*4rxgainerr5ga1 1*4rxgainerr5ga2" },
	{ 0x63, "1agbg0 1agbg1 1agbg2 1aga0 1aga1 1aga2" },
	{ 0x6a, "2tx_duty_cycle_ofdm_40_5g 2tx_duty_cycle_thresh_40_5g "
	    "2tx_duty_cycle_ofdm_80_5g 2tx_duty_cycle_thresh_80_5g" },
	{ 0x86, "2*3pa2gccka0" },
	{ 0x87, "2*12pa5gbw40a0" },
	{ 0x88, "2*12pa5gbw80a0" },
	{ 0x89, "2*12pa5gbw4080a0 2*12pa5gbw4080a1" },
	{ 0x8a, "2subband5gver" },
	{ 0x8b, "1paparambwver" },
};

static uint32_t
cis_le(const uint8_t *p, int w)
{
	uint32_t x = 0;

	while (w-- > 0)
		x = x << 8 | p[w];
	return (x);
}

/*
 * The values of a parameter string, as far as the tuple's data holds
 * them (older, shorter tuples have the first ones).
 */
static int
cis_params(const char *p, const uint8_t *d, size_t dlen, char *buf,
    size_t size, size_t *pos)
{
	char tmp[48];
	size_t off = 0, nl;
	int w, m, i;

	for (;;) {
		while (*p == ' ')
			p++;
		if (*p == '\0')
			return (0);
		w = *p++ - '0';
		m = 1;
		if (*p == '*') {
			for (m = 0, p++; *p >= '0' && *p <= '9'; p++)
				m = m * 10 + (*p - '0');
		}
		for (nl = 0; p[nl] != ' ' && p[nl] != '\0'; nl++)
			;
		if (off + (size_t)w * m > dlen || nl + 2 > sizeof (tmp))
			return (0);
		(void) memcpy(tmp, p, nl);
		tmp[nl] = '=';
		tmp[nl + 1] = '\0';
		p += nl;
		if (nv_add(buf, size, pos, tmp) != 0)
			return (-1);
		for (i = 0; i < m; i++, off += w) {
			(void) snprintf(tmp, sizeof (tmp), "%s0x%x",
			    i > 0 ? "," : "", cis_le(d + off, w));
			if (nv_add(buf, size, pos, tmp) != 0)
				return (-1);
		}
		if (nv_add(buf, size, pos, "\n") != 0)
			return (-1);
	}
}

/*
 * The SROM 11 bit fields of the n bytes at d, which stand for the SROM
 * bytes from offset off on.
 */
static int
cis_fields(const uint8_t *d, size_t n, uint16_t off, char *buf, size_t size,
    size_t *pos)
{
	const struct bwfm_srom_var *v;
	char tmp[96];
	size_t k;

	for (k = 0; k < sizeof (bwfm_srom11_vars) /
	    sizeof (bwfm_srom11_vars[0]); k++) {
		v = &bwfm_srom11_vars[k];
		if ((v->sv_flags & SR_ALIAS) != 0 || v->sv_count != 1 ||
		    v->sv_off < off || v->sv_off + v->sv_width > off + n)
			continue;
		(void) snprintf(tmp, sizeof (tmp), "%s=0x%x\n", v->sv_name,
		    srom_value_at(d + (v->sv_off - off), v, 0));
		if (nv_add(buf, size, pos, tmp) != 0)
			return (-1);
	}
	return (0);
}

static void
cis_unknown(struct bwfm_cis_info *ci, uint8_t tag)
{
	if (ci->ci_unknown < BWFM_CIS_UNK_MAX)
		ci->ci_unk[ci->ci_unknown] = tag;
	ci->ci_unknown++;
}

/* one CISTPL_BRCM_HNBU tuple: d[0] is the code, tlen counts it */
static int
cis_hnbu(const uint8_t *d, size_t tlen, char *buf, size_t size, size_t *pos,
    uint8_t *mac, int *havemac, uint16_t *subdevid, int *boardtype,
    int *chipid, struct bwfm_cis_info *ci)
{
	static const char *bf[] = { "boardflags", "boardflags2",
	    "boardflags3", "boardflags4", "boardflags5" };
	/* the TEMPTHRESH bytes, as SROM 11 offsets */
	static const uint16_t tt[] = { 0xaf, 0xb9, 0xae, 0xb2, 0xb3, 0xb8 };
	const uint8_t *p = d + 1;
	size_t n = tlen - 1, k;
	char tmp[96];
	int r = 0, c;

	switch (d[0]) {
	case HNBU_CHIPID:
		if (n < 4)
			break;
		(void) snprintf(tmp, sizeof (tmp), "vendid=0x%x\ndevid=0x%x\n",
		    cis_le(p, 2), cis_le(p + 2, 2));
		r = nv_add(buf, size, pos, tmp);
		if (r == 0 && n >= 6) {
			(void) snprintf(tmp, sizeof (tmp), "chiprev=%u\n",
			    cis_le(p + 4, 2));
			r = nv_add(buf, size, pos, tmp);
		}
		if (r == 0 && n >= 10) {
			*subdevid = cis_le(p + 8, 2);
			(void) snprintf(tmp, sizeof (tmp),
			    "subvendid=0x%x\nsubdevid=0x%x\n",
			    cis_le(p + 6, 2), *subdevid);
			r = nv_add(buf, size, pos, tmp);
		}
		*chipid = 1;
		ci->ci_known++;
		return (r);
	case HNBU_BOARDREV:
		if (n < 1)
			break;
		(void) snprintf(tmp, sizeof (tmp), "boardrev=0x%x\n",
		    cis_le(p, n >= 2 ? 2 : 1));
		ci->ci_known++;
		return (nv_add(buf, size, pos, tmp));
	case HNBU_BOARDFLAGS:
		if (n < 2)
			break;
		if (n < 4) {
			(void) snprintf(tmp, sizeof (tmp), "boardflags=0x%x\n",
			    cis_le(p, 2));
			r = nv_add(buf, size, pos, tmp);
		}
		for (k = 0; r == 0 && k < 5 && 4 * k + 4 <= n; k++) {
			(void) snprintf(tmp, sizeof (tmp), "%s=0x%x\n", bf[k],
			    cis_le(p + 4 * k, 4));
			r = nv_add(buf, size, pos, tmp);
		}
		ci->ci_known++;
		return (r);
	case HNBU_CCODE:
		if (n < 2)
			break;
		if (p[0] == 0 && p[1] == 0)
			(void) snprintf(tmp, sizeof (tmp), "ccode=0x0\n");
		else if (p[0] >= 0x20 && p[0] < 0x7f && p[1] >= 0x20 &&
		    p[1] < 0x7f)
			(void) snprintf(tmp, sizeof (tmp), "ccode=%c%c\n",
			    p[0], p[1]);
		else
			break;
		r = nv_add(buf, size, pos, tmp);
		if (r == 0 && n >= 3) {
			(void) snprintf(tmp, sizeof (tmp), "cctl=0x%x\n", p[2]);
			r = nv_add(buf, size, pos, tmp);
		}
		ci->ci_known++;
		return (r);
	case HNBU_MACADDR:
		if (n < 6)
			break;
		(void) memcpy(mac, p, 6);
		*havemac = 2;
		ci->ci_known++;
		return (0);
	case HNBU_LEDDC:
		if (n < 2)
			break;
		/* 16 bits in the CIS: off count, on count */
		(void) snprintf(tmp, sizeof (tmp), "leddc=0x%04x\n",
		    (uint32_t)p[1] << 24 | (uint32_t)p[0] << 8);
		ci->ci_known++;
		return (nv_add(buf, size, pos, tmp));
	case HNBU_TEMPTHRESH:
		for (k = 0; r == 0 && k < n && k < 6; k++)
			r = cis_fields(p + k, 1, tt[k], buf, size, pos);
		ci->ci_known++;
		return (r);
	case HNBU_FEM_CFG:
		if (n < 4)
			break;
		ci->ci_known++;
		return (cis_fields(p, 4, 0xaa, buf, size, pos));
	case HNBU_PDOFF_2G:
		if (n < 2)
			break;
		ci->ci_known++;
		return (cis_fields(p, 2, 0xc8, buf, size, pos));
	case HNBU_ACRXGAINS_C0:
	case HNBU_ACRXGAINS_C1:
	case HNBU_ACRXGAINS_C2:
		if (n < 4)
			break;
		/* rxgains (2.4 GHz, 5 GHz), then rxgains1 (5 GHz mid, high) */
		k = (d[0] == HNBU_ACRXGAINS_C0 ? 0xe0 :
		    d[0] == HNBU_ACRXGAINS_C1 ? 0x108 : 0x130);
		r = cis_fields(p, 2, k + 2, buf, size, pos);
		if (r == 0)
			r = cis_fields(p + 2, 2, k, buf, size, pos);
		ci->ci_known++;
		return (r);
	case HNBU_UUID:
		ci->ci_known++;
		return (0);
	default:
		for (c = 0; c < sizeof (bwfm_cis_vars) /
		    sizeof (bwfm_cis_vars[0]); c++) {
			if (bwfm_cis_vars[c].cv_code != d[0])
				continue;
			if (d[0] == HNBU_BOARDTYPE)
				*boardtype = 1;
			ci->ci_known++;
			return (cis_params(bwfm_cis_vars[c].cv_params, p, n,
			    buf, size, pos));
		}
		break;
	}
	cis_unknown(ci, d[0]);
	return (0);
}

int
bwfm_cis_nvram(const uint8_t *cis, size_t len, uint16_t vendid, char *buf,
    size_t size, uint8_t *mac, struct bwfm_cis_info *cip)
{
	struct bwfm_cis_info cil;
	struct bwfm_cis_info *ci = cip != NULL ? cip : &cil;
	size_t i = 0, pos = 0, tlen;
	uint16_t subdevid = 0;
	int standard = 1, havemac = 0, boardtype = 0, chipid = 0;
	uint8_t tup;
	char tmp[96];

	(void) memset(ci, 0, sizeof (*ci));
	(void) memset(mac, 0, 6);
	if (size == 0)
		return (-1);
	buf[0] = '\0';
	for (;;) {
		if (i >= len)
			return (-1);
		if (standard) {
			tup = cis[i++];
			if (tup == CISTPL_NULL || tup == CISTPL_END) {
				tlen = 0;
			} else {
				if (i >= len)
					return (-1);
				tlen = cis[i++];
			}
		} else {
			if (cis[i] == CISTPL_NULL || cis[i] == CISTPL_END) {
				tup = cis[i];
				tlen = 0;
			} else {
				tup = CISTPL_BRCM_HNBU;
				tlen = cis[i];
			}
			i++;
		}
		if (tup == CISTPL_END)
			break;
		if (i + tlen > len)
			return (-1);
		switch (tup) {
		case CISTPL_NULL:
			break;
		case CISTPL_FUNCE:
			if (tlen >= 8 && cis[i] == CISTPL_FUNCE_LAN_NID &&
			    cis[i + 1] == 6 && havemac < 2) {
				(void) memcpy(mac, cis + i + 2, 6);
				havemac = 1;
			}
			break;
		case CISTPL_VERS_1:
		case CISTPL_MANFID:
		case CISTPL_FUNCID:
			break;
		case CISTPL_BRCM_HNBU:
			if (tlen == 0)
				return (-1);
			if (cis[i] == HNBU_HNBUCIS) {
				/* skip the 0xff that ends the standard CIS */
				tlen++;
				standard = 0;
				break;
			}
			if (cis_hnbu(cis + i, tlen, buf, size, &pos, mac,
			    &havemac, &subdevid, &boardtype, &chipid, ci) != 0)
				return (-1);
			break;
		default:
			cis_unknown(ci, tup);
			break;
		}
		i += tlen;
	}
	ci->ci_end = i;
	if (ci->ci_known < BWFM_CIS_MIN_KNOWN)
		return (-1);

	if (!chipid) {
		(void) snprintf(tmp, sizeof (tmp), "vendid=0x%x\n", vendid);
		if (nv_add(buf, size, &pos, tmp) != 0)
			return (-1);
	}
	if (chipid && !boardtype && subdevid != 0) {
		/* srom_parsecis: the subsystem device is the board type */
		(void) snprintf(tmp, sizeof (tmp), "boardtype=0x%x\n",
		    subdevid);
		if (nv_add(buf, size, &pos, tmp) != 0)
			return (-1);
	}
	/* as srom_parsecis: no null or multicast address */
	if (havemac && ((mac[0] | mac[1] | mac[2] | mac[3] | mac[4] |
	    mac[5]) == 0 || (mac[0] & 1) != 0)) {
		(void) memset(mac, 0, 6);
		havemac = 0;
	}
	if (havemac) {
		(void) snprintf(tmp, sizeof (tmp),
		    "macaddr=%02x:%02x:%02x:%02x:%02x:%02x\n",
		    mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
		if (nv_add(buf, size, &pos, tmp) != 0)
			return (-1);
	}
	return ((int)pos);
}

/*
 * Revision 12 (512 words, the BCM43602 of the 2016-2017 MacBook Pros):
 * Broadcom's table-driven conversion (_initvars_srom_pci) over the
 * tables of bwfm_srom12_tbl.h: the board variables, then the per-path
 * ones (name and path number) for the three paths.
 */
static int
srv_shift(uint16_t m)
{
	int i;

	for (i = 0; i < 16 && (m & (1 << i)) == 0; i++)
		;
	return (i);
}

static int
srv_width(uint16_t m)
{
	int i;

	for (i = 15; i >= 0 && (m & (1 << i)) == 0; i--)
		;
	return (i < 0 ? 0 : i - srv_shift(m) + 1);
}

static uint16_t
srom_word(const uint8_t *s, int w)
{
	return (s[2 * w] | s[2 * w + 1] << 8);
}

static int
srom_table(const uint8_t *s, const struct bwfm_sromvar *t, int base,
    int path, char *buf, size_t size, size_t *pos)
{
	const struct bwfm_sromvar *v;
	char tmp[96], name[48];
	uint32_t val, w32;
	int width, flags, in_array = 0;

	for (v = t; v->name != NULL; v++) {
		flags = v->flags;
		if (path < 0)
			(void) snprintf(name, sizeof (name), "%s", v->name);
		else
			(void) snprintf(name, sizeof (name), "%s%d", v->name,
			    path);
		if (flags & SRFL_ETHADDR) {
			(void) snprintf(tmp, sizeof (tmp),
			    "%s=%02x:%02x:%02x:%02x:%02x:%02x\n", name,
			    srom_word(s, base + v->off) >> 8,
			    srom_word(s, base + v->off) & 0xff,
			    srom_word(s, base + v->off + 1) >> 8,
			    srom_word(s, base + v->off + 1) & 0xff,
			    srom_word(s, base + v->off + 2) >> 8,
			    srom_word(s, base + v->off + 2) & 0xff);
			if (nv_add(buf, size, pos, tmp) != 0)
				return (-1);
			continue;
		}
		val = (srom_word(s, base + v->off) & v->mask) >>
		    srv_shift(v->mask);
		width = srv_width(v->mask);
		while (v->flags & SRFL_MORE) {
			v++;
			val += (uint32_t)((srom_word(s, base + v->off) &
			    v->mask) >> srv_shift(v->mask)) << width;
			width += srv_width(v->mask);
		}
		if ((flags & SRFL_NOFFS) && width < 32 &&
		    val == (1U << width) - 1)
			continue;
		if ((flags & SRFL_PRSIGN) && width < 32 &&
		    (val & (1U << (width - 1))) != 0)
			val |= ~0U << width;

		if ((flags & SRFL_ARRAY) || in_array) {
			if (!in_array) {
				(void) snprintf(tmp, sizeof (tmp), "%s=", name);
				if (nv_add(buf, size, pos, tmp) != 0)
					return (-1);
				in_array = 1;
			}
			(void) snprintf(tmp, sizeof (tmp),
			    (flags & SRFL_PRHEX) ? "0x%x%s" :
			    (flags & SRFL_PRSIGN) ? "%d%s" : "%u%s", val,
			    (flags & SRFL_ARRAY) ? "," : "\n");
			if (!(flags & SRFL_ARRAY))
				in_array = 0;
		} else if (flags & SRFL_CCODE) {
			if (val == 0)
				(void) snprintf(tmp, sizeof (tmp), "ccode=\n");
			else
				(void) snprintf(tmp, sizeof (tmp),
				    "ccode=%c%c\n", (val >> 8) & 0xff,
				    val & 0xff);
		} else if (flags & SRFL_LEDDC) {
			/* (oncount << 24) | (offcount << 8) */
			w32 = ((val >> 8) & 0xff) << 24 | (val & 0xff) << 8;
			(void) snprintf(tmp, sizeof (tmp), "leddc=%d\n",
			    (int)w32);
		} else if (flags & SRFL_PRHEX) {
			(void) snprintf(tmp, sizeof (tmp), "%s=0x%x\n", name,
			    val);
		} else if (flags & SRFL_PRSIGN) {
			(void) snprintf(tmp, sizeof (tmp), "%s=%d\n", name,
			    (int)val);
		} else {
			(void) snprintf(tmp, sizeof (tmp), "%s=%u\n", name,
			    val);
		}
		if (nv_add(buf, size, pos, tmp) != 0)
			return (-1);
	}
	return (in_array ? -1 : 0);
}

int
bwfm_srom12_check(const uint8_t *s, size_t len)
{
	uint16_t sig;

	if (len != BWFM_SROM12_BYTES ||
	    (srom_word(s, SROM12_CRCREV) & 0xff) != 12)
		return (-1);
	sig = srom_word(s, SROM12_SIGN);
	if (sig != SROM12_SIGNATURE && sig != BWFM_SROM12_SIG_APPLE)
		return (-1);
	if (srom_crc8(s, len - 1) == s[len - 1])
		return (1);
	/* Apple's: no CRC (0x00) */
	return (s[len - 1] == 0 ? 0 : -1);
}

int
bwfm_srom12_nvram(const uint8_t *s, size_t len, uint16_t vendid,
    char *buf, size_t size, uint8_t *mac)
{
	char tmp[64];
	size_t pos = 0;
	int i, p;

	if (bwfm_srom12_check(s, len) < 0)
		return (-1);
	for (i = 0; i < 6; i++)
		mac[i] = s[2 * BWFM_SROM12_MACADDR + (i ^ 1)];
	if ((mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) == 0 ||
	    (mac[0] & 1) != 0)
		return (-1);
	(void) snprintf(tmp, sizeof (tmp), "sromrev=12\nvendid=0x%x\n",
	    vendid);
	if (nv_add(buf, size, &pos, tmp) != 0 ||
	    srom_table(s, bwfm_srom12_vars, 0, -1, buf, size, &pos) != 0)
		return (-1);
	for (p = 0; p < SROM12_NPATH; p++)
		if (srom_table(s, bwfm_srom12_pathvars, SROM12_PATH0 +
		    p * (SROM12_PATH1 - SROM12_PATH0), p, buf, size,
		    &pos) != 0)
			return (-1);
	return ((int)pos);
}

static const char *bwfm_nvram_min[] = {
	"macaddr", "boardtype", "boardrev", "boardflags", "boardflags2",
	"boardflags3", "boardflags4", "ccode", "regrev", "aa2g", "aa5g",
	"txchain", "rxchain", NULL
};
static const char *bwfm_nvram_r11min[] = {
	"macaddr", "boardtype", "boardrev", "boardflags", "boardflags2",
	"boardflags3", "boardflags4", "ccode", "regrev", "aa2g", "aa5g",
	"txchain", "rxchain", "boardnum", "xtalfreq", NULL
};
static const char *bwfm_nvram_alias[] = {
	"pa2gccka0", "pa5gbw40a0", "pa5gbw80a0", "pa5gbw4080a0",
	"pa5gbw4080a1", NULL
};
static const char *bwfm_nvram_mac[] = { "macaddr", NULL };
/* names of the revision 12 tables, a path number follows */
static const char *bwfm_nvram_r12path[] = {
	"maxp2ga", "maxp5gb0a", "maxp5gb1a", "maxp5gb2a", "maxp5gb3a",
	"maxp5gb4a", "pa2ga", "pa2g40a", "pa5ga", "pa5g40a", "pa5g80a", NULL
};

static int
nv_listed(const char *line, size_t nl, const char **list)
{
	size_t k;

	for (; *list != NULL; list++) {
		k = strlen(*list);
		if (k < nl && strncmp(line, *list, k) == 0 && line[k] == '=')
			return (1);
	}
	return (0);
}

/* "<name><digit>=" */
static int
nv_listed_path(const char *line, size_t nl, const char **list)
{
	size_t k;

	for (; *list != NULL; list++) {
		k = strlen(*list);
		if (k + 1 < nl && strncmp(line, *list, k) == 0 &&
		    line[k] >= '0' && line[k] <= '9' && line[k + 1] == '=')
			return (1);
	}
	return (0);
}

static int
nv_keep(const char *line, size_t nl, int mode)
{
	static const char *hdr[] = { "sromrev", "vendid", "devid", NULL };
	static const char *ident[] = { "boardtype", "boardrev", "subvid",
	    NULL };

	switch (mode) {
	case BWFM_NVRAM_FULL:
		return (1);
	case BWFM_NVRAM_MIN:
		return (nv_listed(line, nl, bwfm_nvram_min));
	case BWFM_NVRAM_NOALIAS:
		return (!nv_listed(line, nl, bwfm_nvram_alias));
	case BWFM_NVRAM_MAC:
		return (nv_listed(line, nl, bwfm_nvram_mac));
	case BWFM_NVRAM_R11MIN:
		return (nv_listed(line, nl, bwfm_nvram_r11min));
	case BWFM_NVRAM_R11:
		return (!nv_listed(line, nl, bwfm_nvram_alias) &&
		    !nv_listed(line, nl, hdr) &&
		    !nv_listed_path(line, nl, bwfm_nvram_r12path));
	case BWFM_NVRAM_R11REF:
		return (nv_keep(line, nl, BWFM_NVRAM_R11) &&
		    !nv_listed(line, nl, ident));
	default:
		return (0);
	}
}

int
bwfm_nvram_filter(char *txt, int len, int mode)
{
	int i = 0, o = 0, nl;

	if (mode == BWFM_NVRAM_FULL)
		return (len);
	while (i < len) {
		for (nl = 0; i + nl < len && txt[i + nl] != '\n'; nl++)
			;
		if (i + nl < len)
			nl++;			/* the newline */
		if (nv_keep(txt + i, nl, mode)) {
			(void) memmove(txt + o, txt + i, nl);
			o += nl;
		}
		i += nl;
	}
	if (o < len)
		txt[o] = '\0';
	return (o);
}

int
bwfm_nvram_r11_header(char *txt, int len, size_t size, int mode,
    uint16_t vendid, uint16_t devid)
{
	char hdr[128];
	int n;

	n = snprintf(hdr, sizeof (hdr), "sromrev=11\nvendid=0x%x\ndevid=0x%x\n"
	    "%s", vendid, devid, mode == BWFM_NVRAM_R11REF ?
	    "subvid=0x14e4\nboardtype=0x61b\nboardrev=0x1421\n" : "");
	if (len < 0 || (size_t)(len + n + 1) > size)
		return (-1);
	(void) memmove(txt + n, txt, len);
	(void) memcpy(txt, hdr, n);
	txt[len + n] = '\0';
	return (len + n);
}

int
bwfm_nvram_setmac(uint8_t *nv, size_t len, const uint8_t *mac)
{
	static const char key[] = "macaddr=";
	char val[18];
	size_t i, k = sizeof (key) - 1, e;

	for (i = 0; i + k <= len; i = e + 1) {
		for (e = i; e < len && nv[e] != '\0'; e++)
			;
		if (e - i != k + 17 || memcmp(nv + i, key, k) != 0)
			continue;
		(void) snprintf(val, sizeof (val),
		    "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2],
		    mac[3], mac[4], mac[5]);
		(void) memcpy(nv + i + k, val, 17);
		return (0);
	}
	return (-1);
}
