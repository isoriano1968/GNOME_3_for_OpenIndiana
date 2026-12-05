import sys
sys.path.insert(0, sys.argv[2])
from edlib import Ed
e = Ed(sys.argv[1])

# --- includes: the illumos compat header instead of OpenBSD's kernel headers
a = e.s.index('#include "bpfilter.h"')
b = e.s.index('#include <dev/ic/bwfmvar.h>')
e.s = e.s[:a] + '#include "bwfm_compat.h"\n\n' + e.s[b:]

# --- prototypes of the ifnet/OpenBSD-net80211 functions this port drops
for old in [
"""void	 bwfm_start(struct ifnet *);
void	 bwfm_init(struct ifnet *);
void	 bwfm_stop(struct ifnet *);
void	 bwfm_iff(struct bwfm_softc *);
void	 bwfm_watchdog(struct ifnet *);
void	 bwfm_update_node(void *, struct ieee80211_node *);
void	 bwfm_update_nodes(struct bwfm_softc *);
int	 bwfm_ioctl(struct ifnet *, u_long, caddr_t);
int	 bwfm_media_change(struct ifnet *);
""",
"""int	 bwfm_set_key(struct ieee80211com *, struct ieee80211_node *,
	     struct ieee80211_key *);
void	 bwfm_delete_key(struct ieee80211com *, struct ieee80211_node *,
	     struct ieee80211_key *);
int	 bwfm_send_mgmt(struct ieee80211com *, struct ieee80211_node *,
	     int, int, int);
int	 bwfm_newstate(struct ieee80211com *, enum ieee80211_state, int);
""",
"""void	 bwfm_set_key_cb(struct bwfm_softc *, void *);
void	 bwfm_delete_key_cb(struct bwfm_softc *, void *);
""",
"""struct mbuf *bwfm_newbuf(void);
""",
"""extern void ieee80211_node2req(struct ieee80211com *,
	     const struct ieee80211_node *, struct ieee80211_nodereq *);
extern void ieee80211_req2node(struct ieee80211com *,
	     const struct ieee80211_nodereq *, struct ieee80211_node *);
""",
"""struct cfdriver bwfm_cd = {
	NULL, "bwfm", DV_IFNET
};
""",
"""int	 bwfm_fwvar_var_set_int(struct bwfm_softc *, char *, uint32_t);
""",
"""void	 bwfm_scan(struct bwfm_softc *);
void	 bwfm_scan_abort(struct bwfm_softc *);
""",
]:
    e.rep(old, "")

e.rep("""void	 bwfm_scan_node(struct bwfm_softc *, struct bwfm_bss_info *, size_t);
""", """void	 bwfm_scan_node(struct bwfm_softc *, struct bwfm_bss_info *, size_t);

/* The rate sets net80211 needs per mode (OpenBSD's ieee80211_std_*). */
static const struct ieee80211_rateset bwfm_rateset_11b =
	{ 4, { 2, 4, 11, 22 } };
static const struct ieee80211_rateset bwfm_rateset_11g =
	{ 12, { 2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108 } };
static const struct ieee80211_rateset bwfm_rateset_11a =
	{ 8, { 12, 18, 24, 36, 48, 72, 96, 108 } };
""")

# --- attach: the net80211 part is done by the illumos attachment
e.func_replace("bwfm_attach", """void
bwfm_attach(struct bwfm_softc *sc)
{
	struct ieee80211com *ic = &sc->sc_ic;

	TAILQ_INIT(&sc->sc_bcdc_rxctlq);

	/* Init host async commands ring. */
	sc->sc_cmdq.cur = sc->sc_cmdq.next = sc->sc_cmdq.queued = 0;
	sc->sc_taskq = taskq_create(DEVNAME(sc), 1, IPL_SOFTNET, 0);
	task_set(&sc->sc_task, bwfm_task, sc);
	ml_init(&sc->sc_evml);

	ic->ic_phytype = IEEE80211_T_OFDM;	/* not only, but not used */
	ic->ic_opmode = IEEE80211_M_STA;	/* default to BSS mode */
	ic->ic_state = IEEE80211_S_INIT;
	ic->ic_maxrssi = 100;			/* dBm + 100, see scan */

	ic->ic_caps =
	    IEEE80211_C_WEP |
	    IEEE80211_C_WPA |		/* WPA/RSN, 4-way handshake by wpad */
	    IEEE80211_C_SHPREAMBLE |
	    IEEE80211_C_SHSLOT;

	/* the channels and rates follow from the firmware: bwfm_preinit */
}
""")
e.func_delete("bwfm_attachhook")

e.rep("""	if (bwfm_fwvar_var_get_data(sc, "cur_etheraddr", ic->ic_myaddr,
	    sizeof(ic->ic_myaddr))) {
		printf("%s: could not read mac address\\n", DEVNAME(sc));
		return 1;
	}

	printf("%s: address %s\\n", DEVNAME(sc), ether_sprintf(ic->ic_myaddr));
""", """	if (bwfm_fwvar_var_get_data(sc, "cur_etheraddr", ic->ic_macaddr,
	    sizeof(ic->ic_macaddr))) {
		printf("%s: could not read mac address\\n", DEVNAME(sc));
		return 1;
	}

	printf("%s: address %s\\n", DEVNAME(sc), ether_sprintf(ic->ic_macaddr));
""")
e.rep("""	struct ieee80211com *ic = &sc->sc_ic;
	struct ifnet *ifp = &ic->ic_if;
	int i, j, nbands, nmode, vhtmode;
	uint32_t bandlist[3], tmp;
""", """	struct ieee80211com *ic = &sc->sc_ic;
	int i, j, nbands;
	uint32_t nmode, vhtmode;
	uint32_t bandlist[3], tmp;
""")
e.rep("""	if (bwfm_fwvar_var_get_int(sc, "scan_ver", &sc->sc_scan_ver))
		sc->sc_scan_ver = 0;""", """	if (bwfm_fwvar_var_get_int(sc, "scan_ver", &tmp))
		sc->sc_scan_ver = 0;
	else
		sc->sc_scan_ver = tmp;""")
e.rep("""			ic->ic_sup_rates[IEEE80211_MODE_11B] =
			    ieee80211_std_rateset_11b;
			ic->ic_sup_rates[IEEE80211_MODE_11G] =
			    ieee80211_std_rateset_11g;

			for (j = 0; j < nitems(bwfm_2ghz_channels); j++) {
				uint8_t chan = bwfm_2ghz_channels[j];
				ic->ic_channels[chan].ic_freq =
				    ieee80211_ieee2mhz(chan, IEEE80211_CHAN_2GHZ);
				ic->ic_channels[chan].ic_flags =
				    IEEE80211_CHAN_CCK | IEEE80211_CHAN_OFDM |
				    IEEE80211_CHAN_DYN | IEEE80211_CHAN_2GHZ;
				if (nmode)
					ic->ic_channels[chan].ic_flags |=
					    IEEE80211_CHAN_HT;
				/* VHT is 5GHz only */
			}""", """			ic->ic_sup_rates[IEEE80211_MODE_11B] =
			    bwfm_rateset_11b;
			ic->ic_sup_rates[IEEE80211_MODE_11G] =
			    bwfm_rateset_11g;

			for (j = 0; j < nitems(bwfm_2ghz_channels); j++) {
				uint8_t chan = bwfm_2ghz_channels[j];
				ic->ic_sup_channels[chan].ich_freq =
				    ieee80211_ieee2mhz(chan, IEEE80211_CHAN_2GHZ);
				ic->ic_sup_channels[chan].ich_flags =
				    IEEE80211_CHAN_CCK | IEEE80211_CHAN_OFDM |
				    IEEE80211_CHAN_DYN | IEEE80211_CHAN_2GHZ;
				/*
				 * HT/VHT are the firmware's business (FullMAC):
				 * illumos net80211 only keeps the legacy modes.
				 */
			}""")
e.rep("""			ic->ic_sup_rates[IEEE80211_MODE_11A] =
			    ieee80211_std_rateset_11a;

			for (j = 0; j < nitems(bwfm_5ghz_channels); j++) {
				uint8_t chan = bwfm_5ghz_channels[j];
				ic->ic_channels[chan].ic_freq =
				    ieee80211_ieee2mhz(chan, IEEE80211_CHAN_5GHZ);
				ic->ic_channels[chan].ic_flags =
				    IEEE80211_CHAN_A;
				if (nmode)
					ic->ic_channels[chan].ic_flags |=
					    IEEE80211_CHAN_HT;
				if (vhtmode)
					ic->ic_channels[chan].ic_flags |=
					    IEEE80211_CHAN_VHT;
			}""", """			ic->ic_sup_rates[IEEE80211_MODE_11A] =
			    bwfm_rateset_11a;

			for (j = 0; j < nitems(bwfm_5ghz_channels); j++) {
				uint8_t chan = bwfm_5ghz_channels[j];
				ic->ic_sup_channels[chan].ich_freq =
				    ieee80211_ieee2mhz(chan, IEEE80211_CHAN_5GHZ);
				ic->ic_sup_channels[chan].ich_flags =
				    IEEE80211_CHAN_5GHZ | IEEE80211_CHAN_OFDM;
			}""")
e.rep("""	/* Configure channel information obtained from firmware. */
	ieee80211_channel_init(ifp);

	/* Configure MAC address. */
	if (if_setlladdr(ifp, ic->ic_myaddr))
		printf("%s: could not set MAC address\\n", DEVNAME(sc));

	ieee80211_media_init(ifp, bwfm_media_change, ieee80211_media_status);
	return 0;
}""", """	return 0;
}""")

e.func_replace("bwfm_detach", """int
bwfm_detach(struct bwfm_softc *sc, int flags)
{
	task_del(sc->sc_taskq, &sc->sc_task);
	taskq_barrier(sc->sc_taskq);
	taskq_destroy(sc->sc_taskq);

	bwfm_cleanup(sc);
	return 0;
}""")
e.func_delete("bwfm_activate")
e.func_delete("bwfm_start")

e.func_replace("bwfm_init", """int
bwfm_init(struct bwfm_softc *sc)
{
	struct ieee80211com *ic = &sc->sc_ic;
	uint8_t evmask[BWFM_EVENT_MASK_LEN];
	struct bwfm_join_pref_params join_pref[2];
	int pm;

	if (!sc->sc_initialized) {
		if (sc->sc_bus_ops->bs_preinit != NULL &&
		    sc->sc_bus_ops->bs_preinit(sc)) {
			printf("%s: could not init bus\\n", DEVNAME(sc));
			return EIO;
		}
		if (bwfm_preinit(sc)) {
			printf("%s: could not init\\n", DEVNAME(sc));
			return EIO;
		}
		sc->sc_initialized = 1;
	} else {
		/* Update MAC in case the upper layers changed it. */
		if (bwfm_fwvar_var_set_data(sc, "cur_etheraddr",
		    ic->ic_macaddr, sizeof(ic->ic_macaddr))) {
			printf("%s: could not write MAC address\\n",
			    DEVNAME(sc));
			return EIO;
		}
	}

	if (bwfm_fwvar_var_set_int(sc, "mpc", 1)) {
		printf("%s: could not set mpc\\n", DEVNAME(sc));
		return EIO;
	}

	/* Select target by RSSI (boost on 5GHz) */
	join_pref[0].type = BWFM_JOIN_PREF_RSSI_DELTA;
	join_pref[0].len = 2;
	join_pref[0].rssi_gain = BWFM_JOIN_PREF_RSSI_BOOST;
	join_pref[0].band = BWFM_JOIN_PREF_BAND_5G;
	join_pref[1].type = BWFM_JOIN_PREF_RSSI;
	join_pref[1].len = 2;
	join_pref[1].rssi_gain = 0;
	join_pref[1].band = 0;
	if (bwfm_fwvar_var_set_data(sc, "join_pref", join_pref,
	    sizeof(join_pref))) {
		printf("%s: could not set join pref\\n", DEVNAME(sc));
		return EIO;
	}

#define BWFM_EVENT(event) evmask[(event) / 8] |= 1 << ((event) % 8)
	memset(evmask, 0, sizeof(evmask));
	BWFM_EVENT(BWFM_E_IF);
	BWFM_EVENT(BWFM_E_LINK);
	BWFM_EVENT(BWFM_E_AUTH);
	BWFM_EVENT(BWFM_E_ASSOC);
	BWFM_EVENT(BWFM_E_EAPOL_MSG);
	BWFM_EVENT(BWFM_E_DEAUTH);
	BWFM_EVENT(BWFM_E_DISASSOC);
	BWFM_EVENT(BWFM_E_ESCAN_RESULT);
#undef BWFM_EVENT

	if (bwfm_fwvar_var_set_data(sc, "event_msgs", evmask, sizeof(evmask))) {
		printf("%s: could not set event mask\\n", DEVNAME(sc));
		return EIO;
	}

	if (bwfm_fwvar_cmd_set_int(sc, BWFM_C_SET_SCAN_CHANNEL_TIME,
	    BWFM_DEFAULT_SCAN_CHANNEL_TIME)) {
		printf("%s: could not set scan channel time\\n", DEVNAME(sc));
		return EIO;
	}
	if (bwfm_fwvar_cmd_set_int(sc, BWFM_C_SET_SCAN_UNASSOC_TIME,
	    BWFM_DEFAULT_SCAN_UNASSOC_TIME)) {
		printf("%s: could not set scan unassoc time\\n", DEVNAME(sc));
		return EIO;
	}
	if (bwfm_fwvar_cmd_set_int(sc, BWFM_C_SET_SCAN_PASSIVE_TIME,
	    BWFM_DEFAULT_SCAN_PASSIVE_TIME)) {
		printf("%s: could not set scan passive time\\n", DEVNAME(sc));
		return EIO;
	}

	/* Fast power saving: we are a station. */
	pm = BWFM_PM_FAST_PS;
	if (bwfm_fwvar_cmd_set_int(sc, BWFM_C_SET_PM, pm)) {
		printf("%s: could not set power\\n", DEVNAME(sc));
		return EIO;
	}

	bwfm_fwvar_var_set_int(sc, "txbf", 1);
	bwfm_fwvar_cmd_set_int(sc, BWFM_C_UP, 0);
	bwfm_fwvar_cmd_set_int(sc, BWFM_C_SET_INFRA, 1);
	bwfm_fwvar_cmd_set_int(sc, BWFM_C_SET_AP, 0);

	/*
	 * Disable all offloading (ARP, NDP, TCP/UDP cksum).  Keeping ND
	 * offload off matters on the 4355/4364 (t2linux 9006: with ndoe
	 * on, their firmware answers neighbour solicitations wrongly).
	 */
	bwfm_fwvar_var_set_int(sc, "arp_ol", 0);
	bwfm_fwvar_var_set_int(sc, "arpoe", 0);
	bwfm_fwvar_var_set_int(sc, "ndoe", 0);
	bwfm_fwvar_var_set_int(sc, "toe", 0);

	/*
	 * The firmware supplicant can handle the WPA handshake for
	 * us, but we honestly want to do this ourselves, so disable
	 * the firmware supplicant and let our stack handle it
	 * (illumos: wpad, EAPOL as data frames).
	 */
	bwfm_fwvar_var_set_int(sc, "sup_wpa", 0);

	bwfm_iff(sc);

	sc->sc_running = 1;
	return 0;
}""")

e.func_replace("bwfm_stop", """void
bwfm_stop(struct bwfm_softc *sc)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct bwfm_join_params join;

	sc->sc_tx_timer = 0;
	sc->sc_running = 0;

	ieee80211_new_state(ic, IEEE80211_S_INIT, -1);

	memset(&join, 0, sizeof(join));
	bwfm_fwvar_cmd_set_data(sc, BWFM_C_SET_SSID, &join, sizeof(join));
	bwfm_fwvar_cmd_set_int(sc, BWFM_C_DOWN, 1);
	bwfm_fwvar_cmd_set_int(sc, BWFM_C_SET_AP, 0);
	bwfm_fwvar_cmd_set_int(sc, BWFM_C_SET_INFRA, 0);
	bwfm_fwvar_cmd_set_int(sc, BWFM_C_UP, 1);
	bwfm_fwvar_cmd_set_int(sc, BWFM_C_SET_PM, BWFM_PM_FAST_PS);
	bwfm_fwvar_var_set_int(sc, "mpc", 1);

	if (sc->sc_bus_ops->bs_stop)
		sc->sc_bus_ops->bs_stop(sc);
}""")

e.func_replace("bwfm_iff", """void
bwfm_iff(struct bwfm_softc *sc)
{
	size_t mcastlen;
	char *mcast;
	uint32_t n;
	int allmulti;

	/* the addresses come from mc_multicst(9E): bwfm_illumos.c */
	allmulti = sc->sc_promisc || sc->sc_nmcast > BWFM_MCAST_MAX;
	n = allmulti ? 0 : sc->sc_nmcast;

	mcastlen = sizeof(uint32_t) + n * ETHER_ADDR_LEN;
	mcast = malloc(mcastlen, M_TEMP, M_WAITOK);
	n = htole32(n);
	memcpy(mcast, &n, sizeof(n));
	if (!allmulti)
		memcpy(mcast + sizeof(uint32_t), sc->sc_mcast,
		    sc->sc_nmcast * ETHER_ADDR_LEN);

	bwfm_fwvar_var_set_data(sc, "mcast_list", mcast, mcastlen);
	bwfm_fwvar_var_set_int(sc, "allmulti", allmulti);
	bwfm_fwvar_cmd_set_int(sc, BWFM_C_SET_PROMISC, !!sc->sc_promisc);

	free(mcast, M_TEMP, mcastlen);
}""")
for f in ["bwfm_watchdog", "bwfm_rate2vhtmcs", "bwfm_rate2htmcs",
          "bwfm_update_node", "bwfm_update_nodes", "bwfm_ioctl",
          "bwfm_media_change", "bwfm_newbuf", "bwfm_send_mgmt",
          "bwfm_set_key", "bwfm_delete_key", "bwfm_delete_key_cb"]:
    e.func_delete(f)
e.rep("""/*
 * Tx-rate to MCS conversion might lie since some rates map to multiple MCS.
 * But this is the best we can do given that firmware only reports kbit/s.
 */

""", "")

# --- connect: the security settings come from wpad (WL_SETOPTIE)
e.func_replace("bwfm_connect", """void
bwfm_connect(struct bwfm_softc *sc)
{
	struct ieee80211com *ic = &sc->sc_ic;
	struct ieee80211_node *in = ic->ic_bss;
	struct bwfm_ext_join_params *params;
	const uint8_t *ssid;
	int ssidlen;

	/*
	 * OPEN: Open or WEP or WPA/WPA2 on newer Chips/Firmware.
	 * illumos: wpad hands the WPA/RSN IE of the (re)association
	 * request down with WL_SETOPTIE (ic_opt_ie); the firmware adds it
	 * and the cipher/AKM settings follow from it.
	 */
	if ((ic->ic_flags & IEEE80211_F_WPA) && ic->ic_opt_ie != NULL &&
	    ic->ic_opt_ie_len > 0) {
		uint32_t wsec = 0;
		uint32_t wpa = 0;

		bwfm_fwvar_var_set_data(sc, "wpaie", ic->ic_opt_ie,
		    ic->ic_opt_ie_len);
		(void) bwfm_wpa_ie_params(ic->ic_opt_ie, ic->ic_opt_ie_len,
		    &wpa, &wsec);
		bwfm_fwvar_var_set_int(sc, "wpa_auth", wpa);
		bwfm_fwvar_var_set_int(sc, "wsec", wsec);
	} else if (ic->ic_flags & IEEE80211_F_PRIVACY) {
		bwfm_fwvar_var_set_data(sc, "wpaie", NULL, 0);
		bwfm_fwvar_var_set_int(sc, "wpa_auth", BWFM_WPA_AUTH_DISABLED);
		bwfm_fwvar_var_set_int(sc, "wsec", BWFM_WSEC_WEP);
	} else {
		bwfm_fwvar_var_set_data(sc, "wpaie", NULL, 0);
		bwfm_fwvar_var_set_int(sc, "wpa_auth", BWFM_WPA_AUTH_DISABLED);
		bwfm_fwvar_var_set_int(sc, "wsec", BWFM_WSEC_NONE);
	}
	bwfm_fwvar_var_set_int(sc, "auth", BWFM_AUTH_OPEN);
	bwfm_fwvar_var_set_int(sc, "mfp", BWFM_MFP_NONE);

	if (ic->ic_des_esslen > 0) {
		ssid = ic->ic_des_essid;
		ssidlen = ic->ic_des_esslen;
	} else {
		ssid = in->in_essid;
		ssidlen = in->in_esslen;
	}
	if (ssidlen > 0 && ssidlen <= BWFM_MAX_SSID_LEN) {
		params = malloc(sizeof(*params), M_TEMP, M_WAITOK | M_ZERO);
		memcpy(params->ssid.ssid, ssid, ssidlen);
		params->ssid.len = htole32(ssidlen);
		memcpy(params->assoc.bssid, in->in_bssid,
		    sizeof(params->assoc.bssid));
		params->scan.scan_type = -1;
		params->scan.nprobes = htole32(-1);
		params->scan.active_time = htole32(-1);
		params->scan.passive_time = htole32(-1);
		params->scan.home_time = htole32(-1);
		if (bwfm_fwvar_var_set_data(sc, "join", params, sizeof(*params))) {
			struct bwfm_join_params join;
			memset(&join, 0, sizeof(join));
			memcpy(join.ssid.ssid, ssid, ssidlen);
			join.ssid.len = htole32(ssidlen);
			memcpy(join.assoc.bssid, in->in_bssid,
			    sizeof(join.assoc.bssid));
			bwfm_fwvar_cmd_set_data(sc, BWFM_C_SET_SSID, &join,
			    sizeof(join));
		}
		free(params, M_TEMP, sizeof(*params));
	}
}""")

# --- rx: illumos has no EAPOL input in net80211 (wpad reads EAPOL from
# the data link), stats are kept in the softc
e.rep("""		m0 = m_dup_pkt(m, ETHER_ALIGN, M_DONTWAIT);
		m_freem(m);
		if (m0 == NULL) {
			ifp->if_ierrors++;
			return;
		}""", """		m0 = m_dup_pkt(m, ETHER_ALIGN, M_DONTWAIT);
		m_freem(m);
		if (m0 == NULL) {
			sc->sc_ierrors++;
			return;
		}""")
e.rep("""	struct ieee80211com *ic = &sc->sc_ic;
	struct ifnet *ifp = &ic->ic_if;
	struct ieee80211_node *ni;
	uint32_t datalen;
	struct bwfm_event *e;
""", """	struct ieee80211com *ic = &sc->sc_ic;
	uint32_t datalen;
	struct bwfm_event *e;
""")
e.rep("""		if (datalen > m->m_len - sizeof(*e)) {
			m_freem(m);
			ifp->if_ierrors++;
			return;
		}""", """		if (datalen > m->m_len - sizeof(*e)) {
			m_freem(m);
			sc->sc_ierrors++;
			return;
		}""")
e.rep("""	if (rx_type != BWFM_RX_ANY && rx_type != BWFM_RX_FRAME) {
		m_freem(m);
		ifp->if_ierrors++;
		return;
	}""", """	if (rx_type != BWFM_RX_ANY && rx_type != BWFM_RX_FRAME) {
		m_freem(m);
		sc->sc_ierrors++;
		return;
	}""")
a = e.s.index("""	if ((ic->ic_flags & IEEE80211_F_RSNON) &&
	    m->m_len >= sizeof(e->ehdr) &&""")
b = e.s.index("""	} else
		ml_enqueue(ml, m);
}""") + len("""	} else
		ml_enqueue(ml, m);
}""")
e.s = e.s[:a] + """	/* EAPOL included: wpad does the handshake over the data link */
	ml_enqueue(ml, m);
}""" + e.s[b:]

# --- events: called with the ring lock held from the interrupt; every
# state change goes to the task (net80211 may sleep).
e.func_replace("bwfm_rx_event", """void
bwfm_rx_event(struct bwfm_softc *sc, struct mbuf *m)
{
	struct bwfm_event *e = mtod(m, void *);

	switch (ntohl(e->msg.event_type)) {
	case BWFM_E_EAPOL_MSG:
		m_freem(m);
		return;
	default:
		break;
	}

	mutex_enter(&sc->sc_cmd_mtx);
	ml_enqueue(&sc->sc_evml, m);
	mutex_exit(&sc->sc_cmd_mtx);

	task_add(sc->sc_taskq, &sc->sc_task);
}""")

e.rep("""	struct ieee80211com *ic = &sc->sc_ic;
	struct ifnet *ifp = &ic->ic_if;
	struct bwfm_event *e = mtod(m, void *);
	size_t len = m->m_len, remain;
""", """	struct ieee80211com *ic = &sc->sc_ic;
	struct bwfm_event *e = mtod(m, void *);
	size_t len = m->m_len, remain;
""")
e.rep("""		if (ntohl(e->msg.status) == BWFM_E_STATUS_SUCCESS) {
			ieee80211_end_scan(ifp);
			break;
		}""", """		if (ntohl(e->msg.status) == BWFM_E_STATUS_SUCCESS) {
			sc->sc_scanning = 0;
			ieee80211_end_scan(ic);
			break;
		}""")
e.rep("""	case BWFM_E_AUTH:
		if (ntohl(e->msg.status) != BWFM_E_STATUS_SUCCESS &&
		    ic->ic_state == IEEE80211_S_AUTH)
			ieee80211_begin_scan(ifp);
		break;
	case BWFM_E_ASSOC:
		if (ntohl(e->msg.status) != BWFM_E_STATUS_SUCCESS &&
		    ic->ic_state == IEEE80211_S_ASSOC)
			ieee80211_begin_scan(ifp);
		break;
	case BWFM_E_DEAUTH:
	case BWFM_E_DISASSOC:
		if (ic->ic_state > IEEE80211_S_SCAN)
			ieee80211_begin_scan(ifp);
		break;
	case BWFM_E_LINK:
		/* Link status has changed */
		if (ic->ic_state > IEEE80211_S_SCAN)
			ieee80211_begin_scan(ifp);
		break;""", """	/*
	 * illumos: the state changes OpenBSD makes in bwfm_rx_event
	 * (interrupt) happen here, in the task, as net80211 may sleep.
	 * A failure or loss of the link goes back to INIT: net80211 and
	 * wpad/NWAM decide whether to scan and connect again.
	 */
	case BWFM_E_AUTH:
		if (ntohl(e->msg.status) == BWFM_E_STATUS_SUCCESS) {
			if (ic->ic_state == IEEE80211_S_AUTH)
				ieee80211_new_state(ic, IEEE80211_S_ASSOC, -1);
		} else if (ic->ic_state == IEEE80211_S_AUTH)
			ieee80211_new_state(ic, IEEE80211_S_INIT, -1);
		break;
	case BWFM_E_ASSOC:
		if (ntohl(e->msg.status) == BWFM_E_STATUS_SUCCESS) {
			if (ic->ic_state == IEEE80211_S_ASSOC)
				ieee80211_new_state(ic, IEEE80211_S_RUN, -1);
		} else if (ntohl(e->msg.status) != BWFM_E_STATUS_UNSOLICITED &&
		    ic->ic_state == IEEE80211_S_ASSOC)
			ieee80211_new_state(ic, IEEE80211_S_INIT, -1);
		break;
	case BWFM_E_DEAUTH:
	case BWFM_E_DISASSOC:
		if (ic->ic_state > IEEE80211_S_SCAN)
			ieee80211_new_state(ic, IEEE80211_S_INIT, -1);
		break;
	case BWFM_E_LINK:
		/* Link status has changed */
		if (ntohl(e->msg.status) == BWFM_E_STATUS_SUCCESS &&
		    ntohl(e->msg.reason) == 0) {
			/* link up: firmware reports it after the assoc */
			if (ic->ic_state == IEEE80211_S_ASSOC)
				ieee80211_new_state(ic, IEEE80211_S_RUN, -1);
		} else if (ic->ic_state > IEEE80211_S_SCAN)
			ieee80211_new_state(ic, IEEE80211_S_INIT, -1);
		break;""")

e.func_replace("bwfm_scan_node", """void
bwfm_scan_node(struct bwfm_softc *sc, struct bwfm_bss_info *bss, size_t len)
{
	struct ieee80211com *ic = &sc->sc_ic;
	mblk_t *mp;
	int chan, rssi;
	uint32_t chanidx;

	/*
	 * A fake beacon frame lets net80211 do all the parsing and add
	 * the BSS to its scan table (bwfm_scan_beacon, bwfm_illumos.c).
	 */
	mp = bwfm_scan_beacon(sc, (const uint8_t *)bss, len, &rssi);
	if (mp == NULL)
		return;

	/* Channel mask equals IEEE80211_CHAN_MAX */
	chanidx = bwfm_spec2chan(sc, letoh32(bss->chanspec));
	chan = chanidx & IEEE80211_CHAN_MAX;
	if (ic->ic_sup_channels[chan].ich_flags == 0) {
		freemsg(mp);
		return;
	}
	/* net80211 takes the frame as received on the current channel */
	ic->ic_curchan = &ic->ic_sup_channels[chan];
	(void) ieee80211_input(ic, mp, ic->ic_bss, rssi, 0);
}""")

# --- the task: the event list and the command ring have their own lock
e.func_replace("bwfm_task", """void
bwfm_task(void *arg)
{
	struct bwfm_softc *sc = arg;
	struct bwfm_host_cmd_ring *ring = &sc->sc_cmdq;
	struct bwfm_host_cmd *cmd;
	struct mbuf *m;

	mutex_enter(&sc->sc_cmd_mtx);
	while (ring->next != ring->cur) {
		cmd = &ring->cmd[ring->next];
		mutex_exit(&sc->sc_cmd_mtx);
		cmd->cb(sc, cmd->data);
		mutex_enter(&sc->sc_cmd_mtx);
		ring->queued--;
		ring->next = (ring->next + 1) % BWFM_HOST_CMD_RING_COUNT;
	}

	while ((m = ml_dequeue(&sc->sc_evml)) != NULL) {
		mutex_exit(&sc->sc_cmd_mtx);
		bwfm_rx_event_cb(sc, m);
		mutex_enter(&sc->sc_cmd_mtx);
	}
	mutex_exit(&sc->sc_cmd_mtx);
}""")
e.func_replace("bwfm_do_async", """void
bwfm_do_async(struct bwfm_softc *sc,
    void (*cb)(struct bwfm_softc *, void *), void *arg, int len)
{
	struct bwfm_host_cmd_ring *ring = &sc->sc_cmdq;
	struct bwfm_host_cmd *cmd;

	mutex_enter(&sc->sc_cmd_mtx);
	/* illumos: a full ring drops the command (KASSERT on OpenBSD) */
	if (ring->queued >= BWFM_HOST_CMD_RING_COUNT) {
		printf("%s: command ring full\\n", DEVNAME(sc));
		mutex_exit(&sc->sc_cmd_mtx);
		return;
	}
	cmd = &ring->cmd[ring->cur];
	cmd->cb = cb;
	ASSERT(len <= sizeof(cmd->data));
	memcpy(cmd->data, arg, len);
	ring->cur = (ring->cur + 1) % BWFM_HOST_CMD_RING_COUNT;
	ring->queued++;
	mutex_exit(&sc->sc_cmd_mtx);
	task_add(sc->sc_taskq, &sc->sc_task);
}""")

# --- keys: net80211's cs_key_set/cs_key_delete; wpad calls them from
# thread context, so the firmware is told at once.
e.func_replace("bwfm_set_key_cb", """int
bwfm_key_set(struct ieee80211com *ic, const struct ieee80211_key *k,
    const uint8_t *mac)
{
	struct bwfm_softc *sc = (struct bwfm_softc *)ic;
	struct bwfm_wsec_key key;
	uint32_t wsec, wsec_enable;
	int ext_key = 0;

	if ((k->wk_flags & IEEE80211_KEY_GROUP) == 0 &&
	    k->wk_cipher->ic_cipher != IEEE80211_CIPHER_WEP)
		ext_key = 1;

	memset(&key, 0, sizeof(key));
	if (ext_key && mac != NULL && !ETHER_IS_MULTICAST(mac))
		memcpy(key.ea, mac, sizeof(key.ea));
	key.index = htole32(k->wk_keyix);
	key.len = htole32(k->wk_keylen);
	memcpy(key.data, k->wk_key, MIN(sizeof(key.data), k->wk_keylen));
	if (!ext_key)
		key.flags = htole32(BWFM_WSEC_PRIMARY_KEY);

	switch (k->wk_cipher->ic_cipher) {
	case IEEE80211_CIPHER_WEP:
		key.algo = htole32(k->wk_keylen <= 5 ?
		    BWFM_CRYPTO_ALGO_WEP1 : BWFM_CRYPTO_ALGO_WEP128);
		wsec_enable = BWFM_WSEC_WEP;
		break;
	case IEEE80211_CIPHER_TKIP:
		key.algo = htole32(BWFM_CRYPTO_ALGO_TKIP);
		wsec_enable = BWFM_WSEC_TKIP;
		/*
		 * The dongle wants the Rx MIC key first in station mode
		 * (brcmf_cfg80211_add_key swaps the two MIC keys).
		 */
		if (k->wk_keylen >= 32) {
			uint8_t mic[8];

			memcpy(mic, &key.data[24], 8);
			memcpy(&key.data[24], &key.data[16], 8);
			memcpy(&key.data[16], mic, 8);
		}
		break;
	case IEEE80211_CIPHER_AES_CCM:
		key.algo = htole32(BWFM_CRYPTO_ALGO_AES_CCM);
		wsec_enable = BWFM_WSEC_AES;
		break;
	default:
		printf("%s: cipher %x not supported\\n", DEVNAME(sc),
		    k->wk_cipher->ic_cipher);
		return 0;
	}

	DELAY(100);

	bwfm_fwvar_var_set_data(sc, "wsec_key", &key, sizeof(key));
	if (bwfm_fwvar_var_get_int(sc, "wsec", &wsec))
		wsec = 0;
	wsec &= ~(BWFM_WSEC_WEP | BWFM_WSEC_TKIP | BWFM_WSEC_AES);
	wsec |= wsec_enable;
	bwfm_fwvar_var_set_int(sc, "wsec", wsec);
	return 1;
}

int
bwfm_key_delete(struct ieee80211com *ic, const struct ieee80211_key *k)
{
	struct bwfm_softc *sc = (struct bwfm_softc *)ic;
	struct bwfm_wsec_key key;

	if (k->wk_keyix == IEEE80211_KEYIX_NONE)
		return 1;
	memset(&key, 0, sizeof(key));
	key.index = htole32(k->wk_keyix);
	key.flags = htole32(BWFM_WSEC_PRIMARY_KEY);
	bwfm_fwvar_var_set_data(sc, "wsec_key", &key, sizeof(key));
	return 1;
}""")

e.func_replace("bwfm_newstate", """int
bwfm_newstate(struct ieee80211com *ic, enum ieee80211_state nstate, int arg)
{
	struct bwfm_softc *sc = (struct bwfm_softc *)ic;
	enum ieee80211_state ostate = ic->ic_state;

	switch (nstate) {
	case IEEE80211_S_INIT:
		if (sc->sc_scanning) {
			bwfm_scan_abort(sc);
			sc->sc_scanning = 0;
		}
		/* illumos: disconnect-wifi and wpad's deauth end up here */
		if (ostate > IEEE80211_S_SCAN)
			bwfm_fwvar_cmd_set_data(sc, BWFM_C_DISASSOC, NULL, 0);
		break;
	case IEEE80211_S_SCAN:
		/* If we tried to connect, abort. */
		if (ostate > IEEE80211_S_SCAN) {
			bwfm_fwvar_cmd_set_data(sc, BWFM_C_DISASSOC, NULL, 0);
			mac_link_update(ic->ic_mach, LINK_STATE_DOWN);
		}
		/*
		 * The firmware scans all channels at once (escan); net80211
		 * gets the results as beacons and ends the scan when the
		 * firmware reports it done.  net80211 stepping through the
		 * channels (ieee80211_next_scan) only lands here again.
		 */
		mutex_enter(&ic->ic_genlock);	/* IEEE80211_LOCK */
		if (ostate != IEEE80211_S_SCAN)
			ieee80211_node_table_reset(&ic->ic_scan);
		ic->ic_flags |= IEEE80211_F_SCAN | IEEE80211_F_ASCAN;
		ic->ic_state = nstate;
		mutex_exit(&ic->ic_genlock);
		if (!sc->sc_scanning) {
			sc->sc_scanning = 1;
			bwfm_scan(sc);
		}
		return 0;
	case IEEE80211_S_AUTH:
		/* the firmware authenticates and associates by itself */
		bwfm_connect(sc);
		ic->ic_state = nstate;
		return 0;
	case IEEE80211_S_ASSOC:
		ic->ic_state = nstate;
		return 0;
	default:
		break;
	}
	return sc->sc_newstate(ic, nstate, arg);
}""")

# --- firmware names: Apple's board-type candidates (brcmfmac order)
e.func_replace("bwfm_loadfirmware", """int
bwfm_loadfirmware(struct bwfm_softc *sc, const char *chip, const char *bus,
    u_char **ucode, size_t *size, u_char **nvram, size_t *nvsize, size_t *nvlen)
{
	char (*bt)[128];
	char name[192];
	int nbt, i;

	*ucode = *nvram = NULL;
	*size = *nvsize = *nvlen = 0;

	/*
	 * illumos: the board types as brcmfmac tries them, most specific
	 * first (brcmf_pcie_prepare_fw_request + t2linux 9007), then the
	 * chip's generic name; the same list for each of the four files.
	 */
	bt = malloc(BWFM_MAX_BOARD_TYPES * sizeof(*bt), M_TEMP,
	    M_WAITOK | M_ZERO);
	nbt = bwfm_board_types(sc->sc_board_type, sc->sc_module,
	    sc->sc_vendor, sc->sc_modrev, sc->sc_antenna_sku,
	    sc->sc_otp_valid, sc->sc_chip.ch_chip, sc->sc_chip.ch_chiprev,
	    bt, BWFM_MAX_BOARD_TYPES);

#define	BWFM_FW_TRY(ext, bufp, sizep)					\\
	for (i = 0; i <= nbt && *(sizep) == 0; i++) {			\\
		if (i < nbt)						\\
			snprintf(name, sizeof(name), "%sbrcmfmac%s%s.%s.%s", \\
			    sc->sc_fwdir, chip, bus, bt[i], (ext));	\\
		else							\\
			snprintf(name, sizeof(name), "%sbrcmfmac%s%s.%s", \\
			    sc->sc_fwdir, chip, bus, (ext));		\\
		if (loadfirmware(name, (bufp), (sizep)) != 0)		\\
			*(sizep) = 0;					\\
		else							\\
			printf("%s: %s\\n", DEVNAME(sc), name);		\\
	}

	BWFM_FW_TRY("bin", ucode, size);
	if (*size == 0) {
		printf("%s: no firmware brcmfmac%s%s[.<board>].bin "
		    "in /kernel/firmware/bwfm (bwfm-firmware(8))\\n",
		    DEVNAME(sc), chip, bus);
		free(bt, M_TEMP, BWFM_MAX_BOARD_TYPES * sizeof(*bt));
		return 1;
	}

	BWFM_FW_TRY("txt", nvram, nvsize);
	if (*nvsize != 0) {
		if (bwfm_nvram_convert(sc->sc_node, nvram, nvsize, nvlen)) {
			printf("%s: failed to process file %s\\n",
			    DEVNAME(sc), name);
			free(*ucode, M_DEVBUF, *size);
			free(*nvram, M_DEVBUF, *nvsize);
			free(bt, M_TEMP, BWFM_MAX_BOARD_TYPES * sizeof(*bt));
			return 1;
		}
	}

	BWFM_FW_TRY("clm_blob", &sc->sc_clm, &sc->sc_clmsize);
	BWFM_FW_TRY("txcap_blob", &sc->sc_txcap, &sc->sc_txcapsize);
#undef	BWFM_FW_TRY

	free(bt, M_TEMP, BWFM_MAX_BOARD_TYPES * sizeof(*bt));
	return 0;
}""")
e.func_replace("bwfm_init_board_type", """void
bwfm_init_board_type(struct bwfm_softc *sc)
{
	/*
	 * illumos: the board type is Apple's ACPI module-instance, set by
	 * the PCI attachment (bwfm_illumos.c) before the chip is attached.
	 */
}""")

# --- PCIe only: the BCDC protocol (SDIO/USB) is not built
e.rep("""int	 bwfm_proto_bcdc_query_dcmd(struct bwfm_softc *, int,
	     int, char *, size_t *);
int	 bwfm_proto_bcdc_set_dcmd(struct bwfm_softc *, int,
	     int, char *, size_t);
void	 bwfm_proto_bcdc_rx(struct bwfm_softc *, struct mbuf *,
	     struct mbuf_list *, enum bwfm_rx_type);
int	 bwfm_proto_bcdc_txctl(struct bwfm_softc *, int, char *, size_t *);
void	 bwfm_proto_bcdc_rxctl(struct bwfm_softc *, char *, size_t);
""", "")
e.rep("""struct bwfm_proto_ops bwfm_proto_bcdc_ops = {
	.proto_query_dcmd = bwfm_proto_bcdc_query_dcmd,
	.proto_set_dcmd = bwfm_proto_bcdc_set_dcmd,
	.proto_rx = bwfm_proto_bcdc_rx,
	.proto_rxctl = bwfm_proto_bcdc_rxctl,
};
""", "")
for f in ["bwfm_proto_bcdc_query_dcmd", "bwfm_proto_bcdc_set_dcmd",
          "bwfm_proto_bcdc_txctl", "bwfm_proto_bcdc_rxctl",
          "bwfm_proto_bcdc_rx"]:
    e.func_delete(f)
e.rep("""/* BCDC protocol implementation */
""", "", 1)

# --- channels: illumos net80211 names
e.rep("chanspec = ieee80211_mhz2ieee(c->ic_freq, 0) & BWFM_CHANSPEC_CHAN_MASK;",
      "chanspec = ieee80211_chan2ieee(&sc->sc_ic, c) & BWFM_CHANSPEC_CHAN_MASK;", 2)

# delay(9) is in microseconds on OpenBSD
import re
e.s = re.sub(r"(?<![_a-zA-Z])delay\(", "DELAY(", e.s)
e.save()
e = Ed(sys.argv[1])
e.rep("struct bwfm_softc *sc = (struct bwfm_softc *)ic;", "struct bwfm_softc *sc = BWFM_IC2SC(ic);", 3)
e.save()

# stop: no empty SET_SSID.  newstate(INIT) above has already sent DISASSOC
# when the link was associated (Linux's brcmf_link_down from
# brcmf_cfg80211_down; Linux never sends an empty join).  On the BCM43602
# (firmware 7.35.177.61) with the radio down by "mpc" (not associated),
# the empty SET_SSID is taken from the control ring but never completed:
# "ioctl 0x1a timed out" when NWAM unplumbed bwfm0 (MacBook Pro 14,3,
# 2026-12-05), and the dongle answered no further ioctl.
e = Ed(sys.argv[1])
e.rep("""	ieee80211_new_state(ic, IEEE80211_S_INIT, -1);

	memset(&join, 0, sizeof(join));
	bwfm_fwvar_cmd_set_data(sc, BWFM_C_SET_SSID, &join, sizeof(join));
	bwfm_fwvar_cmd_set_int(sc, BWFM_C_DOWN, 1);
""", """	ieee80211_new_state(ic, IEEE80211_S_INIT, -1);

	bwfm_fwvar_cmd_set_int(sc, BWFM_C_DOWN, 1);
""")
e.rep("""	struct ieee80211com *ic = &sc->sc_ic;
	struct bwfm_join_params join;

	sc->sc_tx_timer = 0;
	sc->sc_running = 0;
""", """	struct ieee80211com *ic = &sc->sc_ic;

	sc->sc_tx_timer = 0;
	sc->sc_running = 0;
""")
e.save()
