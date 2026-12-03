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
 * files/test/bwfm_compat.h: a userland stand-in for src/bwfm_compat.h, so
 * that files/bwfm_ring_test.c can build the patched if_bwfm_pci.c as it
 * is and drive its msgbuf ring code against a simulated dongle: the
 * dongle's TCM and registers are host memory, DMA memory is malloc'd
 * memory whose "device address" is its host address, locks only record
 * that they are held.  The same names and structures as the kernel
 * compat header, nothing of the code under test is replaced.
 */

#ifndef _BWFM_COMPAT_H
#define	_BWFM_COMPAT_H

#include <sys/types.h>
#include <sys/queue.h>
#include <sys/ethernet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <assert.h>
#include <stddef.h>
#include <stdint.h>

#include "bwfm_util.h"

#define	IEEE80211_STA_ONLY	1

/* kernel types */
typedef struct test_dev_info { int dummy; } dev_info_t;
typedef void *ddi_acc_handle_t;
typedef void *ddi_intr_handle_t;
typedef void *mac_handle_t;
typedef struct test_mblk { int dummy; } mblk_t;
typedef struct { int held; } kmutex_t;
typedef struct { int waiters; } kcondvar_t;

#define	MUTEX_DRIVER		0
#define	CV_DRIVER		0
#define	DDI_INTR_PRI(p)		((void *)(uintptr_t)(p))
#define	DDI_DEV_T_ANY		0
#define	DDI_PROP_DONTPASS	0
#define	DDI_INTR_CLAIMED	1
#define	DDI_INTR_UNCLAIMED	0
#define	CE_CONT			0
#define	KM_SLEEP		0
#define	ASSERT(x)		assert(x)
#define	MUTEX_HELD(m)		((m)->held)
#ifndef _NOTE
#define	_NOTE(x)
#endif
#define	MIN(a, b)		((a) < (b) ? (a) : (b))

static inline void mutex_init(kmutex_t *m, void *n, int t, void *p)
	{ m->held = 0; }
static inline void mutex_destroy(kmutex_t *m) { }
static inline void mutex_enter(kmutex_t *m) { assert(!m->held); m->held = 1; }
static inline void mutex_exit(kmutex_t *m) { assert(m->held); m->held = 0; }
static inline void cv_init(kcondvar_t *c, void *n, int t, void *a) { }
static inline void cv_destroy(kcondvar_t *c) { }
static inline void cv_broadcast(kcondvar_t *c) { c->waiters++; }
static inline clock_t cv_timedwait(kcondvar_t *c, kmutex_t *m, clock_t t)
	{ return (-1); }
static inline clock_t ddi_get_lbolt(void) { return (0); }
static inline clock_t drv_usectohz(clock_t us) { return (us); }
static inline void drv_usecwait(clock_t us) { }
static inline void *kmem_zalloc(size_t n, int f) { return (calloc(1, n)); }
static inline void kmem_free(void *p, size_t n) { free(p); }
#define	dev_err(dip, ce, ...)	((void) printf(__VA_ARGS__))
const char	*ddi_driver_name(dev_info_t *);
int		ddi_get_instance(dev_info_t *);
void		ddi_set_driver_private(dev_info_t *, void *);
void		*ddi_get_driver_private(dev_info_t *);
int		ddi_prop_get_int(int, dev_info_t *, int, char *, int);
#define	DELAY(us)		do { } while (0)

/* OpenBSD's names, as in src/bwfm_compat.h */
#define	__packed		__attribute__((__packed__))
#ifndef nitems
#define	nitems(a)		(sizeof (a) / sizeof ((a)[0]))
#endif
typedef unsigned char	u_char;
typedef uint64_t	paddr_t;

/* the simulated dongle is little-endian; so is the test host (x86) */
#define	letoh16(x)		((uint16_t)(x))
#define	letoh32(x)		((uint32_t)(x))
#define	le16toh(x)		((uint16_t)(x))
#define	le32toh(x)		((uint32_t)(x))
#define	htole16(x)		((uint16_t)(x))
#define	htole32(x)		((uint32_t)(x))

static inline unsigned min(unsigned a, unsigned b) { return (a < b ? a : b); }

#define	M_DEVBUF	1
#define	M_TEMP		2
#define	M_WAITOK	0x0001
#define	M_NOWAIT	0x0002
#define	M_ZERO		0x0008
#define	M_DONTWAIT	M_NOWAIT
#define	malloc(size, type, flags)	calloc(1, (size))
#define	mallocarray(n, size, type, flags)	calloc((n), (size))
#define	free(p, type, size)	free(p)
/* arc4random_buf(3C) is libc's */

typedef ddi_acc_handle_t	bus_space_tag_t;
typedef caddr_t			bus_space_handle_t;
typedef size_t			bus_size_t;
#define	bus_space_read_1(t, h, o)	(*(volatile uint8_t *)((h) + (o)))
#define	bus_space_read_2(t, h, o)	(*(volatile uint16_t *)((h) + (o)))
#define	bus_space_read_4(t, h, o)	(*(volatile uint32_t *)((h) + (o)))
#define	bus_space_write_1(t, h, o, v)	\
	(*(volatile uint8_t *)((h) + (o)) = (v))
#define	bus_space_write_2(t, h, o, v)	\
	(*(volatile uint16_t *)((h) + (o)) = (v))
#define	bus_space_write_4(t, h, o, v)	test_reg_write4((h), (o), (v))
#define	bus_space_read_region_1(t, h, o, p, n)	\
	memcpy((p), (h) + (o), (n))
#define	bus_space_write_region_1(t, h, o, p, n)	\
	memcpy((h) + (o), (p), (n))
void	test_reg_write4(caddr_t, size_t, uint32_t);

typedef ddi_acc_handle_t	pci_chipset_tag_t;
typedef int			pcitag_t;
typedef uint32_t		pcireg_t;
extern uint32_t test_pci_config[64];
#define	pci_conf_read(pc, tag, reg)	(test_pci_config[(reg) / 4])
#define	pci_conf_write(pc, tag, reg, v)	(test_pci_config[(reg) / 4] = (v))

typedef dev_info_t	*bus_dma_tag_t;
typedef struct bus_dma_segment {
	uint64_t	ds_addr;
	size_t		ds_len;
} bus_dma_segment_t;
typedef struct bwfm_dmamap {
	void		*dm_handle;
	off_t		dm_off;
	int		dm_nsegs;
	size_t		dm_mapsize;
	bus_dma_segment_t dm_segs[1];
} *bus_dmamap_t;
#define	BUS_DMA_WAITOK		0
#define	BUS_DMA_NOWAIT		1
#define	BUS_DMASYNC_PREREAD	0x01
#define	BUS_DMASYNC_POSTREAD	0x02
#define	BUS_DMASYNC_PREWRITE	0x04
#define	BUS_DMASYNC_POSTWRITE	0x08

struct mbuf;
int	bus_dmamap_create(bus_dma_tag_t, bus_size_t, int, bus_size_t,
	    bus_size_t, int, bus_dmamap_t *);
void	bus_dmamap_destroy(bus_dma_tag_t, bus_dmamap_t);
int	bus_dmamap_load_mbuf(bus_dma_tag_t, bus_dmamap_t, struct mbuf *, int);
void	bus_dmamap_unload(bus_dma_tag_t, bus_dmamap_t);
void	bus_dmamap_sync(bus_dma_tag_t, bus_dmamap_t, bus_size_t, bus_size_t,
	    int);

typedef struct bwfm_dmamem {
	caddr_t			bdm_kva;
	size_t			bdm_size;
	uint64_t		bdm_dva;
	struct bwfm_dmamap	bdm_mapstore;
	bus_dmamap_t		bdm_map;
} bwfm_dmamem_t;
bwfm_dmamem_t	*bwfm_dmamem_alloc(dev_info_t *, size_t, size_t);
void		bwfm_dmamem_free(bwfm_dmamem_t *);

struct mbuf {
	caddr_t			m_data;
	int			m_len;
	struct {
		int		len;
	} m_pkthdr;
	int			m_flags;
	struct mbuf		*m_nextpkt;
	struct bwfm_mbuf_buf	*m_buf;
};
struct bwfm_mbuf_buf {
	caddr_t		mb_kva;
	size_t		mb_size;
};
#define	mtod(m, t)	((t)((m)->m_data))
struct mbuf	*MCLGETL(struct mbuf *, int, unsigned);
void		m_freem(struct mbuf *);
void		m_adj(struct mbuf *, int);
void		m_copydata(struct mbuf *, int, int, void *);
int		m_defrag(struct mbuf *, int);
unsigned	bwfm_mbuf_avail(struct mbuf *);

struct mbuf_list {
	struct mbuf	*ml_head;
	struct mbuf	*ml_tail;
	unsigned	ml_len;
};
#define	MBUF_LIST_INITIALIZER()	{ NULL, NULL, 0 }
static inline void
ml_enqueue(struct mbuf_list *ml, struct mbuf *m)
{
	m->m_nextpkt = NULL;
	if (ml->ml_tail == NULL)
		ml->ml_head = m;
	else
		ml->ml_tail->m_nextpkt = m;
	ml->ml_tail = m;
	ml->ml_len++;
}
#define	ml_empty(ml)	((ml)->ml_len == 0)

struct if_rxring {
	unsigned	rxr_alive;
	unsigned	rxr_lwm;
	unsigned	rxr_hwm;
};
static inline void
if_rxr_init(struct if_rxring *r, unsigned lwm, unsigned hwm)
{
	r->rxr_alive = 0;
	r->rxr_lwm = lwm;
	r->rxr_hwm = hwm;
}
static inline unsigned
if_rxr_get(struct if_rxring *r, unsigned max)
{
	unsigned n = r->rxr_hwm - r->rxr_alive;

	if (n > max)
		n = max;
	r->rxr_alive += n;
	return (n);
}
static inline void
if_rxr_put(struct if_rxring *r, unsigned n)
{
	r->rxr_alive -= MIN(n, r->rxr_alive);
}

struct task { int dummy; };
struct taskq;

/* the few net80211 names bwfmvar.h and the flowring code use */
#define	IEEE80211_ADDR_LEN	6
enum ieee80211_state {
	IEEE80211_S_INIT, IEEE80211_S_SCAN, IEEE80211_S_AUTH,
	IEEE80211_S_ASSOC, IEEE80211_S_RUN
};
enum ieee80211_opmode { IEEE80211_M_IBSS, IEEE80211_M_STA };
struct ieee80211com {
	enum ieee80211_opmode	ic_opmode;
	enum ieee80211_state	ic_state;
	uint8_t			ic_macaddr[IEEE80211_ADDR_LEN];
};
struct ieee80211_key;
struct ieee80211_node;

struct device {
	dev_info_t	*dv_dip;
	char		dv_xname[16];
};

int	loadfirmware(const char *, u_char **, size_t *);

#define	ETHER_ADDR_LEN		ETHERADDRL
#define	ETHER_HDR_LEN		(sizeof (struct ether_header))
#define	ETHER_MAX_LEN		1518

#endif /* _BWFM_COMPAT_H */
