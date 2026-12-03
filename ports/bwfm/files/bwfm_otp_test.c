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
 * Userland test of bwfm's OTP system vendor parser and of the board type
 * list it gives the firmware lookup: the code between the "bwfm otp"
 * markers of src/bwfm_illumos.c, cut out by the Makefile into
 * bwfm_otp.h.  Expected names follow brcmfmac's
 * brcmf_pcie_prepare_fw_request (+ t2linux 9007).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>

/* the access handle type exists for _KERNEL only; opaque here */
typedef struct __ddi_acc_handle *ddi_acc_handle_t;

#include "bwfm_illumos.h"
#include "bwfm_otp.h"

static int failures;

static void
expect(const char *what, const char *got, const char *want)
{
	if (strcmp(got, want) != 0) {
		(void) printf("FAIL %s: got '%s', want '%s'\n", what, got,
		    want);
		failures++;
	}
}

/* a system vendor tuple body: header 8, chip params, board params */
static size_t
mk_tuple(uint8_t *buf, const char *chip, const char *board)
{
	size_t n = 0;

	buf[n++] = 8;
	buf[n++] = 0;
	buf[n++] = 0;
	buf[n++] = 0;
	(void) strcpy((char *)&buf[n], chip);
	n += strlen(chip) + 1;
	(void) strcpy((char *)&buf[n], board);
	n += strlen(board) + 1;
	return (n);
}

int
main(void)
{
	bwfm_t bw;
	uint8_t t[128];
	char bt[BWFM_MAX_BOARD_TYPES][BWFM_BOARD_TYPE_LEN];
	size_t n;
	int nbt;

	/* a full parameter list (illustrative values, not the 16,1's) */
	bzero(&bw, sizeof (bw));
	n = mk_tuple(t, "s=B3", " M=HRPN V=u m=7.7 ");
	if (!bwfm_otp_sys_vendor(&bw, t, n)) {
		(void) printf("FAIL valid tuple rejected\n");
		failures++;
	}
	expect("module", bw.bw_otp_module, "HRPN");
	expect("vendor", bw.bw_otp_vendor, "u");
	expect("version", bw.bw_otp_version, "7.7");

	/* board types with antenna SKU: six names, most specific first */
	bw.bw_otp_valid = B_TRUE;
	bw.bw_chip = BWFM_CC_4364_CHIP_ID;
	bw.bw_chiprev = 4;
	(void) strcpy(bw.bw_board_type, "apple,bali");
	(void) strcpy(bw.bw_antenna_sku, "X0");
	nbt = bwfm_board_types(&bw, bt);
	if (nbt != 6) {
		(void) printf("FAIL %d board types, want 6\n", nbt);
		failures++;
	} else {
		expect("bt0", bt[0], "apple,bali-HRPN-u-7.7-X0");
		expect("bt1", bt[1], "apple,bali-HRPN-u-7.7");
		expect("bt2", bt[2], "apple,bali-HRPN-u");
		expect("bt3", bt[3], "apple,bali-HRPN");
		expect("bt4", bt[4], "apple,bali-X0");
		expect("bt5", bt[5], "apple,bali");
	}

	/* rev 4 without SKU: only the plain board type (brcmfmac) */
	bw.bw_antenna_sku[0] = '\0';
	nbt = bwfm_board_types(&bw, bt);
	if (nbt != 1)
		(void) printf("FAIL %d board types, want 1\n", nbt), failures++;
	else
		expect("bt0 no sku", bt[0], "apple,bali");

	/* rev 3 (B2, iMac19,x) without SKU: four names (t2linux 9007) */
	bw.bw_chiprev = 3;
	nbt = bwfm_board_types(&bw, bt);
	if (nbt != 4)
		(void) printf("FAIL %d board types, want 4\n", nbt), failures++;
	else
		expect("bt0 b2", bt[0], "apple,bali-HRPN-u-7.7");

	/* no board type: nothing, the plain chip name is used */
	bw.bw_board_type[0] = '\0';
	if (bwfm_board_types(&bw, bt) != 0)
		(void) printf("FAIL board types without board\n"), failures++;

	/* broken tuples */
	bzero(&bw, sizeof (bw));
	n = mk_tuple(t, "", "M=HRPN V=u");		/* no version */
	if (bwfm_otp_sys_vendor(&bw, t, n))
		(void) printf("FAIL incomplete accepted\n"), failures++;
	bzero(&bw, sizeof (bw));
	n = mk_tuple(t, "", "M=ABCDEFGHIJKLMNOPQ V=u m=1");	/* too long */
	if (bwfm_otp_sys_vendor(&bw, t, n))
		(void) printf("FAIL long value accepted\n"), failures++;
	bzero(&bw, sizeof (bw));
	n = mk_tuple(t, "", "M=HRPN V=u m=7.7");
	t[0] = 9;					/* wrong header */
	if (bwfm_otp_sys_vendor(&bw, t, n))
		(void) printf("FAIL bad header accepted\n"), failures++;
	bzero(&bw, sizeof (bw));
	n = mk_tuple(t, "", "M=HRPN V=u m=7.7");
	if (bwfm_otp_sys_vendor(&bw, t, n - 1))	/* unterminated */
		(void) printf("FAIL unterminated accepted\n"), failures++;

	if (failures == 0)
		(void) printf("bwfm_otp_test: all passed\n");
	return (failures == 0 ? 0 : 1);
}
