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
 * bwfm_compat.h: the OpenBSD kernel interfaces that OpenBSD's bwfm.c and
 * if_bwfm_pci.c use, on illumos DDI (as io/iwn/if_iwncompat.h and our
 * urtwn's rtwn_illumos.h).  Only interfaces with the same meaning are
 * mapped here:
 *   - byte order, integer types, malloc(9)/free(9), DELAY, min/max;
 *   - bus_space(9) over a DDI access handle and a mapped base;
 *   - bus_dma(9) over DDI DMA handles: maps of one segment;
 *   - a small mbuf: one contiguous DMA-able buffer (bwfm only ever uses
 *     single-buffer packets on PCIe), with mbuf lists;
 *   - if_rxring(9) accounting, taskq(9)/task_add(9) over ddi_taskq;
 *   - loadfirmware(9) over firmload(9F) (/kernel/firmware/bwfm).
 * What differs in meaning -- ifnet, OpenBSD's net80211, spl/tsleep
 * locking -- is changed in the sources by patches/ and implemented in
 * bwfm_illumos.c, not hidden here.
 */

#ifndef _BWFM_COMPAT_H
#define	_BWFM_COMPAT_H

#include <sys/types.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/cmn_err.h>
#include <sys/kmem.h>
#include <sys/ksynch.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/byteorder.h>
#include <sys/sysmacros.h>
#include <sys/strsun.h>
#include <sys/stream.h>
#include <sys/queue.h>
#include <sys/ethernet.h>
#include <sys/random.h>
#include <sys/mac_provider.h>
#include <sys/mac_wifi.h>
#include <sys/net80211.h>
#include <sys/net80211_proto.h>
#include <sys/net80211_crypto.h>

#include "bwfm_util.h"

#ifdef __cplusplus
extern "C" {
#endif

/* bwfm runs as a station only (no hostap/IBSS in this port yet) */
#define	IEEE80211_STA_ONLY	1

/* OpenBSD's struct device: the name, for messages */
struct device {
	dev_info_t	*dv_dip;
	char		dv_xname[16];
};

#define	__packed		__attribute__((__packed__))
#define	__aligned(x)		__attribute__((__aligned__(x)))
#ifndef nitems
#define	nitems(a)		(sizeof (a) / sizeof ((a)[0]))
#endif

typedef uint8_t		u_int8_t;
typedef uint16_t	u_int16_t;
typedef uint32_t	u_int32_t;
typedef uint64_t	u_int64_t;
typedef unsigned char	u_char;
typedef unsigned long	u_long;
typedef uint64_t	paddr_t;

#define	letoh16(x)		LE_16(x)
#define	letoh32(x)		LE_32(x)
#define	letoh64(x)		LE_64(x)
#define	le16toh(x)		LE_16(x)
#define	le32toh(x)		LE_32(x)
#define	htole16(x)		LE_16(x)
#define	htole32(x)		LE_32(x)
#define	htole64(x)		LE_64(x)
#define	betoh32(x)		BE_32(x)

/* min()/max(): sys/ddi.h has them */

/*
 * DELAY(): OpenBSD's delay(9) spins for microseconds.  Every long delay
 * of bwfm (chip reset 100 ms, firmware start polls of 50 ms, mailbox
 * polls of 10 ms) happens in thread context, so those sleep; short ones
 * spin.  (illumos' own delay() counts clock ticks; the patches use
 * DELAY.)
 */
#undef	DELAY
#define	DELAY(us)	do {						\
	if ((us) >= 1000)						\
		delay(drv_usectohz(us));				\
	else								\
		drv_usecwait(us);					\
	_NOTE(CONSTCOND) } while (0)

/* malloc(9)/free(9) */
#define	M_DEVBUF	1
#define	M_TEMP		2
#define	M_WAITOK	0x0001
#define	M_NOWAIT	0x0002
#define	M_ZERO		0x0008
#define	M_DONTWAIT	M_NOWAIT

static inline void *
bwfm_malloc(size_t size, int flags)
{
	int km = (flags & M_NOWAIT) ? KM_NOSLEEP : KM_SLEEP;

	if (size == 0)
		return (NULL);
	return ((flags & M_ZERO) ? kmem_zalloc(size, km) :
	    kmem_alloc(size, km));
}

static inline void
bwfm_free(void *p, size_t size)
{
	if (p != NULL && size != 0)
		kmem_free(p, size);
}

#define	malloc(size, type, flags)	bwfm_malloc((size), (flags))
#define	mallocarray(n, size, type, flags) \
	bwfm_malloc((size_t)(n) * (size), (flags))
#define	free(p, type, size)		bwfm_free((p), (size))

static inline void
arc4random_buf(void *buf, size_t n)
{
	(void) random_get_pseudo_bytes(buf, n);
}

/*
 * bus_space(9): the tag is the DDI access handle, the handle the mapped
 * base address of the BAR (or a subregion of it).  Accesses go through
 * ddi_get/put with the handle's little-endian attributes, so the code is
 * right on big-endian hosts as well.
 */
typedef ddi_acc_handle_t	bus_space_tag_t;
typedef caddr_t			bus_space_handle_t;
typedef size_t			bus_size_t;

#define	bus_space_read_1(t, h, o)	\
	ddi_get8((t), (uint8_t *)((h) + (o)))
#define	bus_space_read_2(t, h, o)	\
	ddi_get16((t), (uint16_t *)((h) + (o)))
#define	bus_space_read_4(t, h, o)	\
	ddi_get32((t), (uint32_t *)((h) + (o)))
#define	bus_space_write_1(t, h, o, v)	\
	ddi_put8((t), (uint8_t *)((h) + (o)), (v))
#define	bus_space_write_2(t, h, o, v)	\
	ddi_put16((t), (uint16_t *)((h) + (o)), (v))
#define	bus_space_write_4(t, h, o, v)	\
	ddi_put32((t), (uint32_t *)((h) + (o)), (v))
#define	bus_space_read_region_1(t, h, o, p, n)	\
	ddi_rep_get8((t), (uint8_t *)(p), (uint8_t *)((h) + (o)), (n), \
	    DDI_DEV_AUTOINCR)
#define	bus_space_write_region_1(t, h, o, p, n)	\
	ddi_rep_put8((t), (uint8_t *)(p), (uint8_t *)((h) + (o)), (n), \
	    DDI_DEV_AUTOINCR)

/* PCI configuration space: the "chipset tag" is the config handle */
typedef ddi_acc_handle_t	pci_chipset_tag_t;
typedef int			pcitag_t;
typedef uint32_t		pcireg_t;
#define	pci_conf_read(pc, tag, reg)		pci_config_get32((pc), (reg))
#define	pci_conf_write(pc, tag, reg, v)	\
	pci_config_put32((pc), (reg), (v))

/*
 * bus_dma(9): a map is one DDI DMA handle bound to at most one segment;
 * the device sees ds_addr.  The tag is the device's dev_info.
 */
typedef dev_info_t	*bus_dma_tag_t;

typedef struct bus_dma_segment {
	uint64_t	ds_addr;
	size_t		ds_len;
} bus_dma_segment_t;

typedef struct bwfm_dmamap {
	/* the handle and offset bus_dmamap_sync() works on */
	ddi_dma_handle_t	dm_handle;
	off_t			dm_off;
	int			dm_nsegs;
	size_t			dm_mapsize;
	bus_dma_segment_t	dm_segs[1];
} *bus_dmamap_t;

#define	BUS_DMA_WAITOK		0x0000
#define	BUS_DMA_NOWAIT		0x0001
#define	BUS_DMA_ALLOCNOW	0x0002
#define	BUS_DMA_COHERENT	0x0004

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

/*
 * DMA memory of the rings, index and scratch buffers: one physically
 * contiguous, consistent (uncached where that matters) piece, bound for
 * the device (the patches use these in bwfm_pci_dmamem_alloc).
 */
typedef struct bwfm_dmamem {
	ddi_dma_handle_t	bdm_dmah;
	ddi_acc_handle_t	bdm_acch;
	caddr_t			bdm_kva;
	size_t			bdm_size;
	size_t			bdm_realsize;
	uint64_t		bdm_dva;
	struct bwfm_dmamap	bdm_mapstore;
	bus_dmamap_t		bdm_map;
} bwfm_dmamem_t;

bwfm_dmamem_t	*bwfm_dmamem_alloc(dev_info_t *, size_t, size_t);
void		bwfm_dmamem_free(bwfm_dmamem_t *);

/*
 * The mbuf: one contiguous buffer that is DMA-able as one segment
 * (it comes from a DDI DMA allocation: bwfm hands rx and ioctl buffers of
 * 2 KB and 8 KB to the dongle).  m_data/m_len are the packet,
 * m_pkthdr.len is kept equal to m_len (no chains).
 */
struct mbuf {
	caddr_t			m_data;
	int			m_len;
	struct {
		int		len;
	} m_pkthdr;
	int			m_flags;
	struct mbuf		*m_nextpkt;
	/* the buffer */
	struct bwfm_mbuf_buf	*m_buf;
};

#define	M_EXT		0x0001
#define	mtod(m, t)	((t)((m)->m_data))

struct mbuf	*MCLGETL(struct mbuf *, int, u_int);
void		m_freem(struct mbuf *);
void		m_adj(struct mbuf *, int);
void		m_copydata(struct mbuf *, int, int, void *);
int		m_defrag(struct mbuf *, int);
/* the device address of the start of the mbuf's buffer */
uint64_t	bwfm_mbuf_dva(struct mbuf *);
/* the bytes from m_data to the end of the buffer */
u_int		bwfm_mbuf_avail(struct mbuf *);

struct mbuf_list {
	struct mbuf	*ml_head;
	struct mbuf	*ml_tail;
	u_int		ml_len;
};

#define	MBUF_LIST_INITIALIZER()	{ NULL, NULL, 0 }

static inline void
ml_init(struct mbuf_list *ml)
{
	ml->ml_head = ml->ml_tail = NULL;
	ml->ml_len = 0;
}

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

static inline struct mbuf *
ml_dequeue(struct mbuf_list *ml)
{
	struct mbuf *m = ml->ml_head;

	if (m != NULL) {
		ml->ml_head = m->m_nextpkt;
		if (ml->ml_head == NULL)
			ml->ml_tail = NULL;
		m->m_nextpkt = NULL;
		ml->ml_len--;
	}
	return (m);
}

#define	ml_empty(ml)	((ml)->ml_len == 0)

/*
 * if_rxr_init(9): how many receive buffers may be posted.  bwfm posts at
 * most hwm and gets the slots back one by one.
 */
struct if_rxring {
	u_int	rxr_alive;
	u_int	rxr_lwm;
	u_int	rxr_hwm;
};

static inline void
if_rxr_init(struct if_rxring *rxr, u_int lwm, u_int hwm)
{
	rxr->rxr_alive = 0;
	rxr->rxr_lwm = lwm;
	rxr->rxr_hwm = hwm;
}

static inline u_int
if_rxr_get(struct if_rxring *rxr, u_int max)
{
	u_int n = rxr->rxr_hwm - rxr->rxr_alive;

	if (n > max)
		n = max;
	rxr->rxr_alive += n;
	return (n);
}

static inline void
if_rxr_put(struct if_rxring *rxr, u_int n)
{
	rxr->rxr_alive -= MIN(n, rxr->rxr_alive);
}

/*
 * taskq(9): one ordered kernel taskq per device, tasks queued once.
 * illumos has a struct task (projects/tasks, sys/task.h): OpenBSD's is
 * renamed.
 */
#define	task		bwfm_otask
struct task {
	void		(*t_func)(void *);
	void		*t_arg;
	volatile uint_t	t_queued;
};

struct taskq;

/* illumos has its own taskq_create(9F): OpenBSD's names are renamed */
#define	taskq_create	bwfm_taskq_create
#define	taskq_destroy	bwfm_taskq_destroy
#define	taskq_barrier	bwfm_taskq_barrier
#define	task_set	bwfm_task_set
#define	task_add	bwfm_task_add
#define	task_del	bwfm_task_del
struct taskq	*bwfm_taskq_create(const char *, unsigned int, int,
		    unsigned int);
void		bwfm_taskq_destroy(struct taskq *);
void		bwfm_taskq_barrier(struct taskq *);
void		bwfm_task_set(struct task *, void (*)(void *), void *);
int		bwfm_task_add(struct taskq *, struct task *);
int		bwfm_task_del(struct taskq *, struct task *);

#define	IPL_NET		0
#define	IPL_SOFTNET	0

/*
 * loadfirmware(9): the whole file firmware/bwfm/<name> of the module
 * path, in a malloc(M_DEVBUF) buffer the caller frees with its size.
 */
int	loadfirmware(const char *, u_char **, size_t *);

/* ether_sprintf(9): illumos' takes a struct ether_addr */
#define	ether_sprintf	bwfm_ether_sprintf
char	*bwfm_ether_sprintf(const u_char *);

#define	ETHER_ADDR_LEN		ETHERADDRL
#define	ETHER_HDR_LEN		(sizeof (struct ether_header))
#define	ETHER_MAX_LEN		1518
#define	ETHER_ALIGN		2

#ifdef __cplusplus
}
#endif

#endif /* _BWFM_COMPAT_H */
