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
 * Userland test of the msgbuf ring code of the patched if_bwfm_pci.c,
 * compiled here as it is (BWFM_RING_TEST_SRC) on files/test/bwfm_compat.h:
 * the dongle's TCM, registers and DMA memory are host memory, and the
 * test plays the dongle.  Covered: ring set-up in TCM, the write side
 * (reserve, wrap, cancel, multi, commit + doorbell), the read side
 * (avail, wrap, commit, batches of 48), index words in TCM and in host
 * DMA memory, packet ids, ioctl completion, rx/event length bounds, and
 * a flowring from creation to the first TX_POST.
 */

#include BWFM_RING_TEST_SRC

/* the test's own memory is plain libc */
#undef	malloc
#undef	free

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

/*
 * The simulated machine
 */
uint32_t test_pci_config[64];
static uint8_t *tcm, *regs;
static int doorbells;

#define	TCM_SIZE	(1024 * 1024)

void
test_reg_write4(caddr_t h, size_t o, uint32_t v)
{
	*(volatile uint32_t *)(h + o) = v;
	if (h == (caddr_t)regs &&
	    (o == BWFM_PCI_PCIE2REG_H2D_MAILBOX_0 ||
	    o == BWFM_PCI_64_PCIE2REG_H2D_MAILBOX_0))
		doorbells++;
}

static uint16_t
tcm16(uint32_t a)
{
	return (*(uint16_t *)(tcm + a));
}

static uint32_t
tcm32(uint32_t a)
{
	return (*(uint32_t *)(tcm + a));
}

static void
set_tcm16(uint32_t a, uint16_t v)
{
	*(uint16_t *)(tcm + a) = v;
}

/* DMA and mbufs: host memory, the device address is the host address */
bwfm_dmamem_t *
bwfm_dmamem_alloc(dev_info_t *dip, size_t size, size_t align)
{
	bwfm_dmamem_t *bdm = calloc(1, sizeof (*bdm));

	bdm->bdm_kva = calloc(1, size);
	bdm->bdm_size = size;
	bdm->bdm_dva = (uintptr_t)bdm->bdm_kva;
	bdm->bdm_map = &bdm->bdm_mapstore;
	bdm->bdm_map->dm_mapsize = size;
	bdm->bdm_map->dm_segs[0].ds_addr = bdm->bdm_dva;
	return (bdm);
}

void
bwfm_dmamem_free(bwfm_dmamem_t *bdm)
{
	if (bdm != NULL) {
		free(bdm->bdm_kva);
		free(bdm);
	}
}

static int mbufs_out;

struct mbuf *
MCLGETL(struct mbuf *m0, int how, unsigned len)
{
	struct mbuf *m = calloc(1, sizeof (*m));
	struct bwfm_mbuf_buf *b = calloc(1, sizeof (*b));

	b->mb_size = len <= 2048 ? 2048 : 8192;
	b->mb_kva = calloc(1, b->mb_size);
	m->m_buf = b;
	m->m_data = b->mb_kva;
	mbufs_out++;
	return (m);
}

void
m_freem(struct mbuf *m)
{
	if (m == NULL)
		return;
	free(m->m_buf->mb_kva);
	free(m->m_buf);
	free(m);
	mbufs_out--;
}

void
m_adj(struct mbuf *m, int n)
{
	m->m_data += n;
	m->m_len -= n;
	m->m_pkthdr.len = m->m_len;
}

void
m_copydata(struct mbuf *m, int off, int len, void *buf)
{
	memcpy(buf, m->m_data + off, len);
}

int
m_defrag(struct mbuf *m, int how)
{
	return (0);
}

unsigned
bwfm_mbuf_avail(struct mbuf *m)
{
	return (m->m_buf->mb_size - (m->m_data - m->m_buf->mb_kva));
}

int
bus_dmamap_create(bus_dma_tag_t t, bus_size_t s, int n, bus_size_t m,
    bus_size_t b, int f, bus_dmamap_t *mapp)
{
	*mapp = calloc(1, sizeof (**mapp));
	return (0);
}

void
bus_dmamap_destroy(bus_dma_tag_t t, bus_dmamap_t map)
{
	free(map);
}

int
bus_dmamap_load_mbuf(bus_dma_tag_t t, bus_dmamap_t map, struct mbuf *m,
    int f)
{
	map->dm_nsegs = 1;
	map->dm_mapsize = m->m_len;
	map->dm_segs[0].ds_addr = (uintptr_t)m->m_data;
	return (0);
}

void
bus_dmamap_unload(bus_dma_tag_t t, bus_dmamap_t map)
{
	map->dm_nsegs = 0;
}

void
bus_dmamap_sync(bus_dma_tag_t t, bus_dmamap_t map, bus_size_t o,
    bus_size_t l, int ops)
{
}

/*
 * What if_bwfm_pci.c calls outside itself
 */
static struct bwfm_core test_cores[2] = {
	{ BWFM_AGENT_CORE_CHIPCOMMON, 50, 0x18000000, 0x18100000 },
	{ BWFM_AGENT_CORE_PCIE2, 24, 0x18003000, 0x18103000 },
};
static struct mbuf *rx_frames[64];
static int nrx_frames, nrx_events, async_calls;
static struct bwfm_cmd_flowring_create async_flow;

struct bwfm_core *
bwfm_chip_get_core(struct bwfm_softc *sc, int id)
{
	return (id == BWFM_AGENT_CORE_PCIE2 ? &test_cores[1] :
	    id == BWFM_AGENT_CORE_CHIPCOMMON ? &test_cores[0] : NULL);
}

void
bwfm_rx(struct bwfm_softc *sc, struct mbuf *m, struct mbuf_list *ml,
    enum bwfm_rx_type t)
{
	if (t == BWFM_RX_FW_EVENT)
		nrx_events++;
	if (nrx_frames < 64)
		rx_frames[nrx_frames++] = m;
	else
		m_freem(m);
}

void
bwfm_do_async(struct bwfm_softc *sc, void (*cb)(struct bwfm_softc *, void *),
    void *arg, int len)
{
	async_calls++;
	if (cb == bwfm_pci_flowring_create_cb)
		memcpy(&async_flow, arg, sizeof (async_flow));
}

int bwfm_classify(struct mbuf *m) { return (0); }
int bwfm_chip_attach(struct bwfm_softc *sc) { return (1); }
void bwfm_chip_detach(struct bwfm_softc *sc) { }
int bwfm_chip_set_active(struct bwfm_softc *sc, uint32_t v) { return (0); }
void bwfm_attach(struct bwfm_softc *sc) { }
int bwfm_preinit(struct bwfm_softc *sc) { return (1); }
int bwfm_detach(struct bwfm_softc *sc, int f) { return (0); }
int bwfm_loadfirmware(struct bwfm_softc *sc, const char *c, const char *b,
    u_char **u, size_t *s, u_char **n, size_t *ns, size_t *nl)
	{ return (1); }
int bwfm_nvram_convert(int node, u_char **b, size_t *s, size_t *n)
	{ return (1); }
void bwfm_mac_rx(struct bwfm_softc *sc, struct mbuf_list *ml) { }
void bwfm_tx_update(struct bwfm_softc *sc) { }
int bwfm_illumos_pci_setup(dev_info_t *d, ddi_acc_handle_t *a,
    bus_space_tag_t *b, bus_space_handle_t *c, bus_size_t *e,
    bus_space_tag_t *f, bus_space_handle_t *g, bus_size_t *h)
	{ return (-1); }
void bwfm_illumos_pci_teardown(ddi_acc_handle_t *a, bus_space_tag_t *b,
    bus_space_tag_t *c) { }
void bwfm_illumos_pci_master(ddi_acc_handle_t h) { }
void
bwfm_illumos_pci_state(ddi_acc_handle_t h, uint16_t *c, uint16_t *m)
{
	*c = *m = 0;
}
int bwfm_illumos_intr_setup(dev_info_t *d, uint_t (*f)(caddr_t, caddr_t),
    caddr_t a, ddi_intr_handle_t *h, uint_t *p, int *c) { return (-1); }
int bwfm_illumos_intr_enable(ddi_intr_handle_t h, int c) { return (0); }
int bwfm_illumos_intr_disable(ddi_intr_handle_t h, int c) { return (0); }
void bwfm_illumos_intr_teardown(ddi_intr_handle_t h, int c) { }
void bwfm_illumos_board_type(dev_info_t *d, char *a, size_t b, char *c,
    size_t e) { }
void bwfm_illumos_props(dev_info_t *d, struct bwfm_softc *sc) { }
int bwfm_illumos_mac_attach(struct bwfm_softc *sc) { return (-1); }
int bwfm_illumos_mac_detach(struct bwfm_softc *sc) { return (0); }
int loadfirmware(const char *n, u_char **b, size_t *s) { return (ENOENT); }
const char *ddi_driver_name(dev_info_t *d) { return ("bwfm"); }
int ddi_get_instance(dev_info_t *d) { return (0); }
void ddi_set_driver_private(dev_info_t *d, void *p) { }
void *ddi_get_driver_private(dev_info_t *d) { return (NULL); }
int
ddi_prop_get_int(int a, dev_info_t *d, int f, char *n, int def)
{
	return (def);
}

/*
 * The tests
 */
static struct bwfm_pci_softc *
mk_softc(int dma_idx_sz)
{
	struct bwfm_pci_softc *sc = calloc(1, sizeof (*sc));
	int i;

	memset(tcm, 0, TCM_SIZE);
	sc->sc_tcm_ioh = (caddr_t)tcm;
	sc->sc_tcm_ios = TCM_SIZE;
	sc->sc_reg_ioh = (caddr_t)regs;
	sc->sc_pcie_ioh = (caddr_t)regs;	/* window (rev < 64) */
	mutex_init(&sc->sc_sc.sc_mtx, NULL, MUTEX_DRIVER, NULL);
	cv_init(&sc->sc_sc.sc_ioctl_cv, NULL, CV_DRIVER, NULL);
	TAILQ_INIT(&sc->sc_ioctlq);
	sc->sc_sc.sc_ic.ic_opmode = IEEE80211_M_STA;
	sc->sc_dma_idx_sz = dma_idx_sz;
	if (dma_idx_sz)
		sc->sc_dma_idx_buf = bwfm_pci_dmamem_alloc(sc, 256, 8);

	sc->sc_rx_pkts.npkt = 16;
	sc->sc_rx_pkts.pkts = calloc(16, sizeof (struct bwfm_pci_buf));
	sc->sc_ioctl_pkts.npkt = 4;
	sc->sc_ioctl_pkts.pkts = calloc(4, sizeof (struct bwfm_pci_buf));
	sc->sc_tx_pkts.npkt = 8;
	sc->sc_tx_pkts.pkts = calloc(8, sizeof (struct bwfm_pci_buf));
	for (i = 0; i < 16; i++)
		bus_dmamap_create(NULL, 0, 1, 0, 0, 0,
		    &sc->sc_rx_pkts.pkts[i].bb_map);
	for (i = 0; i < 4; i++)
		bus_dmamap_create(NULL, 0, 1, 0, 0, 0,
		    &sc->sc_ioctl_pkts.pkts[i].bb_map);
	for (i = 0; i < 8; i++)
		bus_dmamap_create(NULL, 0, 1, 0, 0, 0,
		    &sc->sc_tx_pkts.pkts[i].bb_map);
	return (sc);
}

/* index words: h2d write at 0x100, h2d read 0x200, d2h write 0x300 ... */
#define	H2D_W	0x100
#define	H2D_R	0x200
#define	D2H_W	0x300
#define	D2H_R	0x400
#define	RINGMEM	0x1000

static void
test_setup_and_write(void)
{
	struct bwfm_pci_softc *sc = mk_softc(0);
	struct bwfm_pci_msgring *r = &sc->sc_ctrl_submit;
	uint32_t ringmem = RINGMEM;
	int n, avail;
	void *p, *first;

	CHECK(bwfm_pci_setup_ring(sc, r, 64, 40, H2D_W, H2D_R, 0, 4,
	    &ringmem) == 0, "setup");
	CHECK(ringmem == RINGMEM + BWFM_RING_MEM_SZ, "ringmem advanced");
	CHECK(tcm32(RINGMEM + BWFM_RING_MEM_BASE_ADDR_LOW) ==
	    (uint32_t)BWFM_PCI_DMA_DVA(r->ring), "ring address low");
	CHECK(tcm32(RINGMEM + BWFM_RING_MEM_BASE_ADDR_HIGH) ==
	    (uint32_t)(BWFM_PCI_DMA_DVA(r->ring) >> 32), "ring address high");
	CHECK(tcm16(RINGMEM + BWFM_RING_MAX_ITEM) == 64, "max items");
	CHECK(tcm16(RINGMEM + BWFM_RING_LEN_ITEMS) == 40, "item size");

	/* an empty ring takes nitem - 1 entries */
	first = bwfm_pci_ring_write_reserve(sc, r);
	CHECK(first == BWFM_PCI_DMA_KVA(r->ring), "first slot");
	for (n = 1; bwfm_pci_ring_write_reserve(sc, r) != NULL; n++)
		;
	CHECK(n == 63, "reserved %d, want 63", n);
	CHECK(r->w_ptr == 63, "w_ptr %u", r->w_ptr);

	doorbells = 0;
	bwfm_pci_ring_write_commit(sc, r);
	CHECK(tcm16(H2D_W) == 63, "w index in TCM %u", tcm16(H2D_W));
	CHECK(doorbells == 1, "doorbell %d", doorbells);

	/* the dongle consumed 10: 10 more fit, wrapping at 64 */
	set_tcm16(H2D_R, 10);
	for (n = 0; (p = bwfm_pci_ring_write_reserve(sc, r)) != NULL; n++)
		;
	CHECK(n == 10 && r->w_ptr == 9, "after wrap: %d, w_ptr %u", n,
	    r->w_ptr);

	/* cancel across the wrap */
	r->w_ptr = 0;
	bwfm_pci_ring_write_cancel(sc, r, 1);
	CHECK(r->w_ptr == 63, "cancel at 0 -> %u", r->w_ptr);
	bwfm_pci_ring_write_cancel(sc, r, 1);
	CHECK(r->w_ptr == 62, "cancel -> %u", r->w_ptr);

	/* multi: bounded by the space and by the end of the ring */
	set_tcm16(H2D_R, 30);
	r->w_ptr = 60;
	p = bwfm_pci_ring_write_reserve_multi(sc, r, 100, &avail);
	CHECK(p != NULL && avail == 4 && r->w_ptr == 0,
	    "multi to the end: %d, w_ptr %u", avail, r->w_ptr);
	p = bwfm_pci_ring_write_reserve_multi(sc, r, 100, &avail);
	CHECK(p != NULL && avail == 29 && r->w_ptr == 29,
	    "multi after wrap: %d, w_ptr %u", avail, r->w_ptr);
	CHECK(bwfm_pci_ring_write_reserve_multi(sc, r, 1, &avail) == NULL,
	    "full ring");
}

static void
test_read_side(int dma_idx)
{
	struct bwfm_pci_softc *sc = mk_softc(dma_idx);
	struct bwfm_pci_msgring *r = &sc->sc_ctrl_complete;
	uint32_t ringmem = RINGMEM, w_base, r_base;
	uint16_t *idx = NULL;
	void *p;
	int avail;

	if (dma_idx) {
		/* index words in host memory, as the dongle's flags ask */
		w_base = 0x10;
		r_base = 0x40;
		idx = BWFM_PCI_DMA_KVA(sc->sc_dma_idx_buf);
	} else {
		w_base = D2H_W;
		r_base = D2H_R;
	}
	CHECK(bwfm_pci_setup_ring(sc, r, 64, 24, w_base, r_base, 0,
	    dma_idx ? 2 : 4, &ringmem) == 0, "setup");

#define	SET_W(v)	(dma_idx ? (void)(idx[w_base / 2] = (v)) : \
	set_tcm16(w_base, (v)))
#define	GET_R()		(dma_idx ? idx[r_base / 2] : tcm16(r_base))

	CHECK(bwfm_pci_ring_read_avail(sc, r, &avail) == NULL && avail == 0,
	    "empty");
	SET_W(5);
	p = bwfm_pci_ring_read_avail(sc, r, &avail);
	CHECK(p == BWFM_PCI_DMA_KVA(r->ring) && avail == 5, "5 avail: %d",
	    avail);
	bwfm_pci_ring_read_commit(sc, r, 5);
	CHECK(GET_R() == 5, "r index %u", GET_R());

	/* the dongle wrapped: first up to the end of the ring */
	SET_W(2);
	p = bwfm_pci_ring_read_avail(sc, r, &avail);
	CHECK(avail == 59 && p == (char *)BWFM_PCI_DMA_KVA(r->ring) + 5 * 24,
	    "to the end: %d", avail);
	bwfm_pci_ring_read_commit(sc, r, 59);
	CHECK(r->r_ptr == 0 && GET_R() == 0, "r_ptr wrapped to 0");
	p = bwfm_pci_ring_read_avail(sc, r, &avail);
	CHECK(avail == 2, "then the rest: %d", avail);
#undef	SET_W
#undef	GET_R
}

/* D2H mailbox completions: each one wakes the condvar once */
static void
put_d2h_mb(void *slot)
{
	struct msgbuf_d2h_mailbox_data *d = slot;

	memset(d, 0, 24);
	d->msg.msgtype = MSGBUF_TYPE_D2H_MAILBOX_DATA;
	d->data = BWFM_PCI_D2H_DEV_D3_ACK;
}

static void
test_ring_rx_batches(void)
{
	struct bwfm_pci_softc *sc = mk_softc(0);
	struct bwfm_pci_msgring *r = &sc->sc_ctrl_complete;
	struct mbuf_list ml = MBUF_LIST_INITIALIZER();
	uint32_t ringmem = RINGMEM;
	char *base;
	int i;

	(void) bwfm_pci_setup_ring(sc, r, 64, 24, D2H_W, D2H_R, 0, 4,
	    &ringmem);
	base = BWFM_PCI_DMA_KVA(r->ring);

	/* 60 messages from 10 on, wrapping: 54 to the end, 6 after */
	r->r_ptr = 10;
	set_tcm16(D2H_R, 10);
	for (i = 0; i < 60; i++)
		put_d2h_mb(base + ((10 + i) % 64) * 24);
	set_tcm16(D2H_W, (10 + 60) % 64);

	sc->sc_sc.sc_ioctl_cv.waiters = 0;
	mutex_enter(&sc->sc_sc.sc_mtx);
	bwfm_pci_ring_rx(sc, r, &ml);
	mutex_exit(&sc->sc_sc.sc_mtx);
	CHECK(sc->sc_sc.sc_ioctl_cv.waiters == 60, "handled %d of 60",
	    sc->sc_sc.sc_ioctl_cv.waiters);
	CHECK(r->r_ptr == 6 && tcm16(D2H_R) == 6, "r_ptr %u", r->r_ptr);
}

static void
test_pktids(void)
{
	struct bwfm_pci_softc *sc = mk_softc(0);
	struct mbuf *m[5];
	uint32_t id[5];
	paddr_t pa;
	int i;

	for (i = 0; i < 4; i++) {
		m[i] = MCLGETL(NULL, M_DONTWAIT, 100);
		m[i]->m_len = 100;
		CHECK(bwfm_pci_pktid_new(sc, &sc->sc_ioctl_pkts, m[i], &id[i],
		    &pa) == 0, "pktid %d", i);
		CHECK(pa == (uintptr_t)m[i]->m_data, "address %d", i);
	}
	CHECK(bwfm_pci_pktid_avail(sc, &sc->sc_ioctl_pkts) == ENOBUFS,
	    "exhausted");
	m[4] = MCLGETL(NULL, M_DONTWAIT, 100);
	CHECK(bwfm_pci_pktid_new(sc, &sc->sc_ioctl_pkts, m[4], &id[4], &pa) ==
	    ENOBUFS, "fifth id");
	CHECK(bwfm_pci_pktid_free(sc, &sc->sc_ioctl_pkts, id[2]) == m[2],
	    "free returns the mbuf");
	CHECK(bwfm_pci_pktid_free(sc, &sc->sc_ioctl_pkts, id[2]) == NULL,
	    "double free");
	CHECK(bwfm_pci_pktid_free(sc, &sc->sc_ioctl_pkts, 99) == NULL,
	    "id out of range");
	CHECK(bwfm_pci_pktid_avail(sc, &sc->sc_ioctl_pkts) == 0, "one free");
	CHECK(bwfm_pci_pktid_new(sc, &sc->sc_ioctl_pkts, m[4], &id[4],
	    &pa) == 0 && id[4] == id[2], "slot reused");
}

/* a control ring for the refills msg_rx makes after each completion */
static void
setup_ctrl_rings(struct bwfm_pci_softc *sc)
{
	uint32_t ringmem = RINGMEM;

	(void) bwfm_pci_setup_ring(sc, &sc->sc_ctrl_submit, 64, 40, H2D_W,
	    H2D_R, 0, 4, &ringmem);
	(void) bwfm_pci_setup_ring(sc, &sc->sc_rxpost_submit, 64, 32, H2D_W,
	    H2D_R, 1, 4, &ringmem);
	sc->sc_max_rxbufpost = 4;
	if_rxr_init(&sc->sc_rxbuf_ring, 4, 4);
	if_rxr_init(&sc->sc_ioctl_ring, 2, 2);
	if_rxr_init(&sc->sc_event_ring, 2, 2);
}

static void
test_ioctl_completion(void)
{
	struct bwfm_pci_softc *sc = mk_softc(0);
	struct mbuf_list ml = MBUF_LIST_INITIALIZER();
	struct msgbuf_ioctl_resp_hdr resp;
	struct bwfm_pci_ioctl ctl;
	struct mbuf *m;
	uint32_t pktid;
	paddr_t pa;

	setup_ctrl_rings(sc);
	m = MCLGETL(NULL, M_DONTWAIT, MSGBUF_MAX_CTL_PKT_SIZE);
	m->m_len = MSGBUF_MAX_CTL_PKT_SIZE;
	(void) bwfm_pci_pktid_new(sc, &sc->sc_rx_pkts, m, &pktid, &pa);

	memset(&ctl, 0, sizeof (ctl));
	ctl.transid = 7;
	TAILQ_INSERT_TAIL(&sc->sc_ioctlq, &ctl, next);

	memset(&resp, 0, sizeof (resp));
	resp.msg.msgtype = MSGBUF_TYPE_IOCTL_CMPLT;
	resp.msg.request_id = pktid;
	resp.trans_id = 7;
	resp.resp_len = 12;
	sc->sc_sc.sc_ioctl_cv.waiters = 0;
	mutex_enter(&sc->sc_sc.sc_mtx);
	bwfm_pci_msg_rx(sc, &resp, &ml);
	mutex_exit(&sc->sc_sc.sc_mtx);

	CHECK(ctl.done == 1 && ctl.m == m && ctl.retlen == 12 &&
	    ctl.status == 0, "ioctl completed");
	CHECK(sc->sc_sc.sc_ioctl_cv.waiters == 1, "waiter woken");
	/* the refill posted rx buffers and ioctl/event buffers */
	CHECK(sc->sc_rxpost_submit.w_ptr == 4, "rx posts %u",
	    sc->sc_rxpost_submit.w_ptr);
	CHECK(sc->sc_ctrl_submit.w_ptr == 4, "ioctl+event posts %u",
	    sc->sc_ctrl_submit.w_ptr);

	/* a response nobody waits for is freed, not leaked */
	m = MCLGETL(NULL, M_DONTWAIT, MSGBUF_MAX_CTL_PKT_SIZE);
	m->m_len = 100;
	(void) bwfm_pci_pktid_free(sc, &sc->sc_rx_pkts, 0);
	(void) bwfm_pci_pktid_new(sc, &sc->sc_rx_pkts, m, &pktid, &pa);
	resp.msg.request_id = pktid;
	resp.trans_id = 99;
	mutex_enter(&sc->sc_sc.sc_mtx);
	bwfm_pci_msg_rx(sc, &resp, &ml);
	mutex_exit(&sc->sc_sc.sc_mtx);
	CHECK(sc->sc_rx_pkts.pkts[pktid].bb_m == NULL ||
	    sc->sc_rx_pkts.pkts[pktid].bb_m != m, "unclaimed response freed");
}

static void
test_rx_bounds(void)
{
	struct bwfm_pci_softc *sc = mk_softc(0);
	struct mbuf_list ml = MBUF_LIST_INITIALIZER();
	struct msgbuf_rx_complete rx;
	struct msgbuf_rx_event ev;
	struct mbuf *m;
	uint32_t pktid;
	paddr_t pa;

	setup_ctrl_rings(sc);
	sc->sc_rx_dataoffset = 8;

	/* a length beyond the buffer is cut to the buffer */
	m = MCLGETL(NULL, M_DONTWAIT, MSGBUF_MAX_PKT_SIZE);
	m->m_len = MSGBUF_MAX_PKT_SIZE;
	(void) bwfm_pci_pktid_new(sc, &sc->sc_rx_pkts, m, &pktid, &pa);
	memset(&rx, 0, sizeof (rx));
	rx.msg.msgtype = MSGBUF_TYPE_RX_CMPLT;
	rx.msg.request_id = pktid;
	rx.data_len = 4000;
	nrx_frames = 0;
	mutex_enter(&sc->sc_sc.sc_mtx);
	bwfm_pci_msg_rx(sc, &rx, &ml);
	mutex_exit(&sc->sc_sc.sc_mtx);
	CHECK(nrx_frames == 1 && rx_frames[0] == m, "frame delivered");
	CHECK(m->m_len == MSGBUF_MAX_PKT_SIZE - 8, "clamped to %d",
	    m->m_len);
	CHECK(m->m_data == m->m_buf->mb_kva + 8, "rx_dataoffset applied");

	/* the message's own data offset wins over rx_dataoffset */
	m = MCLGETL(NULL, M_DONTWAIT, MSGBUF_MAX_PKT_SIZE);
	m->m_len = MSGBUF_MAX_PKT_SIZE;
	(void) bwfm_pci_pktid_new(sc, &sc->sc_rx_pkts, m, &pktid, &pa);
	rx.msg.request_id = pktid;
	rx.data_len = 60;
	rx.data_offset = 2;
	mutex_enter(&sc->sc_sc.sc_mtx);
	bwfm_pci_msg_rx(sc, &rx, &ml);
	mutex_exit(&sc->sc_sc.sc_mtx);
	CHECK(nrx_frames == 2 && m->m_len == 60 &&
	    m->m_data == m->m_buf->mb_kva + 2, "data offset");

	/* events are bounded the same way */
	m = MCLGETL(NULL, M_DONTWAIT, MSGBUF_MAX_CTL_PKT_SIZE);
	m->m_len = MSGBUF_MAX_CTL_PKT_SIZE;
	(void) bwfm_pci_pktid_new(sc, &sc->sc_rx_pkts, m, &pktid, &pa);
	memset(&ev, 0, sizeof (ev));
	ev.msg.msgtype = MSGBUF_TYPE_WL_EVENT;
	ev.msg.request_id = pktid;
	ev.event_data_len = 65000;
	nrx_events = 0;
	mutex_enter(&sc->sc_sc.sc_mtx);
	bwfm_pci_msg_rx(sc, &ev, &ml);
	mutex_exit(&sc->sc_sc.sc_mtx);
	CHECK(nrx_events == 1 && m->m_len == MSGBUF_MAX_CTL_PKT_SIZE - 8,
	    "event clamped to %d", m->m_len);

	/* an unknown packet id is ignored */
	rx.msg.request_id = 12345;
	mutex_enter(&sc->sc_sc.sc_mtx);
	bwfm_pci_msg_rx(sc, &rx, &ml);
	mutex_exit(&sc->sc_sc.sc_mtx);
	CHECK(nrx_frames == 3, "bad id: no frame");
}

static void
test_flowring(void)
{
	struct bwfm_pci_softc *sc = mk_softc(0);
	struct mbuf_list ml = MBUF_LIST_INITIALIZER();
	struct msgbuf_flowring_create_resp resp;
	struct msgbuf_tx_flowring_create_req *req;
	struct msgbuf_tx_msghdr *tx;
	struct bwfm_pci_msgring *fr;
	struct mbuf *m;
	uint8_t *f;
	int i;

	setup_ctrl_rings(sc);
	sc->sc_max_flowrings = 4;
	sc->sc_flowrings = calloc(4, sizeof (struct bwfm_pci_msgring));
	for (i = 0; i < 4; i++) {
		sc->sc_flowrings[i].w_idx_addr = H2D_W + (i + 2) * 4;
		sc->sc_flowrings[i].r_idx_addr = H2D_R + (i + 2) * 4;
	}

	/* an Ethernet frame: DA, SA, IPv4 */
	m = MCLGETL(NULL, M_DONTWAIT, MSGBUF_MAX_PKT_SIZE);
	f = mtod(m, uint8_t *);
	memset(f, 0, 60);
	memset(f, 0x11, 6);
	memset(f + 6, 0x22, 6);
	f[12] = 0x08;
	m->m_len = 60;

	mutex_enter(&sc->sc_sc.sc_mtx);
	CHECK(bwfm_pci_txcheck(&sc->sc_sc) == 0, "txcheck idle");
	async_calls = 0;
	CHECK(bwfm_pci_txdata(&sc->sc_sc, m) == 0, "first tx queues");
	CHECK(async_calls == 1 && async_flow.m == m && async_flow.flowid == 0,
	    "flowring create requested");
	CHECK(sc->sc_flowrings[0].status == RING_OPENING, "opening");
	CHECK(bwfm_pci_txcheck(&sc->sc_sc) == ENOBUFS, "no tx while opening");
	mutex_exit(&sc->sc_sc.sc_mtx);

	/* the task: the create request on the control ring */
	bwfm_pci_flowring_create_cb(&sc->sc_sc, &async_flow);
	fr = &sc->sc_flowrings[0];
	req = (void *)((char *)BWFM_PCI_DMA_KVA(sc->sc_ctrl_submit.ring) +
	    (sc->sc_ctrl_submit.w_ptr - 1) * 40);
	CHECK(req->msg.msgtype == MSGBUF_TYPE_FLOW_RING_CREATE &&
	    req->flow_ring_id == 2 && req->max_items == 512 &&
	    req->len_item == 48, "create request");
	CHECK(req->flow_ring_addr.low_addr ==
	    (uint32_t)BWFM_PCI_DMA_DVA(fr->ring), "flowring address");
	CHECK(memcmp(req->da, f, 6) == 0 && memcmp(req->sa, f + 6, 6) == 0,
	    "flow addresses");

	/* the dongle's answer: the ring opens and the frame goes out */
	memset(&resp, 0, sizeof (resp));
	resp.msg.msgtype = MSGBUF_TYPE_FLOW_RING_CREATE_CMPLT;
	resp.compl_hdr.flow_ring_id = 2;
	sc->sc_tx_restart = 0;
	mutex_enter(&sc->sc_sc.sc_mtx);
	bwfm_pci_msg_rx(sc, &resp, &ml);
	mutex_exit(&sc->sc_sc.sc_mtx);
	CHECK(fr->status == RING_OPEN && fr->m == NULL, "open");
	CHECK(sc->sc_tx_restart == 1, "mac_tx_update due");
	/* packet ids are handed out from last + 1: the first is 1 */
	CHECK(fr->w_ptr == 1 && sc->sc_tx_pkts.pkts[1].bb_m == m,
	    "frame posted");
	tx = BWFM_PCI_DMA_KVA(fr->ring);
	/* request id = packet id + 1 (TX_STATUS subtracts it again) */
	CHECK(tx->msg.msgtype == MSGBUF_TYPE_TX_POST && tx->msg.request_id ==
	    2 && tx->data_len == 60 - ETHER_HDR_LEN &&
	    memcmp(tx->txhdr, f, ETHER_HDR_LEN) == 0, "TX_POST");
	CHECK(tx->data_buf_addr.low_addr ==
	    (uint32_t)((uintptr_t)f + ETHER_HDR_LEN), "payload address");
}

int
main(void)
{
	tcm = calloc(1, TCM_SIZE);
	regs = calloc(1, 0x8000);

	test_setup_and_write();
	test_read_side(0);
	test_read_side(1);
	test_ring_rx_batches();
	test_pktids();
	test_ioctl_completion();
	test_rx_bounds();
	test_flowring();

	(void) printf("bwfm_ring_test: %d checks, %d failed\n", checks,
	    failures);
	return (failures == 0 ? 0 : 1);
}
