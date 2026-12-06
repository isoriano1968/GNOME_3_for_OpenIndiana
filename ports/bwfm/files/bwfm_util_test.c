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
 * Userland tests of src/bwfm_util.c: the OTP parser, the Apple board
 * types and the firmware names the driver derives from them (the order
 * of brcmf_pcie_prepare_fw_request + t2linux 9007), the WPA/RSN IE wpad
 * hands down, frame priorities, the 802.3 <-> 802.11 framing between the
 * dongle and mac_wifi, and scan results as beacons.  The OTP values are
 * illustrative, not the 16,1's.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>

#include "bwfm_util.h"

static int failures, checks;

#define	CHECK(cond, ...)	do {					\
	checks++;							\
	if (!(cond)) {							\
		(void) printf("FAIL %s:%d: ", __func__, __LINE__);	\
		(void) printf(__VA_ARGS__);				\
		(void) printf("\n");					\
		failures++;						\
	}								\
} while (0)

static void
expect(const char *what, const char *got, const char *want)
{
	CHECK(strcmp(got, want) == 0, "%s: got '%s', want '%s'", what, got,
	    want);
}

/* an OTP image: one system vendor tuple, maybe after a CIS tuple */
static size_t
mk_otp(uint8_t *buf, const char *chip, const char *board, int cis_first)
{
	size_t n = 0, start;

	if (cis_first) {
		buf[n++] = 0x80;	/* Broadcom CIS */
		buf[n++] = 3;
		buf[n++] = 1;
		buf[n++] = 2;
		buf[n++] = 3;
	}
	buf[n++] = 0x15;		/* system vendor */
	start = n++;
	buf[n++] = 8;
	buf[n++] = 0;
	buf[n++] = 0;
	buf[n++] = 0;
	(void) strcpy((char *)&buf[n], chip);
	n += strlen(chip) + 1;
	(void) strcpy((char *)&buf[n], board);
	n += strlen(board) + 1;
	buf[start] = n - start - 1;
	buf[n++] = 0;			/* end */
	buf[n++] = 0;
	return (n);
}

static void
test_otp(void)
{
	uint8_t otp[256];
	char mo[16], ve[16], vr[16];
	size_t n;

	n = mk_otp(otp, "s=B3", " M=HRPN V=u m=7.7 ", 0);
	CHECK(bwfm_otp_parse(otp, n, mo, ve, vr, 16) == 1, "valid OTP");
	expect("module", mo, "HRPN");
	expect("vendor", ve, "u");
	expect("version", vr, "7.7");

	n = mk_otp(otp, "", "M=HRPN V=u m=7.7", 1);
	CHECK(bwfm_otp_parse(otp, n, mo, ve, vr, 16) == 1, "after CIS");
	expect("module after CIS", mo, "HRPN");

	n = mk_otp(otp, "", "M=HRPN V=u", 0);
	CHECK(bwfm_otp_parse(otp, n, mo, ve, vr, 16) == 0, "no version");
	CHECK(mo[0] == '\0', "fields cleared when invalid");

	n = mk_otp(otp, "", "M=ABCDEFGHIJKLMNOPQ V=u m=1", 0);
	CHECK(bwfm_otp_parse(otp, n, mo, ve, vr, 16) == 0, "value too long");

	n = mk_otp(otp, "", "M=HRPN V=u m=7.7", 0);
	otp[2] = 9;			/* wrong vendor header */
	CHECK(bwfm_otp_parse(otp, n, mo, ve, vr, 16) == 0, "bad header");

	n = mk_otp(otp, "", "M=HRPN V=u m=7.7", 0);
	otp[1] = 200;			/* tuple longer than the OTP */
	CHECK(bwfm_otp_parse(otp, n, mo, ve, vr, 16) == 0, "overlong tuple");

	n = mk_otp(otp, "", "M=HRPN V=u m=7.7", 0);
	otp[1] -= 1;			/* tuple ends before the board's NUL */
	CHECK(bwfm_otp_parse(otp, n, mo, ve, vr, 16) == 0, "unterminated");

	CHECK(bwfm_otp_parse(otp, 0, mo, ve, vr, 16) == 0, "empty OTP");
}

/* the names bwfm_loadfirmware (patches/0002) tries, in order */
static int
fw_names(const char *chip, char bt[][BWFM_BOARD_TYPE_LEN], int nbt,
    const char *ext, char names[][192])
{
	int i, n = 0;

	for (i = 0; i <= nbt; i++) {
		if (i < nbt)
			(void) snprintf(names[n++], 192,
			    "brcmfmac%s-pcie.%s.%s", chip, bt[i], ext);
		else
			(void) snprintf(names[n++], 192, "brcmfmac%s-pcie.%s",
			    chip, ext);
	}
	return (n);
}

static void
test_board_types(void)
{
	char bt[6][BWFM_BOARD_TYPE_LEN];
	char names[8][192];
	int nbt, n;

	nbt = bwfm_board_types("apple,bali", "HRPN", "u", "7.7", "X0", 1,
	    0x4364, 4, bt, 6);
	CHECK(nbt == 6, "%d board types, want 6", nbt);
	expect("bt0", bt[0], "apple,bali-HRPN-u-7.7-X0");
	expect("bt1", bt[1], "apple,bali-HRPN-u-7.7");
	expect("bt2", bt[2], "apple,bali-HRPN-u");
	expect("bt3", bt[3], "apple,bali-HRPN");
	expect("bt4", bt[4], "apple,bali-X0");
	expect("bt5", bt[5], "apple,bali");

	n = fw_names("4364b3", bt, nbt, "bin", names);
	CHECK(n == 7, "%d names", n);
	expect("name0", names[0],
	    "brcmfmac4364b3-pcie.apple,bali-HRPN-u-7.7-X0.bin");
	expect("name5", names[5], "brcmfmac4364b3-pcie.apple,bali.bin");
	expect("name6", names[6], "brcmfmac4364b3-pcie.bin");
	n = fw_names("4364b3", bt, nbt, "txcap_blob", names);
	expect("txcap1", names[1],
	    "brcmfmac4364b3-pcie.apple,bali-HRPN-u-7.7.txcap_blob");

	/* rev 4 (B3) without SKU: only the plain board type (brcmfmac) */
	nbt = bwfm_board_types("apple,bali", "HRPN", "u", "7.7", "", 1,
	    0x4364, 4, bt, 6);
	CHECK(nbt == 1, "no SKU: %d", nbt);
	expect("bt0 no sku", bt[0], "apple,bali");

	/* rev 3 (B2) without SKU: four names (t2linux 9007) */
	nbt = bwfm_board_types("apple,bali", "HRPN", "u", "7.7", "", 1,
	    0x4364, 3, bt, 6);
	CHECK(nbt == 4, "b2 no SKU: %d", nbt);
	expect("bt0 b2", bt[0], "apple,bali-HRPN-u-7.7");
	expect("bt3 b2", bt[3], "apple,bali");

	/* OTP invalid: only the board type */
	nbt = bwfm_board_types("apple,bali", "", "", "", "X0", 0, 0x4364, 4,
	    bt, 6);
	CHECK(nbt == 1, "no OTP: %d", nbt);

	/* no board type (no ACPI): the chip's generic name only */
	nbt = bwfm_board_types("", "HRPN", "u", "7.7", "X0", 1, 0x4364, 4,
	    bt, 6);
	CHECK(nbt == 0, "no board: %d", nbt);
	n = fw_names("4364b3", bt, nbt, "txt", names);
	CHECK(n == 1, "generic only");
	expect("generic", names[0], "brcmfmac4364b3-pcie.txt");

	/* the caller's array must hold six */
	CHECK(bwfm_board_types("apple,bali", "a", "b", "c", "d", 1, 0x4364,
	    4, bt, 5) == 0, "max < 6");
}

static void
test_wpa_ie(void)
{
	/* RSN, CCMP group + pairwise, PSK */
	static const uint8_t rsn_psk[] = {
		48, 20, 1, 0, 0x00, 0x0f, 0xac, 4, 1, 0, 0x00, 0x0f, 0xac, 4,
		1, 0, 0x00, 0x0f, 0xac, 2, 0x0c, 0x00
	};
	/* RSN, TKIP group, CCMP pairwise, 802.1X + PSK-SHA256 */
	static const uint8_t rsn_mix[] = {
		48, 24, 1, 0, 0x00, 0x0f, 0xac, 2, 1, 0, 0x00, 0x0f, 0xac, 4,
		2, 0, 0x00, 0x0f, 0xac, 1, 0x00, 0x0f, 0xac, 6, 0, 0
	};
	/* WPA1: vendor IE, TKIP, PSK */
	static const uint8_t wpa_psk[] = {
		221, 22, 0x00, 0x50, 0xf2, 1, 1, 0, 0x00, 0x50, 0xf2, 2, 1, 0,
		0x00, 0x50, 0xf2, 2, 1, 0, 0x00, 0x50, 0xf2, 2
	};
	/* truncated pairwise list */
	static const uint8_t rsn_bad[] = {
		48, 10, 1, 0, 0x00, 0x0f, 0xac, 4, 2, 0, 0x00, 0x0f
	};
	uint32_t auth, wsec;

	CHECK(bwfm_wpa_ie_params(rsn_psk, sizeof (rsn_psk), &auth, &wsec) == 0,
	    "rsn psk");
	CHECK(auth == (1 << 7) && wsec == (1 << 2),
	    "rsn psk: auth %x wsec %x", auth, wsec);

	CHECK(bwfm_wpa_ie_params(rsn_mix, sizeof (rsn_mix), &auth, &wsec) == 0,
	    "rsn mix");
	CHECK(auth == ((1 << 6) | (1 << 15)) && wsec == ((1 << 1) | (1 << 2)),
	    "rsn mix: auth %x wsec %x", auth, wsec);

	CHECK(bwfm_wpa_ie_params(wpa_psk, sizeof (wpa_psk), &auth, &wsec) == 0,
	    "wpa psk");
	CHECK(auth == (1 << 2) && wsec == (1 << 1),
	    "wpa psk: auth %x wsec %x", auth, wsec);

	CHECK(bwfm_wpa_ie_params(rsn_bad, sizeof (rsn_bad), &auth, &wsec) ==
	    -1, "truncated IE accepted");
	CHECK(bwfm_wpa_ie_params(rsn_psk, 5, &auth, &wsec) == -1,
	    "IE longer than buffer accepted");
}

static void
test_prio(void)
{
	uint8_t f[64];

	bzero(f, sizeof (f));
	f[12] = 0x08;			/* IPv4, TOS 0xb8 (EF): 5 */
	f[13] = 0x00;
	f[14] = 0x45;
	f[15] = 0xb8;
	CHECK(bwfm_frame_prio(f, 40) == 5, "ipv4 EF");
	f[12] = 0x86;			/* IPv6, class 0xe0: 7 */
	f[13] = 0xdd;
	f[14] = 0x6e;
	f[15] = 0x00;
	CHECK(bwfm_frame_prio(f, 40) == 7, "ipv6 class e0");
	f[12] = 0x81;			/* VLAN PCP 3 */
	f[13] = 0x00;
	f[14] = 0x60;
	CHECK(bwfm_frame_prio(f, 40) == 3, "vlan pcp");
	f[12] = 0x08;			/* ARP: 0 */
	f[13] = 0x06;
	CHECK(bwfm_frame_prio(f, 40) == 0, "arp");
	CHECK(bwfm_frame_prio(f, 10) == 0, "runt");
}

static const uint8_t da[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
static const uint8_t sa[6] = { 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb };
static const uint8_t bssid[6] = { 0x02, 0xde, 0xad, 0xbe, 0xef, 0x01 };

/* what mac_wifi's header builder makes for a station (mac_wifi.c) */
static size_t
mk_wifi_tx(uint8_t *w, int qospad, int ivlen, uint16_t type,
    const uint8_t *pl, size_t plen)
{
	size_t n = 24;

	bzero(w, 64);
	w[0] = 0x08;			/* data */
	w[1] = 0x01;			/* to DS */
	(void) memcpy(w + 4, bssid, 6);
	(void) memcpy(w + 10, sa, 6);
	(void) memcpy(w + 16, da, 6);
	if (qospad) {
		w[0] |= 0x80;
		n += qospad;
	}
	if (ivlen) {
		w[1] |= 0x40;
		n += ivlen;
	}
	w[n++] = 0xaa;
	w[n++] = 0xaa;
	w[n++] = 0x03;
	w[n++] = 0;
	w[n++] = 0;
	w[n++] = 0;
	w[n++] = type >> 8;
	w[n++] = type & 0xff;
	(void) memcpy(w + n, pl, plen);
	return (n + plen);
}

static void
test_framing(void)
{
	static const uint8_t pl[] = "payload-0123456789";
	uint8_t w[256], e[256], w2[256];
	int qos, iv, n, m;

	for (qos = 0; qos <= 4; qos += 2) {
		for (iv = 0; iv <= 8; iv += 4) {
			size_t wl = mk_wifi_tx(w, qos, iv, 0x0800, pl,
			    sizeof (pl));

			n = bwfm_wifi_to_eth(w, wl, e, sizeof (e));
			CHECK(n == (int)(14 + sizeof (pl)),
			    "qos %d iv %d: len %d", qos, iv, n);
			CHECK(memcmp(e, da, 6) == 0 &&
			    memcmp(e + 6, sa, 6) == 0,
			    "qos %d iv %d: addresses", qos, iv);
			CHECK(e[12] == 0x08 && e[13] == 0x00 &&
			    memcmp(e + 14, pl, sizeof (pl)) == 0,
			    "qos %d iv %d: type/payload", qos, iv);
		}
	}

	/* EAPOL (wpad) */
	n = bwfm_wifi_to_eth(w, mk_wifi_tx(w, 0, 0, 0x888e, pl, 4), e,
	    sizeof (e));
	CHECK(n == 18 && e[12] == 0x88 && e[13] == 0x8e, "eapol");

	/* too small output, not data, no SNAP */
	CHECK(bwfm_wifi_to_eth(w, mk_wifi_tx(w, 0, 0, 0x0800, pl,
	    sizeof (pl)), e, 20) == -1, "short output");
	mk_wifi_tx(w, 0, 0, 0x0800, pl, sizeof (pl));
	w[0] = 0x80;			/* beacon */
	CHECK(bwfm_wifi_to_eth(w, 60, e, sizeof (e)) == -1, "mgmt frame");
	mk_wifi_tx(w, 0, 0, 0x0800, pl, sizeof (pl));
	w[24] = 0x42;
	CHECK(bwfm_wifi_to_eth(w, 60, e, sizeof (e)) == -1, "no SNAP");

	/* rx: Ethernet II -> From DS + SNAP, and back */
	(void) memcpy(e, da, 6);
	(void) memcpy(e + 6, sa, 6);
	e[12] = 0x86;
	e[13] = 0xdd;
	(void) memcpy(e + 14, pl, sizeof (pl));
	n = bwfm_eth_to_wifi(e, 14 + sizeof (pl), bssid, w2, sizeof (w2));
	CHECK(n == (int)(14 + sizeof (pl) + BWFM_WIFI_HDR_EXTRA),
	    "rx len %d", n);
	CHECK(w2[0] == 0x08 && w2[1] == 0x02, "rx fc %x %x", w2[0], w2[1]);
	CHECK(memcmp(w2 + 4, da, 6) == 0 && memcmp(w2 + 10, bssid, 6) == 0 &&
	    memcmp(w2 + 16, sa, 6) == 0, "rx addresses (A1 DA A2 BSSID A3 SA)");
	CHECK(w2[24] == 0xaa && w2[29] == 0x00 && w2[30] == 0x86 &&
	    w2[31] == 0xdd, "rx SNAP");
	CHECK(memcmp(w2 + 32, pl, sizeof (pl)) == 0, "rx payload");

	/* IPX gets the 802.1H bridge tunnel */
	e[12] = 0x81;
	e[13] = 0x37;
	n = bwfm_eth_to_wifi(e, 30, bssid, w2, sizeof (w2));
	CHECK(n > 0 && w2[29] == 0xf8, "802.1H for IPX");

	/* 802.3 length frame: the payload is already LLC */
	e[12] = 0x00;
	e[13] = 0x06;
	(void) memcpy(e + 14, "\x42\x42\x03xyz", 6);
	n = bwfm_eth_to_wifi(e, 14 + 6 + 10, bssid, w2, sizeof (w2));
	CHECK(n == 24 + 6 && w2[24] == 0x42, "802.3 LLC frame: %d", n);

	CHECK(bwfm_eth_to_wifi(e, 10, bssid, w2, sizeof (w2)) == -1, "runt");
	e[12] = 0x08;
	e[13] = 0x00;
	CHECK(bwfm_eth_to_wifi(e, 100, bssid, w2, 50) == -1, "small output");

	/* round trip rx -> (pretend loop) tx */
	(void) memcpy(e + 14, pl, sizeof (pl));
	m = bwfm_eth_to_wifi(e, 14 + sizeof (pl), bssid, w2, sizeof (w2));
	w2[1] = 0x01;			/* as if to DS: A3 is the DA */
	(void) memcpy(w2 + 16, da, 6);
	(void) memcpy(w2 + 10, sa, 6);
	n = bwfm_wifi_to_eth(w2, m, w, sizeof (w));
	CHECK(n == (int)(14 + sizeof (pl)) &&
	    memcmp(w + 14, pl, sizeof (pl)) == 0, "round trip");
}

static void
put16(uint8_t *p, uint16_t v)
{
	p[0] = v & 0xff;
	p[1] = v >> 8;
}

static void
put32(uint8_t *p, uint32_t v)
{
	put16(p, v & 0xffff);
	put16(p + 2, v >> 16);
}

static void
test_beacon(void)
{
	uint8_t bss[256], f[512];
	static const uint8_t ies[] = { 0, 4, 'h', 'o', 'm', 'e', 3, 1, 36 };
	int rssi, n;

	bzero(bss, sizeof (bss));
	put32(bss + 0, 109);			/* version */
	put32(bss + 4, 128 + sizeof (ies));	/* length */
	(void) memcpy(bss + 8, bssid, 6);
	put16(bss + 14, 100);			/* beacon period */
	put16(bss + 16, 0x0411);		/* capabilities */
	put16(bss + 78, (uint16_t)-47);		/* RSSI dBm */
	put16(bss + 116, 128);			/* IE offset */
	put32(bss + 120, sizeof (ies));		/* IE length */
	(void) memcpy(bss + 128, ies, sizeof (ies));

	n = bwfm_bss_to_beacon(bss, 128 + sizeof (ies), f, sizeof (f), &rssi);
	CHECK(n == (int)(BWFM_BEACON_HDR + sizeof (ies)), "beacon len %d", n);
	CHECK(f[0] == 0x80 && f[1] == 0, "beacon fc");
	CHECK(f[4] == 0xff && f[9] == 0xff, "broadcast A1");
	CHECK(memcmp(f + 10, bssid, 6) == 0 && memcmp(f + 16, bssid, 6) == 0,
	    "bssid");
	CHECK(f[32] == 100 && f[33] == 0 && f[34] == 0x11 && f[35] == 0x04,
	    "interval/capabilities");
	CHECK(memcmp(f + 36, ies, sizeof (ies)) == 0, "IEs");
	CHECK(rssi == 53, "rssi %d", rssi);

	put16(bss + 78, (uint16_t)-120);
	(void) bwfm_bss_to_beacon(bss, 128 + sizeof (ies), f, sizeof (f),
	    &rssi);
	CHECK(rssi == 0, "rssi floor %d", rssi);

	put32(bss + 120, 200);			/* IEs past the BSS */
	CHECK(bwfm_bss_to_beacon(bss, 128 + sizeof (ies), f, sizeof (f),
	    &rssi) == -1, "IEs out of bounds");
	put32(bss + 120, sizeof (ies));
	put32(bss + 4, 400);			/* length past the buffer */
	CHECK(bwfm_bss_to_beacon(bss, 128 + sizeof (ies), f, sizeof (f),
	    &rssi) == -1, "length out of bounds");
	put32(bss + 4, 128 + sizeof (ies));
	CHECK(bwfm_bss_to_beacon(bss, 100, f, sizeof (f), &rssi) == -1,
	    "short BSS");
	CHECK(bwfm_bss_to_beacon(bss, 128 + sizeof (ies), f, 40, &rssi) ==
	    -1, "small frame buffer");
}

/* the SROM (revision 11) as NVRAM text; values illustrative */
static void
srom_put16(uint8_t *s, int off, uint16_t v)
{
	s[off] = v & 0xff;
	s[off + 1] = v >> 8;
}

static void
srom_seal(uint8_t *s, size_t len)
{
	uint8_t crc = 0xff;
	size_t i;
	int b;

	/* bcma_sprom_crc, bit by bit (its table is this polynomial) */
	for (i = 0; i < len - 1; i++) {
		crc ^= s[i];
		for (b = 0; b < 8; b++)
			crc = (crc & 1) ? (crc >> 1) ^ 0xab : crc >> 1;
	}
	s[len - 1] = crc ^ 0xff;
}

static int
has_line(const char *txt, const char *line)
{
	size_t n = strlen(line);
	const char *p = txt;

	while ((p = strstr(p, line)) != NULL) {
		if ((p == txt || p[-1] == '\n') && p[n] == '\n')
			return (1);
		p++;
	}
	return (0);
}

static void
test_srom(void)
{
	/* a known vector: bytes 01 02, revision 11, CRC from bcma's table */
	static const uint8_t vec[4] = { 0x01, 0x02, 0x0b, 0x57 };
	uint8_t s[BWFM_SROM11_BYTES], mac[6];
	static char txt[BWFM_SROM_NVRAM_MAX];
	int n;

	CHECK(bwfm_srom_check(vec, sizeof (vec)) == 11, "known CRC vector");
	CHECK(bwfm_srom_check(vec, 3) == -1, "odd length");

	(void) memset(s, 0, sizeof (s));
	srom_put16(s, 0x004, 0x073e);			/* boardtype */
	srom_put16(s, 0x080, 0x0634);			/* signature */
	srom_put16(s, 0x082, 0x1101);			/* boardrev */
	srom_put16(s, 0x084, 0x1200);			/* boardflags */
	srom_put16(s, 0x086, 0x1000);
	/* MAC 3c:22:fb:12:34:56 as big-endian words */
	srom_put16(s, 0x090, 0x3c22);
	srom_put16(s, 0x092, 0xfb12);
	srom_put16(s, 0x094, 0x3456);
	srom_put16(s, 0x096, ('U' << 8) | 'S');		/* ccode, high first */
	s[0x098] = 3;					/* regrev */
	s[0x0a8] = 0x77;				/* tx/rxchain */
	srom_put16(s, 0x0da, 0xff3c);			/* pa2ga0 */
	srom_put16(s, 0x0dc, 0x172c);
	srom_put16(s, 0x0de, 0xfd20);
	srom_put16(s, 0x154, 0x3200);			/* mcsbw202gpo */
	srom_put16(s, 0x156, 0x8865);
	srom_put16(s, 0x1be, 0x0ffe);			/* noiselvl5g*[0] */
	s[0x1d2] = 11;					/* sromrev */
	srom_seal(s, sizeof (s));

	CHECK(bwfm_srom_check(s, sizeof (s)) == 11, "revision 11");
	n = bwfm_srom11_nvram(s, sizeof (s), 0x14e4, txt, sizeof (txt), mac);
	CHECK(n > 0 && n == (int)strlen(txt), "nvram length %d", n);
	CHECK(memcmp(mac, "\x3c\x22\xfb\x12\x34\x56", 6) == 0, "mac");
	CHECK(has_line(txt, "macaddr=3c:22:fb:12:34:56"), "macaddr line");
	CHECK(has_line(txt, "vendid=0x14e4"), "vendid");
	CHECK(has_line(txt, "ccode=US"), "ccode");
	CHECK(has_line(txt, "regrev=0x3"), "regrev");
	CHECK(has_line(txt, "boardtype=0x73e"), "boardtype");
	CHECK(has_line(txt, "boardrev=0x1101"), "boardrev");
	CHECK(has_line(txt, "boardflags=0x10001200"), "boardflags (u32)");
	CHECK(has_line(txt, "txchain=0x7") && has_line(txt, "rxchain=0x7"),
	    "chains");
	CHECK(has_line(txt, "pa2ga0=0xff3c,0x172c,0xfd20"), "pa2ga0");
	CHECK(has_line(txt, "pa5ga2=0x0,0x0,0x0,0x0,0x0,0x0,0x0,0x0,0x0,0x0,"
	    "0x0,0x0"), "pa5ga2 (12)");
	CHECK(has_line(txt, "mcsbw202gpo=0x88653200"), "mcsbw202gpo");
	CHECK(has_line(txt, "noiselvl5ga0=0x1e,0x0,0x0,0x0"), "noiselvl5ga0");
	CHECK(has_line(txt, "noiselvl5ga1=0x1f,0x0,0x0,0x0"), "noiselvl5ga1");
	CHECK(has_line(txt, "noiselvl5ga2=0x3,0x0,0x0,0x0"), "noiselvl5ga2");
	CHECK(has_line(txt, "sromrev=0xb"), "sromrev");
	CHECK(strstr(txt, "pa5gbw40a0=") == NULL &&
	    strstr(txt, "pa2gccka0=") == NULL, "no aliases (paparambwver 0)");

	s[0x191] = 0x10;				/* paparambwver 1 */
	srom_seal(s, sizeof (s));
	n = bwfm_srom11_nvram(s, sizeof (s), 0x14e4, txt, sizeof (txt), mac);
	CHECK(n > 0 && strstr(txt, "\npa5gbw40a0=") != NULL &&
	    strstr(txt, "\npa2gccka0=") != NULL, "aliases (paparambwver 1)");

	CHECK(bwfm_srom11_nvram(s, sizeof (s), 0x14e4, txt, 200, mac) == -1,
	    "small buffer");
	s[0x0da] ^= 1;					/* CRC now wrong */
	CHECK(bwfm_srom_check(s, sizeof (s)) == -1, "bad CRC");
	CHECK(bwfm_srom11_nvram(s, sizeof (s), 0x14e4, txt, sizeof (txt),
	    mac) == -1, "bad CRC refused");
	s[0x0da] ^= 1;
	srom_put16(s, 0x080, 0x5372);			/* not the rev 11 sig */
	srom_seal(s, sizeof (s));
	CHECK(bwfm_srom11_nvram(s, sizeof (s), 0x14e4, txt, sizeof (txt),
	    mac) == -1, "wrong signature refused");
}

/* a Broadcom CIS as NVRAM text; values illustrative */
static void
test_cis(void)
{
	static const uint8_t cis[] = {
		0x20, 0x04, 0xe4, 0x14, 0xba, 0x43,	/* MANFID */
		0x22, 0x08, 0x04, 0x06,			/* FUNCE LAN_NID */
		    0x00, 0x90, 0x4c, 0x0d, 0xf4, 0x3e,
		0x80, 0x02, 0x00, 0x0b,			/* SROMREV 11 */
		0x80, 0x0b, 0x01, 0xe4, 0x14, 0xba, 0x43,	/* CHIPID */
		    0x01, 0x00, 0x6b, 0x10, 0x73, 0x01,
		0x80, 0x07, 0x19, 0x3c, 0x22, 0xfb, 0x12, 0x34, 0x56, /* MAC */
		0x80, 0x0d, 0x08, 0x00, 0x12, 0x00, 0x10,	/* BOARDFLAGS */
		    0x02, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x80, 0x04, 0x0a, 'U', 'S', 0x00,	/* CCODE */
		0x80, 0x05, 0x58, 0x93, 0xf9, 0x92, 0x01,	/* FEM_CFG */
		0x80, 0x05, 0x67, 0x9b, 0x0c, 0x2d, 0xbe,	/* ACRXGAINS_C0 */
		0x80, 0x07, 0x3a, 0x7d, 0x1a, 0xfe, 0x28, 0x29, 0x0f, /* TEMP */
		0x80, 0x03, 0x6c, 0x21, 0x83,		/* PDOFF_2G */
		0x80, 0x02, 0x1d, 0x00,			/* HNBUCIS */
		0xff,					/* end of standard */
		0x05, 0x21, 0x07, 0x07, 0x00, 0x00,	/* CHAINSWITCH */
		0x0d, 0x59, 0x03, 0x00, 0x4c, 0x00,	/* ACPA_C0, short */
		    0x3c, 0xff, 0x2c, 0x17, 0x20, 0xfd, 0x48, 0x48,
		0x02, 0x7e, 0x01,			/* unknown */
		0xff
	};
	static char txt[BWFM_SROM_NVRAM_MAX];
	struct bwfm_cis_info ci;
	uint8_t buf[sizeof (cis)], mac[6];
	int n;

	n = bwfm_cis_nvram(cis, sizeof (cis), 0x14e4, txt, sizeof (txt), mac,
	    &ci);
	CHECK(n > 0 && n == (int)strlen(txt), "CIS converted");
	CHECK(ci.ci_end == sizeof (cis), "CIS end");
	CHECK(ci.ci_unknown == 1 && ci.ci_unk[0] == 0x7e, "unknown tuple");
	CHECK(mac[0] == 0x3c && mac[5] == 0x56, "HNBU MAC over LAN_NID");
	CHECK(has_line(txt, "macaddr=3c:22:fb:12:34:56"), "macaddr");
	CHECK(has_line(txt, "sromrev=0xb"), "sromrev");
	CHECK(has_line(txt, "vendid=0x14e4"), "vendid");
	CHECK(has_line(txt, "devid=0x43ba"), "devid");
	CHECK(has_line(txt, "subvendid=0x106b"), "subvendid");
	CHECK(has_line(txt, "boardtype=0x173"), "boardtype from subdevid");
	CHECK(has_line(txt, "boardflags=0x10001200"), "boardflags");
	CHECK(has_line(txt, "boardflags2=0x802"), "boardflags2");
	CHECK(has_line(txt, "boardflags3=0x0"), "boardflags3");
	CHECK(has_line(txt, "ccode=US") && has_line(txt, "cctl=0x0"),
	    "ccode");
	/* fem_cfg1 0xf993, fem_cfg2 0x0192 */
	CHECK(has_line(txt, "tssiposslope2g=0x1"), "tssiposslope2g");
	CHECK(has_line(txt, "epagain2g=0x1"), "epagain2g");
	CHECK(has_line(txt, "pdgain2g=0x19"), "pdgain2g");
	CHECK(has_line(txt, "femctrl=0x1f"), "femctrl");
	CHECK(has_line(txt, "pdgain5g=0x19") &&
	    has_line(txt, "tssiposslope5g=0x0"), "fem_cfg2");
	/* rxgains 0x0c9b: 2g 0x9b, 5g 0x0c; rxgains1 0xbe2d: 5gm, 5gh */
	CHECK(has_line(txt, "rxgains2gtrelnabypa0=0x1") &&
	    has_line(txt, "rxgains2gtrisoa0=0x3") &&
	    has_line(txt, "rxgains2gelnagaina0=0x3"), "rxgains2g");
	CHECK(has_line(txt, "rxgains5gtrisoa0=0x1") &&
	    has_line(txt, "rxgains5gelnagaina0=0x4"), "rxgains5g");
	CHECK(has_line(txt, "rxgains5gmtrisoa0=0x5") &&
	    has_line(txt, "rxgains5ghtrelnabypa0=0x1") &&
	    has_line(txt, "rxgains5ghtrisoa0=0x7"), "rxgains1");
	CHECK(has_line(txt, "tempthresh=0x7d") &&
	    has_line(txt, "temps_period=0xa") &&
	    has_line(txt, "temps_hysteresis=0x1") &&
	    has_line(txt, "tempoffset=0xfe") &&
	    has_line(txt, "tempsense_slope=0x28") &&
	    has_line(txt, "tempcorrx=0xa") &&
	    has_line(txt, "tempsense_option=0x1") &&
	    has_line(txt, "phycal_tempdelta=0xf"), "tempthresh");
	CHECK(has_line(txt, "pdoffset2g40ma0=0x1") &&
	    has_line(txt, "pdoffset2g40ma1=0x2") &&
	    has_line(txt, "pdoffset2g40ma2=0x3") &&
	    has_line(txt, "pdoffset2g40mvalid=0x1"), "pdoffset2g40m");
	CHECK(has_line(txt, "txchain=0x7") && has_line(txt, "rxchain=0x7") &&
	    has_line(txt, "antswitch=0x0"), "chainswitch after HNBUCIS");
	CHECK(has_line(txt, "subband5gver=0x3") &&
	    has_line(txt, "maxp2ga0=0x4c") &&
	    has_line(txt, "pa2ga0=0xff3c,0x172c,0xfd20"), "ACPA_C0 values");
	CHECK(strstr(txt, "maxp5ga0") == NULL &&
	    strstr(txt, "pa5ga0") == NULL, "short ACPA_C0 stops");

	/* not a CIS */
	(void) memset(buf, 0xff, sizeof (buf));
	CHECK(bwfm_cis_nvram(buf, sizeof (buf), 0x14e4, txt, sizeof (txt),
	    mac, &ci) == -1, "blank OTP refused");
	(void) memset(buf, 0, sizeof (buf));
	CHECK(bwfm_cis_nvram(buf, sizeof (buf), 0x14e4, txt, sizeof (txt),
	    mac, &ci) == -1, "zeros refused");
	CHECK(bwfm_cis_nvram(cis, 40, 0x14e4, txt, sizeof (txt), mac,
	    &ci) == -1, "truncated refused");
	(void) memcpy(buf, cis, sizeof (cis));
	buf[sizeof (cis) - 1] = 0x00;
	CHECK(bwfm_cis_nvram(buf, sizeof (buf), 0x14e4, txt, sizeof (txt),
	    mac, &ci) == -1, "no CISTPL_END refused");
	CHECK(bwfm_cis_nvram(cis, sizeof (cis), 0x14e4, txt, 64, mac,
	    &ci) == -1, "small buffer");
	/* multicast MAC address dropped */
	(void) memcpy(buf, cis, sizeof (cis));
	buf[36] = 0x01;
	n = bwfm_cis_nvram(buf, sizeof (buf), 0x14e4, txt, sizeof (txt), mac,
	    NULL);
	CHECK(n > 0 && strstr(txt, "macaddr") == NULL && mac[0] == 0,
	    "multicast MAC dropped");
}

/* revision 12: the MacBook Pro 14,3 image (MAC address replaced) */
#include "bwfm_srom12_mbp143.h"

static void
test_srom12(void)
{
	static char txt[BWFM_SROM_NVRAM_MAX];
	uint8_t s[BWFM_SROM12_BYTES], mac[6];
	int i, n;

	for (i = 0; i < 512; i++)
		srom_put16(s, 2 * i, srom12_mbp143[i]);
	CHECK(bwfm_srom_check(s, BWFM_SROM11_BYTES) != 11, "not revision 11");
	CHECK(bwfm_srom12_check(s, sizeof (s)) == 0, "revision 12, no CRC");
	n = bwfm_srom12_nvram(s, sizeof (s), 0x14e4, txt, sizeof (txt), mac);
	CHECK(n > 0 && n == (int)strlen(txt), "revision 12 converted");
	CHECK(mac[0] == 0x00 && mac[1] == 0x00 && mac[2] == 0x5e &&
	    mac[3] == 0x00 && mac[4] == 0x53 && mac[5] == 0x01, "MAC");
	CHECK(has_line(txt, "macaddr=00:00:5e:00:53:01"), "macaddr");
	CHECK(has_line(txt, "sromrev=12"), "sromrev");
	CHECK(has_line(txt, "vendid=0x14e4"), "vendid");
	CHECK(has_line(txt, "boardtype=0x157"), "boardtype");
	CHECK(has_line(txt, "subvid=0x106b"), "subvid");
	CHECK(has_line(txt, "boardrev=0x1108"), "boardrev");
	CHECK(has_line(txt, "boardflags=0x10401001"), "boardflags");
	CHECK(has_line(txt, "boardflags2=0x800002"), "boardflags2");
	CHECK(has_line(txt, "ccode=X3"), "ccode");
	CHECK(has_line(txt, "regrev=245"), "regrev");
	CHECK(has_line(txt, "aa2g=7") && has_line(txt, "aa5g=7"), "aa");
	CHECK(has_line(txt, "txchain=7") && has_line(txt, "rxchain=7") &&
	    has_line(txt, "antswitch=0"), "chains");
	CHECK(has_line(txt, "maxp2ga0=80") && has_line(txt, "maxp5gb4a0=72"),
	    "maxp path 0");
	CHECK(has_line(txt, "pa2ga0=0x1bed,0xd061,0x0,0x1350"), "pa2ga0");
	CHECK(has_line(txt, "maxp2ga1=80") && has_line(txt, "maxp2ga2=80"),
	    "maxp paths 1, 2");
	CHECK(strstr(txt, "\npa5ga0=0x") != NULL &&
	    strstr(txt, "\npa5ga2=0x") != NULL &&
	    strstr(txt, "\npa5g80a1=0x") != NULL, "pa5g tables");
	CHECK(strstr(txt, "\nrxgains5ghtrisoa0=") != NULL, "rxgains");
	CHECK(has_line(txt, "tempthresh=120") &&
	    has_line(txt, "xtalfreq=40000"), "tempthresh, xtalfreq");
	CHECK(has_line(txt, "pa5ga0=0x1a03,0xe1b7,0xf634,0x293f,0x1a02,0xe2de,"
	    "0xf5a4,0x28b5,0x19c2,0xe58b,0xf42d,0x23e7,0x19cd,0xe51a,0xf4a8,"
	    "0x274e,0x19b8,0xe4eb,0xf4fd,0x28ed"), "pa5ga0 (path 0, 5 bands)");
	CHECK(has_line(txt, "pa2ga2=0x1d63,0xccef,0x0,0x1125"), "pa2ga2");
	CHECK(has_line(txt, "rxgainerr5ga0=50,50,50,52"), "array, decimal");

	/* the bisection modes */
	{
		static char t2[BWFM_SROM_NVRAM_MAX];
		int m;

		(void) memcpy(t2, txt, n + 1);
		CHECK(bwfm_nvram_filter(t2, n, BWFM_NVRAM_FULL) == n,
		    "full: all");
		m = bwfm_nvram_filter(t2, n, BWFM_NVRAM_NOALIAS);
		CHECK(m > 0 && m < n && m == (int)strlen(t2) &&
		    strstr(t2, "pa5gbw") == NULL &&
		    strstr(t2, "pa2gccka0") == NULL &&
		    strstr(t2, "\npa5ga0=") != NULL &&
		    has_line(t2, "sromrev=12"), "no aliases");
		(void) memcpy(t2, txt, n + 1);
		m = bwfm_nvram_filter(t2, n, BWFM_NVRAM_MIN);
		CHECK(m == (int)strlen(t2) &&
		    has_line(t2, "macaddr=00:00:5e:00:53:01") &&
		    has_line(t2, "boardtype=0x157") &&
		    has_line(t2, "boardrev=0x1108") &&
		    has_line(t2, "boardflags=0x10401001") &&
		    has_line(t2, "boardflags2=0x800002") &&
		    has_line(t2, "boardflags3=0xa000005") &&
		    has_line(t2, "boardflags4=0x18") &&
		    has_line(t2, "ccode=X3") && has_line(t2, "regrev=245") &&
		    has_line(t2, "aa2g=7") && has_line(t2, "aa5g=7") &&
		    has_line(t2, "txchain=7") && has_line(t2, "rxchain=7"),
		    "minimal: the set");
		CHECK(strstr(t2, "sromrev") == NULL &&
		    strstr(t2, "pa2ga") == NULL && strstr(t2, "aga0") == NULL,
		    "minimal: nothing else");
		CHECK(m < 400, "minimal: small");
		(void) memcpy(t2, txt, n + 1);
		CHECK(bwfm_nvram_filter(t2, n, BWFM_NVRAM_OFF) == 0 &&
		    t2[0] == '\0', "off: nothing");
		(void) memcpy(t2, txt, n + 1);
		m = bwfm_nvram_filter(t2, n, BWFM_NVRAM_MAC);
		CHECK(m == 26 && strcmp(t2, "macaddr=00:00:5e:00:53:01\n") == 0,
		    "mac only");
		(void) memcpy(t2, txt, n + 1);
		m = bwfm_nvram_filter(t2, n, BWFM_NVRAM_R11MIN);
		m = bwfm_nvram_r11_header(t2, m, sizeof (t2), BWFM_NVRAM_R11,
		    0x14e4, 0x43ba);
		CHECK(m == (int)strlen(t2) &&
		    strncmp(t2, "sromrev=11\nvendid=0x14e4\ndevid=0x43ba\n",
		    38) == 0 && strstr(t2, "sromrev=12") == NULL &&
		    has_line(t2, "macaddr=00:00:5e:00:53:01") &&
		    has_line(t2, "boardnum=21249") &&
		    has_line(t2, "xtalfreq=40000") &&
		    has_line(t2, "txchain=7") && strstr(t2, "pa2ga") == NULL,
		    "r11 minimal");
		(void) memcpy(t2, txt, n + 1);
		m = bwfm_nvram_filter(t2, n, BWFM_NVRAM_R11);
		m = bwfm_nvram_r11_header(t2, m, sizeof (t2), BWFM_NVRAM_R11,
		    0x14e4, 0x43ba);
		CHECK(m == (int)strlen(t2) && has_line(t2, "sromrev=11") &&
		    strstr(t2, "sromrev=12") == NULL &&
		    strstr(t2, "vendid") == t2 + 11 &&
		    strstr(t2, "\npa2ga0=") == NULL &&
		    strstr(t2, "\npa5g80a2=") == NULL &&
		    strstr(t2, "\nmaxp2ga1=") == NULL &&
		    strstr(t2, "\nmaxp5gb4a0=") == NULL &&
		    strstr(t2, "pa5gbw") == NULL &&
		    has_line(t2, "mcsbw202gpo=2536714240") &&
		    has_line(t2, "noiselvl5ga0=18,18,18,20") &&
		    has_line(t2, "rxgains5ghtrisoa2=8") &&
		    has_line(t2, "pdoffsetcck=1057") &&
		    has_line(t2, "macaddr=00:00:5e:00:53:01"),
		    "r11: the public Apple 43602 set");
		(void) memcpy(t2, txt, n + 1);
		m = bwfm_nvram_filter(t2, n, BWFM_NVRAM_R11REF);
		m = bwfm_nvram_r11_header(t2, m, sizeof (t2), BWFM_NVRAM_R11REF,
		    0x14e4, 0x43ba);
		CHECK(m == (int)strlen(t2) && has_line(t2, "boardtype=0x61b") &&
		    has_line(t2, "boardrev=0x1421") &&
		    has_line(t2, "subvid=0x14e4") &&
		    strstr(t2, "0x157") == NULL && strstr(t2, "0x106b") == NULL &&
		    has_line(t2, "sromrev=11") &&
		    has_line(t2, "mcsbw202gpo=2536714240"),
		    "r11 with the reference identity");
		CHECK(bwfm_nvram_r11_header(t2, m, m + 10, BWFM_NVRAM_R11,
		    0x14e4, 0x43ba) ==
		    -1, "r11 header: no room");
	}
	{
		static const uint8_t mac2[6] = { 0x00, 0x00, 0x5e, 0x00, 0x53,
		    0x02 };
		uint8_t nv[] = "sromrev=11\0macaddr=xx:xx:xx:xx:xx:xx\0"
		    "boardnum=1\0\0";
		uint8_t nv2[] = "macaddr=1\0aa2g=7\0\0";

		CHECK(bwfm_nvram_setmac(nv, sizeof (nv), mac2) == 0 &&
		    memcmp(nv + 11, "macaddr=00:00:5e:00:53:02", 26) == 0 &&
		    memcmp(nv + 37, "boardnum=1", 11) == 0, "setmac");
		CHECK(bwfm_nvram_setmac(nv2, sizeof (nv2), mac2) == -1,
		    "setmac: no 17-character macaddr");
	}
	{
		static char t2[64];

		/* a last line without a newline */
		(void) strcpy(t2, "aa2g=3\nfoo=1\naa5g=3");
		CHECK(bwfm_nvram_filter(t2, strlen(t2), BWFM_NVRAM_MIN) == 13 &&
		    strcmp(t2, "aa2g=3\naa5g=3") == 0, "unterminated line");
	}

	s[2 * 64] = 0x77;
	CHECK(bwfm_srom12_check(s, sizeof (s)) == -1, "wrong signature");
	srom_put16(s, 2 * 64, 0x9999);
	s[sizeof (s) - 1] = 0x5a;
	CHECK(bwfm_srom12_check(s, sizeof (s)) == -1, "bad CRC");
	srom_seal(s, sizeof (s));
	CHECK(bwfm_srom12_check(s, sizeof (s)) == 1, "good CRC");
	CHECK(bwfm_srom12_nvram(s, sizeof (s), 0x14e4, txt, 2000, mac) == -1,
	    "small buffer");
	srom_put16(s, 2 * 72, 0x0100);			/* multicast */
	srom_seal(s, sizeof (s));
	CHECK(bwfm_srom12_nvram(s, sizeof (s), 0x14e4, txt, sizeof (txt),
	    mac) == -1, "multicast MAC refused");
}

int
main(void)
{
	test_otp();
	test_board_types();
	test_wpa_ie();
	test_prio();
	test_framing();
	test_beacon();
	test_srom();
	test_cis();
	test_srom12();

	(void) printf("bwfm_util_test: %d checks, %d failed\n", checks,
	    failures);
	return (failures == 0 ? 0 : 1);
}
