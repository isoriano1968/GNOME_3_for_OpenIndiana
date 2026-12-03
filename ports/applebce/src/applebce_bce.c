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
 * The Buffer Copy Engine of the Apple T2 (PCI 106b:1801, function 1 of the
 * T2): mailbox, timestamp, and the DMA queues every T2 service (the
 * virtual USB host controller, audio) runs on.
 *
 * Bring-up, in the order the T2 expects:
 *
 *  1. Memory space and bus mastering on function 1, and on function 0
 *     (the T2's storage controller, 106b:2005): the T2 accepts DMA on
 *     function 1 only while function 0 is a bus master.
 *  2. MSI: the T2 asks for five vectors (vector 0 the mailbox, vector 4 the
 *     DMA completions.
 *  3. The timestamp: a cold-start sentinel, then the host's monotonic
 *     time every 125 ms for as long as the driver runs.
 *  4. The protocol handshake over the mailbox.
 *  5. The command completion queue (qid 0) and the command submission
 *     queue (qid 1), registered by mailbox.  Every further queue is
 *     registered through the command queue.
 *
 * Locking: ab_q_lock (interrupt priority) protects the queue table; the
 * DMA interrupt holds it while it walks the completion queues and calls
 * the submission queues' callbacks, so a callback must not block.  Queue
 * destruction takes it too, so no callback runs on a queue being freed.
 * ab_cmd_lock serialises the command queue (one command at a time);
 * ab_mb_lock the mailbox.
 */

#include <sys/types.h>
#include <sys/conf.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/sunndi.h>
#include <sys/pci.h>
#include <sys/cmn_err.h>
#include <sys/kmem.h>
#include <sys/sysmacros.h>
#include <sys/time.h>
#include "applebce.h"

#define	BCE_MB_TIMEOUT_US	1000000
#define	BCE_CMD_TIMEOUT_US	(5 * 1000000)
#define	BCE_HIT_MAX		64	/* SQs with completions per pass */

static ddi_device_acc_attr_t bce_reg_attr = {
	DDI_DEVICE_ATTR_V1,
	DDI_STRUCTURE_LE_ACC,
	DDI_STRICTORDER_ACC,
	DDI_DEFAULT_ACC
};

static ddi_device_acc_attr_t bce_mem_attr = {
	DDI_DEVICE_ATTR_V0,
	DDI_NEVERSWAP_ACC,
	DDI_STRICTORDER_ACC
};

/* 37-bit DMA, one cookie per allocation, page aligned */
static const ddi_dma_attr_t bce_dma_attr_tmpl = {
	DMA_ATTR_V0,
	0,				/* dma_attr_addr_lo */
	(1ULL << 37) - 1,		/* dma_attr_addr_hi */
	0xffffffffULL,			/* dma_attr_count_max */
	0x1000,				/* dma_attr_align */
	0xfff,				/* dma_attr_burstsizes */
	1,				/* dma_attr_minxfer */
	0xffffffffULL,			/* dma_attr_maxxfer */
	(1ULL << 37) - 1,		/* dma_attr_seg */
	1,				/* dma_attr_sgllen */
	1,				/* dma_attr_granular */
	0				/* dma_attr_flags */
};

static inline uint32_t
mb_get32(applebce_t *ab, uint_t off)
{
	return (ddi_get32(ab->ab_mbh, (uint32_t *)(ab->ab_mb + off)));
}

static inline void
mb_put32(applebce_t *ab, uint_t off, uint32_t v)
{
	ddi_put32(ab->ab_mbh, (uint32_t *)(ab->ab_mb + off), v);
}

static inline void
bce_doorbell(applebce_t *ab, uint16_t qid, uint32_t idx)
{
	membar_producer();
	ddi_put32(ab->ab_dmah, (uint32_t *)(ab->ab_dmar + BCE_DOORBELL(qid)),
	    idx);
}

/*
 * DMA memory
 */
int
bce_dma_alloc(applebce_t *ab, bce_dma_t *d, size_t len)
{
	ddi_dma_cookie_t c;
	uint_t nc;
	size_t rlen;

	bzero(d, sizeof (*d));
	if (ddi_dma_alloc_handle(ab->ab_dip, &ab->ab_dma_attr, DDI_DMA_SLEEP,
	    NULL, &d->bd_dmah) != DDI_SUCCESS)
		return (ENOMEM);
	if (ddi_dma_mem_alloc(d->bd_dmah, len, &bce_mem_attr,
	    DDI_DMA_CONSISTENT, DDI_DMA_SLEEP, NULL, &d->bd_va, &rlen,
	    &d->bd_acch) != DDI_SUCCESS) {
		ddi_dma_free_handle(&d->bd_dmah);
		return (ENOMEM);
	}
	bzero(d->bd_va, rlen);
	if (ddi_dma_addr_bind_handle(d->bd_dmah, NULL, d->bd_va, rlen,
	    DDI_DMA_RDWR | DDI_DMA_CONSISTENT, DDI_DMA_SLEEP, NULL, &c,
	    &nc) != DDI_DMA_MAPPED) {
		ddi_dma_mem_free(&d->bd_acch);
		ddi_dma_free_handle(&d->bd_dmah);
		return (ENOMEM);
	}
	ASSERT3U(nc, ==, 1);
	d->bd_pa = c.dmac_laddress;
	d->bd_len = rlen;
	return (0);
}

void
bce_dma_free(bce_dma_t *d)
{
	if (d->bd_dmah == NULL)
		return;
	(void) ddi_dma_unbind_handle(d->bd_dmah);
	ddi_dma_mem_free(&d->bd_acch);
	ddi_dma_free_handle(&d->bd_dmah);
	bzero(d, sizeof (*d));
}

static void
bce_dma_sync(bce_dma_t *d, off_t off, size_t len, uint_t how)
{
	(void) ddi_dma_sync(d->bd_dmah, off, len, how);
}

/*
 * Mailbox: one message, one reply.
 */
static int
bce_mb_send(applebce_t *ab, uint64_t msg, uint64_t *reply)
{
	clock_t until;
	int ret = 0;

	mutex_enter(&ab->ab_mb_lock);
	mutex_enter(&ab->ab_mb_ilock);
	ab->ab_mb_wait = B_TRUE;
	ab->ab_mb_have = B_FALSE;
	mutex_exit(&ab->ab_mb_ilock);

	mb_put32(ab, BCE_MB_SEND, (uint32_t)msg);
	mb_put32(ab, BCE_MB_SEND + 4, (uint32_t)(msg >> 32));
	mb_put32(ab, BCE_MB_SEND + 8, 0);
	mb_put32(ab, BCE_MB_SEND + 12, 0);

	until = ddi_get_lbolt() + drv_usectohz(BCE_MB_TIMEOUT_US);
	mutex_enter(&ab->ab_mb_ilock);
	while (!ab->ab_mb_have) {
		if (cv_timedwait(&ab->ab_mb_cv, &ab->ab_mb_ilock, until) < 0)
			break;
	}
	if (ab->ab_mb_have)
		*reply = ab->ab_mb_reply;
	else
		ret = ETIMEDOUT;
	ab->ab_mb_wait = B_FALSE;
	mutex_exit(&ab->ab_mb_ilock);
	mutex_exit(&ab->ab_mb_lock);

	if (ret != 0) {
		dev_err(ab->ab_dip, CE_WARN, "!mailbox message type 0x%x: "
		    "no reply", BCE_MB_TYPE(msg));
	}
	return (ret);
}

static uint_t
bce_intr_mbox(caddr_t arg1, caddr_t arg2)
{
	applebce_t *ab = (applebce_t *)arg1;
	uint32_t n, i;
	uint64_t r = 0;

	n = BCE_MB_REPLY_N(mb_get32(ab, BCE_MB_REPLY_COUNT));
	if (n == 0)
		return (DDI_INTR_UNCLAIMED);
	for (i = 0; i < n; i++) {
		uint32_t lo = mb_get32(ab, BCE_MB_REPLY);
		uint32_t hi = mb_get32(ab, BCE_MB_REPLY + 4);

		(void) mb_get32(ab, BCE_MB_REPLY + 8);
		(void) mb_get32(ab, BCE_MB_REPLY + 12);
		r = ((uint64_t)hi << 32) | lo;
	}

	mutex_enter(&ab->ab_mb_ilock);
	if (ab->ab_mb_wait) {
		ab->ab_mb_reply = r;
		ab->ab_mb_have = B_TRUE;
		cv_broadcast(&ab->ab_mb_cv);
	} else {
		dev_err(ab->ab_dip, CE_NOTE, "!unsolicited mailbox reply "
		    "type 0x%x", BCE_MB_TYPE(r));
	}
	mutex_exit(&ab->ab_mb_ilock);
	return (DDI_INTR_CLAIMED);
}

/*
 * Timestamp: the T2 keeps its clock in step with the host's monotonic
 * time, written every 125 ms (low word first, at +8, then high at +0).
 * gethrtime() is never slewed, as the T2 expects.
 *
 * The T2 counts on these writes: the T2's USB host stopped answering
 * twice while the host was busy (a GNOME login, fullscreen video).  So
 * the tick runs at soft interrupt level 1, where no busy thread holds it
 * back (DDI_IPL_0 runs it from a kernel thread), and takes no lock:
 * ab_ts_on is only cleared before ddi_periodic_delete(), which waits for
 * a running tick.  bce_ts_late counts ticks more than 500 ms apart.
 */
uint_t bce_ts_late;

static void
bce_ts_tick(void *arg)
{
	applebce_t *ab = arg;
	hrtime_t now;

	if (!ab->ab_ts_on)
		return;
	(void) mb_get32(ab, BCE_TS + 8);
	membar_consumer();
	now = gethrtime();
	if (ab->ab_ts_last != 0 && now - ab->ab_ts_last > 500000000LL)
		bce_ts_late++;
	ab->ab_ts_last = now;
	mb_put32(ab, BCE_TS + 8, (uint32_t)now);
	mb_put32(ab, BCE_TS, (uint32_t)((uint64_t)now >> 32));
}

static void
bce_ts_start(applebce_t *ab)
{
	(void) mb_get32(ab, BCE_TS);
	membar_consumer();
	mb_put32(ab, BCE_TS + 8, BCE_TS_START_COLD);
	mb_put32(ab, BCE_TS, (uint32_t)-1);
	ab->ab_ts_last = 0;
	membar_producer();
	ab->ab_ts_on = B_TRUE;
	ab->ab_ts_periodic = ddi_periodic_add(bce_ts_tick, ab,
	    BCE_TS_INTERVAL_NS, DDI_IPL_1);
}

static void
bce_ts_stop(applebce_t *ab)
{
	ab->ab_ts_on = B_FALSE;
	membar_producer();
	if (ab->ab_ts_periodic != NULL) {
		ddi_periodic_delete(ab->ab_ts_periodic);
		ab->ab_ts_periodic = NULL;
	}
	mb_put32(ab, BCE_TS + 8, BCE_TS_STOP);
	mb_put32(ab, BCE_TS, (uint32_t)-1);
}

/*
 * Queues
 */
static int
bce_qid_alloc(applebce_t *ab, void *q)
{
	int qid;

	mutex_enter(&ab->ab_q_lock);
	for (qid = BCE_QID_USER_MIN; qid < BCE_QUEUE_MAX; qid++) {
		if (ab->ab_q[qid] == NULL)
			break;
	}
	if (qid == BCE_QUEUE_MAX) {
		mutex_exit(&ab->ab_q_lock);
		return (-1);
	}
	/* reserved until registered: the interrupt ignores it */
	ab->ab_q[qid] = q;
	mutex_exit(&ab->ab_q_lock);
	return (qid);
}

static void
bce_qid_free(applebce_t *ab, uint16_t qid)
{
	mutex_enter(&ab->ab_q_lock);
	ab->ab_q[qid] = NULL;
	mutex_exit(&ab->ab_q_lock);
}

static bce_cq_t *
bce_cq_alloc(applebce_t *ab, uint16_t qid, uint16_t count)
{
	bce_cq_t *cq = kmem_zalloc(sizeof (*cq), KM_SLEEP);

	cq->bcq_type = BCE_Q_CQ;
	cq->bcq_qid = qid;
	cq->bcq_count = count;
	if (bce_dma_alloc(ab, &cq->bcq_mem, count * sizeof (bce_cqe_t)) !=
	    0) {
		kmem_free(cq, sizeof (*cq));
		return (NULL);
	}
	return (cq);
}

static void
bce_cq_free(bce_cq_t *cq)
{
	bce_dma_free(&cq->bcq_mem);
	kmem_free(cq, sizeof (*cq));
}

static bce_sq_t *
bce_sq_alloc(applebce_t *ab, uint16_t qid, size_t esize, uint16_t count,
    bce_sq_cb_t cb, void *arg)
{
	bce_sq_t *sq = kmem_zalloc(sizeof (*sq), KM_SLEEP);

	sq->bsq_type = BCE_Q_SQ;
	sq->bsq_qid = qid;
	sq->bsq_count = count;
	sq->bsq_esize = esize;
	sq->bsq_free = count - 1;
	sq->bsq_cb = cb;
	sq->bsq_cbarg = arg;
	sq->bsq_bce = ab;
	sq->bsq_done = kmem_zalloc(count * sizeof (bce_done_t), KM_SLEEP);
	mutex_init(&sq->bsq_lock, NULL, MUTEX_DRIVER,
	    DDI_INTR_PRI(ab->ab_intr_pri));
	cv_init(&sq->bsq_cv, NULL, CV_DRIVER, NULL);
	if (bce_dma_alloc(ab, &sq->bsq_mem, count * esize) != 0) {
		mutex_destroy(&sq->bsq_lock);
		cv_destroy(&sq->bsq_cv);
		kmem_free(sq->bsq_done, count * sizeof (bce_done_t));
		kmem_free(sq, sizeof (*sq));
		return (NULL);
	}
	return (sq);
}

static void
bce_sq_free(bce_sq_t *sq)
{
	bce_dma_free(&sq->bsq_mem);
	mutex_destroy(&sq->bsq_lock);
	cv_destroy(&sq->bsq_cv);
	kmem_free(sq->bsq_done, sq->bsq_count * sizeof (bce_done_t));
	kmem_free(sq, sizeof (*sq));
}

/*
 * Reserve one entry of an SQ.  timeout: ticks to wait, 0 = do not wait.
 */
int
bce_sq_reserve(bce_sq_t *sq, clock_t timeout)
{
	clock_t until = ddi_get_lbolt() + timeout;

	mutex_enter(&sq->bsq_lock);
	while (sq->bsq_free == 0) {
		if (timeout == 0 ||
		    cv_timedwait(&sq->bsq_cv, &sq->bsq_lock, until) < 0) {
			mutex_exit(&sq->bsq_lock);
			return (EAGAIN);
		}
	}
	sq->bsq_free--;
	mutex_exit(&sq->bsq_lock);
	return (0);
}

void
bce_sq_unreserve(bce_sq_t *sq)
{
	mutex_enter(&sq->bsq_lock);
	sq->bsq_free++;
	cv_signal(&sq->bsq_cv);
	mutex_exit(&sq->bsq_lock);
}

/*
 * The next entry to fill (the caller holds a reservation and serialises
 * its own fills of this SQ).  bce_sq_ring() hands it to the T2.
 */
bce_sqe_t *
bce_sq_fill(bce_sq_t *sq)
{
	bce_sqe_t *e;

	mutex_enter(&sq->bsq_lock);
	e = (bce_sqe_t *)(sq->bsq_mem.bd_va + sq->bsq_tail * sq->bsq_esize);
	sq->bsq_tail = (sq->bsq_tail + 1) % sq->bsq_count;
	mutex_exit(&sq->bsq_lock);
	bzero(e, sq->bsq_esize);
	return (e);
}

void
bce_sq_ring(bce_sq_t *sq)
{
	uint32_t tail;

	bce_dma_sync(&sq->bsq_mem, 0, 0, DDI_DMA_SYNC_FORDEV);
	mutex_enter(&sq->bsq_lock);
	tail = sq->bsq_tail;
	mutex_exit(&sq->bsq_lock);
	bce_doorbell(sq->bsq_bce, sq->bsq_qid, tail);
}

/*
 * The oldest finished entry, in order.  The entry stays the caller's
 * until bce_sq_release(); its index is bsq_head.
 */
boolean_t
bce_sq_next_done(bce_sq_t *sq, bce_done_t *dn)
{
	boolean_t have = B_FALSE;

	mutex_enter(&sq->bsq_lock);
	if (sq->bsq_dhead != sq->bsq_dtail) {
		*dn = sq->bsq_done[sq->bsq_dhead];
		sq->bsq_dhead = (sq->bsq_dhead + 1) % sq->bsq_count;
		have = B_TRUE;
	}
	mutex_exit(&sq->bsq_lock);
	return (have);
}

void
bce_sq_release(bce_sq_t *sq)
{
	mutex_enter(&sq->bsq_lock);
	sq->bsq_head = (sq->bsq_head + 1) % sq->bsq_count;
	sq->bsq_free++;
	cv_signal(&sq->bsq_cv);
	mutex_exit(&sq->bsq_lock);
}

/*
 * DMA interrupt: every completion queue's new entries go to their SQs;
 * then each SQ that got one has its callback run.  ab_q_lock is held.
 */
static void
bce_cq_drain(applebce_t *ab, bce_cq_t *cq, bce_sq_t **hit, uint_t *nhit)
{
	boolean_t any = B_FALSE;

	bce_dma_sync(&cq->bcq_mem, 0, 0, DDI_DMA_SYNC_FORKERNEL);
	for (;;) {
		bce_cqe_t *e = (bce_cqe_t *)cq->bcq_mem.bd_va + cq->bcq_head;
		bce_sq_t *sq;
		void *q;

		if ((e->bc_flags & BCE_CQE_PENDING) == 0)
			break;
		membar_consumer();
		any = B_TRUE;

		q = (e->bc_qid < BCE_QUEUE_MAX) ? ab->ab_q[e->bc_qid] : NULL;
		sq = q;
		if (sq == NULL || sq->bsq_type != BCE_Q_SQ) {
			dev_err(ab->ab_dip, CE_WARN, "!completion for unknown "
			    "queue %u", e->bc_qid);
		} else {
			mutex_enter(&sq->bsq_lock);
			if (e->bc_index != sq->bsq_dtail) {
				dev_err(ab->ab_dip, CE_WARN, "!queue %u: "
				    "completion %u, expected %u", e->bc_qid,
				    e->bc_index, sq->bsq_dtail);
			} else {
				bce_done_t *dn = &sq->bsq_done[sq->bsq_dtail];

				dn->bdn_status = e->bc_status;
				dn->bdn_size = e->bc_size;
				dn->bdn_result = e->bc_result;
				sq->bsq_dtail = (sq->bsq_dtail + 1) %
				    sq->bsq_count;
			}
			mutex_exit(&sq->bsq_lock);

			uint_t i;
			for (i = 0; i < *nhit; i++) {
				if (hit[i] == sq)
					break;
			}
			if (i == *nhit && *nhit < BCE_HIT_MAX)
				hit[(*nhit)++] = sq;
		}
		e->bc_flags = 0;
		cq->bcq_head = (cq->bcq_head + 1) % cq->bcq_count;
	}
	if (any) {
		bce_dma_sync(&cq->bcq_mem, 0, 0, DDI_DMA_SYNC_FORDEV);
		bce_doorbell(ab, cq->bcq_qid, cq->bcq_head);
	}
}

static uint_t
bce_intr_dma(caddr_t arg1, caddr_t arg2)
{
	applebce_t *ab = (applebce_t *)arg1;
	bce_sq_t *hit[BCE_HIT_MAX];
	uint_t nhit = 0, i;
	int qid;

	mutex_enter(&ab->ab_q_lock);
	for (qid = 0; qid < BCE_QUEUE_MAX; qid++) {
		bce_cq_t *cq = ab->ab_q[qid];

		if (cq == NULL || cq->bcq_type != BCE_Q_CQ)
			continue;
		bce_cq_drain(ab, cq, hit, &nhit);
		if (nhit >= ARRAY_SIZE(hit) - 1) {
			for (i = 0; i < nhit; i++)
				hit[i]->bsq_cb(hit[i], hit[i]->bsq_cbarg);
			nhit = 0;
		}
	}
	for (i = 0; i < nhit; i++)
		hit[i]->bsq_cb(hit[i], hit[i]->bsq_cbarg);
	mutex_exit(&ab->ab_q_lock);
	return (DDI_INTR_CLAIMED);
}

/*
 * Every vector runs both: with fewer vectors than the T2's 5 (pcplusmp
 * gives a device 2 MSI at most), its message numbers fold onto the
 * vectors we have (mailbox 0 and DMA 4 both land on vector 0), so any
 * vector may carry either event.
 */
static uint_t
bce_intr(caddr_t arg1, caddr_t arg2)
{
	(void) bce_intr_mbox(arg1, arg2);
	return (bce_intr_dma(arg1, arg2));
}

/*
 * The command queue: one command at a time; the reply's status is
 * BCE_CQE_SUCCESS (0) on success.
 */
static void
bce_cmd_cb(bce_sq_t *sq, void *arg)
{
	applebce_t *ab = arg;
	bce_done_t dn;

	while (bce_sq_next_done(sq, &dn)) {
		mutex_enter(&ab->ab_cmd_lock);
		ab->ab_cmd_status = dn.bdn_status;
		ab->ab_cmd_done = B_TRUE;
		cv_broadcast(&ab->ab_cmd_cv);
		mutex_exit(&ab->ab_cmd_lock);
		bce_sq_release(sq);
	}
}

/*
 * ab_cmd_lock is at interrupt priority (the callback takes it), so the
 * sleeping serialisation of callers is ab_cmd_sq's reservation: the queue
 * has 31 entries but bce_cmd_run() keeps only one outstanding by holding
 * ab_cmd_serial.
 */
static kmutex_t bce_cmd_serial;

/*
 * A queue id taken but not yet registered: its type matches neither CQ nor
 * SQ, so the DMA interrupt skips it.
 */
static const bce_qtype_t bce_q_reserved = 0;
#define	BCE_Q_RESERVED	((void *)&bce_q_reserved)

static int
bce_cmd_run(applebce_t *ab, void (*fill)(void *, void *), void *arg)
{
	bce_sq_t *sq = ab->ab_cmd_sq;
	clock_t until;
	void *e;
	int ret = 0;

	mutex_enter(&bce_cmd_serial);
	if (bce_sq_reserve(sq, drv_usectohz(BCE_CMD_TIMEOUT_US)) != 0) {
		mutex_exit(&bce_cmd_serial);
		return (EAGAIN);
	}
	mutex_enter(&ab->ab_cmd_lock);
	ab->ab_cmd_done = B_FALSE;
	mutex_exit(&ab->ab_cmd_lock);

	e = bce_sq_fill(sq);
	fill(e, arg);
	bce_sq_ring(sq);

	until = ddi_get_lbolt() + drv_usectohz(BCE_CMD_TIMEOUT_US);
	mutex_enter(&ab->ab_cmd_lock);
	while (!ab->ab_cmd_done) {
		if (cv_timedwait(&ab->ab_cmd_cv, &ab->ab_cmd_lock, until) < 0)
			break;
	}
	if (!ab->ab_cmd_done)
		ret = ETIMEDOUT;
	else if (ab->ab_cmd_status != BCE_CQE_SUCCESS)
		ret = EIO;
	mutex_exit(&ab->ab_cmd_lock);
	mutex_exit(&bce_cmd_serial);
	return (ret);
}

typedef struct {
	uint16_t	qid;
	uint16_t	count;
	uint16_t	cq;
	boolean_t	to_dev;
	const char	*name;
	uint64_t	addr;
	uint64_t	len;
} bce_regq_arg_t;

static void
bce_fill_regq(void *ep, void *argp)
{
	bce_cmd_regq_t *c = ep;
	bce_regq_arg_t *a = argp;

	c->brq_cmd = BCE_CMD_REGISTER_QUEUE;
	c->brq_flags = (a->name != NULL ? BCE_REGQ_NAMED : 0) |
	    (a->to_dev ? BCE_REGQ_TO_DEVICE : 0);
	c->brq_qid = a->qid;
	c->brq_count = a->count;
	c->brq_cq = a->cq;
	if (a->name != NULL) {
		size_t n = MIN(strlen(a->name), BCE_QUEUE_NAME_MAX);

		c->brq_namelen = (uint16_t)n;
		bcopy(a->name, c->brq_name, n);
	}
	c->brq_addr = a->addr;
	c->brq_len = a->len;
}

static void
bce_fill_unregq(void *ep, void *argp)
{
	bce_cmd_queue_t *c = ep;

	c->bcq_cmd = BCE_CMD_UNREGISTER_QUEUE;
	c->bcq_qid = *(uint16_t *)argp;
}

static void
bce_fill_flushq(void *ep, void *argp)
{
	bce_cmd_queue_t *c = ep;

	c->bcq_cmd = BCE_CMD_FLUSH_QUEUE;
	c->bcq_qid = *(uint16_t *)argp;
}

bce_cq_t *
bce_cq_create(applebce_t *ab, uint16_t count)
{
	bce_regq_arg_t a;
	bce_cq_t *cq;
	int qid, ret;

	if ((qid = bce_qid_alloc(ab, BCE_Q_RESERVED)) < 0)
		return (NULL);
	if ((cq = bce_cq_alloc(ab, (uint16_t)qid, count)) == NULL) {
		bce_qid_free(ab, (uint16_t)qid);
		return (NULL);
	}
	bzero(&a, sizeof (a));
	a.qid = (uint16_t)qid;
	a.count = count;
	a.addr = cq->bcq_mem.bd_pa;
	a.len = count * sizeof (bce_cqe_t);
	if ((ret = bce_cmd_run(ab, bce_fill_regq, &a)) != 0) {
		dev_err(ab->ab_dip, CE_WARN, "!CQ %d: registration failed "
		    "(%d)", qid, ret);
		bce_cq_free(cq);
		bce_qid_free(ab, (uint16_t)qid);
		return (NULL);
	}
	mutex_enter(&ab->ab_q_lock);
	ab->ab_q[qid] = cq;
	mutex_exit(&ab->ab_q_lock);
	return (cq);
}

bce_sq_t *
bce_sq_create(applebce_t *ab, bce_cq_t *cq, const char *name,
    uint16_t count, boolean_t to_dev, bce_sq_cb_t cb, void *cbarg)
{
	bce_regq_arg_t a;
	bce_sq_t *sq;
	int qid, ret;

	if (cq == NULL || name == NULL)
		return (NULL);
	if ((qid = bce_qid_alloc(ab, BCE_Q_RESERVED)) < 0)
		return (NULL);
	sq = bce_sq_alloc(ab, (uint16_t)qid, sizeof (bce_sqe_t), count, cb,
	    cbarg);
	if (sq == NULL) {
		bce_qid_free(ab, (uint16_t)qid);
		return (NULL);
	}
	/* visible before registration: the T2 never completes before that */
	mutex_enter(&ab->ab_q_lock);
	ab->ab_q[qid] = sq;
	mutex_exit(&ab->ab_q_lock);

	bzero(&a, sizeof (a));
	a.qid = (uint16_t)qid;
	a.count = count;
	a.cq = cq->bcq_qid;
	a.to_dev = to_dev;
	a.name = name;
	a.addr = sq->bsq_mem.bd_pa;
	a.len = count * sizeof (bce_sqe_t);
	if ((ret = bce_cmd_run(ab, bce_fill_regq, &a)) != 0) {
		dev_err(ab->ab_dip, CE_WARN, "!SQ %d (%s): registration "
		    "failed (%d)", qid, name, ret);
		bce_qid_free(ab, (uint16_t)qid);
		bce_sq_free(sq);
		return (NULL);
	}
	return (sq);
}

int
bce_sq_flush(applebce_t *ab, bce_sq_t *sq)
{
	uint16_t qid = sq->bsq_qid;

	return (bce_cmd_run(ab, bce_fill_flushq, &qid));
}

static void
bce_q_unregister(applebce_t *ab, uint16_t qid)
{
	int ret;

	if ((ret = bce_cmd_run(ab, bce_fill_unregq, &qid)) != 0) {
		dev_err(ab->ab_dip, CE_WARN, "!queue %u: unregister failed "
		    "(%d)", qid, ret);
	}
}

void
bce_sq_destroy(applebce_t *ab, bce_sq_t *sq)
{
	if (sq == NULL)
		return;
	bce_q_unregister(ab, sq->bsq_qid);
	bce_qid_free(ab, sq->bsq_qid);
	bce_sq_free(sq);
}

void
bce_cq_destroy(applebce_t *ab, bce_cq_t *cq)
{
	if (cq == NULL)
		return;
	bce_q_unregister(ab, cq->bcq_qid);
	bce_qid_free(ab, cq->bcq_qid);
	bce_cq_free(cq);
}

/*
 * The two command queues, registered through the mailbox with a queue
 * description in DMA memory.
 */
static int
bce_cmdq_register(applebce_t *ab, uint32_t type, uint16_t qid,
    uint16_t count, uint16_t cq, bce_dma_t *mem, size_t len)
{
	bce_dma_t cfgm;
	bce_memcfg_t *cfg;
	uint64_t reply;
	int ret;

	if ((ret = bce_dma_alloc(ab, &cfgm, sizeof (bce_memcfg_t))) != 0)
		return (ret);
	cfg = (bce_memcfg_t *)cfgm.bd_va;
	cfg->bm_qid = qid;
	cfg->bm_count = count;
	cfg->bm_cq = cq;
	cfg->bm_addr = mem->bd_pa;
	cfg->bm_len = len;
	bce_dma_sync(&cfgm, 0, 0, DDI_DMA_SYNC_FORDEV);

	ret = bce_mb_send(ab, BCE_MB_MSG(type, cfgm.bd_pa), &reply);
	bce_dma_free(&cfgm);
	if (ret != 0)
		return (ret);
	if (BCE_MB_TYPE(reply) != BCE_MB_REGISTER_CMD_REPLY) {
		dev_err(ab->ab_dip, CE_WARN, "!command queue %u: reply type "
		    "0x%x", qid, BCE_MB_TYPE(reply));
		return (EIO);
	}
	return (0);
}

static int
bce_cmdq_init(applebce_t *ab)
{
	int ret;

	ab->ab_cmd_cq = bce_cq_alloc(ab, BCE_QID_CMD_CQ, BCE_CMD_QUEUE_LEN);
	ab->ab_cmd_sq = bce_sq_alloc(ab, BCE_QID_CMD_SQ, BCE_CMD_SIZE,
	    BCE_CMD_QUEUE_LEN, bce_cmd_cb, ab);
	if (ab->ab_cmd_cq == NULL || ab->ab_cmd_sq == NULL)
		return (ENOMEM);

	mutex_enter(&ab->ab_q_lock);
	ab->ab_q[BCE_QID_CMD_CQ] = ab->ab_cmd_cq;
	ab->ab_q[BCE_QID_CMD_SQ] = ab->ab_cmd_sq;
	mutex_exit(&ab->ab_q_lock);

	if ((ret = bce_cmdq_register(ab, BCE_MB_REGISTER_CMD_CQ,
	    BCE_QID_CMD_CQ, BCE_CMD_QUEUE_LEN, 0, &ab->ab_cmd_cq->bcq_mem,
	    BCE_CMD_QUEUE_LEN * sizeof (bce_cqe_t))) != 0)
		return (ret);
	return (bce_cmdq_register(ab, BCE_MB_REGISTER_CMD_SQ,
	    BCE_QID_CMD_SQ, BCE_CMD_QUEUE_LEN, BCE_QID_CMD_CQ,
	    &ab->ab_cmd_sq->bsq_mem, BCE_CMD_QUEUE_LEN * BCE_CMD_SIZE));
}

static void
bce_cmdq_fini(applebce_t *ab)
{
	mutex_enter(&ab->ab_q_lock);
	ab->ab_q[BCE_QID_CMD_CQ] = NULL;
	ab->ab_q[BCE_QID_CMD_SQ] = NULL;
	mutex_exit(&ab->ab_q_lock);
	if (ab->ab_cmd_sq != NULL)
		bce_sq_free(ab->ab_cmd_sq);
	if (ab->ab_cmd_cq != NULL)
		bce_cq_free(ab->ab_cmd_cq);
	ab->ab_cmd_sq = NULL;
	ab->ab_cmd_cq = NULL;
}

/*
 * PCI: the register set of a BAR, by its config offset in "reg".
 */
static int
bce_bar_rnumber(dev_info_t *dip, uint_t bar)
{
	pci_regspec_t *regs;
	uint_t len, n, i;
	int r = -1;

	if (ddi_prop_lookup_int_array(DDI_DEV_T_ANY, dip, DDI_PROP_DONTPASS,
	    "reg", (int **)&regs, &len) != DDI_PROP_SUCCESS)
		return (-1);
	n = len * sizeof (int) / sizeof (pci_regspec_t);
	for (i = 0; i < n; i++) {
		if (PCI_REG_REG_G(regs[i].pci_phys_hi) ==
		    PCI_CONF_BASE0 + 4 * bar) {
			r = (int)i;
			break;
		}
	}
	ddi_prop_free(regs);
	return (r);
}

static void
bce_pci_enable(ddi_acc_handle_t h)
{
	uint16_t cmd = pci_config_get16(h, PCI_CONF_COMM);

	cmd |= PCI_COMM_MAE | PCI_COMM_ME;
	pci_config_put16(h, PCI_CONF_COMM, cmd);
}

/*
 * Function 0 of the T2 (its storage controller): the T2 only accepts DMA
 * on our function while function 0 is a bus master.  Its node is our
 * sibling with the same device number and function 0.
 */
static int
bce_fn0_enable(applebce_t *ab)
{
	dev_info_t *pdip = ddi_get_parent(ab->ab_dip), *c;
	pci_regspec_t *regs;
	uint_t len, mydev, ret = ENODEV;

	if (ddi_prop_lookup_int_array(DDI_DEV_T_ANY, ab->ab_dip,
	    DDI_PROP_DONTPASS, "reg", (int **)&regs, &len) !=
	    DDI_PROP_SUCCESS)
		return (ENODEV);
	mydev = PCI_REG_DEV_G(regs[0].pci_phys_hi);
	ddi_prop_free(regs);

	ndi_devi_enter(pdip);
	for (c = ddi_get_child(pdip); c != NULL; c = ddi_get_next_sibling(c)) {
		if (c == ab->ab_dip)
			continue;
		if (ddi_prop_lookup_int_array(DDI_DEV_T_ANY, c,
		    DDI_PROP_DONTPASS, "reg", (int **)&regs, &len) !=
		    DDI_PROP_SUCCESS)
			continue;
		if (PCI_REG_DEV_G(regs[0].pci_phys_hi) == mydev &&
		    PCI_REG_FUNC_G(regs[0].pci_phys_hi) == 0) {
			ab->ab_fn0 = c;
			ndi_hold_devi(c);
		}
		ddi_prop_free(regs);
		if (ab->ab_fn0 != NULL)
			break;
	}
	ndi_devi_exit(pdip);

	if (ab->ab_fn0 == NULL) {
		dev_err(ab->ab_dip, CE_WARN, "!function 0 of the T2 not found");
		return (ENODEV);
	}
	if (pci_config_setup(ab->ab_fn0, &ab->ab_cfgh0) != DDI_SUCCESS) {
		dev_err(ab->ab_dip, CE_WARN, "!function 0 (%s): no config "
		    "access", ddi_node_name(ab->ab_fn0));
		ndi_rele_devi(ab->ab_fn0);
		ab->ab_fn0 = NULL;
		return (ENXIO);
	}
	bce_pci_enable(ab->ab_cfgh0);
	ret = 0;
	return (ret);
}

/*
 * Interrupts: MSI, as many vectors as the system gives (the T2 asks for
 * 5: mailbox on 0, DMA on 4); each runs both handlers (bce_intr()).
 */
static int
bce_intr_init(applebce_t *ab)
{
	int types, navail, n, i;

	if (ddi_intr_get_supported_types(ab->ab_dip, &types) != DDI_SUCCESS ||
	    (types & DDI_INTR_TYPE_MSI) == 0) {
		dev_err(ab->ab_dip, CE_WARN, "!no MSI");
		return (ENOTSUP);
	}
	if (ddi_intr_get_navail(ab->ab_dip, DDI_INTR_TYPE_MSI, &navail) !=
	    DDI_SUCCESS || navail < 1) {
		dev_err(ab->ab_dip, CE_WARN, "!no MSI vector available");
		return (ENOTSUP);
	}
	n = MIN(navail, (int)ARRAY_SIZE(ab->ab_intr));
	if (ddi_intr_alloc(ab->ab_dip, ab->ab_intr, DDI_INTR_TYPE_MSI, 0, n,
	    &ab->ab_nintr, DDI_INTR_ALLOC_STRICT) != DDI_SUCCESS) {
		dev_err(ab->ab_dip, CE_WARN, "!cannot allocate %d MSI", n);
		return (ENOTSUP);
	}
	if (ddi_intr_get_pri(ab->ab_intr[0], &ab->ab_intr_pri) !=
	    DDI_SUCCESS)
		return (EIO);
	if (ab->ab_intr_pri >= ddi_intr_get_hilevel_pri()) {
		dev_err(ab->ab_dip, CE_WARN, "!high-level MSI");
		return (ENOTSUP);
	}
	for (i = 0; i < ab->ab_nintr; i++) {
		if (ddi_intr_add_handler(ab->ab_intr[i], bce_intr, (caddr_t)ab,
		    NULL) != DDI_SUCCESS)
			return (EIO);
	}
	return (0);
}

static int
bce_intr_enable(applebce_t *ab)
{
	int cap, i;

	(void) ddi_intr_get_cap(ab->ab_intr[0], &cap);
	if (cap & DDI_INTR_FLAG_BLOCK)
		return (ddi_intr_block_enable(ab->ab_intr, ab->ab_nintr) ==
		    DDI_SUCCESS ? 0 : EIO);
	for (i = 0; i < ab->ab_nintr; i++) {
		if (ddi_intr_enable(ab->ab_intr[i]) != DDI_SUCCESS)
			return (EIO);
	}
	return (0);
}

static void
bce_intr_fini(applebce_t *ab)
{
	int cap = 0, i;

	if (ab->ab_nintr == 0)
		return;
	(void) ddi_intr_get_cap(ab->ab_intr[0], &cap);
	if (cap & DDI_INTR_FLAG_BLOCK) {
		(void) ddi_intr_block_disable(ab->ab_intr, ab->ab_nintr);
	} else {
		for (i = 0; i < ab->ab_nintr; i++)
			(void) ddi_intr_disable(ab->ab_intr[i]);
	}
	for (i = 0; i < ab->ab_nintr; i++) {
		(void) ddi_intr_remove_handler(ab->ab_intr[i]);
		(void) ddi_intr_free(ab->ab_intr[i]);
	}
	ab->ab_nintr = 0;
}

int
bce_init(applebce_t *ab)
{
	int rdma, rmb, ret;
	uint64_t reply;

	ab->ab_dma_attr = bce_dma_attr_tmpl;
	mutex_init(&bce_cmd_serial, NULL, MUTEX_DRIVER, NULL);

	if (pci_config_setup(ab->ab_dip, &ab->ab_cfgh) != DDI_SUCCESS)
		return (ENXIO);
	if ((rdma = bce_bar_rnumber(ab->ab_dip, BCE_BAR_DMA)) < 0 ||
	    (rmb = bce_bar_rnumber(ab->ab_dip, BCE_BAR_MBOX)) < 0) {
		dev_err(ab->ab_dip, CE_WARN, "!BAR %d or %d missing",
		    BCE_BAR_DMA, BCE_BAR_MBOX);
		return (ENXIO);
	}
	if (ddi_regs_map_setup(ab->ab_dip, rmb, &ab->ab_mb, 0, 0,
	    &bce_reg_attr, &ab->ab_mbh) != DDI_SUCCESS ||
	    ddi_regs_map_setup(ab->ab_dip, rdma, &ab->ab_dmar, 0, 0,
	    &bce_reg_attr, &ab->ab_dmah) != DDI_SUCCESS) {
		dev_err(ab->ab_dip, CE_WARN, "!cannot map the BARs");
		return (ENXIO);
	}

	if ((ret = bce_intr_init(ab)) != 0)
		return (ret);
	mutex_init(&ab->ab_mb_lock, NULL, MUTEX_DRIVER, NULL);
	mutex_init(&ab->ab_mb_ilock, NULL, MUTEX_DRIVER,
	    DDI_INTR_PRI(ab->ab_intr_pri));
	cv_init(&ab->ab_mb_cv, NULL, CV_DRIVER, NULL);
	mutex_init(&ab->ab_ts_lock, NULL, MUTEX_DRIVER, NULL);
	mutex_init(&ab->ab_q_lock, NULL, MUTEX_DRIVER,
	    DDI_INTR_PRI(ab->ab_intr_pri));
	mutex_init(&ab->ab_cmd_lock, NULL, MUTEX_DRIVER,
	    DDI_INTR_PRI(ab->ab_intr_pri));
	cv_init(&ab->ab_cmd_cv, NULL, CV_DRIVER, NULL);

	bce_pci_enable(ab->ab_cfgh);
	if ((ret = bce_fn0_enable(ab)) != 0)
		return (ret);
	if ((ret = bce_intr_enable(ab)) != 0)
		return (ret);

	bce_ts_start(ab);

	if ((ret = bce_mb_send(ab, BCE_MB_MSG(BCE_MB_SET_FW_PROTOCOL_VERSION,
	    BCE_PROTOCOL_VERSION), &reply)) != 0)
		return (ret);
	if (BCE_MB_TYPE(reply) != BCE_MB_SET_FW_PROTOCOL_VERSION ||
	    BCE_MB_VALUE(reply) != BCE_PROTOCOL_VERSION) {
		dev_err(ab->ab_dip, CE_WARN, "!protocol handshake: reply "
		    "0x%x:0x%llx", BCE_MB_TYPE(reply),
		    (u_longlong_t)BCE_MB_VALUE(reply));
		return (EPROTO);
	}
	dev_err(ab->ab_dip, CE_CONT, "?T2 protocol 0x%x, %d MSI vectors\n",
	    BCE_PROTOCOL_VERSION, ab->ab_nintr);

	if ((ret = bce_cmdq_init(ab)) != 0) {
		dev_err(ab->ab_dip, CE_WARN, "!command queues: %d", ret);
		return (ret);
	}
	return (0);
}

/*
 * Undo bce_init(), from whatever point it reached.  Queues other than the
 * command queues are gone already (their owners destroyed them).
 */
void
bce_fini(applebce_t *ab)
{
	if (ab->ab_mbh != NULL)
		bce_ts_stop(ab);
	bce_intr_fini(ab);
	bce_cmdq_fini(ab);
	if (ab->ab_cfgh0 != NULL)
		pci_config_teardown(&ab->ab_cfgh0);
	if (ab->ab_fn0 != NULL) {
		ndi_rele_devi(ab->ab_fn0);
		ab->ab_fn0 = NULL;
	}
	if (ab->ab_dmah != NULL)
		ddi_regs_map_free(&ab->ab_dmah);
	if (ab->ab_mbh != NULL)
		ddi_regs_map_free(&ab->ab_mbh);
	if (ab->ab_cfgh != NULL)
		pci_config_teardown(&ab->ab_cfgh);
	mutex_destroy(&ab->ab_mb_lock);
	mutex_destroy(&ab->ab_mb_ilock);
	cv_destroy(&ab->ab_mb_cv);
	mutex_destroy(&ab->ab_ts_lock);
	mutex_destroy(&ab->ab_q_lock);
	mutex_destroy(&ab->ab_cmd_lock);
	cv_destroy(&ab->ab_cmd_cv);
	mutex_destroy(&bce_cmd_serial);
}

/*
 * Fast reboot: leave the T2 quiet (the VHCI is disabled by the caller
 * first); no allocation is touched.
 */
void
bce_quiesce(applebce_t *ab)
{
	ab->ab_ts_on = B_FALSE;
	mb_put32(ab, BCE_TS + 8, BCE_TS_STOP);
	mb_put32(ab, BCE_TS, (uint32_t)-1);
}
