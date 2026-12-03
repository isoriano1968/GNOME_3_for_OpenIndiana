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
 * bwfm: Broadcom FullMAC Wi-Fi over PCIe for illumos, first for the
 * BCM4364 (14e4:4464) of the T2 MacBook Pros.  This is the illumos
 * attachment; the chip and msgbuf protocol code will be OpenBSD's bwfm(4)
 * (ISC), the Apple firmware selection follows Linux's brcmfmac (ISC).
 *
 * Stage 1, the probe.  attach(9E):
 *   1. reads the PCI identity, puts the function in D0, enables memory
 *      space decoding (not bus mastering: there is no DMA yet);
 *   2. maps BAR0 (32 KB, registers behind a 4 KB backplane window) and
 *      BAR2 (4 MB, the dongle's TCM);
 *   3. reads ChipCommon's chip id through the window;
 *   4. reads the board parameters (module, vendor, version) from the OTP
 *      as brcmfmac does on the 4364;
 *   5. reads Apple's ACPI firmware selection: "module-instance" (Apple's
 *      _DSM device properties, or a _DSD) and the antenna SKU (RWCV);
 *   6. looks for the firmware, NVRAM, CLM and TX cap files in the order
 *      brcmfmac requests them, under /kernel/firmware/bwfm;
 *   7. reports the interrupt types (MSI) the function offers.
 * Everything found is logged and set as properties of the node (prtconf
 * -v).  The ARM core is not reset or started and nothing is written to
 * the TCM: the only writes are the BAR0 window (configuration space),
 * the PCI command/PM registers and the OTP select bit of SROM control,
 * which is put back at once.
 */

#include <sys/types.h>
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/conf.h>
#include <sys/modctl.h>
#include <sys/kmem.h>
#include <sys/cmn_err.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/sunndi.h>
#include <sys/pci.h>
#include <sys/pci_cap.h>
#include <sys/firmload.h>
#include <sys/sysmacros.h>
#include <sys/acpi/acpi.h>
#include <sys/acpica.h>

#include "bwfm_illumos.h"

static void *bwfm_state;

static ddi_device_acc_attr_t bwfm_regs_attr = {
	.devacc_attr_version =		DDI_DEVICE_ATTR_V0,
	.devacc_attr_endian_flags =	DDI_STRUCTURE_LE_ACC,
	.devacc_attr_dataorder =	DDI_STRICTORDER_ACC,
};

static const char *bwfm_fw_ext[BWFM_FW_NKINDS] = {
	"bin", "txt", "clm_blob", "txcap_blob"
};

static const char *bwfm_fw_prop[BWFM_FW_NKINDS] = {
	"bwfm-fw-code", "bwfm-fw-nvram", "bwfm-fw-clm", "bwfm-fw-txcap"
};

/*
 * Apple's _DSM device properties: a0b5b7c6-1318-441c-b0c9-fe695eaf949b
 * and the ACPI _DSD device properties: daffd814-6eba-4d8c-8a91-
 * bc9bbf4aa301, both in the byte order of an ACPI ToUUID buffer.
 */
static const uint8_t bwfm_apple_dsm_uuid[16] = {
	0xc6, 0xb7, 0xb5, 0xa0, 0x18, 0x13, 0x1c, 0x44,
	0xb0, 0xc9, 0xfe, 0x69, 0x5e, 0xaf, 0x94, 0x9b
};

static const uint8_t bwfm_dsd_uuid[16] = {
	0x14, 0xd8, 0xff, 0xda, 0xba, 0x6e, 0x8c, 0x4d,
	0x8a, 0x91, 0xbc, 0x9b, 0xbf, 0x4a, 0xa3, 0x01
};

#define	BWFM_LOG(bw, lvl, ...)	\
	dev_err((bw)->bw_dip, (lvl), __VA_ARGS__)

/*
 * The register number in "reg" of a BAR, by its configuration offset
 * (PCI_CONF_BASE0 ...), so the mapping does not depend on the order the
 * PCI nexus lists the BARs in.
 */
static int
bwfm_reg_number(bwfm_t *bw, uint_t bar_off)
{
	int *regs;
	uint_t nregs, i;
	int rnum = -1;

	if (ddi_prop_lookup_int_array(DDI_DEV_T_ANY, bw->bw_dip,
	    DDI_PROP_DONTPASS, "reg", &regs, &nregs) != DDI_PROP_SUCCESS)
		return (-1);

	for (i = 0; i < nregs / 5; i++) {
		pci_regspec_t *rs = (pci_regspec_t *)&regs[i * 5];

		if (PCI_REG_REG_G(rs->pci_phys_hi) == bar_off) {
			rnum = i;
			break;
		}
	}
	ddi_prop_free(regs);
	return (rnum);
}

static int
bwfm_map_bar(bwfm_t *bw, uint_t bar_off, ddi_acc_handle_t *hp,
    caddr_t *basep, off_t *sizep)
{
	int rnum = bwfm_reg_number(bw, bar_off);

	if (rnum < 0) {
		BWFM_LOG(bw, CE_WARN, "no reg entry for BAR at 0x%x", bar_off);
		return (DDI_FAILURE);
	}
	if (ddi_dev_regsize(bw->bw_dip, rnum, sizep) != DDI_SUCCESS ||
	    ddi_regs_map_setup(bw->bw_dip, rnum, basep, 0, 0,
	    &bwfm_regs_attr, hp) != DDI_SUCCESS) {
		BWFM_LOG(bw, CE_WARN, "cannot map BAR at 0x%x", bar_off);
		return (DDI_FAILURE);
	}
	return (DDI_SUCCESS);
}

/*
 * The backplane window: BAR0 shows 4 KB of the chip's AXI address space
 * at the page written to BWFM_PCI_BAR0_WINDOW (bwfm_pci_buscore_read).
 * The write is repeated once when it does not stick, as bwfm and
 * brcmfmac do after a reset.
 */
static uint32_t
bwfm_bp_window(bwfm_t *bw, uint32_t addr)
{
	uint32_t page = addr & ~(BWFM_PCI_BAR0_REG_SIZE - 1);

	pci_config_put32(bw->bw_cfgh, BWFM_PCI_BAR0_WINDOW, page);
	if (pci_config_get32(bw->bw_cfgh, BWFM_PCI_BAR0_WINDOW) != page)
		pci_config_put32(bw->bw_cfgh, BWFM_PCI_BAR0_WINDOW, page);
	return (addr & (BWFM_PCI_BAR0_REG_SIZE - 1));
}

static uint32_t
bwfm_bp_read32(bwfm_t *bw, uint32_t addr)
{
	uint32_t off = bwfm_bp_window(bw, addr);

	return (ddi_get32(bw->bw_regh, (uint32_t *)(bw->bw_regs + off)));
}

static void
bwfm_bp_write32(bwfm_t *bw, uint32_t addr, uint32_t val)
{
	uint32_t off = bwfm_bp_window(bw, addr);

	ddi_put32(bw->bw_regh, (uint32_t *)(bw->bw_regs + off), val);
}

/*
 * PCI identity, D0 and memory decoding (pci_enable_device without
 * pci_set_master: the probe does no DMA).
 */
static int
bwfm_pci_setup(bwfm_t *bw)
{
	ddi_acc_handle_t h = bw->bw_cfgh;
	uint16_t pmbase, comm;

	bw->bw_vendor = pci_config_get16(h, PCI_CONF_VENID);
	bw->bw_device = pci_config_get16(h, PCI_CONF_DEVID);
	bw->bw_subvendor = pci_config_get16(h, PCI_CONF_SUBVENID);
	bw->bw_subdevice = pci_config_get16(h, PCI_CONF_SUBSYSID);
	bw->bw_revid = pci_config_get8(h, PCI_CONF_REVID);

	if (bw->bw_vendor == 0xffff) {
		BWFM_LOG(bw, CE_WARN, "configuration space reads all ones");
		return (DDI_FAILURE);
	}

	if (PCI_CAP_LOCATE(h, PCI_CAP_ID_PM, &pmbase) == DDI_SUCCESS) {
		uint16_t pmcsr = pci_config_get16(h, pmbase + PCI_PMCSR);

		if ((pmcsr & PCI_PMCSR_STATE_MASK) != PCI_PMCSR_D0) {
			BWFM_LOG(bw, CE_NOTE, "!power state D%u, setting D0",
			    pmcsr & PCI_PMCSR_STATE_MASK);
			pci_config_put16(h, pmbase + PCI_PMCSR,
			    pmcsr & ~PCI_PMCSR_STATE_MASK);
			/* D3hot -> D0: 10 ms (PCI PM 1.2, 5.6.1) */
			delay(drv_usectohz(10000));
		}
	}

	comm = pci_config_get16(h, PCI_CONF_COMM);
	if ((comm & PCI_COMM_MAE) == 0)
		pci_config_put16(h, PCI_CONF_COMM, comm | PCI_COMM_MAE);

	return (DDI_SUCCESS);
}

static int
bwfm_chip_probe(bwfm_t *bw)
{
	uint32_t id = bwfm_bp_read32(bw, BWFM_CHIP_BASE + BWFM_CHIP_REG_CHIPID);

	bw->bw_chipid = id;
	if (id == 0xffffffffU) {
		BWFM_LOG(bw, CE_WARN, "chip id reads all ones (link down "
		    "or the function is not in D0)");
		return (DDI_FAILURE);
	}
	bw->bw_chip = BWFM_CHIPID_ID(id);
	bw->bw_chiprev = BWFM_CHIPID_REV(id);

	if (BWFM_CHIPID_TYPE(id) != BWFM_CHIPID_TYPE_SOCI_AI) {
		BWFM_LOG(bw, CE_WARN, "chip 0x%x: interconnect type %u, "
		    "only AXI (AI) chips are supported", bw->bw_chip,
		    BWFM_CHIPID_TYPE(id));
		return (DDI_FAILURE);
	}

	/*
	 * Firmware names, as brcmf_pcie_fwnames: the 4364 is "b2" up to
	 * chip revision 3 and "b3" from revision 4.
	 */
	switch (bw->bw_chip) {
	case BWFM_CC_4364_CHIP_ID:
		(void) snprintf(bw->bw_chipname, sizeof (bw->bw_chipname),
		    "4364%s", bw->bw_chiprev <= 3 ? "b2" : "b3");
		break;
	default:
		BWFM_LOG(bw, CE_WARN, "chip 0x%x rev %u: no firmware naming "
		    "known", bw->bw_chip, bw->bw_chiprev);
		return (DDI_FAILURE);
	}
	return (DDI_SUCCESS);
}

/* bwfm otp: begin (also built by files/bwfm_otp_test.c) */
/*
 * One "X=value" parameter list of the system vendor tuple, e.g.
 * "M=HRPN V=u m=7.7": M module, V vendor, m version (brcmfmac's
 * brcmf_pcie_parse_otp_sys_vendor).
 */
static boolean_t
bwfm_otp_sys_vendor(bwfm_t *bw, const uint8_t *data, size_t size)
{
	const char *chip_params, *p;
	size_t idx = 4;

	/* a 4-byte header and two strings (chip and board parameters) */
	if (size < 6)
		return (B_FALSE);
	if ((data[0] | data[1] << 8 | data[2] << 16 |
	    (uint32_t)data[3] << 24) != BWFM_OTP_VENDOR_HDR)
		return (B_FALSE);

	chip_params = (const char *)&data[idx];
	idx += strnlen(chip_params, size - idx) + 1;
	if (idx >= size)
		return (B_FALSE);
	p = (const char *)&data[idx];
	if (idx + strnlen(p, size - idx) >= size)
		return (B_FALSE);	/* no terminator inside the tuple */

	while (*p == ' ')
		p++;
	while (*p != '\0') {
		char tag = *p++;
		const char *end;
		size_t len;
		char *dst = NULL;

		if (*p++ != '=')
			return (B_FALSE);
		for (end = p; *end != '\0' && *end != ' '; end++)
			;
		len = end - p;
		if (len > BWFM_OTP_PARAM_LEN - 1)
			return (B_FALSE);

		switch (tag) {
		case 'M':
			dst = bw->bw_otp_module;
			break;
		case 'V':
			dst = bw->bw_otp_vendor;
			break;
		case 'm':
			dst = bw->bw_otp_version;
			break;
		}
		if (dst != NULL) {
			bcopy(p, dst, len);
			dst[len] = '\0';
		}
		for (p = end; *p == ' '; p++)
			;
	}

	return (bw->bw_otp_module[0] != '\0' && bw->bw_otp_vendor[0] != '\0' &&
	    bw->bw_otp_version[0] != '\0');
}

/*
 * The board types brcmfmac tries, most specific first
 * (brcmf_pcie_prepare_fw_request, with t2linux 9007: on the 4364 rev 3
 * the antenna SKU is optional).  Returns the number of entries.
 */
static int
bwfm_board_types(bwfm_t *bw, char bt[][BWFM_BOARD_TYPE_LEN])
{
	const char *b = bw->bw_board_type, *sku = bw->bw_antenna_sku;
	const char *mo = bw->bw_otp_module, *ve = bw->bw_otp_vendor;
	const char *vr = bw->bw_otp_version;
	boolean_t have_sku = (sku[0] != '\0');
	const size_t L = BWFM_BOARD_TYPE_LEN;
	int n = 0;

	if (b[0] == '\0')
		return (0);

	if (bw->bw_otp_valid && (have_sku ||
	    (bw->bw_chip == BWFM_CC_4364_CHIP_ID && bw->bw_chiprev == 3))) {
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

/* bwfm otp: end */

/*
 * The 4364's OTP is read through ChipCommon's shadow area at 0x8c0
 * after setting OTPSEL in SROM control (brcmf_pcie_read_otp).  Linux
 * reads it after the chip has been reset and put passive; the probe
 * reads it as the chip comes from the firmware, so an invalid result
 * here is not yet an error of the chip (see the notes).
 */
static void
bwfm_otp_read(bwfm_t *bw)
{
	uint32_t cc = BWFM_CHIP_BASE, sromctl, off;
	size_t words = BWFM_4364_OTP_WORDS, size = words * 2, p;
	uint16_t *otp;
	uint8_t *b;
	uint_t i;

	if (bw->bw_chip != BWFM_CC_4364_CHIP_ID)
		return;

	sromctl = bwfm_bp_read32(bw, cc + BWFM_CHIP_REG_SROMCONTROL);
	if ((sromctl & BWFM_SROMCONTROL_OTP_PRESENT) == 0) {
		BWFM_LOG(bw, CE_NOTE, "!no OTP (SROM control 0x%x)", sromctl);
		return;
	}
	bwfm_bp_write32(bw, cc + BWFM_CHIP_REG_SROMCONTROL,
	    sromctl | BWFM_SROMCONTROL_OTPSEL);

	otp = kmem_zalloc(size, KM_SLEEP);
	off = bwfm_bp_window(bw, cc + BWFM_4364_OTP_BASE);
	for (i = 0; i < words; i++) {
		otp[i] = ddi_get16(bw->bw_regh,
		    (uint16_t *)(bw->bw_regs + off + i * 2));
	}

	bwfm_bp_write32(bw, cc + BWFM_CHIP_REG_SROMCONTROL, sromctl);

	/* little-endian 16-bit words, parsed as bytes */
	b = kmem_alloc(size, KM_SLEEP);
	for (i = 0; i < words; i++) {
		b[i * 2] = otp[i] & 0xff;
		b[i * 2 + 1] = otp[i] >> 8;
	}
	kmem_free(otp, size);

	for (p = 0; p + 1 < size; ) {
		uint8_t type = b[p], len = b[p + 1];

		if (type == 0 || p + 2 + len > size)
			break;
		if (type == BWFM_OTP_SYS_VENDOR &&
		    bwfm_otp_sys_vendor(bw, &b[p + 2], len))
			bw->bw_otp_valid = B_TRUE;
		p += 2 + len;
	}
	kmem_free(b, size);

	if (!bw->bw_otp_valid) {
		bw->bw_otp_module[0] = bw->bw_otp_vendor[0] =
		    bw->bw_otp_version[0] = '\0';
	}
}

/* An ACPI string or string-like buffer value, NUL-terminated into dst. */
static boolean_t
bwfm_acpi_strval(const ACPI_OBJECT *o, char *dst, size_t dstlen)
{
	const char *s;
	size_t len;

	if (o->Type == ACPI_TYPE_STRING) {
		s = o->String.Pointer;
		len = o->String.Length;
	} else if (o->Type == ACPI_TYPE_BUFFER) {
		s = (const char *)o->Buffer.Pointer;
		len = strnlen(s, o->Buffer.Length);
	} else {
		return (B_FALSE);
	}
	if (len == 0 || len >= dstlen)
		return (B_FALSE);
	bcopy(s, dst, len);
	dst[len] = '\0';
	return (B_TRUE);
}

static boolean_t
bwfm_acpi_key_is(const ACPI_OBJECT *k, const char *key)
{
	return (k->Type == ACPI_TYPE_STRING &&
	    k->String.Length == strlen(key) &&
	    bcmp(k->String.Pointer, key, k->String.Length) == 0);
}

/*
 * Apple's _DSM properties: function 0 gives a buffer whose first byte is
 * the protocol version (3), function 1 a package of alternating keys and
 * values.
 */
static boolean_t
bwfm_acpi_apple_dsm(bwfm_t *bw, ACPI_HANDLE h, const char *key, char *dst,
    size_t dstlen)
{
	ACPI_OBJECT args[4];
	ACPI_OBJECT_LIST arglist = { 4, args };
	ACPI_BUFFER buf;
	ACPI_OBJECT *o;
	boolean_t found = B_FALSE;
	UINT32 i;
	int fn;

	for (fn = 0; fn <= 1; fn++) {
		args[0].Type = ACPI_TYPE_BUFFER;
		args[0].Buffer.Length = sizeof (bwfm_apple_dsm_uuid);
		args[0].Buffer.Pointer = (UINT8 *)bwfm_apple_dsm_uuid;
		args[1].Type = ACPI_TYPE_INTEGER;
		args[1].Integer.Value = 1;
		args[2].Type = ACPI_TYPE_INTEGER;
		args[2].Integer.Value = fn;
		args[3].Type = ACPI_TYPE_PACKAGE;
		args[3].Package.Count = 0;
		args[3].Package.Elements = NULL;

		buf.Length = ACPI_ALLOCATE_BUFFER;
		buf.Pointer = NULL;
		if (ACPI_FAILURE(AcpiEvaluateObject(h, "_DSM", &arglist,
		    &buf)) || buf.Pointer == NULL)
			return (B_FALSE);
		o = buf.Pointer;

		if (fn == 0) {
			boolean_t ok = (o->Type == ACPI_TYPE_BUFFER &&
			    o->Buffer.Length > 0 && o->Buffer.Pointer[0] == 3);

			if (!ok) {
				BWFM_LOG(bw, CE_NOTE, "!Apple _DSM: no "
				    "properties version 3");
			}
			AcpiOsFree(buf.Pointer);
			if (!ok)
				return (B_FALSE);
			continue;
		}

		if (o->Type == ACPI_TYPE_PACKAGE) {
			for (i = 0; i + 1 < o->Package.Count; i += 2) {
				if (bwfm_acpi_key_is(&o->Package.Elements[i],
				    key)) {
					found = bwfm_acpi_strval(
					    &o->Package.Elements[i + 1], dst,
					    dstlen);
					break;
				}
			}
		}
		AcpiOsFree(buf.Pointer);
	}
	return (found);
}

/* A string property of the standard _DSD device properties. */
static boolean_t
bwfm_acpi_dsd(ACPI_HANDLE h, const char *key, char *dst, size_t dstlen)
{
	ACPI_BUFFER buf = { ACPI_ALLOCATE_BUFFER, NULL };
	ACPI_OBJECT *o, *props, *kv;
	boolean_t found = B_FALSE;
	UINT32 i, j;

	if (ACPI_FAILURE(AcpiEvaluateObjectTyped(h, "_DSD", NULL, &buf,
	    ACPI_TYPE_PACKAGE)) || buf.Pointer == NULL)
		return (B_FALSE);
	o = buf.Pointer;

	for (i = 0; !found && i + 1 < o->Package.Count; i += 2) {
		ACPI_OBJECT *uuid = &o->Package.Elements[i];

		props = &o->Package.Elements[i + 1];
		if (uuid->Type != ACPI_TYPE_BUFFER ||
		    uuid->Buffer.Length != sizeof (bwfm_dsd_uuid) ||
		    bcmp(uuid->Buffer.Pointer, bwfm_dsd_uuid,
		    sizeof (bwfm_dsd_uuid)) != 0 ||
		    props->Type != ACPI_TYPE_PACKAGE)
			continue;
		for (j = 0; j < props->Package.Count; j++) {
			kv = &props->Package.Elements[j];
			if (kv->Type == ACPI_TYPE_PACKAGE &&
			    kv->Package.Count == 2 &&
			    bwfm_acpi_key_is(&kv->Package.Elements[0], key)) {
				found = bwfm_acpi_strval(
				    &kv->Package.Elements[1], dst, dstlen);
				break;
			}
		}
	}
	AcpiOsFree(buf.Pointer);
	return (found);
}

/*
 * Apple's firmware selection (brcmf_acpi_probe): board type
 * "apple,<module-instance>", antenna SKU = the first two bytes of RWCV.
 */
static void
bwfm_acpi_probe(bwfm_t *bw)
{
	ACPI_HANDLE h = NULL;
	ACPI_BUFFER buf;
	ACPI_OBJECT *o;
	char inst[48], *ns;

	if (ACPI_FAILURE(acpica_get_handle(bw->bw_dip, &h))) {
		h = NULL;
		if (ddi_prop_lookup_string(DDI_DEV_T_ANY, bw->bw_dip,
		    DDI_PROP_DONTPASS, "acpi-namespace", &ns) ==
		    DDI_PROP_SUCCESS) {
			if (ACPI_FAILURE(AcpiGetHandle(NULL, ns, &h)))
				h = NULL;
			ddi_prop_free(ns);
		}
	}
	if (h == NULL) {
		BWFM_LOG(bw, CE_NOTE, "!no ACPI node");
		return;
	}

	if (bwfm_acpi_apple_dsm(bw, h, "module-instance", inst,
	    sizeof (inst)) ||
	    bwfm_acpi_dsd(h, "module-instance", inst, sizeof (inst))) {
		(void) snprintf(bw->bw_board_type, sizeof (bw->bw_board_type),
		    "apple,%s", inst);
	} else {
		BWFM_LOG(bw, CE_NOTE, "!no ACPI module-instance");
		return;
	}

	buf.Length = ACPI_ALLOCATE_BUFFER;
	buf.Pointer = NULL;
	if (ACPI_SUCCESS(AcpiEvaluateObject(h, "RWCV", NULL, &buf)) &&
	    buf.Pointer != NULL) {
		o = buf.Pointer;
		if (o->Type == ACPI_TYPE_BUFFER && o->Buffer.Length >= 2) {
			bw->bw_antenna_sku[0] = o->Buffer.Pointer[0];
			bw->bw_antenna_sku[1] = o->Buffer.Pointer[1];
			bw->bw_antenna_sku[2] = '\0';
		}
		AcpiOsFree(buf.Pointer);
	}
	if (bw->bw_antenna_sku[0] == '\0')
		BWFM_LOG(bw, CE_NOTE, "!no ACPI antenna-sku (RWCV)");
}

static boolean_t
bwfm_fw_exists(const char *name, off_t *sizep)
{
	firmware_handle_t fh;

	if (firmware_open(BWFM_FW_DIR, name, &fh) != 0)
		return (B_FALSE);
	*sizep = firmware_get_size(fh);
	(void) firmware_close(fh);
	return (B_TRUE);
}

static void
bwfm_fw_lookup(bwfm_t *bw)
{
	char (*bt)[BWFM_BOARD_TYPE_LEN];
	char name[BWFM_FW_NAME_LEN];
	int nbt, k, i;
	off_t size;

	bt = kmem_zalloc(BWFM_MAX_BOARD_TYPES * BWFM_BOARD_TYPE_LEN,
	    KM_SLEEP);
	nbt = bwfm_board_types(bw, bt);

	for (k = 0; k < BWFM_FW_NKINDS; k++) {
		bwfm_fw_t *fw = &bw->bw_fw[k];

		for (i = 0; i <= nbt && !fw->bf_found; i++) {
			if (i < nbt) {
				(void) snprintf(name, sizeof (name),
				    "brcmfmac%s-pcie.%s.%s", bw->bw_chipname,
				    bt[i], bwfm_fw_ext[k]);
			} else {
				(void) snprintf(name, sizeof (name),
				    "brcmfmac%s-pcie.%s", bw->bw_chipname,
				    bwfm_fw_ext[k]);
			}
			if (bwfm_fw_exists(name, &size)) {
				(void) strlcpy(fw->bf_name, name,
				    sizeof (fw->bf_name));
				fw->bf_size = size;
				fw->bf_found = B_TRUE;
			}
		}
		if (fw->bf_found) {
			BWFM_LOG(bw, CE_CONT, "?%s: %s (%lld bytes)\n",
			    bwfm_fw_prop[k], fw->bf_name,
			    (longlong_t)fw->bf_size);
		} else if (k == BWFM_FW_CODE) {
			BWFM_LOG(bw, CE_NOTE, "!no firmware brcmfmac%s-pcie"
			    "[.<board>].bin under /kernel/firmware/%s",
			    bw->bw_chipname, BWFM_FW_DIR);
		}
	}
	if (nbt > 0) {
		BWFM_LOG(bw, CE_CONT, "?most specific board type: %s\n",
		    bt[0]);
	}
	kmem_free(bt, BWFM_MAX_BOARD_TYPES * BWFM_BOARD_TYPE_LEN);
}

static void
bwfm_intr_probe(bwfm_t *bw)
{
	if (ddi_intr_get_supported_types(bw->bw_dip, &bw->bw_intr_types) !=
	    DDI_SUCCESS)
		bw->bw_intr_types = 0;
	if ((bw->bw_intr_types & DDI_INTR_TYPE_MSI) == 0 ||
	    ddi_intr_get_nintrs(bw->bw_dip, DDI_INTR_TYPE_MSI,
	    &bw->bw_nmsi) != DDI_SUCCESS)
		bw->bw_nmsi = 0;
	if ((bw->bw_intr_types & DDI_INTR_TYPE_MSIX) == 0 ||
	    ddi_intr_get_nintrs(bw->bw_dip, DDI_INTR_TYPE_MSIX,
	    &bw->bw_nmsix) != DDI_SUCCESS)
		bw->bw_nmsix = 0;
}

static void
bwfm_props(bwfm_t *bw)
{
	dev_info_t *dip = bw->bw_dip;
	int k;

	(void) ddi_prop_update_int(DDI_DEV_T_NONE, dip, "bwfm-chip-id",
	    bw->bw_chip);
	(void) ddi_prop_update_int(DDI_DEV_T_NONE, dip, "bwfm-chip-rev",
	    bw->bw_chiprev);
	(void) ddi_prop_update_int(DDI_DEV_T_NONE, dip, "bwfm-chipid-reg",
	    (int)bw->bw_chipid);
	(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip, "bwfm-chip-name",
	    bw->bw_chipname);
	if (bw->bw_otp_valid) {
		(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip,
		    "bwfm-otp-module", bw->bw_otp_module);
		(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip,
		    "bwfm-otp-vendor", bw->bw_otp_vendor);
		(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip,
		    "bwfm-otp-version", bw->bw_otp_version);
	}
	if (bw->bw_board_type[0] != '\0') {
		(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip,
		    "bwfm-board-type", bw->bw_board_type);
	}
	if (bw->bw_antenna_sku[0] != '\0') {
		(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip,
		    "bwfm-antenna-sku", bw->bw_antenna_sku);
	}
	(void) ddi_prop_update_int(DDI_DEV_T_NONE, dip, "bwfm-intr-types",
	    bw->bw_intr_types);
	(void) ddi_prop_update_int(DDI_DEV_T_NONE, dip, "bwfm-msi-count",
	    bw->bw_nmsi);
	(void) ddi_prop_update_int(DDI_DEV_T_NONE, dip, "bwfm-msix-count",
	    bw->bw_nmsix);
	for (k = 0; k < BWFM_FW_NKINDS; k++) {
		if (bw->bw_fw[k].bf_found) {
			(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip,
			    (char *)bwfm_fw_prop[k], bw->bw_fw[k].bf_name);
		}
	}
}

static void
bwfm_cleanup(bwfm_t *bw)
{
	if (bw->bw_tcmh != NULL)
		ddi_regs_map_free(&bw->bw_tcmh);
	if (bw->bw_regh != NULL)
		ddi_regs_map_free(&bw->bw_regh);
	if (bw->bw_cfgh != NULL)
		pci_config_teardown(&bw->bw_cfgh);
	ddi_prop_remove_all(bw->bw_dip);
	ddi_soft_state_free(bwfm_state, bw->bw_inst);
}

static int
bwfm_attach(dev_info_t *dip, ddi_attach_cmd_t cmd)
{
	bwfm_t *bw;
	int inst = ddi_get_instance(dip);

	if (cmd != DDI_ATTACH)
		return (DDI_FAILURE);

	if (ddi_soft_state_zalloc(bwfm_state, inst) != DDI_SUCCESS)
		return (DDI_FAILURE);
	bw = ddi_get_soft_state(bwfm_state, inst);
	bw->bw_dip = dip;
	bw->bw_inst = inst;
	ddi_set_driver_private(dip, bw);

	if (pci_config_setup(dip, &bw->bw_cfgh) != DDI_SUCCESS) {
		bw->bw_cfgh = NULL;
		dev_err(dip, CE_WARN, "cannot set up configuration space");
		goto fail;
	}
	if (bwfm_pci_setup(bw) != DDI_SUCCESS)
		goto fail;
	if (bwfm_map_bar(bw, PCI_CONF_BASE0, &bw->bw_regh, &bw->bw_regs,
	    &bw->bw_regsize) != DDI_SUCCESS)
		goto fail;
	if (bwfm_map_bar(bw, PCI_CONF_BASE2, &bw->bw_tcmh, &bw->bw_tcm,
	    &bw->bw_tcmsize) != DDI_SUCCESS)
		goto fail;
	if (bwfm_chip_probe(bw) != DDI_SUCCESS)
		goto fail;

	bwfm_otp_read(bw);
	bwfm_acpi_probe(bw);
	bwfm_intr_probe(bw);
	bwfm_fw_lookup(bw);
	bwfm_props(bw);

	dev_err(dip, CE_CONT, "?pci %04x:%04x (%04x:%04x) rev %u, chip "
	    "%x rev %u (%s), BAR0 %lld KB, TCM %lld KB, MSI %d MSI-X %d\n",
	    bw->bw_vendor, bw->bw_device, bw->bw_subvendor,
	    bw->bw_subdevice, bw->bw_revid, bw->bw_chip, bw->bw_chiprev,
	    bw->bw_chipname, (longlong_t)bw->bw_regsize / 1024,
	    (longlong_t)bw->bw_tcmsize / 1024, bw->bw_nmsi, bw->bw_nmsix);
	dev_err(dip, CE_CONT, "?OTP %s%s%s%s%s%s, board %s, antenna %s\n",
	    bw->bw_otp_valid ? "M=" : "invalid",
	    bw->bw_otp_module, bw->bw_otp_valid ? " V=" : "",
	    bw->bw_otp_vendor, bw->bw_otp_valid ? " m=" : "",
	    bw->bw_otp_version,
	    bw->bw_board_type[0] != '\0' ? bw->bw_board_type : "-",
	    bw->bw_antenna_sku[0] != '\0' ? bw->bw_antenna_sku : "-");

	ddi_report_dev(dip);
	return (DDI_SUCCESS);

fail:
	bwfm_cleanup(bw);
	ddi_set_driver_private(dip, NULL);
	return (DDI_FAILURE);
}

static int
bwfm_detach(dev_info_t *dip, ddi_detach_cmd_t cmd)
{
	bwfm_t *bw = ddi_get_driver_private(dip);

	if (cmd != DDI_DETACH || bw == NULL)
		return (DDI_FAILURE);

	bwfm_cleanup(bw);
	ddi_set_driver_private(dip, NULL);
	return (DDI_SUCCESS);
}

static struct cb_ops bwfm_cb_ops = {
	.cb_open =	nulldev,
	.cb_close =	nulldev,
	.cb_strategy =	nodev,
	.cb_print =	nodev,
	.cb_dump =	nodev,
	.cb_read =	nodev,
	.cb_write =	nodev,
	.cb_ioctl =	nodev,
	.cb_devmap =	nodev,
	.cb_mmap =	nodev,
	.cb_segmap =	nodev,
	.cb_chpoll =	nochpoll,
	.cb_prop_op =	ddi_prop_op,
	.cb_str =	NULL,
	.cb_flag =	D_MP,
	.cb_rev =	CB_REV,
	.cb_aread =	nodev,
	.cb_awrite =	nodev
};

static struct dev_ops bwfm_dev_ops = {
	.devo_rev =		DEVO_REV,
	.devo_refcnt =		0,
	.devo_getinfo =		ddi_no_info,
	.devo_identify =	nulldev,
	.devo_probe =		nulldev,
	.devo_attach =		bwfm_attach,
	.devo_detach =		bwfm_detach,
	.devo_reset =		nodev,
	.devo_cb_ops =		&bwfm_cb_ops,
	.devo_bus_ops =		NULL,
	.devo_power =		NULL,
	/* stage 1 starts nothing on the chip: no DMA to stop */
	.devo_quiesce =		ddi_quiesce_not_needed
};

static struct modldrv bwfm_modldrv = {
	&mod_driverops,
	"Broadcom FullMAC PCIe Wi-Fi (probe)",
	&bwfm_dev_ops
};

static struct modlinkage bwfm_modlinkage = {
	MODREV_1, { &bwfm_modldrv, NULL }
};

int
_init(void)
{
	int rv;

	if ((rv = ddi_soft_state_init(&bwfm_state, sizeof (bwfm_t), 1)) != 0)
		return (rv);
	if ((rv = mod_install(&bwfm_modlinkage)) != 0)
		ddi_soft_state_fini(&bwfm_state);
	return (rv);
}

int
_fini(void)
{
	int rv;

	if ((rv = mod_remove(&bwfm_modlinkage)) == 0)
		ddi_soft_state_fini(&bwfm_state);
	return (rv);
}

int
_info(struct modinfo *mip)
{
	return (mod_info(&bwfm_modlinkage, mip));
}
