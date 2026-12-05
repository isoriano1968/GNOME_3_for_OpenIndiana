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
 * bwfm_srom.c: the board's SROM (revision 11) as the NVRAM text the
 * FullMAC firmware takes from the host.  See bwfm_util.h.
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

static uint32_t
srom_value(const uint8_t *s, const struct bwfm_srom_var *v, int i)
{
	const uint8_t *p = s + v->sv_off + i * v->sv_stride;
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
