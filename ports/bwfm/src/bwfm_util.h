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
 * bwfm_util.h: the parts of the illumos attachment that are plain
 * functions of their arguments, built into the module and into the
 * userland tests (files/bwfm_util_test.c): OTP board parameters, the
 * Apple board-type list for the firmware names, the WPA/RSN IE that wpad
 * hands down, frame priority, and the 802.3 <-> 802.11 framing between
 * the dongle (Ethernet frames) and mac_wifi (802.11 data frames).
 * Everything works on bytes, so it is the same on little- and big-endian
 * hosts.
 */

#ifndef _BWFM_UTIL_H
#define	_BWFM_UTIL_H

#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define	BWFM_BOARD_TYPE_LEN	128
#define	BWFM_OTP_PARAM_LEN	16

/* chip ids (bwfmvar.h has the full list) */
#define	BWFM_UTIL_4364_CHIP_ID	0x4364

/*
 * The OTP image (tuples: type, length, data) as bytes.  Fills module,
 * vendor, version (each len bytes, NUL-terminated) from the system
 * vendor tuple; returns 1 if all three were found (brcmf_pcie_read_otp,
 * brcmf_pcie_parse_otp_sys_vendor).
 */
int	bwfm_otp_parse(const uint8_t *, size_t, char *, char *, char *,
	    size_t);

/*
 * Apple's board-type candidates, most specific first
 * (brcmf_pcie_prepare_fw_request + t2linux 9007): board, OTP module,
 * vendor, version, antenna SKU, OTP valid, chip, chip rev; at most max
 * entries of BWFM_BOARD_TYPE_LEN.  Returns the count (0: no board type).
 */
int	bwfm_board_types(const char *, const char *, const char *,
	    const char *, const char *, int, uint32_t, uint32_t,
	    char [][BWFM_BOARD_TYPE_LEN], int);

/*
 * The firmware's "wpa_auth" and "wsec" for the WPA (vendor 00:50:f2:1)
 * or RSN IE wpad passes (brcmf_set_wpa_version/_cipher/_key_mgmt).
 * Returns 0, or -1 if the IE cannot be parsed.
 */
int	bwfm_wpa_ie_params(const uint8_t *, size_t, uint32_t *, uint32_t *);

/* 802.1D priority 0..7 of an Ethernet frame (IP precedence, VLAN PCP) */
int	bwfm_frame_prio(const uint8_t *, size_t);

/*
 * mac_wifi -> dongle: an 802.11 data frame (To DS) with LLC/SNAP, maybe
 * with QoS/IV space (mac_wifi's pdata), to an Ethernet frame.  Returns
 * the Ethernet length, or -1.
 */
int	bwfm_wifi_to_eth(const uint8_t *, size_t, uint8_t *, size_t);

/*
 * dongle -> mac_wifi: an Ethernet frame to an 802.11 data frame (From
 * DS, BSSID given) with LLC/SNAP.  Returns the length, or -1.
 */
int	bwfm_eth_to_wifi(const uint8_t *, size_t, const uint8_t *, uint8_t *,
	    size_t);
#define	BWFM_WIFI_HDR_EXTRA	(24 + 8 - 14)	/* 802.11 + SNAP - Ethernet */

/*
 * A scan result (struct bwfm_bss_info, little-endian, len bytes) as an
 * 802.11 beacon for net80211.  Returns the frame length or -1; *rssi
 * gets the signal as dBm + 100 (0..100).
 */
int	bwfm_bss_to_beacon(const uint8_t *, size_t, uint8_t *, size_t, int *);
#define	BWFM_BEACON_HDR		(24 + 12)	/* header + fixed fields */

/*
 * bwfm_srom.c: the board SROM (little-endian words as bytes).
 * bwfm_srom_check: the revision if the CRC-8 in the last byte matches,
 * else -1.  bwfm_srom11_nvram: a revision 11 SROM as NVRAM text
 * ("name=value\n" lines, NUL-terminated) for the firmware, with the
 * board's MAC address in mac; returns the text length, or -1 if the
 * SROM is not a valid revision 11 one or the text does not fit.
 */
#define	BWFM_SROM11_BYTES	0x1d4		/* 234 words */
#define	BWFM_SROM_NVRAM_MAX	8192
int	bwfm_srom_check(const uint8_t *, size_t);
int	bwfm_srom11_nvram(const uint8_t *, size_t, uint16_t, char *, size_t,
	    uint8_t *);

/*
 * Revision 12 (512 words; signature 0x8888, Apple's 0x9999).
 * bwfm_srom12_check: 1 with a good CRC-8, 0 for Apple's images without
 * one (CRC byte 0), -1 if not a revision 12 SROM.  bwfm_srom12_nvram:
 * as bwfm_srom11_nvram; -1 also for a null or multicast MAC address.
 */
#define	BWFM_SROM12_BYTES	1024
#define	BWFM_SROM12_SIG_APPLE	0x9999
#define	BWFM_SROM12_MACADDR	72		/* word */
int	bwfm_srom12_check(const uint8_t *, size_t);
/*
 * The BCM43602 host NVRAM, by bwfm_nvram_mode.  bwfm_nvram_filter keeps
 * the lines of an NVRAM text (from the SROM) the mode asks for, in
 * place, and returns the new length:
 *   BWFM_NVRAM_OFF      nothing (no NVRAM: the firmware's defaults);
 *   BWFM_NVRAM_MIN      MAC address, board type/revision/flags, country,
 *                       antennas and chains;
 *   BWFM_NVRAM_FULL     all;
 *   BWFM_NVRAM_NOALIAS  all but the revision 11 bandwidth-variant PA
 *                       aliases (pa2gccka0, pa5gbw40a0, pa5gbw80a0,
 *                       pa5gbw4080a0/a1);
 *   BWFM_NVRAM_MAC      the MAC address only;
 *   BWFM_NVRAM_R11MIN   the minimal set with board number and crystal,
 *                       under a revision 11 header (below);
 *   BWFM_NVRAM_FILE     an installed NVRAM file, with the SROM's MAC
 *                       address (bwfm_nvram_setmac; not filtered here);
 *   BWFM_NVRAM_R11      all but the revision 12 per-path power and PA
 *                       tables and the aliases, under a revision 11
 *                       header: the variables the public Apple 43602
 *                       NVRAMs (sromrev=11) have;
 *   BWFM_NVRAM_R11REF   as BWFM_NVRAM_R11, but with the board identity
 *                       of those public NVRAMs (boardtype 0x61b,
 *                       boardrev 0x1421, subvid 0x14e4: Broadcom's
 *                       reference board) in place of Apple's.
 * bwfm_nvram_r11_header puts "sromrev=11", "vendid" and "devid" (and
 * for BWFM_NVRAM_R11REF the reference identity) in front of the text
 * for the revision 11 modes; returns the new length, or -1 if it does
 * not fit in size.  bwfm_nvram_setmac overwrites the value of
 * "macaddr=" (17 characters) in a converted (NUL-separated) NVRAM;
 * returns -1 if there is no such entry.
 */
#define	BWFM_NVRAM_OFF		0
#define	BWFM_NVRAM_MIN		1
#define	BWFM_NVRAM_FULL		2
#define	BWFM_NVRAM_NOALIAS	3
#define	BWFM_NVRAM_MAC		4
#define	BWFM_NVRAM_R11MIN	5
#define	BWFM_NVRAM_FILE		6
#define	BWFM_NVRAM_R11		7
#define	BWFM_NVRAM_R11REF	8
int	bwfm_nvram_filter(char *, int, int);
int	bwfm_nvram_r11_header(char *, int, size_t, int, uint16_t, uint16_t);
int	bwfm_nvram_setmac(uint8_t *, size_t, const uint8_t *);
int	bwfm_srom12_nvram(const uint8_t *, size_t, uint16_t, char *, size_t,
	    uint8_t *);

/*
 * bwfm_cis_nvram: a Broadcom CIS (PCMCIA-style tuples with the
 * CISTPL_BRCM_HNBU board variables, as kept in the OTP's software
 * region) as NVRAM text, as bwfm_srom11_nvram.  mac gets the MAC
 * address tuple (zero if none).  Returns the text length, or -1 if the
 * bytes are not a CIS: a tuple runs past len, no CISTPL_END, or fewer
 * than BWFM_CIS_MIN_KNOWN board variable tuples.  ci, if not NULL, gets
 * what was found.
 */
#define	BWFM_CIS_MIN_KNOWN	3
#define	BWFM_CIS_UNK_MAX	8
struct bwfm_cis_info {
	int	ci_known;		/* board variable tuples converted */
	int	ci_unknown;		/* tuples skipped */
	uint8_t	ci_unk[BWFM_CIS_UNK_MAX];	/* their tags (HNBU codes) */
	size_t	ci_end;			/* bytes up to CISTPL_END */
};
int	bwfm_cis_nvram(const uint8_t *, size_t, uint16_t, char *, size_t,
	    uint8_t *, struct bwfm_cis_info *);

#ifdef __cplusplus
}
#endif

#endif /* _BWFM_UTIL_H */
