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
 * bwfm_illumos.h: the illumos attachment of the Broadcom FullMAC PCIe
 * driver (BCM4364 in the T2 Macs first).  Stage 1 ("probe"): the PCI
 * function, its two BARs, the chip id behind the BAR0 window, the OTP
 * board parameters, Apple's ACPI firmware selection and the firmware
 * files the chip would need.  No firmware is downloaded, no DMA, no
 * interrupt is added: see notes/mbp16-bcm4364-wifi.md.
 *
 * The register offsets are the public ones of the Broadcom PCIe dongle
 * interface as OpenBSD's bwfm(4) (ISC) and Linux's brcmfmac (ISC) name
 * them; stage 2 brings OpenBSD's bwfm.c / if_bwfm_pci.c in as pristine
 * files plus patches and this header keeps only the illumos part.
 */

#ifndef _BWFM_ILLUMOS_H
#define	_BWFM_ILLUMOS_H

#include <sys/types.h>
#include <sys/dditypes.h>

#ifdef __cplusplus
extern "C" {
#endif

/* PCI configuration space of the dongle */
#define	BWFM_PCI_BAR0_WINDOW		0x80	/* backplane address of BAR0 */
#define	BWFM_PCI_BAR0_REG_SIZE		0x1000	/* the BAR0 window */

/* the backplane (AXI) address of ChipCommon, the same on every AI chip */
#define	BWFM_CHIP_BASE			0x18000000U
#define	BWFM_CHIP_REG_CHIPID		0x000
#define	BWFM_CHIPID_ID(x)		((x) & 0xffff)
#define	BWFM_CHIPID_REV(x)		(((x) >> 16) & 0xf)
#define	BWFM_CHIPID_PKG(x)		(((x) >> 20) & 0xf)
#define	BWFM_CHIPID_TYPE(x)		(((x) >> 28) & 0xf)
#define	BWFM_CHIPID_TYPE_SOCI_SB	0
#define	BWFM_CHIPID_TYPE_SOCI_AI	1
#define	BWFM_CHIP_REG_SROMCONTROL	0x190
#define	BWFM_SROMCONTROL_OTPSEL		(1U << 4)
#define	BWFM_SROMCONTROL_OTP_PRESENT	(1U << 5)

/* chips */
#define	BWFM_CC_4364_CHIP_ID		0x4364

/* the OTP of the 4364: in ChipCommon's shadow area */
#define	BWFM_4364_OTP_BASE		0x8c0
#define	BWFM_4364_OTP_WORDS		0x1a0

/* OTP tuples */
#define	BWFM_OTP_SYS_VENDOR		0x15
#define	BWFM_OTP_BRCM_CIS		0x80
#define	BWFM_OTP_VENDOR_HDR		0x00000008U
#define	BWFM_OTP_PARAM_LEN		16

/*
 * Firmware images are looked up with firmload(9F) under
 * firmware/bwfm/ in the module path (/kernel/firmware/bwfm).
 */
#define	BWFM_FW_DIR			"bwfm"
/*
 * A board type: "apple,<instance>" (< 64) and up to three OTP values and
 * the antenna SKU, so < 64 + 3 * 16 + 3 = 115; a firmware name adds
 * "brcmfmac<chip>-pcie." and the longest extension ".txcap_blob".
 */
#define	BWFM_BOARD_TYPE_LEN		128
#define	BWFM_FW_NAME_LEN		192
#define	BWFM_MAX_BOARD_TYPES		6

typedef enum bwfm_fw_kind {
	BWFM_FW_CODE = 0,	/* .bin, required */
	BWFM_FW_NVRAM,		/* .txt */
	BWFM_FW_CLM,		/* .clm_blob */
	BWFM_FW_TXCAP,		/* .txcap_blob */
	BWFM_FW_NKINDS
} bwfm_fw_kind_t;

typedef struct bwfm_fw {
	char		bf_name[BWFM_FW_NAME_LEN];
	off_t		bf_size;
	boolean_t	bf_found;
} bwfm_fw_t;

typedef struct bwfm {
	dev_info_t		*bw_dip;
	int			bw_inst;

	ddi_acc_handle_t	bw_cfgh;
	uint16_t		bw_vendor;
	uint16_t		bw_device;
	uint16_t		bw_subvendor;
	uint16_t		bw_subdevice;
	uint8_t			bw_revid;

	/* BAR0: registers through the backplane window; BAR2: TCM */
	ddi_acc_handle_t	bw_regh;
	caddr_t			bw_regs;
	off_t			bw_regsize;
	ddi_acc_handle_t	bw_tcmh;
	caddr_t			bw_tcm;
	off_t			bw_tcmsize;

	uint32_t		bw_chipid;
	uint16_t		bw_chip;
	uint8_t			bw_chiprev;
	char			bw_chipname[16];	/* "4364b3" */

	boolean_t		bw_otp_valid;
	char			bw_otp_module[BWFM_OTP_PARAM_LEN];
	char			bw_otp_vendor[BWFM_OTP_PARAM_LEN];
	char			bw_otp_version[BWFM_OTP_PARAM_LEN];

	/* Apple's ACPI firmware selection (module-instance, RWCV) */
	char			bw_board_type[64];	/* "apple,<instance>" */
	char			bw_antenna_sku[3];

	int			bw_intr_types;
	int			bw_nmsi;
	int			bw_nmsix;

	bwfm_fw_t		bw_fw[BWFM_FW_NKINDS];
} bwfm_t;

#ifdef __cplusplus
}
#endif

#endif /* _BWFM_ILLUMOS_H */
