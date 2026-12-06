import sys, re
sys.path.insert(0, sys.argv[2])
from edlib import Ed
e = Ed(sys.argv[1])

a = e.s.index('#include <sys/param.h>')
b = e.s.index('#include <dev/ic/bwfmvar.h>')
e.s = e.s[:a] + '#include <sys/pci.h>\n#include "bwfm_compat.h"\n\n' + e.s[b:]
e.rep("""#include <dev/pci/if_bwfm_pci.h>
""", """#include <dev/pci/if_bwfm_pci.h>

/* illumos: DDI DMA memory (bwfm_compat.h) */
#define	bwfm_pci_dmamem		bwfm_dmamem
""")

e.rep("""	struct bwfm_pci_dmamem	*ring;
	struct mbuf		*m;
""", """	struct bwfm_pci_dmamem	*ring;
	struct mbuf		*m;
	kcondvar_t		 cv;	/* illumos: flowring deleted */
""")
e.rep("""	int16_t			 status;
	struct mbuf		*m;
	TAILQ_ENTRY(bwfm_pci_ioctl) next;""", """	int16_t			 status;
	int			 done;	/* illumos: response arrived */
	struct mbuf		*m;
	TAILQ_ENTRY(bwfm_pci_ioctl) next;""")
e.rep("""	uint8_t			 sc_mbdata_done;
	uint8_t			 sc_pcireg64;
	uint8_t			 sc_mb_via_ctl;
};

struct bwfm_pci_dmamem {
	bus_dmamap_t		bdm_map;
	bus_dma_segment_t	bdm_seg;
	size_t			bdm_size;
	caddr_t			bdm_kva;
};

#define BWFM_PCI_DMA_MAP(_bdm)	((_bdm)->bdm_map)
#define BWFM_PCI_DMA_LEN(_bdm)	((_bdm)->bdm_size)
#define BWFM_PCI_DMA_DVA(_bdm)	((uint64_t)(_bdm)->bdm_map->dm_segs[0].ds_addr)
#define BWFM_PCI_DMA_KVA(_bdm)	((void *)(_bdm)->bdm_kva)
""", """	uint8_t			 sc_mbdata_done;
	uint8_t			 sc_pcireg64;
	uint8_t			 sc_mb_via_ctl;

	/* illumos */
	dev_info_t		*sc_dip;
	ddi_intr_handle_t	 sc_intrh;
	uint_t			 sc_intr_pri;
	int			 sc_intr_cap;
	int			 sc_tx_restart;	/* mac_tx_update() due */
	int			 sc_rings_up;	/* DMA handed to the dongle */
	uint64_t		 sc_nintr;	/* claimed interrupts */
	uint64_t		 sc_nintr_unclaimed;
};

#define BWFM_PCI_DMA_MAP(_bdm)	((_bdm)->bdm_map)
#define BWFM_PCI_DMA_LEN(_bdm)	((_bdm)->bdm_size)
#define BWFM_PCI_DMA_DVA(_bdm)	((_bdm)->bdm_dva)
#define BWFM_PCI_DMA_KVA(_bdm)	((void *)(_bdm)->bdm_kva)
""")

e.rep("""int		 bwfm_pci_match(struct device *, void *, void *);
void		 bwfm_pci_attach(struct device *, struct device *, void *);
int		 bwfm_pci_detach(struct device *, int);
int		 bwfm_pci_activate(struct device *, int);
void		 bwfm_pci_cleanup(struct bwfm_pci_softc *);

#if defined(__HAVE_FDT)
int		 bwfm_pci_read_otp(struct bwfm_pci_softc *);
void		 bwfm_pci_process_otp_tuple(struct bwfm_pci_softc *, uint8_t,
		    uint8_t, uint8_t *);
#endif

int		 bwfm_pci_intr(void *);""", """int		 bwfm_pci_attach(dev_info_t *);
int		 bwfm_pci_detach(dev_info_t *);
int		 bwfm_pci_quiesce(dev_info_t *);
void		 bwfm_pci_cleanup(struct bwfm_pci_softc *);
void		 bwfm_pci_hw_stop(struct bwfm_pci_softc *);

int		 bwfm_pci_read_otp(struct bwfm_pci_softc *);

uint_t		 bwfm_pci_intr(caddr_t, caddr_t);""")
e.rep("""#ifdef BWFM_DEBUG
void		 bwfm_pci_debug_console(struct bwfm_pci_softc *);
#endif
""", """void		 bwfm_pci_debug_console(struct bwfm_pci_softc *);
void		 bwfm_pci_diag(struct bwfm_pci_softc *, const char *);
""")

# the OpenBSD detach/activate: replaced by the illumos ones below
e.func_delete("bwfm_pci_detach")
e.func_delete("bwfm_pci_activate")

a = e.s.index("const struct cfattach bwfm_pci_ca = {")
b = e.s.index("int\nbwfm_pci_preinit(struct bwfm_softc *bwfm)")
e.s = e.s[:a] + """/*
 * illumos attachment, replacing autoconf(9)'s match/attach.  The DDI
 * plumbing (BARs, MSI, ACPI board type) is in bwfm_illumos.c; the order
 * follows OpenBSD's bwfm_pci_attach + bwfm_attachhook, as Linux's
 * brcmf_pcie_probe: chip attach, OTP, firmware, rings, then the
 * control path.  "bwfm-init-stage" (driver.conf) stops early for
 * bring-up: 1 chip + OTP + firmware lookup, 2 + firmware boot,
 * 3 + rings and the control path, 4 (default) + net80211/GLDv3.
 */
int
bwfm_pci_attach(dev_info_t *dip)
{
	struct bwfm_pci_softc *sc;
	struct bwfm_softc *bwfm;

	sc = kmem_zalloc(sizeof(*sc), KM_SLEEP);
	bwfm = &sc->sc_sc;
	sc->sc_dip = dip;
	bwfm->sc_dev.dv_dip = dip;
	snprintf(bwfm->sc_dev.dv_xname, sizeof(bwfm->sc_dev.dv_xname),
	    "%s%d", ddi_driver_name(dip), ddi_get_instance(dip));
	ddi_set_driver_private(dip, sc);
	sc->sc_dmat = dip;

	if (bwfm_illumos_pci_setup(dip, &sc->sc_pc, &sc->sc_reg_iot,
	    &sc->sc_reg_ioh, &sc->sc_reg_ios, &sc->sc_tcm_iot,
	    &sc->sc_tcm_ioh, &sc->sc_tcm_ios) != 0)
		goto fail;
	sc->sc_pcie_iot = sc->sc_reg_iot;
	/*
	 * The PCIe2 core's registers: through the BAR0 window with the
	 * PCIe2 core selected, as Linux (brcmf_pcie_read/write_reg32);
	 * OpenBSD's 0x2000 enumeration-space alias only for cores of
	 * rev >= 64 (bwfm_pci_buscore_reset), the chips it was made for.
	 */
	sc->sc_pcie_ioh = sc->sc_reg_ioh;

	if (bwfm_illumos_intr_setup(dip, bwfm_pci_intr, (caddr_t)sc,
	    &sc->sc_intrh, &sc->sc_intr_pri, &sc->sc_intr_cap) != 0)
		goto fail;
	mutex_init(&bwfm->sc_mtx, NULL, MUTEX_DRIVER,
	    DDI_INTR_PRI(sc->sc_intr_pri));
	/* both are taken by the interrupt handler (events: bwfm_rx_event) */
	mutex_init(&bwfm->sc_cmd_mtx, NULL, MUTEX_DRIVER,
	    DDI_INTR_PRI(sc->sc_intr_pri));
	cv_init(&bwfm->sc_ioctl_cv, NULL, CV_DRIVER, NULL);
	TAILQ_INIT(&sc->sc_ioctlq);

	bwfm_illumos_board_type(dip, bwfm->sc_board_type,
	    sizeof(bwfm->sc_board_type), bwfm->sc_antenna_sku,
	    sizeof(bwfm->sc_antenna_sku));
	bwfm->sc_stage = ddi_prop_get_int(DDI_DEV_T_ANY, dip,
	    DDI_PROP_DONTPASS, "bwfm-init-stage", 4);

	sc->sc_sc.sc_bus_ops = &bwfm_pci_bus_ops;
	sc->sc_sc.sc_proto_ops = &bwfm_pci_msgbuf_ops;
	bwfm_attach(&sc->sc_sc);

	/*
	 * The DDI interrupt (MSI) is enabled in bwfm_pci_preinit, after the
	 * chip reset and the firmware start, as Linux's brcmf_pcie_setup
	 * does (brcmf_pcie_request_irq after the download).
	 */

	/* bwfm_attachhook: bus, firmware, control path */
	if (bwfm_pci_preinit(bwfm) != 0)
		goto fail;
	if (bwfm->sc_stage < 3) {
		bwfm_illumos_props(dip, bwfm);
		return 0;
	}
	if (bwfm_preinit(bwfm) != 0)
		goto fail;
	bwfm->sc_initialized = 1;
	bwfm_illumos_props(dip, bwfm);
	if (bwfm->sc_stage < 4) {
		printf("%s: bwfm-init-stage %d: stopping the dongle\\n",
		    DEVNAME(sc), bwfm->sc_stage);
		bwfm_pci_hw_stop(sc);
		return 0;
	}

	if (bwfm_illumos_mac_attach(bwfm) != 0)
		goto fail;
	return 0;

fail:
	bwfm_pci_hw_stop(sc);
	if (bwfm->sc_taskq != NULL)
		bwfm_detach(bwfm, 0);
	bwfm_pci_cleanup(sc);		/* frees sc */
	return 1;
}

/*
 * Stop the dongle before its DMA memory goes away: interrupts off, then
 * the chip reset by the ChipCommon watchdog (brcmf_pcie_remove ->
 * brcmf_pcie_reset_device), so that the firmware no longer touches host
 * memory.  Also what quiesce(9E) does, without sleeping.
 */
void
bwfm_pci_hw_stop(struct bwfm_pci_softc *sc)
{
	struct bwfm_softc *bwfm = (void *)sc;

	if (sc->sc_intrh != NULL)
		(void) bwfm_illumos_intr_disable(sc->sc_intrh,
		    sc->sc_intr_cap);
	if (bwfm_chip_get_core(bwfm, BWFM_AGENT_CORE_PCIE2) == NULL)
		return;
	bwfm_pci_select_core(sc, BWFM_AGENT_CORE_PCIE2);
	bwfm_pci_intr_disable(sc);
	(void) bwfm_pci_buscore_reset(bwfm);
	sc->sc_initialized = 0;
	sc->sc_rings_up = 0;
}

int
bwfm_pci_detach(dev_info_t *dip)
{
	struct bwfm_pci_softc *sc = ddi_get_driver_private(dip);
	struct bwfm_softc *bwfm = (void *)sc;

	if (sc == NULL)
		return 0;
	if (bwfm->sc_mh != NULL && bwfm_illumos_mac_detach(bwfm) != 0)
		return 1;
	bwfm_pci_hw_stop(sc);
	bwfm_detach(bwfm, 0);
	bwfm_pci_cleanup(sc);
	return 0;
}

int
bwfm_pci_quiesce(dev_info_t *dip)
{
	struct bwfm_pci_softc *sc = ddi_get_driver_private(dip);

	if (sc == NULL)
		return 0;
	/* no locks, no sleeping: interrupts off, chip in reset */
	bwfm_pci_select_core(sc, BWFM_AGENT_CORE_PCIE2);
	bwfm_pci_intr_disable(sc);
	bwfm_pci_select_core(sc, BWFM_AGENT_CORE_CHIPCOMMON);
	bus_space_write_4(sc->sc_reg_iot, sc->sc_reg_ioh,
	    BWFM_CHIP_REG_WATCHDOG, 4);
	drv_usecwait(100 * 1000);
	return 0;
}

""" + e.s[b:]

e.rep("""#if defined(__HAVE_FDT)
	if (bwfm_pci_read_otp(sc)) {
		printf("%s: cannot read OTP\\n", DEVNAME(sc));
		return 1;
	}
#endif
""", """	/* illumos: Apple's x86 Macs have no device tree, but the OTP */
	if (bwfm_pci_read_otp(sc)) {
		printf("%s: cannot read OTP\\n", DEVNAME(sc));
		return 1;
	}
""")
e.rep("""	if (bwfm_loadfirmware(bwfm, chip, "-pcie", &ucode, &size,
	    &nvram, &nvsize, &nvlen) != 0)
		return 1;
""", """	strlcpy(bwfm->sc_chip.ch_name, chip, sizeof(bwfm->sc_chip.ch_name));
	printf("%s: chip %x rev %u (%s), RAM 0x%x at 0x%x, board %s%s%s\\n",
	    DEVNAME(sc), bwfm->sc_chip.ch_chip, bwfm->sc_chip.ch_chiprev,
	    chip, bwfm->sc_chip.ch_ramsize, bwfm->sc_chip.ch_rambase,
	    bwfm->sc_board_type[0] ? bwfm->sc_board_type : "-",
	    bwfm->sc_otp_valid ? " OTP " : "",
	    bwfm->sc_otp_valid ? bwfm->sc_module : "");

	if (bwfm_loadfirmware(bwfm, chip, "-pcie", &ucode, &size,
	    &nvram, &nvsize, &nvlen) != 0)
		return 1;
	if (bwfm->sc_stage < 2) {
		printf("%s: bwfm-init-stage 1: not starting the firmware\\n",
		    DEVNAME(sc));
		free(ucode, M_DEVBUF, size);
		free(nvram, M_DEVBUF, nvsize);
		return 0;
	}
""")
e.rep("""	sc->sc_shared_flags = bus_space_read_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
	    sc->sc_shared_address + BWFM_SHARED_INFO);""", """	sc->sc_shared_flags = bus_space_read_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
	    sc->sc_shared_address + BWFM_SHARED_INFO);
	printf("%s: firmware up, shared RAM at 0x%08x, flags 0x%08x\\n",
	    DEVNAME(sc), sc->sc_shared_address, sc->sc_shared_flags);""")
e.rep("""	/* Read ring information. */
	bus_space_read_region_1(sc->sc_tcm_iot, sc->sc_tcm_ioh,
	    sc->sc_ring_info_addr, (void *)&ringinfo, sizeof(ringinfo));
""", """	sc->sc_console_readidx = 0;
	bwfm_pci_debug_console(sc);
	if (bwfm->sc_stage < 3) {
		printf("%s: bwfm-init-stage 2: stopping the firmware\\n",
		    DEVNAME(sc));
		bwfm_pci_hw_stop(sc);
		return 0;
	}

	/* Read ring information. */
	bus_space_read_region_1(sc->sc_tcm_iot, sc->sc_tcm_ioh,
	    sc->sc_ring_info_addr, (void *)&ringinfo, sizeof(ringinfo));
""")
e.rep("""	sc->sc_flowrings = malloc(sc->sc_max_flowrings *
	    sizeof(struct bwfm_pci_msgring), M_DEVBUF, M_WAITOK | M_ZERO);
	for (i = 0; i < sc->sc_max_flowrings; i++) {
		struct bwfm_pci_msgring *ring = &sc->sc_flowrings[i];
		ring->w_idx_addr = h2d_w_idx_ptr + (i + 2) * idx_offset;
		ring->r_idx_addr = h2d_r_idx_ptr + (i + 2) * idx_offset;
	}""", """	sc->sc_flowrings = malloc(sc->sc_max_flowrings *
	    sizeof(struct bwfm_pci_msgring), M_DEVBUF, M_WAITOK | M_ZERO);
	for (i = 0; i < sc->sc_max_flowrings; i++) {
		struct bwfm_pci_msgring *ring = &sc->sc_flowrings[i];
		ring->w_idx_addr = h2d_w_idx_ptr + (i + 2) * idx_offset;
		ring->r_idx_addr = h2d_r_idx_ptr + (i + 2) * idx_offset;
		cv_init(&ring->cv, NULL, CV_DRIVER, NULL);
	}""")
e.rep("""	bwfm_pci_select_core(sc, BWFM_AGENT_CORE_PCIE2);
	bwfm_pci_intr_enable(sc);
	bwfm_pci_hostready(sc);

	/* Maps RX mbufs to a packet id and back. */""", """	/* Maps RX mbufs to a packet id and back. */""")
e.rep("""	if_rxr_init(&sc->sc_rxbuf_ring, min(256, sc->sc_max_rxbufpost),
	    sc->sc_max_rxbufpost);
	if_rxr_init(&sc->sc_ioctl_ring, 8, 8);
	if_rxr_init(&sc->sc_event_ring, 8, 8);
	bwfm_pci_fill_rx_rings(sc);

	TAILQ_INIT(&sc->sc_ioctlq);

#ifdef BWFM_DEBUG
	sc->sc_console_readidx = 0;
	bwfm_pci_debug_console(sc);
#endif

	sc->sc_initialized = 1;
	return 0;
""", """	if_rxr_init(&sc->sc_rxbuf_ring, min(256, sc->sc_max_rxbufpost),
	    sc->sc_max_rxbufpost);
	if_rxr_init(&sc->sc_ioctl_ring, 8, 8);
	if_rxr_init(&sc->sc_event_ring, 8, 8);

	/*
	 * illumos: the rings and their buffers are complete before the
	 * dongle may interrupt (OpenBSD enables the mailbox interrupt
	 * before the packet id maps exist; harmless there under spl).
	 */
	/*
	 * Bus mastering again (the chip's watchdog reset may have taken
	 * it), then the DDI interrupt: Linux enables MSI only here, after
	 * reset and download (brcmf_pcie_request_irq), with the mailbox
	 * interrupt masked.
	 */
	bwfm_illumos_pci_master(sc->sc_pc);
	bwfm_pci_select_core(sc, BWFM_AGENT_CORE_PCIE2);
	bwfm_pci_intr_disable(sc);
	if (bwfm_illumos_intr_enable(sc->sc_intrh, sc->sc_intr_cap) != 0) {
		printf("%s: cannot enable the interrupt\\n", DEVNAME(sc));
		goto cleanup;
	}

	/*
	 * Order of Linux: the msgbuf attach posts the rx, ioctl response
	 * and event buffers, then brcmf_pcie_preinit enables the mailbox
	 * interrupt and rings hostready.
	 */
	mutex_enter(&bwfm->sc_mtx);
	sc->sc_rings_up = 1;
	sc->sc_initialized = 1;
	bwfm_pci_fill_rx_rings(sc);
	bwfm_pci_select_core(sc, BWFM_AGENT_CORE_PCIE2);
	bwfm_pci_intr_enable(sc);
	bwfm_pci_hostready(sc);
	mutex_exit(&bwfm->sc_mtx);

	bwfm_pci_debug_console(sc);
	if (bwfm->sc_stage == 3)
		bwfm_pci_diag(sc, "rings up");
	return 0;
""")

# load_microcode: the reset vector is little-endian
e.rep("""	bwfm_chip_set_active(bwfm, *(uint32_t *)ucode);""",
      """	bwfm_chip_set_active(bwfm, letoh32(*(uint32_t *)ucode));""")


e.func_replace("bwfm_pci_cleanup", """void
bwfm_pci_cleanup(struct bwfm_pci_softc *sc)
{
	struct bwfm_softc *bwfm = (void *)sc;
	int i;

	/* illumos: also after a partial bwfm_pci_preinit */
	if (sc->sc_rx_pkts.pkts != NULL) {
		for (i = 0; i < BWFM_NUM_RX_PKTIDS; i++) {
			bus_dmamap_destroy(sc->sc_dmat,
			    sc->sc_rx_pkts.pkts[i].bb_map);
			if (sc->sc_rx_pkts.pkts[i].bb_m)
				m_freem(sc->sc_rx_pkts.pkts[i].bb_m);
		}
		free(sc->sc_rx_pkts.pkts, M_DEVBUF, BWFM_NUM_RX_PKTIDS *
		    sizeof(struct bwfm_pci_buf));
		sc->sc_rx_pkts.pkts = NULL;
	}

	if (sc->sc_tx_pkts.pkts != NULL) {
		for (i = 0; i < BWFM_NUM_TX_PKTIDS; i++) {
			bus_dmamap_destroy(sc->sc_dmat,
			    sc->sc_tx_pkts.pkts[i].bb_map);
			if (sc->sc_tx_pkts.pkts[i].bb_m)
				m_freem(sc->sc_tx_pkts.pkts[i].bb_m);
		}
		free(sc->sc_tx_pkts.pkts, M_DEVBUF, BWFM_NUM_TX_PKTIDS *
		    sizeof(struct bwfm_pci_buf));
		sc->sc_tx_pkts.pkts = NULL;
	}

	if (sc->sc_ioctl_pkts.pkts != NULL) {
		for (i = 0; i < BWFM_NUM_IOCTL_PKTIDS; i++) {
			bus_dmamap_destroy(sc->sc_dmat,
			    sc->sc_ioctl_pkts.pkts[i].bb_map);
			if (sc->sc_ioctl_pkts.pkts[i].bb_m)
				m_freem(sc->sc_ioctl_pkts.pkts[i].bb_m);
		}
		free(sc->sc_ioctl_pkts.pkts, M_DEVBUF, BWFM_NUM_IOCTL_PKTIDS *
		    sizeof(struct bwfm_pci_buf));
		sc->sc_ioctl_pkts.pkts = NULL;
	}

	if (sc->sc_flowrings != NULL) {
		for (i = 0; i < sc->sc_max_flowrings; i++) {
			if (sc->sc_flowrings[i].status >= RING_OPEN)
				bwfm_pci_dmamem_free(sc,
				    sc->sc_flowrings[i].ring);
			cv_destroy(&sc->sc_flowrings[i].cv);
		}
		free(sc->sc_flowrings, M_DEVBUF, sc->sc_max_flowrings *
		    sizeof(struct bwfm_pci_msgring));
		sc->sc_flowrings = NULL;
	}

#define	BWFM_PCI_DMAMEM_FREE(x)	do {					\\
	if ((x) != NULL) {						\\
		bwfm_pci_dmamem_free(sc, (x));				\\
		(x) = NULL;						\\
	}								\\
	_NOTE(CONSTCOND) } while (0)
	BWFM_PCI_DMAMEM_FREE(sc->sc_ringupd_buf);
	BWFM_PCI_DMAMEM_FREE(sc->sc_scratch_buf);
	BWFM_PCI_DMAMEM_FREE(sc->sc_rx_complete.ring);
	BWFM_PCI_DMAMEM_FREE(sc->sc_tx_complete.ring);
	BWFM_PCI_DMAMEM_FREE(sc->sc_ctrl_complete.ring);
	BWFM_PCI_DMAMEM_FREE(sc->sc_rxpost_submit.ring);
	BWFM_PCI_DMAMEM_FREE(sc->sc_ctrl_submit.ring);
	BWFM_PCI_DMAMEM_FREE(sc->sc_dma_idx_buf);
#undef	BWFM_PCI_DMAMEM_FREE

	sc->sc_initialized = 0;

	/* illumos: the attachment's own resources */
	if (sc->sc_dip != NULL && ddi_get_driver_private(sc->sc_dip) == sc) {
		bwfm_chip_detach(bwfm);
		bwfm_illumos_intr_teardown(sc->sc_intrh, sc->sc_intr_cap);
		if (sc->sc_intrh != NULL) {
			cv_destroy(&bwfm->sc_ioctl_cv);
			mutex_destroy(&bwfm->sc_cmd_mtx);
			mutex_destroy(&bwfm->sc_mtx);
		}
		bwfm_illumos_pci_teardown(&sc->sc_pc, &sc->sc_reg_iot,
		    &sc->sc_tcm_iot);
		ddi_set_driver_private(sc->sc_dip, NULL);
		kmem_free(sc, sizeof(*sc));
	}
}""")

# OTP: on every platform; Linux's tuple semantics (bwfm_otp_parse)
e.rep("""#if defined(__HAVE_FDT)
int
bwfm_pci_read_otp(struct bwfm_pci_softc *sc)""", """int
bwfm_pci_read_otp(struct bwfm_pci_softc *sc)""")
e.rep("""	for (i = 0; i < (words * sizeof(uint16_t)) - 1; i += otp[i + 1]) {
		if (otp[i + 0] == 0)
			break;
		if (i + otp[i + 1] > words * sizeof(uint16_t))
			break;
		bwfm_pci_process_otp_tuple(sc, otp[i + 0], otp[i + 1],
		    &otp[i + 2]);
	}

	free(otp, M_TEMP, words * sizeof(uint16_t));
	return 0;
}""", """	/*
	 * illumos: brcmf_pcie_read_otp's walk and parser (tuple type,
	 * length, then length bytes; the system vendor tuple's board
	 * string), on the little-endian words as bytes.
	 */
	for (i = 0; i < words; i++)
		((uint16_t *)otp)[i] = htole16(((uint16_t *)otp)[i]);
	bwfm->sc_otp_valid = bwfm_otp_parse(otp, words * sizeof(uint16_t),
	    bwfm->sc_module, bwfm->sc_vendor, bwfm->sc_modrev,
	    sizeof(bwfm->sc_module));
	if (!bwfm->sc_otp_valid)
		printf("%s: no board parameters in the OTP\\n", DEVNAME(sc));

	free(otp, M_TEMP, words * sizeof(uint16_t));
	return 0;
}""")
e.func_delete("bwfm_pci_process_otp_tuple")
# the #endif that closed the FDT block
e.rep("""#endif

/* DMA code */""", """/* DMA code */""")

e.func_replace("bwfm_pci_dmamem_alloc", """struct bwfm_pci_dmamem *
bwfm_pci_dmamem_alloc(struct bwfm_pci_softc *sc, bus_size_t size, bus_size_t align)
{
	/* illumos: ddi_dma_mem_alloc, zeroed (bwfm_illumos.c) */
	return (bwfm_dmamem_alloc(sc->sc_dip, size, align));
}""")
e.func_replace("bwfm_pci_dmamem_free", """void
bwfm_pci_dmamem_free(struct bwfm_pci_softc *sc, struct bwfm_pci_dmamem *bdm)
{
	bwfm_dmamem_free(bdm);
}""")

# --- locking: spl(9) -> the ring mutex (sc_mtx), taken by the callers of
# the fill functions (interrupt handler, preinit)
for f in ["bwfm_pci_fill_rx_ioctl_ring", "bwfm_pci_fill_rx_buf_ring"]:
    a, b = e.func_span(f)
    body = e.s[a:b]
    body = body.replace("\tint s, slots;\n", "\tint slots;\n")
    body = body.replace("\ts = splnet();\n", "\tASSERT(MUTEX_HELD(&sc->sc_sc.sc_mtx));\n")
    body = body.replace("\tsplx(s);\n", "")
    e.s = e.s[:a] + body + e.s[b:]

e.rep("""	struct ifnet *ifp = &sc->sc_sc.sc_ic.ic_if;
	struct msgbuf_ioctl_resp_hdr *resp;""", """	struct msgbuf_ioctl_resp_hdr *resp;""")
e.s = e.s.replace("\t\t\tifq_restart(&ifp->if_snd);\n", "\t\t\tsc->sc_tx_restart = 1;\n")
e.s = e.s.replace("\t\tifq_restart(&ifp->if_snd);\n", "\t\tsc->sc_tx_restart = 1;\n")
e.rep("""			if (bwfm_pci_txdata(&sc->sc_sc, m))
				m_freem(ring->m);""", """			if (bwfm_pci_txdata(&sc->sc_sc, m))
				m_freem(m);	/* illumos: was ring->m (NULL) */""")
e.rep("""		if (d2h->data & BWFM_PCI_D2H_DEV_D3_ACK) {
			sc->sc_mbdata_done = 1;
			wakeup(&sc->sc_mbdata_done);
		}""", """		if (d2h->data & BWFM_PCI_D2H_DEV_D3_ACK) {
			sc->sc_mbdata_done = 1;
			cv_broadcast(&sc->sc_sc.sc_ioctl_cv);
		}""")
e.rep("""	if (reg & BWFM_PCI_D2H_DEV_D3_ACK) {
		sc->sc_mbdata_done = 1;
		wakeup(&sc->sc_mbdata_done);
	}""", """	if (reg & BWFM_PCI_D2H_DEV_D3_ACK) {
		sc->sc_mbdata_done = 1;
		cv_broadcast(&sc->sc_sc.sc_ioctl_cv);
	}""")

e.s = e.s.replace("prio = ieee80211_classify(ic, m);", "prio = bwfm_classify(m);")
e.rep("""	tx->flags |= ieee80211_classify(&sc->sc_sc.sc_ic, m) <<
	    BWFM_MSGBUF_PKT_FLAGS_PRIO_SHIFT;""", """	tx->flags |= bwfm_classify(m) <<
	    BWFM_MSGBUF_PKT_FLAGS_PRIO_SHIFT;""")

a, b = e.func_span("bwfm_pci_flowring_create_cb")
body = e.s[a:b]
body = body.replace("\tuint8_t *da, *sa;\n\tint s;\n", "\tuint8_t *da, *sa;\n")
body = body.replace("\ts = splnet();\n", "\tmutex_enter(&sc->sc_sc.sc_mtx);\n")
body = body.replace("\t\tsplx(s);\n", "\t\tmutex_exit(&sc->sc_sc.sc_mtx);\n")
body = body.replace("\tsplx(s);\n", "\tmutex_exit(&sc->sc_sc.sc_mtx);\n")
e.s = e.s[:a] + body + e.s[b:]

e.func_replace("bwfm_pci_flowring_delete", """void
bwfm_pci_flowring_delete(struct bwfm_pci_softc *sc, int flowid)
{
	struct msgbuf_tx_flowring_delete_req *req;
	struct bwfm_pci_msgring *ring;
	clock_t deadline;

	ring = &sc->sc_flowrings[flowid];
	if (ring->status != RING_OPEN) {
		printf("%s: flowring not open\\n", DEVNAME(sc));
		return;
	}

	mutex_enter(&sc->sc_sc.sc_mtx);
	req = bwfm_pci_ring_write_reserve(sc, &sc->sc_ctrl_submit);
	if (req == NULL) {
		printf("%s: cannot reserve for flowring\\n", DEVNAME(sc));
		mutex_exit(&sc->sc_sc.sc_mtx);
		return;
	}

	ring->status = RING_CLOSING;

	req->msg.msgtype = MSGBUF_TYPE_FLOW_RING_DELETE;
	req->msg.ifidx = 0;
	req->msg.request_id = 0;
	req->flow_ring_id = letoh16(flowid + 2);
	req->reason = 0;

	bwfm_pci_ring_write_commit(sc, &sc->sc_ctrl_submit);

	/* illumos: tsleep_nsec(ring, 2 s) */
	deadline = ddi_get_lbolt() + drv_usectohz(2000000);
	while (ring->status != RING_CLOSED &&
	    cv_timedwait(&ring->cv, &sc->sc_sc.sc_mtx, deadline) != -1)
		;
	mutex_exit(&sc->sc_sc.sc_mtx);
	if (ring->status != RING_CLOSED)
		printf("%s: flowring not closing\\n", DEVNAME(sc));
}""")
e.func_replace("bwfm_pci_flowring_delete_cb", """void
bwfm_pci_flowring_delete_cb(struct bwfm_softc *bwfm, void *arg)
{
	struct bwfm_pci_softc *sc = (void *)bwfm;
	struct bwfm_cmd_flowring_create *cmd = arg;
	struct bwfm_pci_msgring *ring;

	ring = &sc->sc_flowrings[cmd->flowid];
	bwfm_pci_dmamem_free(sc, ring->ring);
	mutex_enter(&sc->sc_sc.sc_mtx);
	ring->ring = NULL;
	ring->status = RING_CLOSED;
	cv_broadcast(&ring->cv);
	mutex_exit(&sc->sc_sc.sc_mtx);
}""")
# stop: called from mc_stop; txcheck/txdata: from mc_tx with sc_mtx held
e.rep("""	/* If we are transitioning, we cannot send. */""",
      """	ASSERT(MUTEX_HELD(&sc->sc_sc.sc_mtx));
	/* If we are transitioning, we cannot send. */""")

e.func_replace("bwfm_pci_debug_console", """void
bwfm_pci_debug_console(struct bwfm_pci_softc *sc)
{
	/*
	 * illumos: the firmware's console as messages, a line at a time
	 * ("?" = verbose boot / dmesg only), as brcmf_pcie_bus_console_read.
	 */
	char line[128];
	size_t n = 0;
	uint32_t newidx;

	if (sc->sc_console_buf_size == 0 ||
	    sc->sc_console_buf_size > sc->sc_tcm_ios)
		return;
	newidx = bus_space_read_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
	    sc->sc_console_base_addr + BWFM_CONSOLE_WRITEIDX);
	if (newidx >= sc->sc_console_buf_size)
		return;

	while (newidx != sc->sc_console_readidx) {
		uint8_t ch = bus_space_read_1(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    sc->sc_console_buf_addr + sc->sc_console_readidx);
		sc->sc_console_readidx++;
		if (sc->sc_console_readidx == sc->sc_console_buf_size)
			sc->sc_console_readidx = 0;
		if (ch == '\\r')
			continue;
		if (ch == '\\n' || n == sizeof(line) - 1) {
			line[n] = '\\0';
			if (n > 0)
				dev_err(sc->sc_dip, CE_CONT, "?fw: %s\\n", line);
			n = 0;
			if (ch == '\\n')
				continue;
		}
		line[n++] = (ch >= 0x20 && ch < 0x7f) ? ch : '.';
	}
	if (n > 0) {
		line[n] = '\\0';
		dev_err(sc->sc_dip, CE_CONT, "?fw: %s\\n", line);
	}
}""")
e.rep("""#ifdef BWFM_DEBUG
void
bwfm_pci_debug_console(struct bwfm_pci_softc *sc)""", """void
bwfm_pci_debug_console(struct bwfm_pci_softc *sc)""")
e.rep("""		dev_err(sc->sc_dip, CE_CONT, "?fw: %s\\n", line);
	}
}
#endif
""", """		dev_err(sc->sc_dip, CE_CONT, "?fw: %s\\n", line);
	}
}
""")

e.func_replace("bwfm_pci_intr", """/*
 * illumos bring-up diagnostic: PCI command/MSI state, mailbox registers,
 * ring indices (TCM or host DMA memory), posted buffers, interrupts.
 */
static uint32_t
bwfm_pci_idx(struct bwfm_pci_softc *sc, uint32_t addr)
{
	if (sc->sc_dma_idx_sz == 0)
		return bus_space_read_2(sc->sc_tcm_iot, sc->sc_tcm_ioh, addr);
	bus_dmamap_sync(sc->sc_dmat, BWFM_PCI_DMA_MAP(sc->sc_dma_idx_buf),
	    addr, sc->sc_dma_idx_sz, BUS_DMASYNC_POSTREAD);
	if (sc->sc_dma_idx_sz == 4)
		return letoh32(*(uint32_t *)
		    ((char *)BWFM_PCI_DMA_KVA(sc->sc_dma_idx_buf) + addr));
	return letoh16(*(uint16_t *)
	    ((char *)BWFM_PCI_DMA_KVA(sc->sc_dma_idx_buf) + addr));
}

void
bwfm_pci_diag(struct bwfm_pci_softc *sc, const char *when)
{
	struct bwfm_softc *bwfm = (void *)sc;
	struct bwfm_core *core;
	uint16_t cmd = 0, msictl = 0;

	bwfm_illumos_pci_state(sc->sc_pc, &cmd, &msictl);
	core = bwfm_chip_get_core(bwfm, BWFM_AGENT_CORE_PCIE2);
	bwfm_pci_select_core(sc, BWFM_AGENT_CORE_PCIE2);
	printf("%s: diag %s: pci cmd 0x%04x msi ctl 0x%04x, pcie2 rev %d "
	    "reg64 %d, mailboxint 0x%08x mask 0x%08x intmask 0x%08x, "
	    "shared v%d flags 0x%08x idx %d B, intr %llu unclaimed %llu\\n",
	    DEVNAME(sc), when, cmd, msictl, core ? core->co_rev : -1,
	    sc->sc_pcireg64, bwfm_pci_intr_status(sc),
	    bus_space_read_4(sc->sc_pcie_iot, sc->sc_pcie_ioh,
	    sc->sc_pcireg64 ? BWFM_PCI_64_PCIE2REG_MAILBOXMASK :
	    BWFM_PCI_PCIE2REG_MAILBOXMASK), bwfm_pci_intmask(sc),
	    sc->sc_shared_version, sc->sc_shared_flags, sc->sc_dma_idx_sz,
	    (unsigned long long)sc->sc_nintr,
	    (unsigned long long)sc->sc_nintr_unclaimed);
	if (!sc->sc_rings_up)
		return;
	printf("%s: diag %s: ctrl submit w %u/%u r %u, ctrl complete "
	    "w %u r %u/%u, rxpost w %u/%u r %u, posted rx %u ioctl %u "
	    "event %u, mb data h2d 0x%08x d2h 0x%08x\\n", DEVNAME(sc), when,
	    sc->sc_ctrl_submit.w_ptr,
	    bwfm_pci_idx(sc, sc->sc_ctrl_submit.w_idx_addr),
	    bwfm_pci_idx(sc, sc->sc_ctrl_submit.r_idx_addr),
	    bwfm_pci_idx(sc, sc->sc_ctrl_complete.w_idx_addr),
	    sc->sc_ctrl_complete.r_ptr,
	    bwfm_pci_idx(sc, sc->sc_ctrl_complete.r_idx_addr),
	    sc->sc_rxpost_submit.w_ptr,
	    bwfm_pci_idx(sc, sc->sc_rxpost_submit.w_idx_addr),
	    bwfm_pci_idx(sc, sc->sc_rxpost_submit.r_idx_addr),
	    sc->sc_rxbuf_ring.rxr_alive, sc->sc_ioctl_ring.rxr_alive,
	    sc->sc_event_ring.rxr_alive,
	    sc->sc_htod_mb_data_addr ? bus_space_read_4(sc->sc_tcm_iot,
	    sc->sc_tcm_ioh, sc->sc_htod_mb_data_addr) : 0,
	    sc->sc_dtoh_mb_data_addr ? bus_space_read_4(sc->sc_tcm_iot,
	    sc->sc_tcm_ioh, sc->sc_dtoh_mb_data_addr) : 0);
	{
		struct bwfm_pci_ringinfo ri;
		uint32_t rm;

		bus_space_read_region_1(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    sc->sc_ring_info_addr, (void *)&ri, sizeof(ri));
		rm = letoh32(ri.ringmem);
		printf("%s: diag %s: TCM ringinfo at 0x%x: ringmem 0x%x "
		    "h2d w 0x%x:%08x r 0x%x:%08x d2h w 0x%x:%08x r 0x%x:%08x "
		    "(idx buf 0x%llx), max sub %u flow %u compl %u, "
		    "host_cap 0x%x\\n", DEVNAME(sc), when,
		    sc->sc_ring_info_addr, rm,
		    letoh32(ri.h2d_w_idx_hostaddr_high),
		    letoh32(ri.h2d_w_idx_hostaddr_low),
		    letoh32(ri.h2d_r_idx_hostaddr_high),
		    letoh32(ri.h2d_r_idx_hostaddr_low),
		    letoh32(ri.d2h_w_idx_hostaddr_high),
		    letoh32(ri.d2h_w_idx_hostaddr_low),
		    letoh32(ri.d2h_r_idx_hostaddr_high),
		    letoh32(ri.d2h_r_idx_hostaddr_low),
		    sc->sc_dma_idx_buf ? (unsigned long long)
		    BWFM_PCI_DMA_DVA(sc->sc_dma_idx_buf) : 0ULL,
		    letoh16(ri.max_submissionrings),
		    letoh16(ri.max_flowrings),
		    letoh16(ri.max_completionrings),
		    bus_space_read_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    sc->sc_shared_address + BWFM_SHARED_HOST_CAP));
		printf("%s: diag %s: TCM ctrl submit ring 0x%x:%08x max %u "
		    "len %u (host 0x%llx), ctrl complete 0x%x:%08x, "
		    "ring_info_addr in shared 0x%x\\n", DEVNAME(sc), when,
		    bus_space_read_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    rm + BWFM_RING_MEM_BASE_ADDR_HIGH),
		    bus_space_read_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    rm + BWFM_RING_MEM_BASE_ADDR_LOW),
		    bus_space_read_2(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    rm + BWFM_RING_MAX_ITEM),
		    bus_space_read_2(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    rm + BWFM_RING_LEN_ITEMS),
		    (unsigned long long)BWFM_PCI_DMA_DVA(
		    sc->sc_ctrl_submit.ring),
		    bus_space_read_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    rm + 2 * BWFM_RING_MEM_SZ + BWFM_RING_MEM_BASE_ADDR_HIGH),
		    bus_space_read_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    rm + 2 * BWFM_RING_MEM_SZ + BWFM_RING_MEM_BASE_ADDR_LOW),
		    bus_space_read_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    sc->sc_shared_address + BWFM_SHARED_RING_INFO_ADDR));
	}
}

uint_t
bwfm_pci_intr(caddr_t arg1, caddr_t arg2)
{
	struct bwfm_pci_softc *sc = (void *)arg1;
	struct bwfm_softc *bwfm = (void *)sc;
	struct mbuf_list ml = MBUF_LIST_INITIALIZER();
	uint32_t status, mask;
	int restart;

	mutex_enter(&bwfm->sc_mtx);
	if (!sc->sc_initialized || !sc->sc_rings_up) {
		sc->sc_nintr_unclaimed++;
		mutex_exit(&bwfm->sc_mtx);
		return DDI_INTR_UNCLAIMED;
	}

	status = bwfm_pci_intr_status(sc);
	/* FIXME: interrupt status seems to be zero? */
	if (status == 0 && sc->sc_pcireg64)
		status |= BWFM_PCI_64_PCIE2REG_MAILBOXMASK_INT_D2H_DB;
	if (status == 0 || status == 0xffffffff) {
		sc->sc_nintr_unclaimed++;
		mutex_exit(&bwfm->sc_mtx);
		return DDI_INTR_UNCLAIMED;
	}
	sc->sc_nintr++;

	bwfm_pci_intr_disable(sc);
	bwfm_pci_intr_ack(sc, status);

	if (!sc->sc_pcireg64 &&
	    (status & (BWFM_PCI_PCIE2REG_MAILBOXMASK_INT_FN0_0 |
	    BWFM_PCI_PCIE2REG_MAILBOXMASK_INT_FN0_1)))
		bwfm_pci_handle_mb_data(sc);

	mask = BWFM_PCI_PCIE2REG_MAILBOXMASK_INT_D2H_DB;
	if (sc->sc_pcireg64)
		mask = BWFM_PCI_64_PCIE2REG_MAILBOXMASK_INT_D2H_DB;

	if (status & mask) {
		bwfm_pci_ring_rx(sc, &sc->sc_ctrl_complete, &ml);
		bwfm_pci_ring_rx(sc, &sc->sc_rx_complete, &ml);
		bwfm_pci_ring_rx(sc, &sc->sc_tx_complete, &ml);
	}

	bwfm_pci_intr_enable(sc);
	restart = sc->sc_tx_restart;
	sc->sc_tx_restart = 0;
	mutex_exit(&bwfm->sc_mtx);

	/* illumos: up the stack without the ring lock */
	if (!ml_empty(&ml))
		bwfm_mac_rx(bwfm, &ml);
	if (restart)
		bwfm_tx_update(bwfm);
	return DDI_INTR_CLAIMED;
}""")

e.func_replace("bwfm_pci_msgbuf_query_dcmd", """int
bwfm_pci_msgbuf_query_dcmd(struct bwfm_softc *bwfm, int ifidx,
    int cmd, char *buf, size_t *len)
{
	struct bwfm_pci_softc *sc = (void *)bwfm;
	struct msgbuf_ioctl_req_hdr *req;
	struct bwfm_pci_ioctl *ctl;
	struct mbuf *m;
	uint32_t pktid;
	paddr_t paddr;
	size_t buflen;
	clock_t deadline;

	buflen = min(*len, BWFM_DMA_H2D_IOCTL_BUF_LEN);
	m = MCLGETL(NULL, M_WAITOK, buflen);
	if (m == NULL)
		return 1;
	m->m_len = m->m_pkthdr.len = buflen;

	if (buf)
		memcpy(mtod(m, char *), buf, buflen);
	else
		memset(mtod(m, char *), 0, buflen);

	/* illumos: allocated before the ring lock is taken */
	ctl = malloc(sizeof(*ctl), M_TEMP, M_WAITOK|M_ZERO);

	mutex_enter(&bwfm->sc_mtx);
	if (!sc->sc_rings_up) {
		mutex_exit(&bwfm->sc_mtx);
		free(ctl, M_TEMP, sizeof(*ctl));
		m_freem(m);
		return 1;
	}
	req = bwfm_pci_ring_write_reserve(sc, &sc->sc_ctrl_submit);
	if (req == NULL) {
		mutex_exit(&bwfm->sc_mtx);
		free(ctl, M_TEMP, sizeof(*ctl));
		m_freem(m);
		return 1;
	}

	if (bwfm_pci_pktid_new(sc, &sc->sc_ioctl_pkts, m, &pktid, &paddr)) {
		bwfm_pci_ring_write_cancel(sc, &sc->sc_ctrl_submit, 1);
		mutex_exit(&bwfm->sc_mtx);
		free(ctl, M_TEMP, sizeof(*ctl));
		m_freem(m);
		return 1;
	}

	ctl->transid = sc->sc_ioctl_transid++;
	TAILQ_INSERT_TAIL(&sc->sc_ioctlq, ctl, next);

	req->msg.msgtype = MSGBUF_TYPE_IOCTLPTR_REQ;
	req->msg.ifidx = 0;
	req->msg.flags = 0;
	req->msg.request_id = htole32(pktid);
	req->cmd = htole32(cmd);
	req->output_buf_len = htole16(*len);
	req->trans_id = htole16(ctl->transid);

	req->input_buf_len = htole16(m->m_len);
	req->req_buf_addr.high_addr = htole32((uint64_t)paddr >> 32);
	req->req_buf_addr.low_addr = htole32(paddr & 0xffffffff);

	bwfm_pci_ring_write_commit(sc, &sc->sc_ctrl_submit);

	/* illumos: tsleep_nsec(ctl, 5 s) */
	deadline = ddi_get_lbolt() + drv_usectohz(5000000);
	while (!ctl->done &&
	    cv_timedwait(&bwfm->sc_ioctl_cv, &bwfm->sc_mtx, deadline) != -1)
		;
	TAILQ_REMOVE(&sc->sc_ioctlq, ctl, next);
	mutex_exit(&bwfm->sc_mtx);

	if (!ctl->done) {
		/*
		 * illumos bring-up: tell "no interrupt" from "no
		 * completion": the state, then the control completion ring
		 * read once by hand.
		 */
		printf("%s: ioctl 0x%x timed out\\n", DEVNAME(sc), cmd);
		bwfm_pci_debug_console(sc);
		bwfm_pci_diag(sc, "ioctl timeout");
		mutex_enter(&bwfm->sc_mtx);
		TAILQ_INSERT_TAIL(&sc->sc_ioctlq, ctl, next);
		{
			struct mbuf_list pml = MBUF_LIST_INITIALIZER();

			bwfm_pci_ring_rx(sc, &sc->sc_ctrl_complete, &pml);
		}
		TAILQ_REMOVE(&sc->sc_ioctlq, ctl, next);
		mutex_exit(&bwfm->sc_mtx);
		printf("%s: polled control completions: ioctl %s\\n",
		    DEVNAME(sc), ctl->done ? "COMPLETED (interrupt missing)" :
		    "still pending (no completion from the dongle)");
		bwfm_pci_diag(sc, "after poll");
		if (ctl->m != NULL)
			m_freem(ctl->m);
		free(ctl, M_TEMP, sizeof(*ctl));
		return 1;
	}
	if (ctl->m == NULL) {
		free(ctl, M_TEMP, sizeof(*ctl));
		return 1;
	}

	/*
	 * illumos: not m->m_len -- the request mbuf belongs to the ioctl
	 * packet id map and may already be freed by IOCTLPTR_REQ_ACK.
	 */
	*len = min(ctl->retlen, buflen);
	*len = min(*len, ctl->m->m_len);
	if (buf)
		m_copydata(ctl->m, 0, *len, buf);
	m_freem(ctl->m);

	if (ctl->status < 0) {
		free(ctl, M_TEMP, sizeof(*ctl));
		return 1;
	}

	free(ctl, M_TEMP, sizeof(*ctl));
	return 0;
}""")
e.rep("""		ctl->m = m;
		ctl->retlen = letoh16(resp->resp_len);
		ctl->status = letoh16(resp->compl_hdr.status);
		wakeup(ctl);
		return;""", """		ctl->m = m;
		ctl->retlen = letoh16(resp->resp_len);
		ctl->status = letoh16(resp->compl_hdr.status);
		ctl->done = 1;
		cv_broadcast(&sc->sc_sc.sc_ioctl_cv);
		return;""")
e.rep("""	m_freem(m);
}

int
bwfm_pci_msgbuf_h2d_mb_write""", """	if (m != NULL)
		m_freem(m);
}

int
bwfm_pci_msgbuf_h2d_mb_write""")
a, b = e.func_span("bwfm_pci_msgbuf_h2d_mb_write")
body = e.s[a:b]
body = body.replace("\tint s;\n\n\ts = splnet();\n", "\n\tmutex_enter(&sc->sc_sc.sc_mtx);\n")
body = body.replace("\t\tsplx(s);\n", "\t\tmutex_exit(&sc->sc_sc.sc_mtx);\n")
body = body.replace("\tsplx(s);\n", "\tmutex_exit(&sc->sc_sc.sc_mtx);\n")
e.s = e.s[:a] + body + e.s[b:]

# illumos: the lengths the dongle reports are bounded by the buffer
e.rep("""		m->m_len = m->m_pkthdr.len = letoh16(event->event_data_len);""",
      """		m->m_len = m->m_pkthdr.len = min(letoh16(event->event_data_len),
		    bwfm_mbuf_avail(m));""")
e.rep("""		m->m_len = m->m_pkthdr.len = letoh16(rx->data_len);""",
      """		m->m_len = m->m_pkthdr.len = min(letoh16(rx->data_len),
		    bwfm_mbuf_avail(m));""")

# illumos: rev >= 64 PCIe2 cores use the 0x2000 alias (see the attach)
e.rep("""	if (core->co_rev >= 64)
		sc->sc_pcireg64 = 1;
""", """	if (core->co_rev >= 64) {
		sc->sc_pcireg64 = 1;
		sc->sc_pcie_ioh = sc->sc_reg_ioh + 0x2000;
	}
""")

# illumos: no host capabilities, as Linux's brcmf_pcie_init_share_ram_info
# (which works on the 4364 with shared v7): with HOST_CAP written, the
# firmware announces "hostready:Y" and processed nothing (16,1 test).
e.rep("""		host_cap = sc->sc_shared_version;
		if (sc->sc_shared_flags & BWFM_SHARED_INFO_HOSTRDY_DB1)
			host_cap |= BWFM_SHARED_HOST_CAP_H2D_ENABLE_HOSTRDY;
		if (sc->sc_shared_flags & BWFM_SHARED_INFO_SHARED_DAR)
			host_cap |= BWFM_SHARED_HOST_CAP_H2D_DAR;
		host_cap |= BWFM_SHARED_HOST_CAP_DS_NO_OOB_DW;

		bus_space_write_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    sc->sc_shared_address + BWFM_SHARED_HOST_CAP, host_cap);
		bus_space_write_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    sc->sc_shared_address + BWFM_SHARED_HOST_CAP2, 0);
	}""", """		/*
		 * illumos: Linux's brcmf_pcie_init_share_ram_info writes
		 * no host capabilities and works on the 4364 (shared v7);
		 * written as OpenBSD does, the 4364 firmware took nothing
		 * from the rings.  Only the newer chips OpenBSD was made
		 * for (PCIe2 rev >= 64) get them.
		 */
		host_cap = sc->sc_shared_version;
		if (sc->sc_shared_flags & BWFM_SHARED_INFO_HOSTRDY_DB1)
			host_cap |= BWFM_SHARED_HOST_CAP_H2D_ENABLE_HOSTRDY;
		if (sc->sc_shared_flags & BWFM_SHARED_INFO_SHARED_DAR)
			host_cap |= BWFM_SHARED_HOST_CAP_H2D_DAR;
		host_cap |= BWFM_SHARED_HOST_CAP_DS_NO_OOB_DW;

		if (sc->sc_pcireg64) {
			bus_space_write_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
			    sc->sc_shared_address + BWFM_SHARED_HOST_CAP,
			    host_cap);
			bus_space_write_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
			    sc->sc_shared_address + BWFM_SHARED_HOST_CAP2, 0);
		}
	}""")

# illumos: the BCM43602's board data from its SROM/OTP as the host NVRAM
# (bwfm_srom.c), when no NVRAM file is installed
e.rep("""int		 bwfm_pci_read_otp(struct bwfm_pci_softc *);
""", """int		 bwfm_pci_read_otp(struct bwfm_pci_softc *);
int		 bwfm_pci_srom_nvram(struct bwfm_pci_softc *, u_char **,
		    size_t *, size_t *, uint8_t *);
extern int	 bwfm_nvram_mode;
""")
e.rep("""	    &nvram, &nvsize, &nvlen) != 0)
		return 1;
""", """	    &nvram, &nvsize, &nvlen) != 0)
		return 1;
	if (bwfm->sc_chip.ch_chip == BRCM_CC_43602_CHIP_ID &&
	    bwfm_nvram_mode == BWFM_NVRAM_FILE) {
		/* the installed NVRAM file with the board's MAC address */
		if (nvram == NULL)
			printf("%s: NVRAM mode 6: no NVRAM file, firmware "
			    "defaults\\n", DEVNAME(sc));
		else if (bwfm_pci_srom_nvram(sc, NULL, NULL, NULL,
		    srommac) != 0 ||
		    bwfm_nvram_setmac(nvram, nvlen, srommac) != 0)
			printf("%s: NVRAM mode 6: the file as it is (no board "
			    "MAC address, or no 17-character macaddr)\\n",
			    DEVNAME(sc));
		else
			printf("%s: NVRAM mode 6: the file with MAC "
			    "%02x:%02x:%02x:%02x:%02x:%02x\\n", DEVNAME(sc),
			    srommac[0], srommac[1], srommac[2], srommac[3],
			    srommac[4], srommac[5]);
	} else if (bwfm->sc_chip.ch_chip == BRCM_CC_43602_CHIP_ID) {
		if (nvram != NULL) {
			printf("%s: NVRAM file not used (bwfm_nvram_mode "
			    "%d)\\n", DEVNAME(sc), bwfm_nvram_mode);
			free(nvram, M_DEVBUF, nvsize);
			nvram = NULL;
			nvsize = nvlen = 0;
		}
		if (bwfm_pci_srom_nvram(sc, &nvram, &nvsize, &nvlen,
		    srommac) != 0)
			printf("%s: no NVRAM, firmware defaults\\n",
			    DEVNAME(sc));
	}
""")
# the random seed before the NVRAM: only for the chips Linux gives one
# (WCC_SEED in brcmf_pcie_devid_table); the BCM43602 firmware has none
e.rep("""	if (nvram) {
		addr = bwfm->sc_chip.ch_rambase + bwfm->sc_chip.ch_ramsize -
		    nvlen;
		for (i = 0; i < nvlen; i++)
			bus_space_write_1(sc->sc_tcm_iot, sc->sc_tcm_ioh,
			    addr + i, nvram[i]);

		footer.length""", """	if (nvram) {
		addr = bwfm->sc_chip.ch_rambase + bwfm->sc_chip.ch_ramsize -
		    nvlen;
		for (i = 0; i < nvlen; i++)
			bus_space_write_1(sc->sc_tcm_iot, sc->sc_tcm_ioh,
			    addr + i, nvram[i]);
		/* illumos: where the NVRAM went, for the 43602 bisection */
		printf("%s: NVRAM %u bytes at 0x%x-0x%x (firmware 0x%x-0x%x),"
		    " token 0x%08x\\n", DEVNAME(sc), (uint32_t)nvlen, addr,
		    addr + (uint32_t)nvlen - 1, bwfm->sc_chip.ch_rambase,
		    bwfm->sc_chip.ch_rambase + (uint32_t)size - 1,
		    bus_space_read_4(sc->sc_tcm_iot, sc->sc_tcm_ioh,
		    bwfm->sc_chip.ch_rambase + bwfm->sc_chip.ch_ramsize - 4));
	}

	if (nvram && bwfm->sc_chip.ch_chip != BRCM_CC_43602_CHIP_ID) {
		footer.length""")
a = e.s.index("int\nbwfm_pci_read_otp(struct bwfm_pci_softc *sc)")
e.s = e.s[:a] + """/*
 * illumos: the BCM43602 of the 2016-2017 MacBook Pros keeps its board data
 * (MAC address, antennas, PA and power tables) in the chip's SROM/OTP,
 * read by macOS's split-MAC driver; the FullMAC firmware does not read
 * it and, without a host NVRAM, runs on its defaults (MAC
 * 00:90:4c:0d:f4:3e).  Read the chipcommon SROM/OTP shadow and hand
 * the board data to the firmware as NVRAM text (bwfm_srom.c), as
 * Broadcom's host drivers do: a revision 12 or 11 SROM image
 * (sprom_read_pci, otp_read_pci: the OTP's hardware region), else a CIS
 * (srom_parsecis: the OTP's software region).  Only reads; SROMCONTROL's
 * OTP select bit is set for the OTP view and put back.  The MacBook Pro
 * 14,3 has a revision 12 image (Apple's signature, no CRC) in the SROM
 * view; its OTP holds only Apple's module string.
 *
 * The OTP layout (bcmotp.c, _ipxotp_init): the general-use region
 * header (HSB: hardware region end, SFB: software region end, in bits)
 * is 4 words before the hardware region, which starts at OTPLAYOUT's
 * offset (in bits) on newer chipcommons, at word 24 on older ones; the
 * software region follows the hardware one.
 *
 * bwfm_srom_dump (default off; "set bwfm:bwfm_srom_dump = 1" in
 * /etc/system) logs both views of the shadow and each attempt, for the
 * layout of boards whose data is in none of these forms.
 */
#define	BWFM_CC_OTPS		0x0010
#define	BWFM_CC_OTPL		0x001c
#define	 BWFM_CC_OTPL_HWRGN_OFF	0x00000fff	/* bits */
#define	BWFM_CC_CAP_SPROM	0x40000000
#define	BWFM_CC_SROMCTL_PRESENT	0x00000001
#define	BWFM_CC_SPROM		0x0800		/* the shadow: to 0xbff */
#define	BWFM_SHADOW_WORDS	512
#define	BWFM_OTPGU_OLD		20		/* REVB8_OTPGU_BASE */
#define	BWFM_BRCM_VENDOR	0x14e4	/* "vendid": the chip's, not Apple's */

int bwfm_srom_dump = 0;
/*
 * bwfm_nvram_mode: the BCM43602's host NVRAM (bwfm_util.h).  With the
 * SROM's revision 12 variables as they are (23512.7, mode 2) or only a
 * minimal set of them (23512.8, mode 1) the firmware does not come up;
 * with none it does (mode 0, the default until a mode is found that
 * works).  1 minimal, 2 all, 3 all but the aliases, 4 MAC address only,
 * 5 minimal under a revision 11 header (sromrev=11, vendid, devid),
 * 6 the installed NVRAM file with the SROM's MAC address, 7 the
 * variables of the public Apple 43602 NVRAMs under a revision 11 header,
 * 8 as 7 with their board identity.  In the other modes an NVRAM file is
 * not used.  "set bwfm:bwfm_nvram_mode = 6" in /etc/system.  With
 * bwfm_srom_dump, the first BWFM_NVRAM_DUMP_LINES lines are logged.
 */
int bwfm_nvram_mode = BWFM_NVRAM_OFF;
#define	BWFM_NVRAM_DUMP_LINES	64

static void
bwfm_pci_shadow_read(struct bwfm_pci_softc *sc, struct bwfm_core *core,
    uint8_t *buf)
{
	uint32_t page, cur = 0xffffffff, a;
	uint16_t w;
	int i;

	for (i = 0; i < BWFM_SHADOW_WORDS; i++) {
		a = core->co_base + BWFM_CC_SPROM + 2 * i;
		page = a & ~(BWFM_PCI_BAR0_REG_SIZE - 1);
		if (page != cur) {
			pci_conf_write(sc->sc_pc, sc->sc_tag,
			    BWFM_PCI_BAR0_WINDOW, page);
			cur = page;
		}
		w = bus_space_read_2(sc->sc_reg_iot, sc->sc_reg_ioh,
		    a & (BWFM_PCI_BAR0_REG_SIZE - 1));
		buf[2 * i] = w & 0xff;
		buf[2 * i + 1] = w >> 8;
	}
}

static uint16_t
bwfm_shadow_word(const uint8_t *b, int i)
{
	return (b[2 * i] | b[2 * i + 1] << 8);
}

static void
bwfm_pci_shadow_dump(struct bwfm_pci_softc *sc, const char *view,
    const uint8_t *b)
{
	int i, j, blank = 0;

	for (i = 0; i < BWFM_SHADOW_WORDS; i += 16) {
		for (j = 0; j < 32 && b[2 * i + j] == 0xff; j++)
			;
		if (j == 32) {
			blank++;
			continue;
		}
		if (blank > 0)
			printf("%s: %s: %d lines of ffff\\n", DEVNAME(sc), view,
			    blank);
		blank = 0;
		printf("%s: %s %03x: %04x %04x %04x %04x %04x %04x %04x %04x "
		    "%04x %04x %04x %04x %04x %04x %04x %04x\\n", DEVNAME(sc),
		    view, i,
		    bwfm_shadow_word(b, i), bwfm_shadow_word(b, i + 1),
		    bwfm_shadow_word(b, i + 2), bwfm_shadow_word(b, i + 3),
		    bwfm_shadow_word(b, i + 4), bwfm_shadow_word(b, i + 5),
		    bwfm_shadow_word(b, i + 6), bwfm_shadow_word(b, i + 7),
		    bwfm_shadow_word(b, i + 8), bwfm_shadow_word(b, i + 9),
		    bwfm_shadow_word(b, i + 10), bwfm_shadow_word(b, i + 11),
		    bwfm_shadow_word(b, i + 12), bwfm_shadow_word(b, i + 13),
		    bwfm_shadow_word(b, i + 14), bwfm_shadow_word(b, i + 15));
	}
	if (blank > 0)
		printf("%s: %s: %d lines of ffff\\n", DEVNAME(sc), view, blank);
}

int
bwfm_pci_srom_nvram(struct bwfm_pci_softc *sc, u_char **nvram,
    size_t *nvsize, size_t *nvlen, uint8_t *macp)
{
	static const char *viewname[2] = { "SROM shadow", "OTP shadow" };
	struct bwfm_softc *bwfm = (void *)sc;
	struct bwfm_core *core;
	struct bwfm_cis_info ci;
	uint32_t cap, sromctl, otps, otpl;
	uint8_t *sh, *b, mac[6];
	int start[8], nstart = 0, gu[2], ngu = 0, hw, sw;
	int i, j, k, n = -1, nview = 1, rev;
	char *txt;

	core = bwfm_chip_get_core(bwfm, BWFM_AGENT_CORE_CHIPCOMMON);
	if (core == NULL)
		return 1;
	bwfm_pci_select_core(sc, BWFM_AGENT_CORE_CHIPCOMMON);
	cap = bus_space_read_4(sc->sc_reg_iot, sc->sc_reg_ioh,
	    BWFM_CHIP_REG_CAPABILITIES);
	sromctl = bus_space_read_4(sc->sc_reg_iot, sc->sc_reg_ioh,
	    BWFM_CHIP_REG_SROMCONTROL);
	otps = bus_space_read_4(sc->sc_reg_iot, sc->sc_reg_ioh, BWFM_CC_OTPS);
	otpl = bus_space_read_4(sc->sc_reg_iot, sc->sc_reg_ioh, BWFM_CC_OTPL);
	printf("%s: SROM: chipcommon rev %u, capabilities 0x%08x, "
	    "sromcontrol 0x%08x, OTP status 0x%08x, layout 0x%08x\\n",
	    DEVNAME(sc), core->co_rev, cap, sromctl, otps, otpl);
	if ((sromctl & (BWFM_CC_SROMCTL_PRESENT |
	    BWFM_CHIP_REG_SROMCONTROL_OTP_PRESENT)) == 0) {
		printf("%s: SROM: neither SPROM nor OTP present\\n",
		    DEVNAME(sc));
		return 1;
	}

	/* view 0: as the chip has it; view 1: with the OTP selected */
	sh = malloc(2 * 2 * BWFM_SHADOW_WORDS, M_TEMP, M_WAITOK);
	bwfm_pci_shadow_read(sc, core, sh);
	if ((sromctl & BWFM_CHIP_REG_SROMCONTROL_OTP_PRESENT) &&
	    !(sromctl & BWFM_CHIP_REG_SROMCONTROL_OTPSEL)) {
		bwfm_pci_select_core(sc, BWFM_AGENT_CORE_CHIPCOMMON);
		bus_space_write_4(sc->sc_reg_iot, sc->sc_reg_ioh,
		    BWFM_CHIP_REG_SROMCONTROL,
		    sromctl | BWFM_CHIP_REG_SROMCONTROL_OTPSEL);
		bwfm_pci_shadow_read(sc, core, sh + 2 * BWFM_SHADOW_WORDS);
		bwfm_pci_select_core(sc, BWFM_AGENT_CORE_CHIPCOMMON);
		bus_space_write_4(sc->sc_reg_iot, sc->sc_reg_ioh,
		    BWFM_CHIP_REG_SROMCONTROL, sromctl);
		nview = 2;
	}
	if (bwfm_srom_dump)
		for (j = 0; j < nview; j++)
			bwfm_pci_shadow_dump(sc, viewname[j],
			    sh + j * 2 * BWFM_SHADOW_WORDS);

	/* where the OTP regions may start, in words */
	hw = (otpl & BWFM_CC_OTPL_HWRGN_OFF) / 16;
	if (hw >= 4 && hw < BWFM_SHADOW_WORDS)
		gu[ngu++] = hw - 4;
	if (hw != BWFM_OTPGU_OLD + 4)
		gu[ngu++] = BWFM_OTPGU_OLD;
	start[nstart++] = 0;
	for (k = 0; k < ngu; k++)
		start[nstart++] = gu[k] + 4;
	for (j = 0; j < nview; j++) {
		b = sh + j * 2 * BWFM_SHADOW_WORDS;
		for (k = 0; k < ngu; k++) {
			sw = bwfm_shadow_word(b, gu[k]) / 16;
			if (bwfm_srom_dump)
				printf("%s: %s: general-use header at word "
				    "%d: %04x %04x %04x %04x\\n", DEVNAME(sc),
				    viewname[j], gu[k], bwfm_shadow_word(b, gu[k]),
				    bwfm_shadow_word(b, gu[k] + 1),
				    bwfm_shadow_word(b, gu[k] + 2),
				    bwfm_shadow_word(b, gu[k] + 3));
			for (i = 0; i < nstart && start[i] != sw; i++)
				;
			if (sw > gu[k] + 4 && sw < BWFM_SHADOW_WORDS &&
			    i == nstart && nstart < 8)
				start[nstart++] = sw;
		}
	}

	txt = malloc(BWFM_SROM_NVRAM_MAX, M_TEMP, M_WAITOK);
	/* a revision 12 SROM image: the whole shadow */
	for (j = 0; j < nview && n <= 0; j++) {
		b = sh + j * 2 * BWFM_SHADOW_WORDS;
		rev = bwfm_srom12_check(b, BWFM_SROM12_BYTES);
		if (bwfm_srom_dump)
			printf("%s: %s: SROM revision 12 %s\\n", DEVNAME(sc),
			    viewname[j], rev < 0 ? "not found" :
			    rev == 0 ? "found, no CRC" : "found");
		if (rev >= 0)
			n = bwfm_srom12_nvram(b, BWFM_SROM12_BYTES,
			    BWFM_BRCM_VENDOR, txt, BWFM_SROM_NVRAM_MAX, mac);
		if (n > 0)
			printf("%s: board data from the %s revision 12 "
			    "SROM image%s\\n", DEVNAME(sc), viewname[j],
			    rev == 0 ? " (no CRC)" : "");
	}
	/* a revision 11 SROM image */
	for (j = 0; j < nview && n <= 0; j++) {
		b = sh + j * 2 * BWFM_SHADOW_WORDS;
		for (i = 0; i < nstart && n <= 0; i++) {
			if (start[i] * 2 + BWFM_SROM11_BYTES >
			    2 * BWFM_SHADOW_WORDS ||
			    bwfm_shadow_word(b, start[i]) == 0xffff)
				continue;
			rev = bwfm_srom_check(b + start[i] * 2,
			    BWFM_SROM11_BYTES);
			if (bwfm_srom_dump)
				printf("%s: %s word %d: SROM revision %u%s\\n",
				    DEVNAME(sc), viewname[j], start[i],
				    b[start[i] * 2 + BWFM_SROM11_BYTES - 2],
				    rev < 0 ? ", bad CRC" : "");
			if (rev == 11)
				n = bwfm_srom11_nvram(b + start[i] * 2,
				    BWFM_SROM11_BYTES, BWFM_BRCM_VENDOR, txt,
				    BWFM_SROM_NVRAM_MAX, mac);
			if (n > 0)
				printf("%s: board data from the %s SROM image "
				    "at word %d\\n", DEVNAME(sc), viewname[j],
				    start[i]);
		}
	}
	/* a CIS */
	for (j = 0; j < nview && n <= 0; j++) {
		b = sh + j * 2 * BWFM_SHADOW_WORDS;
		for (i = 0; i < nstart && n <= 0; i++) {
			if (bwfm_shadow_word(b, start[i]) == 0xffff)
				continue;
			n = bwfm_cis_nvram(b + start[i] * 2,
			    2 * (BWFM_SHADOW_WORDS - start[i]),
			    BWFM_BRCM_VENDOR, txt, BWFM_SROM_NVRAM_MAX, mac,
			    &ci);
			if (bwfm_srom_dump)
				printf("%s: %s word %d: CIS %s, %d board "
				    "variable tuples, %d others (%02x %02x %02x "
				    "%02x), %d bytes\\n", DEVNAME(sc),
				    viewname[j], start[i],
				    n > 0 ? "found" : "not found", ci.ci_known,
				    ci.ci_unknown, ci.ci_unk[0], ci.ci_unk[1],
				    ci.ci_unk[2], ci.ci_unk[3], (int)ci.ci_end);
		}
	}
	free(sh, M_TEMP, 2 * 2 * BWFM_SHADOW_WORDS);
	if (n <= 0) {
		free(txt, M_TEMP, BWFM_SROM_NVRAM_MAX);
		return 1;
	}

	memcpy(macp, mac, sizeof (mac));
	if (nvram == NULL) {
		/* the MAC address only (bwfm_nvram_mode 6) */
		free(txt, M_TEMP, BWFM_SROM_NVRAM_MAX);
		return 0;
	}

	/* what goes to the firmware: bwfm_nvram_mode (bwfm_util.h) */
	k = n;
	n = bwfm_nvram_filter(txt, n, bwfm_nvram_mode);
	if (bwfm_nvram_mode == BWFM_NVRAM_R11MIN ||
	    bwfm_nvram_mode == BWFM_NVRAM_R11 ||
	    bwfm_nvram_mode == BWFM_NVRAM_R11REF)
		n = bwfm_nvram_r11_header(txt, n, BWFM_SROM_NVRAM_MAX,
		    bwfm_nvram_mode, BWFM_BRCM_VENDOR,
		    pci_conf_read(sc->sc_pc, sc->sc_tag, 0) >> 16);
	printf("%s: board data: MAC %02x:%02x:%02x:%02x:%02x:%02x, "
	    "NVRAM mode %d: %d of %d bytes\\n", DEVNAME(sc), mac[0], mac[1],
	    mac[2], mac[3], mac[4], mac[5], bwfm_nvram_mode, n, k);
	if (bwfm_srom_dump) {
		for (i = 0, j = 0, k = 0; i < n && k < BWFM_NVRAM_DUMP_LINES;
		    i++) {
			if (txt[i] != '\\n')
				continue;
			txt[i] = '\\0';
			printf("%s: NVRAM %s\\n", DEVNAME(sc), txt + j);
			txt[i] = '\\n';
			j = i + 1;
			k++;
		}
	}
	if (n <= 0) {
		free(txt, M_TEMP, BWFM_SROM_NVRAM_MAX);
		return 1;
	}

	*nvram = malloc(n, M_DEVBUF, M_WAITOK);
	memcpy(*nvram, txt, n);
	free(txt, M_TEMP, BWFM_SROM_NVRAM_MAX);
	*nvsize = n;
	if (bwfm_nvram_convert(0, nvram, nvsize, nvlen)) {
		free(*nvram, M_DEVBUF, *nvsize);
		*nvram = NULL;
		return 1;
	}
	return 0;
}

""" + e.s[a:]

# illumos: the board's MAC address for an NVRAM file (bwfm_nvram_mode 6)
e.rep("""	u_char *ucode, *nvram;
	size_t size, nvsize, nvlen;
	uint32_t d2h_w_idx_ptr, d2h_r_idx_ptr;""", """	u_char *ucode, *nvram;
	size_t size, nvsize, nvlen;
	uint8_t srommac[6];
	uint32_t d2h_w_idx_ptr, d2h_r_idx_ptr;""")

# illumos: the last RAM word when the firmware does not come up (its
# NVRAM token unchanged: the firmware stopped before handing over)
e.rep("""		printf("%s: firmware did not come up\\n", DEVNAME(sc));""",
"""		printf("%s: firmware did not come up (last RAM word 0x%08x)\\n",
		    DEVNAME(sc), shared);""")

e.s = re.sub(r"(?<![_a-zA-Z])delay\(", "DELAY(", e.s)
e.save()
