/*
 * Byte-order unit test for the xhci(4D) helpers that build what the
 * controller reads from DMA memory.  The functions under test are not
 * copied here: run.sh extracts them verbatim from the gate sources
 * (xhci_usba.c, xhci_ring.c, xhci_dma.c) into xhci_extracted.c, which this
 * file includes after minimal userland stand-ins for the kernel types.
 *
 * Every check compares raw memory bytes with the little-endian layout the
 * xHCI 1.2 specification prescribes, so the same test is valid on a
 * big-endian host (SPARC) and a little-endian one (x86).
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/param.h>
#if defined(__sun)
#include <sys/byteorder.h>
#else	/* the illumos LE_* macros on a Linux host */
#include <endian.h>
typedef unsigned int uint_t;
#define	LE_16(x)	htole16(x)
#define	LE_32(x)	htole32(x)
#define	LE_64(x)	htole64(x)
#endif
#include <sys/usb/hcd/xhci/xhcireg.h>

#if !defined(__sun)
typedef enum { B_FALSE, B_TRUE } boolean_t;
#endif
#define	VERIFY(x)		do { if (!(x)) abort(); } while (0)
#define	ASSERT3U(a, op, b)	VERIFY((a) op (b))

/* usba / xhci stand-ins: only the members the extracted code uses */
typedef struct {
	uint8_t		ctrl_bmRequestType;
	uint8_t		ctrl_bRequest;
	uint16_t	ctrl_wValue;
	uint16_t	ctrl_wIndex;
	uint16_t	ctrl_wLength;
} usb_ctrl_req_t;

typedef struct {
	uint64_t	dmac_laddress;
} ddi_dma_cookie_t;

typedef struct {
	uint_t			xdb_ncookies;
	ddi_dma_cookie_t	xdb_cookies[1];
} xhci_dma_buffer_t;

#pragma pack(1)
typedef struct xhci_trb {
	uint64_t	trb_addr;
	uint32_t	trb_status;
	uint32_t	trb_flags;
} xhci_trb_t;
#pragma pack()

typedef struct xhci_ring {
	xhci_dma_buffer_t	xr_dma;
	uint_t			xr_ntrb;
	xhci_trb_t		*xr_trb;
	uint_t			xr_head;
	uint_t			xr_tail;
	uint8_t			xr_cycle;
} xhci_ring_t;

#pragma pack(1)
typedef struct xhci_endpoint_context {
	uint32_t	xec_info;
	uint32_t	xec_info2;
	uint64_t	xec_dequeue;
	uint32_t	xec_txinfo;
	uint32_t	xec_reserved[3];
} xhci_endpoint_context_t;
#pragma pack()

typedef struct {
	xhci_endpoint_context_t *xd_endout[32];
} xhci_device_t;

typedef struct {
	uint_t	xep_num;
} xhci_endpoint_t;

#include "xhci_extracted.c"

static int fails;

static void
check(const char *what, const void *got, const uint8_t *want, size_t len)
{
	const uint8_t *g = got;

	if (memcmp(g, want, len) == 0) {
		printf("ok   %s\n", what);
		return;
	}
	fails++;
	printf("FAIL %s: got", what);
	for (size_t i = 0; i < len; i++)
		printf(" %02x", g[i]);
	printf(", want");
	for (size_t i = 0; i < len; i++)
		printf(" %02x", want[i]);
	printf("\n");
}

int
main(void)
{
	/* SETUP stage: GET_DESCRIPTOR(DEVICE), wValue 0x0100, wLength 18 */
	usb_ctrl_req_t req = { 0x80, 0x06, 0x0100, 0x0000, 0x0012 };
	uint64_t setup = xhci_hcdi_ctrl_req_to_trb(&req);
	const uint8_t want_setup[8] = { 0x80, 0x06, 0x00, 0x01,
	    0x00, 0x00, 0x12, 0x00 };
	check("setup TRB = USB SETUP packet bytes", &setup, want_setup, 8);

	usb_ctrl_req_t req2 = { 0x21, 0x09, 0x0200, 0x0003, 0x0001 };
	setup = xhci_hcdi_ctrl_req_to_trb(&req2);
	const uint8_t want_setup2[8] = { 0x21, 0x09, 0x00, 0x02,
	    0x03, 0x00, 0x01, 0x00 };
	check("setup TRB SET_REPORT wIndex", &setup, want_setup2, 8);

	/*
	 * A 4-entry ring (last entry = link TRB).  Produce a chained TD of two
	 * TRBs across the link: the link TRB must get the chain bit (bit 4 of
	 * the little-endian flags, byte 12 = 0x10) and the cycle toggle.
	 */
	xhci_trb_t trbs[4];
	xhci_ring_t r;
	memset(trbs, 0, sizeof (trbs));
	memset(&r, 0, sizeof (r));
	r.xr_trb = trbs;
	r.xr_ntrb = 4;
	r.xr_cycle = 1;
	r.xr_dma.xdb_ncookies = 1;
	r.xr_dma.xdb_cookies[0].dmac_laddress = 0x12345000ULL;
	trbs[3].trb_addr = LE_64(0x12345000ULL);
	trbs[3].trb_flags = LE_32(XHCI_TRB_TYPE_LINK | XHCI_TRB_LINKSEG |
	    XHCI_TRB_CYCLE);

	/* advance head to entry 2 with one ordinary TRB pair first */
	xhci_trb_t host;
	uint64_t pa;
	host.trb_addr = LE_64(0x1000);
	host.trb_status = LE_32(XHCI_TRB_LEN(8));
	host.trb_flags = LE_32(XHCI_TRB_TYPE_NORMAL | XHCI_TRB_CHAIN);
	xhci_ring_trb_fill(&r, 0, &host, &pa, B_FALSE);
	xhci_ring_trb_fill(&r, 1, &host, NULL, B_TRUE);
	xhci_ring_trb_produce(&r, 2);
	host.trb_flags = LE_32(XHCI_TRB_TYPE_NORMAL | XHCI_TRB_CHAIN);
	xhci_ring_trb_fill(&r, 0, &host, NULL, B_FALSE);
	host.trb_flags = LE_32(XHCI_TRB_TYPE_NORMAL | XHCI_TRB_IOC);
	xhci_ring_trb_fill(&r, 1, &host, NULL, B_TRUE);
	xhci_ring_trb_produce(&r, 2);

	const uint8_t want_pa[8] = { 0x00, 0x50, 0x34, 0x12, 0, 0, 0, 0 };
	uint64_t pa_le = LE_64(pa);
	check("trb_fill physical address", &pa_le, want_pa, 8);

	/* entry 2: normal, chain, cycle 1 -> flags 0x00000411 LE */
	const uint8_t want_e2[16] = { 0x00, 0x10, 0, 0, 0, 0, 0, 0,
	    0x08, 0, 0, 0, 0x11, 0x04, 0, 0 };
	check("ring entry 2 (normal, chain, cycle 1)", &trbs[2], want_e2, 16);

	/* link TRB: type 6, ENT (bit 1), chain (bit 4), cycle now 0 */
	const uint8_t want_link[4] = { 0x12, 0x18, 0, 0 };
	check("link TRB flags (chain copied, cycle toggled)",
	    &trbs[3].trb_flags, want_link, 4);

	/* entry 0 after the wrap: normal + IOC (bit 5), cycle 0 */
	const uint8_t want_e0[4] = { 0x20, 0x04, 0, 0 };
	check("ring entry 0 after wrap (IOC, cycle 0)", &trbs[0].trb_flags,
	    want_e0, 4);

	/*
	 * Isochronous TBC/TLBPC from the output endpoint context: MPS 1024,
	 * max burst 3 as the controller writes them (little endian).
	 */
	xhci_endpoint_context_t ep;
	xhci_device_t xd;
	xhci_endpoint_t xep = { 1 };
	uint_t tbc, tlbpc;
	memset(&ep, 0, sizeof (ep));
	ep.xec_info2 = LE_32(XHCI_EPCTX_SET_MPS(1024) |
	    XHCI_EPCTX_SET_MAXB(3));
	xd.xd_endout[1] = &ep;
	xhci_transfer_calculate_isoc(&xd, &xep, 5 * 1024, &tbc, &tlbpc);
	uint8_t got_iso[2] = { (uint8_t)tbc, (uint8_t)tlbpc };
	const uint8_t want_iso[2] = { 1, 0 };
	check("isoc TBC/TLBPC from LE endpoint context", got_iso, want_iso, 2);

	printf("%s: %d failure(s), %s-endian host\n", fails ? "FAIL" : "PASS",
	    fails, LE_16(1) == 1 ? "little" : "big");
	return (fails != 0);
}
