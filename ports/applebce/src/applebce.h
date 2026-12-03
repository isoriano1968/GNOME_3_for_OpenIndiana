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

#ifndef _APPLEBCE_H
#define	_APPLEBCE_H

/*
 * applebce: the T2's Buffer Copy Engine and the virtual USB host controller
 * the T2 offers through it (internal keyboard, trackpad, Touch Bar, camera).
 * Driver-private state.
 */

#include <sys/types.h>
#include <sys/ksynch.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/cyclic.h>
#include "applebce_reg.h"

typedef struct applebce applebce_t;
typedef struct bce_sq bce_sq_t;

/* One coherent DMA allocation */
typedef struct bce_dma {
	ddi_dma_handle_t	bd_dmah;
	ddi_acc_handle_t	bd_acch;
	caddr_t			bd_va;
	uint64_t		bd_pa;	/* device address (one cookie) */
	size_t			bd_len;
} bce_dma_t;

typedef enum {
	BCE_Q_CQ = 1,
	BCE_Q_SQ
} bce_qtype_t;

/* A completion queue: the T2 writes bce_cqe_t entries */
typedef struct bce_cq {
	bce_qtype_t	bcq_type;	/* first: queues[] is typed by it */
	uint16_t	bcq_qid;
	uint16_t	bcq_count;
	uint32_t	bcq_head;
	bce_dma_t	bcq_mem;
} bce_cq_t;

/* What the T2 reported for one finished submission */
typedef struct bce_done {
	uint16_t	bdn_status;	/* BCE_CQE_* */
	uint64_t	bdn_size;
	uint64_t	bdn_result;
} bce_done_t;

typedef void (*bce_sq_cb_t)(bce_sq_t *, void *);

/*
 * A submission queue.  Entries are bce_sqe_t (BCE_CMD_SIZE for the command
 * queue).  The interrupt records each completion in bsq_done[] at its
 * index and calls bsq_cb; the owner consumes them in order with
 * bce_sq_next_done() and frees the slot with bce_sq_release().
 */
struct bce_sq {
	bce_qtype_t	bsq_type;
	uint16_t	bsq_qid;
	uint16_t	bsq_count;
	size_t		bsq_esize;
	bce_dma_t	bsq_mem;
	kmutex_t	bsq_lock;
	kcondvar_t	bsq_cv;		/* a slot was released */
	uint32_t	bsq_tail;	/* next entry the host fills */
	uint32_t	bsq_head;	/* oldest entry not yet consumed */
	uint32_t	bsq_free;	/* entries that may be reserved */
	uint32_t	bsq_dtail;	/* bsq_done[] written by the intr */
	uint32_t	bsq_dhead;	/* bsq_done[] consumed */
	bce_done_t	*bsq_done;
	bce_sq_cb_t	bsq_cb;
	void		*bsq_cbarg;
	applebce_t	*bsq_bce;
};

/* The device */
struct applebce {
	dev_info_t		*ab_dip;
	int			ab_inst;
	ddi_acc_handle_t	ab_cfgh;
	ddi_acc_handle_t	ab_cfgh0;	/* function 0, for bus master */
	dev_info_t		*ab_fn0;
	ddi_acc_handle_t	ab_mbh;
	caddr_t			ab_mb;
	ddi_acc_handle_t	ab_dmah;
	caddr_t			ab_dmar;
	ddi_dma_attr_t		ab_dma_attr;

	ddi_intr_handle_t	ab_intr[8];
	int			ab_nintr;
	uint_t			ab_intr_pri;

	/* mailbox: one message at a time */
	kmutex_t		ab_mb_lock;	/* held across a send */
	kmutex_t		ab_mb_ilock;	/* intr state */
	kcondvar_t		ab_mb_cv;
	boolean_t		ab_mb_wait;
	boolean_t		ab_mb_have;
	uint64_t		ab_mb_reply;

	/* timestamp */
	kmutex_t		ab_ts_lock;	/* unused (lock-free tick) */
	ddi_periodic_t		ab_ts_periodic;
	volatile boolean_t	ab_ts_on;
	hrtime_t		ab_ts_last;

	/* queues */
	kmutex_t		ab_q_lock;	/* ab_q[] and qid allocation */
	void			*ab_q[BCE_QUEUE_MAX];
	bce_cq_t		*ab_cmd_cq;
	bce_sq_t		*ab_cmd_sq;
	kmutex_t		ab_cmd_lock;	/* one command at a time */
	kcondvar_t		ab_cmd_cv;
	boolean_t		ab_cmd_done;
	uint16_t		ab_cmd_status;

	struct bce_vhci		*ab_vhci;
};

/*
 * Key presses on the keyboards behind the T2 (applebce_usba.c), for
 * appletp's disable while typing: a key that went down in a report (a key
 * held, or a report sent again, is no new press).
 */
typedef struct applebce_keypress {
	uint64_t	akp_seq;	/* its number, from 1 */
	hrtime_t	akp_time;	/* gethrtime() */
	uint8_t		akp_usage;	/* its HID usage (page 7) */
	uint8_t		akp_mods;	/* the modifier byte at it */
	hrtime_t	akp_held;	/* the oldest other key down then: */
					/* when it went down, 0 = none */
} applebce_keypress_t;
#define	APPLEBCE_KP_RING	16
/* the presses numbered after "after", oldest first, at most max */
extern uint_t applebce_keypress_get(uint64_t, applebce_keypress_t *, uint_t);
extern kmutex_t applebce_kp_lock;

/*
 * The Fn key of the Mac's internal keyboard (a device whose product
 * string holds "Internal Keyboard", as Linux appletb-kbd matches it): the
 * byte after the key array of its boot keyboard report.  appletb
 * registers a function called on every change (from the task queue, no
 * locks of the caller's held); NULL unregisters.  hid keeps the keyboard.
 */
typedef void (*applebce_fn_cb_t)(boolean_t);
extern void applebce_fn_register(applebce_fn_cb_t);

/*
 * More listeners of the same Fn state (appletbfb, the Touch Bar display's
 * digitizer, for its drawing daemon's Fn layer), at most
 * APPLEBCE_FN_LISTENERS besides appletb's: applebce_fn_add() returns 0 or
 * ENOSPC; after applebce_fn_remove() returns the function is not called
 * again.  The same calling context as applebce_fn_register()'s.
 */
#define	APPLEBCE_FN_LISTENERS	3
extern int applebce_fn_add(applebce_fn_cb_t);
extern void applebce_fn_remove(applebce_fn_cb_t);

/* applebce.c */
extern applebce_t *applebce_from_dip(dev_info_t *);
extern applebce_t *applebce_hold(void);	/* for appleaudio */
extern void applebce_rele(applebce_t *);

/* applebce_bce.c */
extern uint_t bce_ts_late;
extern int bce_init(applebce_t *);
extern void bce_fini(applebce_t *);
extern void bce_quiesce(applebce_t *);
extern int bce_dma_alloc(applebce_t *, bce_dma_t *, size_t);
extern void bce_dma_free(bce_dma_t *);
extern bce_cq_t *bce_cq_create(applebce_t *, uint16_t);
extern void bce_cq_destroy(applebce_t *, bce_cq_t *);
extern bce_sq_t *bce_sq_create(applebce_t *, bce_cq_t *, const char *,
    uint16_t, boolean_t, bce_sq_cb_t, void *);
extern void bce_sq_destroy(applebce_t *, bce_sq_t *);
extern int bce_sq_flush(applebce_t *, bce_sq_t *);
extern int bce_sq_reserve(bce_sq_t *, clock_t);
extern void bce_sq_unreserve(bce_sq_t *);
extern bce_sqe_t *bce_sq_fill(bce_sq_t *);
extern void bce_sq_ring(bce_sq_t *);
extern boolean_t bce_sq_next_done(bce_sq_t *, bce_done_t *);
extern void bce_sq_release(bce_sq_t *);

/* applebce_vhci.c */
extern int bce_vhci_attach(applebce_t *);
extern int bce_vhci_detach(applebce_t *);
extern void bce_vhci_quiesce(applebce_t *);

#endif /* _APPLEBCE_H */
