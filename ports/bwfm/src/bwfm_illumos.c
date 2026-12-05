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
 * BCM4364 (14e4:4464) of the T2 MacBook Pros and the BCM43602 (14e4:43ba) of
 * the 2016-2017 MacBook Pros.
 *
 * The chip, firmware and msgbuf protocol code is OpenBSD's bwfm(4)
 * (sys/dev/ic/bwfm.c, sys/dev/pci/if_bwfm_pci.c, ISC), built from the
 * pristine files plus patches/.  This file is the illumos side:
 *   - the OpenBSD kernel interfaces of bwfm_compat.h: bus_dma over DDI
 *     DMA, mbufs as DMA-able buffers, taskq, loadfirmware;
 *   - the PCI function: configuration space, BAR0 (registers behind the
 *     backplane window) and BAR2 (the dongle's TCM), MSI;
 *   - Apple's firmware selection from ACPI (module-instance, RWCV), as
 *     Linux's brcmfmac (acpi.c, pcie.c);
 *   - GLDv3 with mac_wifi and illumos net80211: the dongle speaks
 *     Ethernet frames, mac_wifi 802.11 ones; WPA's 4-way handshake is
 *     wpad's (EAPOL as data), the keys go to the firmware.
 * See notes/mbp16-bcm4364-wifi.md.
 */

/* the system headers first: bwfm_compat.h renames a few OpenBSD names */
#include <sys/types.h>
#include <sys/conf.h>
#include <sys/modctl.h>
#include <sys/pci.h>
#include <sys/pci_cap.h>
#include <sys/firmload.h>
#include <sys/taskq.h>
#include <sys/disp.h>
#include <sys/atomic.h>
#include <sys/note.h>
#include <sys/debug.h>
#include <inet/wifi_ioctl.h>
#ifdef __x86
#include <sys/acpi/acpi.h>
#include <sys/acpica.h>
#endif

#include "bwfm_compat.h"

#include <dev/ic/bwfmvar.h>
#include <dev/ic/bwfmreg.h>
#include <dev/pci/if_bwfm_pci.h>

/* bwfm_util.c reads struct bwfm_bss_info by these offsets */
CTASSERT(offsetof(struct bwfm_bss_info, length) == 4);
CTASSERT(offsetof(struct bwfm_bss_info, bssid) == 8);
CTASSERT(offsetof(struct bwfm_bss_info, beacon_period) == 14);
CTASSERT(offsetof(struct bwfm_bss_info, capability) == 16);
CTASSERT(offsetof(struct bwfm_bss_info, rssi) == 78);
CTASSERT(offsetof(struct bwfm_bss_info, ie_offset) == 116);
CTASSERT(offsetof(struct bwfm_bss_info, ie_length) == 120);
CTASSERT(sizeof (struct bwfm_bss_info) == 128);

/* if_bwfm_pci.c */
extern int bwfm_pci_attach(dev_info_t *);
extern int bwfm_pci_detach(dev_info_t *);
extern int bwfm_pci_quiesce(dev_info_t *);

/*
 * DMA
 */
static ddi_dma_attr_t bwfm_dma_attr = {
	.dma_attr_version =	DMA_ATTR_V0,
	.dma_attr_addr_lo =	0,
	.dma_attr_addr_hi =	0xffffffffffffffffULL,	/* 64-bit dongle DMA */
	.dma_attr_count_max =	0xffffffffULL,
	.dma_attr_align =	8,
	.dma_attr_burstsizes =	0xfff,
	.dma_attr_minxfer =	1,
	.dma_attr_maxxfer =	0xffffffffULL,
	.dma_attr_seg =		0xffffffffULL,
	.dma_attr_sgllen =	1,
	.dma_attr_granular =	1,
	.dma_attr_flags =	0
};

/* the CPU writes ring entries little-endian itself (htole*) */
static ddi_device_acc_attr_t bwfm_dma_acc_attr = {
	.devacc_attr_version =		DDI_DEVICE_ATTR_V0,
	.devacc_attr_endian_flags =	DDI_NEVERSWAP_ACC,
	.devacc_attr_dataorder =	DDI_STRICTORDER_ACC
};

static ddi_device_acc_attr_t bwfm_regs_attr = {
	.devacc_attr_version =		DDI_DEVICE_ATTR_V0,
	.devacc_attr_endian_flags =	DDI_STRUCTURE_LE_ACC,
	.devacc_attr_dataorder =	DDI_STRICTORDER_ACC
};

static int
bwfm_dma_alloc(dev_info_t *dip, size_t size, size_t align, int sleep,
    ddi_dma_handle_t *dmah, ddi_acc_handle_t *acch, caddr_t *kva,
    size_t *realsize, uint64_t *dva)
{
	int (*cb)(caddr_t) = sleep ? DDI_DMA_SLEEP : DDI_DMA_DONTWAIT;
	ddi_dma_attr_t attr = bwfm_dma_attr;
	ddi_dma_cookie_t cookie;
	uint_t ncookies;

	attr.dma_attr_align = MAX(align, 8);
	if (ddi_dma_alloc_handle(dip, &attr, cb, NULL, dmah) != DDI_SUCCESS)
		return (DDI_FAILURE);
	if (ddi_dma_mem_alloc(*dmah, size, &bwfm_dma_acc_attr,
	    DDI_DMA_CONSISTENT, cb, NULL, kva, realsize, acch) !=
	    DDI_SUCCESS) {
		ddi_dma_free_handle(dmah);
		return (DDI_FAILURE);
	}
	if (ddi_dma_addr_bind_handle(*dmah, NULL, *kva, *realsize,
	    DDI_DMA_RDWR | DDI_DMA_CONSISTENT, cb, NULL, &cookie,
	    &ncookies) != DDI_DMA_MAPPED) {
		ddi_dma_mem_free(acch);
		ddi_dma_free_handle(dmah);
		return (DDI_FAILURE);
	}
	ASSERT3U(ncookies, ==, 1);
	*dva = cookie.dmac_laddress;
	bzero(*kva, *realsize);
	return (DDI_SUCCESS);
}

static void
bwfm_dma_free(ddi_dma_handle_t *dmah, ddi_acc_handle_t *acch)
{
	(void) ddi_dma_unbind_handle(*dmah);
	ddi_dma_mem_free(acch);
	ddi_dma_free_handle(dmah);
}

bwfm_dmamem_t *
bwfm_dmamem_alloc(dev_info_t *dip, size_t size, size_t align)
{
	bwfm_dmamem_t *bdm = kmem_zalloc(sizeof (*bdm), KM_SLEEP);

	if (bwfm_dma_alloc(dip, size, align, 1, &bdm->bdm_dmah,
	    &bdm->bdm_acch, &bdm->bdm_kva, &bdm->bdm_realsize,
	    &bdm->bdm_dva) != DDI_SUCCESS) {
		kmem_free(bdm, sizeof (*bdm));
		return (NULL);
	}
	bdm->bdm_size = size;
	bdm->bdm_map = &bdm->bdm_mapstore;
	bdm->bdm_map->dm_handle = bdm->bdm_dmah;
	bdm->bdm_map->dm_off = 0;
	bdm->bdm_map->dm_nsegs = 1;
	bdm->bdm_map->dm_mapsize = size;
	bdm->bdm_map->dm_segs[0].ds_addr = bdm->bdm_dva;
	bdm->bdm_map->dm_segs[0].ds_len = size;
	return (bdm);
}

void
bwfm_dmamem_free(bwfm_dmamem_t *bdm)
{
	if (bdm == NULL)
		return;
	bwfm_dma_free(&bdm->bdm_dmah, &bdm->bdm_acch);
	kmem_free(bdm, sizeof (*bdm));
}

/*
 * mbufs: kmem caches of constructed DMA buffers (2 KB packets, 8 KB
 * control/event buffers), shared by the instances; the dip they are
 * allocated for is the first attached instance's (all sit on the same
 * PCI root, the DMA attributes are the driver's).
 */
struct bwfm_mbuf_buf {
	struct mbuf		mb_mbuf;
	ddi_dma_handle_t	mb_dmah;
	ddi_acc_handle_t	mb_acch;
	caddr_t			mb_kva;
	size_t			mb_size;
	uint64_t		mb_dva;
	kmem_cache_t		*mb_cache;
};

#define	BWFM_NBUFCACHES	2
static struct {
	size_t		size;
	kmem_cache_t	*cache;
} bwfm_bufcache[BWFM_NBUFCACHES] = {
	{ MSGBUF_MAX_PKT_SIZE, NULL },
	{ MSGBUF_MAX_CTL_PKT_SIZE, NULL }
};
static kmutex_t bwfm_dma_lock;
static int bwfm_dma_refs;
static dev_info_t *bwfm_dma_dip;

static int
bwfm_mbuf_ctor(void *buf, void *arg, int kmflags)
{
	struct bwfm_mbuf_buf *b = buf;
	size_t size = (size_t)(uintptr_t)arg, real;

	bzero(b, sizeof (*b));
	if (bwfm_dma_alloc(bwfm_dma_dip, size, 64,
	    (kmflags & KM_NOSLEEP) == 0, &b->mb_dmah, &b->mb_acch,
	    &b->mb_kva, &real, &b->mb_dva) != DDI_SUCCESS)
		return (-1);
	b->mb_size = size;
	return (0);
}

static void
bwfm_mbuf_dtor(void *buf, void *arg)
{
	struct bwfm_mbuf_buf *b = buf;

	bwfm_dma_free(&b->mb_dmah, &b->mb_acch);
}

static int
bwfm_dma_init(dev_info_t *dip)
{
	char name[32];
	int i;

	mutex_enter(&bwfm_dma_lock);
	if (bwfm_dma_refs++ > 0) {
		mutex_exit(&bwfm_dma_lock);
		return (0);
	}
	bwfm_dma_dip = dip;
	for (i = 0; i < BWFM_NBUFCACHES; i++) {
		(void) snprintf(name, sizeof (name), "bwfm_buf_%lu",
		    (ulong_t)bwfm_bufcache[i].size);
		bwfm_bufcache[i].cache = kmem_cache_create(name,
		    sizeof (struct bwfm_mbuf_buf), 64, bwfm_mbuf_ctor,
		    bwfm_mbuf_dtor, NULL,
		    (void *)(uintptr_t)bwfm_bufcache[i].size, NULL, 0);
	}
	mutex_exit(&bwfm_dma_lock);
	return (0);
}

static void
bwfm_dma_fini(void)
{
	int i;

	mutex_enter(&bwfm_dma_lock);
	if (--bwfm_dma_refs == 0) {
		for (i = 0; i < BWFM_NBUFCACHES; i++) {
			kmem_cache_destroy(bwfm_bufcache[i].cache);
			bwfm_bufcache[i].cache = NULL;
		}
		bwfm_dma_dip = NULL;
	}
	mutex_exit(&bwfm_dma_lock);
}

struct mbuf *
MCLGETL(struct mbuf *m0, int how, u_int len)
{
	struct bwfm_mbuf_buf *b;
	kmem_cache_t *kc = NULL;
	int i;

	ASSERT(m0 == NULL);
	for (i = 0; i < BWFM_NBUFCACHES; i++) {
		if (len <= bwfm_bufcache[i].size) {
			kc = bwfm_bufcache[i].cache;
			break;
		}
	}
	if (kc == NULL)
		return (NULL);
	b = kmem_cache_alloc(kc, (how & M_NOWAIT) ? KM_NOSLEEP : KM_SLEEP);
	if (b == NULL)
		return (NULL);
	b->mb_cache = kc;
	bzero(&b->mb_mbuf, sizeof (b->mb_mbuf));
	b->mb_mbuf.m_buf = b;
	b->mb_mbuf.m_data = b->mb_kva;
	b->mb_mbuf.m_flags = M_EXT;
	return (&b->mb_mbuf);
}

void
m_freem(struct mbuf *m)
{
	struct bwfm_mbuf_buf *b;

	if (m == NULL)
		return;
	b = m->m_buf;
	kmem_cache_free(b->mb_cache, b);
}

void
m_adj(struct mbuf *m, int n)
{
	if (n >= 0) {
		n = MIN(n, m->m_len);
		m->m_data += n;
		m->m_len -= n;
	} else {
		m->m_len -= MIN(-n, m->m_len);
	}
	m->m_pkthdr.len = m->m_len;
}

void
m_copydata(struct mbuf *m, int off, int len, void *buf)
{
	ASSERT(off + len <= m->m_len);
	bcopy(m->m_data + off, buf, len);
}

int
m_defrag(struct mbuf *m, int how)
{
	return (0);		/* always one buffer */
}

uint64_t
bwfm_mbuf_dva(struct mbuf *m)
{
	return (m->m_buf->mb_dva);
}

u_int
bwfm_mbuf_avail(struct mbuf *m)
{
	struct bwfm_mbuf_buf *b = m->m_buf;

	return (b->mb_size - (m->m_data - b->mb_kva));
}

int
bus_dmamap_create(bus_dma_tag_t t, bus_size_t size, int nsegs,
    bus_size_t maxsegsz, bus_size_t boundary, int flags, bus_dmamap_t *mapp)
{
	*mapp = kmem_zalloc(sizeof (**mapp), KM_SLEEP);
	return (0);
}

void
bus_dmamap_destroy(bus_dma_tag_t t, bus_dmamap_t map)
{
	if (map != NULL)
		kmem_free(map, sizeof (*map));
}

int
bus_dmamap_load_mbuf(bus_dma_tag_t t, bus_dmamap_t map, struct mbuf *m,
    int flags)
{
	struct bwfm_mbuf_buf *b = m->m_buf;
	off_t off = m->m_data - b->mb_kva;

	if (off < 0 || off + m->m_len > b->mb_size)
		return (EFBIG);
	map->dm_handle = b->mb_dmah;
	map->dm_off = off;
	map->dm_nsegs = 1;
	map->dm_mapsize = m->m_len;
	map->dm_segs[0].ds_addr = b->mb_dva + off;
	map->dm_segs[0].ds_len = m->m_len;
	return (0);
}

void
bus_dmamap_unload(bus_dma_tag_t t, bus_dmamap_t map)
{
	map->dm_handle = NULL;
	map->dm_nsegs = 0;
	map->dm_mapsize = 0;
}

void
bus_dmamap_sync(bus_dma_tag_t t, bus_dmamap_t map, bus_size_t off,
    bus_size_t len, int ops)
{
	if (map->dm_handle == NULL || len == 0)
		return;
	if (ops & (BUS_DMASYNC_PREREAD | BUS_DMASYNC_PREWRITE)) {
		(void) ddi_dma_sync(map->dm_handle, map->dm_off + off, len,
		    DDI_DMA_SYNC_FORDEV);
	}
	if (ops & (BUS_DMASYNC_POSTREAD | BUS_DMASYNC_POSTWRITE)) {
		(void) ddi_dma_sync(map->dm_handle, map->dm_off + off, len,
		    DDI_DMA_SYNC_FORKERNEL);
	}
}

/*
 * taskq(9) on a kernel taskq: one thread, tasks run in order and are
 * queued at most once (task_add from the interrupt handler: no locks).
 */
#undef	taskq_create
#undef	taskq_destroy
#undef	taskq_barrier

struct taskq {
	taskq_t		*tq;
};

struct taskq *
bwfm_taskq_create(const char *name, unsigned int nthreads, int ipl,
    unsigned int flags)
{
	struct taskq *t = kmem_zalloc(sizeof (*t), KM_SLEEP);

	t->tq = taskq_create(name, 1, minclsyspri, 1, 8, TASKQ_PREPOPULATE);
	return (t);
}

void
bwfm_taskq_destroy(struct taskq *t)
{
	taskq_destroy(t->tq);
	kmem_free(t, sizeof (*t));
}

void
bwfm_taskq_barrier(struct taskq *t)
{
	taskq_wait(t->tq);
}

void
bwfm_task_set(struct task *task, void (*fn)(void *), void *arg)
{
	task->t_func = fn;
	task->t_arg = arg;
	task->t_queued = 0;
}

static void
bwfm_task_run(void *arg)
{
	struct task *task = arg;

	atomic_swap_uint(&task->t_queued, 0);
	task->t_func(task->t_arg);
}

int
bwfm_task_add(struct taskq *t, struct task *task)
{
	if (atomic_cas_uint(&task->t_queued, 0, 1) != 0)
		return (0);
	if (taskq_dispatch(t->tq, bwfm_task_run, task, TQ_NOSLEEP) ==
	    TASKQID_INVALID) {
		atomic_swap_uint(&task->t_queued, 0);
		return (0);
	}
	return (1);
}

int
bwfm_task_del(struct taskq *t, struct task *task)
{
	/* a dispatched kernel task cannot be taken back: barrier waits */
	return (0);
}

/*
 * loadfirmware(9): /kernel/firmware/bwfm/<name> by firmload(9F)
 */
#define	BWFM_FW_DIR		"bwfm"
#define	BWFM_FW_MAXSIZE		(8 * 1024 * 1024)

int
loadfirmware(const char *name, u_char **bufp, size_t *sizep)
{
	firmware_handle_t fh;
	off_t size;
	u_char *buf;

	if (firmware_open(BWFM_FW_DIR, name, &fh) != 0)
		return (ENOENT);
	size = firmware_get_size(fh);
	if (size <= 0 || size > BWFM_FW_MAXSIZE) {
		(void) firmware_close(fh);
		return (EFBIG);
	}
	buf = kmem_alloc(size, KM_SLEEP);
	if (firmware_read(fh, 0, buf, size) != 0) {
		kmem_free(buf, size);
		(void) firmware_close(fh);
		return (EIO);
	}
	(void) firmware_close(fh);
	*bufp = buf;
	*sizep = size;
	return (0);
}

char *
bwfm_ether_sprintf(const u_char *a)
{
	static char buf[18];

	(void) snprintf(buf, sizeof (buf), "%02x:%02x:%02x:%02x:%02x:%02x",
	    a[0], a[1], a[2], a[3], a[4], a[5]);
	return (buf);
}

/*
 * The PCI function
 */

/*
 * The register number in "reg" of a BAR, by its configuration offset,
 * so the mapping does not depend on the order the nexus lists BARs in.
 */
static int
bwfm_reg_number(dev_info_t *dip, uint_t bar_off)
{
	int *regs;
	uint_t nregs, i;
	int rnum = -1;

	if (ddi_prop_lookup_int_array(DDI_DEV_T_ANY, dip, DDI_PROP_DONTPASS,
	    "reg", &regs, &nregs) != DDI_PROP_SUCCESS)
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
bwfm_map_bar(dev_info_t *dip, uint_t bar_off, ddi_acc_handle_t *hp,
    caddr_t *basep, bus_size_t *sizep)
{
	int rnum = bwfm_reg_number(dip, bar_off);
	off_t size;

	if (rnum < 0) {
		dev_err(dip, CE_WARN, "no reg entry for BAR at 0x%x", bar_off);
		return (DDI_FAILURE);
	}
	if (ddi_dev_regsize(dip, rnum, &size) != DDI_SUCCESS ||
	    ddi_regs_map_setup(dip, rnum, basep, 0, 0, &bwfm_regs_attr,
	    hp) != DDI_SUCCESS) {
		dev_err(dip, CE_WARN, "cannot map BAR at 0x%x", bar_off);
		*hp = NULL;
		return (DDI_FAILURE);
	}
	*sizep = size;
	return (DDI_SUCCESS);
}

/*
 * Configuration space, D0, memory decoding and bus mastering
 * (pci_enable_device + pci_set_master), the two BARs.
 */
int
bwfm_illumos_pci_setup(dev_info_t *dip, ddi_acc_handle_t *cfgh,
    bus_space_tag_t *regh, bus_space_handle_t *regs, bus_size_t *regsize,
    bus_space_tag_t *tcmh, bus_space_handle_t *tcm, bus_size_t *tcmsize)
{
	ddi_acc_handle_t h;
	uint16_t pmbase, comm;

	*cfgh = *regh = *tcmh = NULL;
	if (pci_config_setup(dip, cfgh) != DDI_SUCCESS) {
		*cfgh = NULL;
		dev_err(dip, CE_WARN, "cannot set up configuration space");
		return (-1);
	}
	h = *cfgh;
	if (pci_config_get16(h, PCI_CONF_VENID) == 0xffff) {
		dev_err(dip, CE_WARN, "configuration space reads all ones");
		goto fail;
	}

	if (PCI_CAP_LOCATE(h, PCI_CAP_ID_PM, &pmbase) == DDI_SUCCESS) {
		uint16_t pmcsr = pci_config_get16(h, pmbase + PCI_PMCSR);

		if ((pmcsr & PCI_PMCSR_STATE_MASK) != PCI_PMCSR_D0) {
			dev_err(dip, CE_NOTE, "!power state D%u, setting D0",
			    pmcsr & PCI_PMCSR_STATE_MASK);
			pci_config_put16(h, pmbase + PCI_PMCSR,
			    pmcsr & ~PCI_PMCSR_STATE_MASK);
			/* D3hot -> D0: 10 ms (PCI PM 1.2, 5.6.1) */
			delay(drv_usectohz(10000));
		}
	}

	comm = pci_config_get16(h, PCI_CONF_COMM);
	pci_config_put16(h, PCI_CONF_COMM, comm | PCI_COMM_MAE | PCI_COMM_ME);

	if (bwfm_map_bar(dip, PCI_CONF_BASE0, regh, regs, regsize) !=
	    DDI_SUCCESS)
		goto fail;
	if (bwfm_map_bar(dip, PCI_CONF_BASE2, tcmh, tcm, tcmsize) !=
	    DDI_SUCCESS)
		goto fail;

	(void) bwfm_dma_init(dip);
	return (0);

fail:
	if (*regh != NULL)
		ddi_regs_map_free(regh);
	pci_config_teardown(cfgh);
	*cfgh = *regh = *tcmh = NULL;
	return (-1);
}

void
bwfm_illumos_pci_teardown(ddi_acc_handle_t *cfgh, bus_space_tag_t *regh,
    bus_space_tag_t *tcmh)
{
	if (*cfgh == NULL)
		return;
	bwfm_dma_fini();
	if (*tcmh != NULL)
		ddi_regs_map_free(tcmh);
	if (*regh != NULL)
		ddi_regs_map_free(regh);
	/* bus mastering off: nothing may reach host memory any more */
	pci_config_put16(*cfgh, PCI_CONF_COMM,
	    pci_config_get16(*cfgh, PCI_CONF_COMM) & ~PCI_COMM_ME);
	pci_config_teardown(cfgh);
	*cfgh = *regh = *tcmh = NULL;
}

/* Bus mastering on (again: a chip watchdog reset may clear it). */
void
bwfm_illumos_pci_master(ddi_acc_handle_t cfgh)
{
	uint16_t comm = pci_config_get16(cfgh, PCI_CONF_COMM);

	if ((comm & (PCI_COMM_MAE | PCI_COMM_ME)) !=
	    (PCI_COMM_MAE | PCI_COMM_ME)) {
		pci_config_put16(cfgh, PCI_CONF_COMM,
		    comm | PCI_COMM_MAE | PCI_COMM_ME);
	}
}

/* The command register and the MSI control word, for diagnostics. */
void
bwfm_illumos_pci_state(ddi_acc_handle_t cfgh, uint16_t *cmd, uint16_t *msictl)
{
	uint16_t base;

	*cmd = pci_config_get16(cfgh, PCI_CONF_COMM);
	*msictl = 0xffff;
	if (PCI_CAP_LOCATE(cfgh, PCI_CAP_ID_MSI, &base) == DDI_SUCCESS)
		*msictl = pci_config_get16(cfgh, base + PCI_MSI_CTRL);
}

/*
 * One MSI (as brcmfmac and bwfm), else the INTx line.
 */
int
bwfm_illumos_intr_setup(dev_info_t *dip, uint_t (*fn)(caddr_t, caddr_t),
    caddr_t arg, ddi_intr_handle_t *hp, uint_t *prip, int *capp)
{
	int types, type, count, actual;

	*hp = NULL;
	if (ddi_intr_get_supported_types(dip, &types) != DDI_SUCCESS)
		types = DDI_INTR_TYPE_FIXED;
	type = (types & DDI_INTR_TYPE_MSI) ? DDI_INTR_TYPE_MSI :
	    DDI_INTR_TYPE_FIXED;
	for (;;) {
		if (ddi_intr_get_nintrs(dip, type, &count) == DDI_SUCCESS &&
		    count >= 1 &&
		    ddi_intr_alloc(dip, hp, type, 0, 1, &actual,
		    DDI_INTR_ALLOC_STRICT) == DDI_SUCCESS)
			break;
		*hp = NULL;
		if (type == DDI_INTR_TYPE_FIXED) {
			dev_err(dip, CE_WARN, "cannot allocate an interrupt");
			return (-1);
		}
		type = DDI_INTR_TYPE_FIXED;
	}
	if (ddi_intr_get_pri(*hp, prip) != DDI_SUCCESS ||
	    *prip >= ddi_intr_get_hilevel_pri() ||
	    ddi_intr_add_handler(*hp, fn, arg, NULL) != DDI_SUCCESS) {
		dev_err(dip, CE_WARN, "cannot add the interrupt handler");
		(void) ddi_intr_free(*hp);
		*hp = NULL;
		return (-1);
	}
	if (ddi_intr_get_cap(*hp, capp) != DDI_SUCCESS)
		*capp = 0;
	dev_err(dip, CE_CONT, "?interrupt: %s\n",
	    type == DDI_INTR_TYPE_MSI ? "MSI" : "INTx");
	return (0);
}

int
bwfm_illumos_intr_enable(ddi_intr_handle_t h, int cap)
{
	if (h == NULL)
		return (-1);
	return ((cap & DDI_INTR_FLAG_BLOCK) ? ddi_intr_block_enable(&h, 1) :
	    ddi_intr_enable(h)) == DDI_SUCCESS ? 0 : -1;
}

int
bwfm_illumos_intr_disable(ddi_intr_handle_t h, int cap)
{
	if (h == NULL)
		return (-1);
	return ((cap & DDI_INTR_FLAG_BLOCK) ? ddi_intr_block_disable(&h, 1) :
	    ddi_intr_disable(h)) == DDI_SUCCESS ? 0 : -1;
}

void
bwfm_illumos_intr_teardown(ddi_intr_handle_t h, int cap)
{
	if (h == NULL)
		return;
	(void) bwfm_illumos_intr_disable(h, cap);
	(void) ddi_intr_remove_handler(h);
	(void) ddi_intr_free(h);
}

/*
 * Apple's firmware selection (brcmf_acpi_probe, x86 Macs): board type
 * "apple,<module-instance>", antenna SKU = the first two bytes of RWCV.
 * Without ACPI (SPARC, device-tree ARM) the board type stays empty and
 * the chip's generic firmware names are used.
 */
#ifdef __x86
/*
 * Apple's _DSM device properties: a0b5b7c6-1318-441c-b0c9-fe695eaf949b,
 * and the ACPI _DSD ones: daffd814-6eba-4d8c-8a91-bc9bbf4aa301, both in
 * the byte order of an ACPI ToUUID buffer.
 */
static const uint8_t bwfm_apple_dsm_uuid[16] = {
	0xc6, 0xb7, 0xb5, 0xa0, 0x18, 0x13, 0x1c, 0x44,
	0xb0, 0xc9, 0xfe, 0x69, 0x5e, 0xaf, 0x94, 0x9b
};

static const uint8_t bwfm_dsd_uuid[16] = {
	0x14, 0xd8, 0xff, 0xda, 0xba, 0x6e, 0x8c, 0x4d,
	0x8a, 0x91, 0xbc, 0x9b, 0xbf, 0x4a, 0xa3, 0x01
};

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
bwfm_acpi_apple_dsm(dev_info_t *dip, ACPI_HANDLE h, const char *key,
    char *dst, size_t dstlen)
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
				dev_err(dip, CE_NOTE, "!Apple _DSM: no "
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
#endif	/* __x86 */

void
bwfm_illumos_board_type(dev_info_t *dip, char *bt, size_t btlen, char *sku,
    size_t skulen)
{
#ifdef __x86
	ACPI_HANDLE h = NULL;
	ACPI_BUFFER buf;
	ACPI_OBJECT *o;
	char inst[48], *ns;

	bt[0] = sku[0] = '\0';
	if (ACPI_FAILURE(acpica_get_handle(dip, &h))) {
		h = NULL;
		if (ddi_prop_lookup_string(DDI_DEV_T_ANY, dip,
		    DDI_PROP_DONTPASS, "acpi-namespace", &ns) ==
		    DDI_PROP_SUCCESS) {
			if (ACPI_FAILURE(AcpiGetHandle(NULL, ns, &h)))
				h = NULL;
			ddi_prop_free(ns);
		}
	}
	if (h == NULL) {
		dev_err(dip, CE_NOTE, "!no ACPI node");
		return;
	}

	if (bwfm_acpi_apple_dsm(dip, h, "module-instance", inst,
	    sizeof (inst)) ||
	    bwfm_acpi_dsd(h, "module-instance", inst, sizeof (inst))) {
		(void) snprintf(bt, btlen, "apple,%s", inst);
	} else {
		dev_err(dip, CE_NOTE, "!no ACPI module-instance");
		return;
	}

	buf.Length = ACPI_ALLOCATE_BUFFER;
	buf.Pointer = NULL;
	if (skulen >= 3 &&
	    ACPI_SUCCESS(AcpiEvaluateObject(h, "RWCV", NULL, &buf)) &&
	    buf.Pointer != NULL) {
		o = buf.Pointer;
		if (o->Type == ACPI_TYPE_BUFFER && o->Buffer.Length >= 2) {
			sku[0] = o->Buffer.Pointer[0];
			sku[1] = o->Buffer.Pointer[1];
			sku[2] = '\0';
		}
		AcpiOsFree(buf.Pointer);
	}
	if (sku[0] == '\0')
		dev_err(dip, CE_NOTE, "!no ACPI antenna-sku (RWCV)");
#else
	bt[0] = sku[0] = '\0';
#endif
}

/* What the attach found, as node properties (prtconf -v). */
void
bwfm_illumos_props(dev_info_t *dip, struct bwfm_softc *sc)
{
	(void) ddi_prop_update_int(DDI_DEV_T_NONE, dip, "bwfm-chip-id",
	    sc->sc_chip.ch_chip);
	(void) ddi_prop_update_int(DDI_DEV_T_NONE, dip, "bwfm-chip-rev",
	    sc->sc_chip.ch_chiprev);
	(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip, "bwfm-chip-name",
	    sc->sc_chip.ch_name);
	(void) ddi_prop_update_int(DDI_DEV_T_NONE, dip, "bwfm-ram-size",
	    sc->sc_chip.ch_ramsize);
	(void) ddi_prop_update_int(DDI_DEV_T_NONE, dip, "bwfm-init-stage-done",
	    sc->sc_initialized ? sc->sc_stage : 0);
	if (sc->sc_otp_valid) {
		(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip,
		    "bwfm-otp-module", sc->sc_module);
		(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip,
		    "bwfm-otp-vendor", sc->sc_vendor);
		(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip,
		    "bwfm-otp-version", sc->sc_modrev);
	}
	if (sc->sc_board_type[0] != '\0') {
		(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip,
		    "bwfm-board-type", sc->sc_board_type);
	}
	if (sc->sc_antenna_sku[0] != '\0') {
		(void) ddi_prop_update_string(DDI_DEV_T_NONE, dip,
		    "bwfm-antenna-sku", sc->sc_antenna_sku);
	}
	if (sc->sc_initialized && sc->sc_stage >= 3) {
		(void) ddi_prop_update_byte_array(DDI_DEV_T_NONE, dip,
		    "bwfm-mac-address", sc->sc_ic.ic_macaddr,
		    IEEE80211_ADDR_LEN);
		(void) ddi_prop_update_int(DDI_DEV_T_NONE, dip,
		    "bwfm-io-type", sc->sc_io_type);
	}
}

/*
 * GLDv3 + net80211
 */
static int	bwfm_m_stat(void *, uint_t, uint64_t *);
static int	bwfm_m_start(void *);
static void	bwfm_m_stop(void *);
static int	bwfm_m_promisc(void *, boolean_t);
static int	bwfm_m_multicst(void *, boolean_t, const uint8_t *);
static int	bwfm_m_unicst(void *, const uint8_t *);
static mblk_t	*bwfm_m_tx(void *, mblk_t *);
static void	bwfm_m_ioctl(void *, queue_t *, mblk_t *);
static int	bwfm_m_setprop(void *, const char *, mac_prop_id_t, uint_t,
		    const void *);
static int	bwfm_m_getprop(void *, const char *, mac_prop_id_t, uint_t,
		    void *);
static void	bwfm_m_propinfo(void *, const char *, mac_prop_id_t,
		    mac_prop_info_handle_t);

static mac_callbacks_t bwfm_m_callbacks = {
	.mc_callbacks =	MC_IOCTL | MC_SETPROP | MC_GETPROP | MC_PROPINFO,
	.mc_getstat =	bwfm_m_stat,
	.mc_start =	bwfm_m_start,
	.mc_stop =	bwfm_m_stop,
	.mc_setpromisc = bwfm_m_promisc,
	.mc_multicst =	bwfm_m_multicst,
	.mc_unicst =	bwfm_m_unicst,
	.mc_tx =	bwfm_m_tx,
	.mc_ioctl =	bwfm_m_ioctl,
	.mc_setprop =	bwfm_m_setprop,
	.mc_getprop =	bwfm_m_getprop,
	.mc_propinfo =	bwfm_m_propinfo
};

/*
 * net80211 transmits management frames only from the state machine the
 * firmware runs for us (bwfm_newstate): nothing goes out from here.
 */
static int
bwfm_ic_xmit(ieee80211com_t *ic, mblk_t *mp, uint8_t type)
{
	freemsg(mp);
	return (0);
}

static int
bwfm_key_alloc(ieee80211com_t *ic, const struct ieee80211_key *k,
    ieee80211_keyix *keyix, ieee80211_keyix *rxkeyix)
{
	/*
	 * The dongle keeps the keys: the default keys by their index,
	 * the pairwise key as index 0 bound to the BSSID.
	 */
	if (k >= &ic->ic_nw_keys[0] && k < &ic->ic_nw_keys[IEEE80211_WEP_NKID])
		*keyix = k - ic->ic_nw_keys;
	else
		*keyix = 0;
	*rxkeyix = *keyix;
	return (1);
}

int
bwfm_illumos_mac_attach(struct bwfm_softc *sc)
{
	ieee80211com_t *ic = &sc->sc_ic;
	dev_info_t *dip = sc->sc_dev.dv_dip;
	mac_register_t *macp;
	wifi_data_t wd = { 0 };
	int err;

	ic->ic_xmit = bwfm_ic_xmit;
	ieee80211_attach(ic);

	sc->sc_newstate = ic->ic_newstate;
	ic->ic_newstate = bwfm_newstate;
	ic->ic_crypto.cs_key_alloc = bwfm_key_alloc;
	ic->ic_crypto.cs_key_set = bwfm_key_set;
	ic->ic_crypto.cs_key_delete = bwfm_key_delete;
	ic->ic_crypto.cs_max_keyix = IEEE80211_WEP_NKID;

	ieee80211_media_init(ic);
	ic->ic_def_txkey = 0;

	/* wpad's events */
	ieee80211_register_door(ic, ddi_driver_name(dip),
	    ddi_get_instance(dip));

	wd.wd_opmode = ic->ic_opmode;
	wd.wd_secalloc = WIFI_SEC_NONE;
	IEEE80211_ADDR_COPY(wd.wd_bssid, ic->ic_bss->in_bssid);

	if ((macp = mac_alloc(MAC_VERSION)) == NULL) {
		ieee80211_detach(ic);
		return (-1);
	}
	macp->m_type_ident = MAC_PLUGIN_IDENT_WIFI;
	macp->m_driver = sc;
	macp->m_dip = dip;
	macp->m_src_addr = ic->ic_macaddr;
	macp->m_callbacks = &bwfm_m_callbacks;
	macp->m_min_sdu = 0;
	macp->m_max_sdu = IEEE80211_MTU;
	macp->m_pdata = &wd;
	macp->m_pdata_size = sizeof (wd);

	err = mac_register(macp, &ic->ic_mach);
	mac_free(macp);
	if (err != 0) {
		dev_err(dip, CE_WARN, "mac_register: %d", err);
		ieee80211_detach(ic);
		return (-1);
	}
	sc->sc_mh = ic->ic_mach;
	mac_link_update(ic->ic_mach, LINK_STATE_DOWN);
	return (0);
}

int
bwfm_illumos_mac_detach(struct bwfm_softc *sc)
{
	ieee80211com_t *ic = &sc->sc_ic;

	if (mac_disable(sc->sc_mh) != 0)
		return (-1);
	if (sc->sc_running)
		bwfm_stop(sc);
	(void) mac_unregister(sc->sc_mh);
	ieee80211_detach(ic);
	sc->sc_mh = NULL;
	return (0);
}

static int
bwfm_m_stat(void *arg, uint_t stat, uint64_t *val)
{
	struct bwfm_softc *sc = arg;
	ieee80211com_t *ic = &sc->sc_ic;

	switch (stat) {
	case MAC_STAT_IFSPEED:
		/* the firmware chooses the rate; report the link as up/down */
		*val = (ic->ic_state == IEEE80211_S_RUN) ? 54000000ULL : 0;
		break;
	case MAC_STAT_IPACKETS:
		*val = sc->sc_ipackets;
		break;
	case MAC_STAT_OPACKETS:
		*val = sc->sc_opackets;
		break;
	case MAC_STAT_RBYTES:
		*val = sc->sc_rbytes;
		break;
	case MAC_STAT_OBYTES:
		*val = sc->sc_obytes;
		break;
	case MAC_STAT_IERRORS:
		*val = sc->sc_ierrors;
		break;
	case MAC_STAT_OERRORS:
		*val = sc->sc_oerrors;
		break;
	case MAC_STAT_NORCVBUF:
		*val = sc->sc_norcvbuf;
		break;
	case MAC_STAT_NOXMTBUF:
		*val = sc->sc_noxmtbuf;
		break;
	case WIFI_STAT_TX_FRAGS:
	case WIFI_STAT_MCAST_TX:
	case WIFI_STAT_TX_FAILED:
	case WIFI_STAT_TX_RETRANS:
	case WIFI_STAT_RTS_SUCCESS:
	case WIFI_STAT_RTS_FAILURE:
	case WIFI_STAT_ACK_FAILURE:
	case WIFI_STAT_RX_FRAGS:
	case WIFI_STAT_MCAST_RX:
	case WIFI_STAT_FCS_ERRORS:
	case WIFI_STAT_WEP_ERRORS:
	case WIFI_STAT_RX_DUPS:
		return (ieee80211_stat(ic, stat, val));
	default:
		return (ENOTSUP);
	}
	return (0);
}

static int
bwfm_m_start(void *arg)
{
	struct bwfm_softc *sc = arg;
	int err;

	if ((err = bwfm_init(sc)) != 0)
		return (err);
	ieee80211_new_state(&sc->sc_ic, IEEE80211_S_INIT, -1);
	return (0);
}

static void
bwfm_m_stop(void *arg)
{
	struct bwfm_softc *sc = arg;

	if (sc->sc_running)
		bwfm_stop(sc);
}

/* filters go to the firmware from the task (they wait for the dongle) */
static void
bwfm_iff_cb(struct bwfm_softc *sc, void *arg)
{
	if (sc->sc_running)
		bwfm_iff(sc);
}

static void
bwfm_unicst_cb(struct bwfm_softc *sc, void *arg)
{
	if (sc->sc_running) {
		(void) bwfm_fwvar_var_set_data(sc, "cur_etheraddr",
		    sc->sc_ic.ic_macaddr, IEEE80211_ADDR_LEN);
	}
}

static int
bwfm_m_promisc(void *arg, boolean_t on)
{
	struct bwfm_softc *sc = arg;

	sc->sc_promisc = on;
	bwfm_do_async(sc, bwfm_iff_cb, NULL, 0);
	return (0);
}

static int
bwfm_m_multicst(void *arg, boolean_t add, const uint8_t *addr)
{
	struct bwfm_softc *sc = arg;
	int i, n;

	mutex_enter(&sc->sc_cmd_mtx);
	n = MIN(sc->sc_nmcast, BWFM_MCAST_MAX);
	if (add) {
		if (sc->sc_nmcast < BWFM_MCAST_MAX)
			bcopy(addr, sc->sc_mcast[n], ETHER_ADDR_LEN);
		sc->sc_nmcast++;
	} else {
		for (i = 0; i < n; i++) {
			if (bcmp(sc->sc_mcast[i], addr, ETHER_ADDR_LEN) == 0)
				break;
		}
		if (i < n) {
			bcopy(sc->sc_mcast[n - 1], sc->sc_mcast[i],
			    ETHER_ADDR_LEN);
		}
		if (sc->sc_nmcast > 0)
			sc->sc_nmcast--;
	}
	mutex_exit(&sc->sc_cmd_mtx);
	bwfm_do_async(sc, bwfm_iff_cb, NULL, 0);
	return (0);
}

static int
bwfm_m_unicst(void *arg, const uint8_t *addr)
{
	struct bwfm_softc *sc = arg;

	IEEE80211_ADDR_COPY(sc->sc_ic.ic_macaddr, addr);
	bwfm_do_async(sc, bwfm_unicst_cb, NULL, 0);
	return (0);
}

/* 802.11 from mac_wifi -> an Ethernet frame in a DMA buffer */
static struct mbuf *
bwfm_tx_mbuf(mblk_t *mp)
{
	uint8_t fbuf[IEEE80211_MTU + 64], *f = fbuf;
	struct mbuf *m;
	size_t len = msgsize(mp);
	int elen;

	if (len > sizeof (fbuf))
		return (NULL);
	if (mp->b_cont == NULL) {
		f = mp->b_rptr;
	} else {
		mblk_t *bp;
		size_t off = 0;

		for (bp = mp; bp != NULL; bp = bp->b_cont) {
			bcopy(bp->b_rptr, fbuf + off, MBLKL(bp));
			off += MBLKL(bp);
		}
	}
	if ((m = MCLGETL(NULL, M_DONTWAIT, MSGBUF_MAX_PKT_SIZE)) ==
	    NULL)
		return (NULL);
	elen = bwfm_wifi_to_eth(f, len, mtod(m, uint8_t *),
	    MSGBUF_MAX_PKT_SIZE);
	if (elen < (int)ETHER_HDR_LEN) {
		m_freem(m);
		return (NULL);
	}
	m->m_len = m->m_pkthdr.len = elen;
	return (m);
}

static mblk_t *
bwfm_m_tx(void *arg, mblk_t *mp)
{
	struct bwfm_softc *sc = arg;
	ieee80211com_t *ic = &sc->sc_ic;
	struct mbuf *m;
	mblk_t *next;

	if (ic->ic_state != IEEE80211_S_RUN || !sc->sc_running) {
		while (mp != NULL) {
			next = mp->b_next;
			freemsg(mp);
			mp = next;
		}
		return (NULL);
	}

	while (mp != NULL) {
		next = mp->b_next;
		mp->b_next = NULL;

		if ((m = bwfm_tx_mbuf(mp)) == NULL) {
			sc->sc_oerrors++;
			freemsg(mp);
			mp = next;
			continue;
		}

		mutex_enter(&sc->sc_mtx);
		if (sc->sc_bus_ops->bs_txcheck(sc)) {
			sc->sc_tx_blocked = 1;
			sc->sc_noxmtbuf++;
			mutex_exit(&sc->sc_mtx);
			m_freem(m);
			mp->b_next = next;
			return (mp);
		}
		if (sc->sc_bus_ops->bs_txdata(sc, m) != 0) {
			mutex_exit(&sc->sc_mtx);
			m_freem(m);
			sc->sc_oerrors++;
		} else {
			sc->sc_opackets++;
			sc->sc_obytes += m->m_len;
			mutex_exit(&sc->sc_mtx);
		}
		freemsg(mp);
		mp = next;
	}
	return (NULL);
}

void
bwfm_tx_update(struct bwfm_softc *sc)
{
	if (sc->sc_mh != NULL && sc->sc_tx_blocked) {
		sc->sc_tx_blocked = 0;
		mac_tx_update(sc->sc_mh);
	}
}

/* Ethernet frames from the dongle -> 802.11 data frames for mac_wifi */
void
bwfm_mac_rx(struct bwfm_softc *sc, struct mbuf_list *ml)
{
	ieee80211com_t *ic = &sc->sc_ic;
	mblk_t *head = NULL, **tailp = &head, *mp;
	struct mbuf *m;
	int n;

	while ((m = ml_dequeue(ml)) != NULL) {
		if (sc->sc_mh == NULL || ic->ic_state != IEEE80211_S_RUN) {
			m_freem(m);
			continue;
		}
		mp = allocb(m->m_len + BWFM_WIFI_HDR_EXTRA, BPRI_MED);
		if (mp == NULL) {
			sc->sc_norcvbuf++;
			m_freem(m);
			continue;
		}
		n = bwfm_eth_to_wifi(mtod(m, uint8_t *), m->m_len,
		    ic->ic_bss->in_bssid, mp->b_wptr,
		    m->m_len + BWFM_WIFI_HDR_EXTRA);
		m_freem(m);
		if (n < 0) {
			sc->sc_ierrors++;
			freemsg(mp);
			continue;
		}
		mp->b_wptr += n;
		sc->sc_ipackets++;
		sc->sc_rbytes += n;
		*tailp = mp;
		tailp = &mp->b_next;
	}
	if (head != NULL)
		mac_rx(sc->sc_mh, NULL, head);
}

int
bwfm_classify(struct mbuf *m)
{
	return (bwfm_frame_prio(mtod(m, uint8_t *), m->m_len));
}

mblk_t *
bwfm_scan_beacon(struct bwfm_softc *sc, const uint8_t *bss, size_t len,
    int *rssi)
{
	mblk_t *mp;
	int n;

	if (len < sizeof (struct bwfm_bss_info))
		return (NULL);
	mp = allocb(BWFM_BEACON_HDR + len, BPRI_MED);
	if (mp == NULL)
		return (NULL);
	n = bwfm_bss_to_beacon(bss, len, mp->b_wptr, BWFM_BEACON_HDR + len,
	    rssi);
	if (n < 0) {
		freemsg(mp);
		return (NULL);
	}
	mp->b_wptr += n;
	return (mp);
}

/*
 * After net80211 changed something that needs the firmware to act
 * (ENETRESET: ESSID, keys, mode), reconnect as other illumos Wi-Fi
 * drivers do: a scan, which joins the desired network at its end.
 */
static void
bwfm_reconnect(struct bwfm_softc *sc)
{
	ieee80211com_t *ic = &sc->sc_ic;

	if (sc->sc_running && ic->ic_des_esslen != 0)
		ieee80211_new_state(ic, IEEE80211_S_SCAN, -1);
}

static void
bwfm_m_ioctl(void *arg, queue_t *wq, mblk_t *mp)
{
	struct bwfm_softc *sc = arg;

	if (ieee80211_ioctl(&sc->sc_ic, wq, mp) == ENETRESET)
		bwfm_reconnect(sc);
}

static int
bwfm_m_setprop(void *arg, const char *name, mac_prop_id_t id, uint_t len,
    const void *val)
{
	struct bwfm_softc *sc = arg;
	int err;

	err = ieee80211_setprop(&sc->sc_ic, name, id, len, val);
	if (err == ENETRESET) {
		bwfm_reconnect(sc);
		err = 0;
	}
	return (err);
}

static int
bwfm_m_getprop(void *arg, const char *name, mac_prop_id_t id, uint_t len,
    void *val)
{
	struct bwfm_softc *sc = arg;

	return (ieee80211_getprop(&sc->sc_ic, name, id, len, val));
}

static void
bwfm_m_propinfo(void *arg, const char *name, mac_prop_id_t id,
    mac_prop_info_handle_t prh)
{
	struct bwfm_softc *sc = arg;

	ieee80211_propinfo(&sc->sc_ic, name, id, prh);
}

/*
 * dev_ops
 */
static int
bwfm_ddi_attach(dev_info_t *dip, ddi_attach_cmd_t cmd)
{
	if (cmd != DDI_ATTACH)
		return (DDI_FAILURE);	/* no suspend/resume yet */
	if (bwfm_pci_attach(dip) != 0)
		return (DDI_FAILURE);
	ddi_report_dev(dip);
	return (DDI_SUCCESS);
}

static int
bwfm_ddi_detach(dev_info_t *dip, ddi_detach_cmd_t cmd)
{
	if (cmd != DDI_DETACH)
		return (DDI_FAILURE);
	if (bwfm_pci_detach(dip) != 0)
		return (DDI_FAILURE);
	ddi_prop_remove_all(dip);
	return (DDI_SUCCESS);
}

static int
bwfm_ddi_quiesce(dev_info_t *dip)
{
	return (bwfm_pci_quiesce(dip) == 0 ? DDI_SUCCESS : DDI_FAILURE);
}

DDI_DEFINE_STREAM_OPS(bwfm_dev_ops, nulldev, nulldev, bwfm_ddi_attach,
    bwfm_ddi_detach, nodev, NULL, D_MP, NULL, bwfm_ddi_quiesce);

static struct modldrv bwfm_modldrv = {
	&mod_driverops,
	"Broadcom FullMAC PCIe Wi-Fi",
	&bwfm_dev_ops
};

static struct modlinkage bwfm_modlinkage = {
	MODREV_1, { &bwfm_modldrv, NULL }
};

int
_init(void)
{
	int rv;

	mutex_init(&bwfm_dma_lock, NULL, MUTEX_DRIVER, NULL);
	mac_init_ops(&bwfm_dev_ops, "bwfm");
	if ((rv = mod_install(&bwfm_modlinkage)) != 0) {
		mac_fini_ops(&bwfm_dev_ops);
		mutex_destroy(&bwfm_dma_lock);
	}
	return (rv);
}

int
_fini(void)
{
	int rv;

	if ((rv = mod_remove(&bwfm_modlinkage)) == 0) {
		mac_fini_ops(&bwfm_dev_ops);
		mutex_destroy(&bwfm_dma_lock);
	}
	return (rv);
}

int
_info(struct modinfo *mip)
{
	return (mod_info(&bwfm_modlinkage, mip));
}
