# bwfmvar.h for illumos: no ifmedia, Linux's 16-byte OTP parameters, the
# illumos softc fields and the prototypes the illumos files share.
import sys
sys.path.insert(0, sys.argv[2])
from edlib import Ed
e = Ed(sys.argv[1])
# PCIe only: no BCDC protocol (SDIO/USB)
e.rep("""extern struct bwfm_proto_ops bwfm_proto_bcdc_ops;
""", "")
e.rep("""	struct ieee80211com	 sc_ic;
	struct ifmedia		 sc_media;
""", """	struct ieee80211com	 sc_ic;
""")
e.rep("""	char			 sc_board_type[128];
	char			 sc_module[8];
	char			 sc_vendor[8];
	char			 sc_modrev[8];
};
""", """	char			 sc_board_type[128];
	char			 sc_module[16];
	char			 sc_vendor[16];
	char			 sc_modrev[16];

	/* illumos (bwfm_illumos.c) */
	kmutex_t		 sc_mtx;	/* rings, pkt ids, ioctls */
	kcondvar_t		 sc_ioctl_cv;	/* ioctl and mailbox done */
	kmutex_t		 sc_cmd_mtx;	/* sc_cmdq, sc_evml, filters */
	mac_handle_t		 sc_mh;
	int			 sc_running;	/* mac started */
	int			 sc_tx_blocked;	/* mac_tx_update() owed */
	int			 sc_scanning;	/* firmware escan running */
	int			 sc_stage;	/* bwfm-init-stage */
	char			 sc_antenna_sku[3];
	int			 sc_otp_valid;
	uint64_t		 sc_ipackets, sc_opackets;
	uint64_t		 sc_rbytes, sc_obytes;
	uint64_t		 sc_ierrors, sc_oerrors;
	uint64_t		 sc_norcvbuf, sc_noxmtbuf;
#define	BWFM_MCAST_MAX		32
	uint8_t			 sc_mcast[BWFM_MCAST_MAX][ETHER_ADDR_LEN];
	int			 sc_nmcast;	/* > BWFM_MCAST_MAX: all */
	int			 sc_promisc;
};
""")
e.rep("""void bwfm_attach(struct bwfm_softc *);
void bwfm_attachhook(struct device *);
int bwfm_preinit(struct bwfm_softc *);
void bwfm_cleanup(struct bwfm_softc *);
int bwfm_detach(struct bwfm_softc *, int);
int bwfm_activate(struct bwfm_softc *, int);
""", """void bwfm_attach(struct bwfm_softc *);
int bwfm_preinit(struct bwfm_softc *);
void bwfm_cleanup(struct bwfm_softc *);
int bwfm_detach(struct bwfm_softc *, int);
int bwfm_init(struct bwfm_softc *);
void bwfm_stop(struct bwfm_softc *);
void bwfm_chip_detach(struct bwfm_softc *);
void bwfm_iff(struct bwfm_softc *);
void bwfm_scan(struct bwfm_softc *);
void bwfm_scan_abort(struct bwfm_softc *);
int bwfm_newstate(struct ieee80211com *, enum ieee80211_state, int);
int bwfm_key_set(struct ieee80211com *, const struct ieee80211_key *,
    const uint8_t *);
int bwfm_key_delete(struct ieee80211com *, const struct ieee80211_key *);
""")
e.rep("""int bwfm_nvram_convert(int, u_char **, size_t *, size_t *);
int bwfm_loadfirmware(struct bwfm_softc *, const char *, const char *,
    u_char **, size_t *, u_char **, size_t *, size_t *);""", """int bwfm_nvram_convert(int, u_char **, size_t *, size_t *);
int bwfm_loadfirmware(struct bwfm_softc *, const char *, const char *,
    u_char **, size_t *, u_char **, size_t *, size_t *);
int bwfm_fwvar_var_set_int(struct bwfm_softc *, char *, uint32_t);
int bwfm_fwvar_var_get_int(struct bwfm_softc *, char *, uint32_t *);
int bwfm_fwvar_var_set_data(struct bwfm_softc *, char *, void *, size_t);
int bwfm_fwvar_var_get_data(struct bwfm_softc *, char *, void *, size_t);
int bwfm_fwvar_cmd_set_int(struct bwfm_softc *, int, uint32_t);
int bwfm_fwvar_cmd_get_int(struct bwfm_softc *, int, uint32_t *);
int bwfm_fwvar_cmd_set_data(struct bwfm_softc *, int, void *, size_t);
int bwfm_fwvar_cmd_get_data(struct bwfm_softc *, int, void *, size_t);

/* illumos: bwfm_illumos.c */
#define	BWFM_IC2SC(ic)	\\
	((struct bwfm_softc *)((caddr_t)(ic) - offsetof(struct bwfm_softc, sc_ic)))
#define	BWFM_MAX_BOARD_TYPES	6
int bwfm_illumos_pci_setup(dev_info_t *, ddi_acc_handle_t *,
    bus_space_tag_t *, bus_space_handle_t *, bus_size_t *,
    bus_space_tag_t *, bus_space_handle_t *, bus_size_t *);
void bwfm_illumos_pci_teardown(ddi_acc_handle_t *, bus_space_tag_t *,
    bus_space_tag_t *);
void bwfm_illumos_pci_master(ddi_acc_handle_t);
void bwfm_illumos_pci_state(ddi_acc_handle_t, uint16_t *, uint16_t *);
int bwfm_illumos_intr_setup(dev_info_t *, uint_t (*)(caddr_t, caddr_t),
    caddr_t, ddi_intr_handle_t *, uint_t *, int *);
int bwfm_illumos_intr_enable(ddi_intr_handle_t, int);
int bwfm_illumos_intr_disable(ddi_intr_handle_t, int);
void bwfm_illumos_intr_teardown(ddi_intr_handle_t, int);
void bwfm_illumos_board_type(dev_info_t *, char *, size_t, char *, size_t);
void bwfm_illumos_props(dev_info_t *, struct bwfm_softc *);
int bwfm_illumos_mac_attach(struct bwfm_softc *);
int bwfm_illumos_mac_detach(struct bwfm_softc *);
void bwfm_mac_rx(struct bwfm_softc *, struct mbuf_list *);
void bwfm_tx_update(struct bwfm_softc *);
int bwfm_classify(struct mbuf *);
mblk_t *bwfm_scan_beacon(struct bwfm_softc *, const uint8_t *, size_t,
    int *);""")
e.save()
