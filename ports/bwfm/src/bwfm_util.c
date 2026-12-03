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
 * bwfm_util.c: see bwfm_util.h.  Kernel and userland (unit tests): only
 * byte arithmetic, the string functions both have, no allocation.
 */

#include <sys/types.h>
#ifdef _KERNEL
#include <sys/systm.h>
#include <sys/sunddi.h>
#else
#include <stdio.h>
#include <string.h>
#include <strings.h>
#endif

#include "bwfm_util.h"

static uint16_t
le16_at(const uint8_t *p)
{
	return ((uint16_t)(p[0] | p[1] << 8));
}

static uint32_t
le32_at(const uint8_t *p)
{
	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	    (uint32_t)p[3] << 24);
}

/*
 * OTP
 */
#define	BWFM_OTP_SYS_VENDOR	0x15
#define	BWFM_OTP_VENDOR_HDR	0x00000008U

/* One system vendor tuple: header, chip params, board params "M=.. V=.." */
static int
bwfm_otp_sys_vendor(const uint8_t *data, size_t size, char *module,
    char *vendor, char *version, size_t plen)
{
	const char *chip_params, *p;
	size_t idx = 4;

	/* a 4-byte header and two strings */
	if (size < 6 || le32_at(data) != BWFM_OTP_VENDOR_HDR)
		return (0);

	chip_params = (const char *)&data[idx];
	idx += strnlen(chip_params, size - idx) + 1;
	if (idx >= size)
		return (0);
	p = (const char *)&data[idx];
	if (idx + strnlen(p, size - idx) >= size)
		return (0);	/* no terminator inside the tuple */

	while (*p == ' ')
		p++;
	while (*p != '\0') {
		char tag = *p++;
		const char *end;
		size_t len;
		char *dst = NULL;

		if (*p++ != '=')
			return (0);
		for (end = p; *end != '\0' && *end != ' '; end++)
			;
		len = end - p;
		if (len > plen - 1)
			return (0);

		switch (tag) {
		case 'M':
			dst = module;
			break;
		case 'V':
			dst = vendor;
			break;
		case 'm':
			dst = version;
			break;
		}
		if (dst != NULL) {
			bcopy(p, dst, len);
			dst[len] = '\0';
		}
		for (p = end; *p == ' '; p++)
			;
	}

	return (module[0] != '\0' && vendor[0] != '\0' && version[0] != '\0');
}

int
bwfm_otp_parse(const uint8_t *otp, size_t size, char *module, char *vendor,
    char *version, size_t plen)
{
	size_t p;
	int valid = 0;

	module[0] = vendor[0] = version[0] = '\0';
	for (p = 0; p + 1 < size; ) {
		uint8_t type = otp[p], len = otp[p + 1];

		if (type == 0 || p + 2 + len > size)
			break;
		if (type == BWFM_OTP_SYS_VENDOR &&
		    bwfm_otp_sys_vendor(&otp[p + 2], len, module, vendor,
		    version, plen))
			valid = 1;
		p += 2 + len;
	}
	if (!valid)
		module[0] = vendor[0] = version[0] = '\0';
	return (valid);
}

/*
 * Board types
 */
int
bwfm_board_types(const char *b, const char *mo, const char *ve,
    const char *vr, const char *sku, int otp_valid, uint32_t chip,
    uint32_t chiprev, char bt[][BWFM_BOARD_TYPE_LEN], int max)
{
	const size_t L = BWFM_BOARD_TYPE_LEN;
	int have_sku = (sku != NULL && sku[0] != '\0');
	int n = 0;

	if (b == NULL || b[0] == '\0' || max < 6)
		return (0);

	if (otp_valid && (have_sku ||
	    (chip == BWFM_UTIL_4364_CHIP_ID && chiprev == 3))) {
		if (have_sku) {
			(void) snprintf(bt[n++], L, "%s-%s-%s-%s-%s", b, mo, ve,
			    vr, sku);
		}
		(void) snprintf(bt[n++], L, "%s-%s-%s-%s", b, mo, ve, vr);
		(void) snprintf(bt[n++], L, "%s-%s-%s", b, mo, ve);
		(void) snprintf(bt[n++], L, "%s-%s", b, mo);
		if (have_sku)
			(void) snprintf(bt[n++], L, "%s-%s", b, sku);
	}
	(void) strlcpy(bt[n++], b, L);
	return (n);
}

/*
 * WPA/RSN IE -> wpa_auth, wsec (values of bwfmreg.h)
 */
#define	BWFM_WPA_AUTH_DISABLED		0
#define	BWFM_WPA_AUTH_WPA_UNSPECIFIED	(1 << 1)
#define	BWFM_WPA_AUTH_WPA_PSK		(1 << 2)
#define	BWFM_WPA_AUTH_WPA2_UNSPECIFIED	(1 << 6)
#define	BWFM_WPA_AUTH_WPA2_PSK		(1 << 7)
#define	BWFM_WPA_AUTH_WPA2_1X_SHA256	(1 << 12)
#define	BWFM_WPA_AUTH_WPA2_PSK_SHA256	(1 << 15)
#define	BWFM_WSEC_WEP			(1 << 0)
#define	BWFM_WSEC_TKIP			(1 << 1)
#define	BWFM_WSEC_AES			(1 << 2)

static const uint8_t bwfm_oui_wpa[3] = { 0x00, 0x50, 0xf2 };
static const uint8_t bwfm_oui_rsn[3] = { 0x00, 0x0f, 0xac };

static uint32_t
bwfm_cipher_wsec(const uint8_t *s, const uint8_t *oui)
{
	if (bcmp(s, oui, 3) != 0)
		return (0);
	switch (s[3]) {
	case 1:		/* WEP-40 */
	case 5:		/* WEP-104 */
		return (BWFM_WSEC_WEP);
	case 2:
		return (BWFM_WSEC_TKIP);
	case 4:
		return (BWFM_WSEC_AES);
	default:
		return (0);
	}
}

int
bwfm_wpa_ie_params(const uint8_t *ie, size_t len, uint32_t *wpa_auth,
    uint32_t *wsec)
{
	const uint8_t *p, *end, *oui;
	int rsn, i, n;

	*wpa_auth = BWFM_WPA_AUTH_DISABLED;
	*wsec = 0;
	if (len < 2 || ie[1] + 2U > len)
		return (-1);
	end = ie + 2 + ie[1];

	if (ie[0] == 48) {				/* RSN */
		rsn = 1;
		oui = bwfm_oui_rsn;
		p = ie + 2;
	} else if (ie[0] == 221 && ie[1] >= 4 &&
	    bcmp(ie + 2, bwfm_oui_wpa, 3) == 0 && ie[5] == 1) {
		rsn = 0;
		oui = bwfm_oui_wpa;
		p = ie + 6;
	} else {
		return (-1);
	}

	/* version 1 */
	if (end - p < 2 || le16_at(p) != 1)
		return (-1);
	p += 2;

	/* group cipher; default CCMP (RSN) / TKIP (WPA) if absent */
	if (end - p < 4) {
		*wsec = rsn ? BWFM_WSEC_AES : BWFM_WSEC_TKIP;
		*wpa_auth = rsn ? BWFM_WPA_AUTH_WPA2_UNSPECIFIED :
		    BWFM_WPA_AUTH_WPA_UNSPECIFIED;
		return (0);
	}
	*wsec |= bwfm_cipher_wsec(p, oui);
	p += 4;

	/* pairwise ciphers */
	if (end - p < 2)
		goto noakm;
	n = le16_at(p);
	p += 2;
	if (end - p < 4 * n)
		return (-1);
	for (i = 0; i < n; i++, p += 4)
		*wsec |= bwfm_cipher_wsec(p, oui);

	/* AKM suites */
	if (end - p < 2)
		goto noakm;
	n = le16_at(p);
	p += 2;
	if (end - p < 4 * n)
		return (-1);
	for (i = 0; i < n; i++, p += 4) {
		if (bcmp(p, oui, 3) != 0)
			continue;
		switch (p[3]) {
		case 1:
			*wpa_auth |= rsn ? BWFM_WPA_AUTH_WPA2_UNSPECIFIED :
			    BWFM_WPA_AUTH_WPA_UNSPECIFIED;
			break;
		case 2:
			*wpa_auth |= rsn ? BWFM_WPA_AUTH_WPA2_PSK :
			    BWFM_WPA_AUTH_WPA_PSK;
			break;
		case 5:
			if (rsn)
				*wpa_auth |= BWFM_WPA_AUTH_WPA2_1X_SHA256;
			break;
		case 6:
			if (rsn)
				*wpa_auth |= BWFM_WPA_AUTH_WPA2_PSK_SHA256;
			break;
		}
	}
	return (0);

noakm:
	*wpa_auth = rsn ? BWFM_WPA_AUTH_WPA2_UNSPECIFIED :
	    BWFM_WPA_AUTH_WPA_UNSPECIFIED;
	return (0);
}

/*
 * Priority (as OpenBSD's ieee80211_classify: IP precedence; VLAN PCP)
 */
int
bwfm_frame_prio(const uint8_t *f, size_t len)
{
	uint16_t type;

	if (len < 14)
		return (0);
	type = (uint16_t)(f[12] << 8 | f[13]);
	if (type == 0x8100 && len >= 18)		/* 802.1Q */
		return (f[14] >> 5);
	if (type == 0x0800 && len >= 16)		/* IPv4: TOS */
		return (f[15] >> 5);
	if (type == 0x86dd && len >= 16)		/* IPv6: class */
		return ((((f[14] & 0x0f) << 4) | (f[15] >> 4)) >> 5);
	return (0);
}

/*
 * Framing
 */
#define	WH_FC0_SUBTYPE_QOS	0x80
#define	WH_FC0_TYPE_MASK	0x0c
#define	WH_FC0_TYPE_DATA	0x08
#define	WH_FC1_DIR_MASK		0x03
#define	WH_FC1_DIR_TODS		0x01
#define	WH_FC1_DIR_FROMDS	0x02
#define	WH_FC1_DIR_DSTODS	0x03

static const uint8_t bwfm_snap[6] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00 };
static const uint8_t bwfm_bridge_tunnel[6] =
	{ 0xaa, 0xaa, 0x03, 0x00, 0x00, 0xf8 };

int
bwfm_wifi_to_eth(const uint8_t *w, size_t len, uint8_t *e, size_t elen)
{
	const uint8_t *da, *sa, *llc = NULL;
	size_t hdr = 24, off, plen;

	if (len < hdr + 8)
		return (-1);
	if ((w[0] & WH_FC0_TYPE_MASK) != WH_FC0_TYPE_DATA)
		return (-1);

	switch (w[1] & WH_FC1_DIR_MASK) {
	case WH_FC1_DIR_TODS:		/* station: A1 BSSID, A2 SA, A3 DA */
		da = w + 16;
		sa = w + 10;
		break;
	case 0:				/* no DS: A1 DA, A2 SA */
		da = w + 4;
		sa = w + 10;
		break;
	default:
		return (-1);
	}
	if (w[0] & WH_FC0_SUBTYPE_QOS)
		hdr += 2;

	/*
	 * mac_wifi may leave QoS padding and IV space (zeroed: its pdata
	 * says what it reserved, the frame does not), so the LLC/SNAP
	 * header is looked for in the few places it can be.
	 */
	for (off = hdr; off <= hdr + 12 && off + 8 <= len; off += 2) {
		if (bcmp(w + off, bwfm_snap, 6) == 0 ||
		    bcmp(w + off, bwfm_bridge_tunnel, 6) == 0) {
			llc = w + off;
			break;
		}
	}
	if (llc == NULL)
		return (-1);

	plen = len - (llc + 8 - w);
	if (14 + plen > elen)
		return (-1);
	bcopy(da, e, 6);
	bcopy(sa, e + 6, 6);
	e[12] = llc[6];
	e[13] = llc[7];
	bcopy(llc + 8, e + 14, plen);
	return ((int)(14 + plen));
}

int
bwfm_eth_to_wifi(const uint8_t *e, size_t len, const uint8_t *bssid,
    uint8_t *w, size_t wlen)
{
	uint16_t type;
	size_t plen, n;

	if (len < 14)
		return (-1);
	type = (uint16_t)(e[12] << 8 | e[13]);
	plen = len - 14;

	n = 24 + (type >= 0x600 ? 8 : 0) + plen;
	if (n > wlen)
		return (-1);
	bzero(w, 24);
	w[0] = WH_FC0_TYPE_DATA;
	w[1] = WH_FC1_DIR_FROMDS;	/* A1 DA, A2 BSSID, A3 SA */
	bcopy(e, w + 4, 6);
	bcopy(bssid, w + 10, 6);
	bcopy(e + 6, w + 16, 6);
	if (type >= 0x600) {
		/* Ethernet II: RFC 1042 SNAP (802.1H for IPX/AARP) */
		if (type == 0x8137 || type == 0x80f3)
			bcopy(bwfm_bridge_tunnel, w + 24, 6);
		else
			bcopy(bwfm_snap, w + 24, 6);
		w[30] = e[12];
		w[31] = e[13];
		bcopy(e + 14, w + 32, plen);
	} else {
		/* 802.3 with its own LLC: the payload is the LLC frame */
		if (type < plen)
			plen = type;
		bcopy(e + 14, w + 24, plen);
		n = 24 + plen;
	}
	return ((int)n);
}

/*
 * Scan result -> beacon.  Offsets of struct bwfm_bss_info (bwfmreg.h,
 * natural alignment; checked against the struct in bwfm_illumos.c).
 */
#define	BSS_OFF_LENGTH		4
#define	BSS_OFF_BSSID		8
#define	BSS_OFF_BEACON_PERIOD	14
#define	BSS_OFF_CAPABILITY	16
#define	BSS_OFF_RSSI		78
#define	BSS_OFF_IE_OFFSET	116
#define	BSS_OFF_IE_LENGTH	120
#define	BSS_FIXED_LEN		128

int
bwfm_bss_to_beacon(const uint8_t *bss, size_t len, uint8_t *f, size_t flen,
    int *rssi)
{
	uint32_t blen, ieslen;
	uint16_t iesoff;
	int16_t dbm;
	size_t n;

	if (len < BSS_FIXED_LEN)
		return (-1);
	blen = le32_at(bss + BSS_OFF_LENGTH);
	if (blen < BSS_FIXED_LEN || blen > len)
		return (-1);
	iesoff = le16_at(bss + BSS_OFF_IE_OFFSET);
	ieslen = le32_at(bss + BSS_OFF_IE_LENGTH);
	if (iesoff > blen || ieslen > blen - iesoff)
		return (-1);

	n = BWFM_BEACON_HDR + ieslen;
	if (n > flen)
		return (-1);

	bzero(f, BWFM_BEACON_HDR);
	f[0] = 0x80;			/* management, beacon */
	f[1] = 0;			/* no DS */
	(void) memset(f + 4, 0xff, 6);	/* A1 broadcast */
	bcopy(bss + BSS_OFF_BSSID, f + 10, 6);
	bcopy(bss + BSS_OFF_BSSID, f + 16, 6);
	/* timestamp 0, then interval and capabilities (little-endian) */
	f[24 + 8] = bss[BSS_OFF_BEACON_PERIOD];
	f[24 + 9] = bss[BSS_OFF_BEACON_PERIOD + 1];
	f[24 + 10] = bss[BSS_OFF_CAPABILITY];
	f[24 + 11] = bss[BSS_OFF_CAPABILITY + 1];
	bcopy(bss + iesoff, f + BWFM_BEACON_HDR, ieslen);

	dbm = (int16_t)le16_at(bss + BSS_OFF_RSSI);
	if (dbm < -100)
		dbm = -100;
	if (dbm > 0)
		dbm = 0;
	*rssi = dbm + 100;
	return ((int)n);
}
