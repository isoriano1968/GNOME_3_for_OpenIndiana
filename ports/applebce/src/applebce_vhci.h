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

#ifndef _APPLEBCE_VHCI_H
#define	_APPLEBCE_VHCI_H

/*
 * The T2's virtual USB host controller: state shared by the message layer
 * (applebce_vhci.c) and the USBA host controller (applebce_usba.c).
 */

#include "applebce.h"

#define	VH_CMD_TIMEOUT_US	(2 * 1000000)
#define	VH_CMD_TIMEOUT_LONG_US	(30 * 1000000)	/* controller, port pm */
#define	VH_EV_RING		256
#define	VH_DEAD_AFTER		3

typedef enum {
	VQ_CMD = 0,
	VQ_SYS,
	VQ_ISOC,
	VQ_INTR,
	VQ_ASYNC,
	VQ_N,
	VQ_XFER = VQ_N		/* ring only: a transfer SQ has completions */
} vq_kind_t;

struct bce_vhci;

/* A host message queue: SQ to the T2, its own CQ, the message buffers */
typedef struct vh_mq {
	bce_cq_t	*mq_cq;
	bce_sq_t	*mq_sq;
	bce_dma_t	mq_data;
	kmutex_t	mq_lock;	/* serialises fills */
} vh_mq_t;

/* A firmware event queue: SQ from the T2 with buffers posted */
typedef struct vh_evq {
	struct bce_vhci	*eq_vh;
	vq_kind_t	eq_kind;
	bce_sq_t	*eq_sq;
	bce_dma_t	eq_data;
} vh_evq_t;

typedef struct vh_ev {
	vq_kind_t	ve_kind;
	bce_vmsg_t	ve_msg;
	void		*ve_ptr;	/* VQ_XFER: the endpoint's SQ handle */
} vh_ev_t;

struct vhu;

typedef struct bce_vhci {
	applebce_t	*vh_ab;
	vh_mq_t		vh_mq[VQ_N];
	bce_cq_t	*vh_evcq;
	vh_evq_t	vh_evq[VQ_N];

	/* one host command at a time */
	kmutex_t	vh_cmd_serial;
	kmutex_t	vh_cmd_lock;	/* interrupt priority */
	kcondvar_t	vh_cmd_cv;
	uint16_t	vh_cmd_wait;	/* command awaiting its reply, or 0 */
	boolean_t	vh_cmd_have;
	bce_vmsg_t	vh_cmd_reply;

	/* events for the task queue */
	kmutex_t	vh_ev_lock;	/* interrupt priority */
	vh_ev_t		vh_ev[VH_EV_RING];
	uint_t		vh_ev_head, vh_ev_tail;
	uint_t		vh_ev_lost;
	ddi_taskq_t	*vh_tq;
	boolean_t	vh_tq_queued;
	/*
	 * Endpoint recovery (abort: pause/flush/active; reset): commands
	 * that wait up to seconds for the T2 run here, never on vh_tq, which
	 * must stay free to answer the T2's own requests (the reference
	 * handles those on their own ordered work queue and cancels URBs
	 * from the caller's context).
	 */
	ddi_taskq_t	*vh_rtq;

	/*
	 * Commands without a reply in a row; from VH_DEAD_AFTER on, the
	 * T2's USB host counts as wedged: commands fail at once instead of
	 * holding every caller (hubd, clients, the task queue) for seconds,
	 * until the T2 sends anything again.
	 */
	uint_t		vh_noreply;
	boolean_t	vh_dead;

	uint32_t	vh_port_mask;
	uint_t		vh_nports;
	boolean_t	vh_started;

	struct vhu	*vh_usba;	/* the USBA side, once registered */
} bce_vhci_t;

/* applebce_vhci.c */
extern int vh_cmd(bce_vhci_t *, uint16_t, uint32_t, uint64_t, uint64_t *);
extern int vh_mq_write(bce_vhci_t *, vq_kind_t, const bce_vmsg_t *);
extern uint_t vh_sqe_index(bce_sq_t *, bce_sqe_t *);
extern void vh_ev_post(bce_vhci_t *, vq_kind_t, const bce_vmsg_t *, void *);

/* applebce_usba.c */
extern int vhu_attach(bce_vhci_t *);
extern int vhu_detach(bce_vhci_t *);
extern void vhu_port_change(bce_vhci_t *, uint_t, uint64_t);
extern void vhu_usb_event(bce_vhci_t *, vq_kind_t, const bce_vmsg_t *);
extern uint16_t vhu_ep_request_state(bce_vhci_t *, const bce_vmsg_t *);
extern void vhu_xfer_done(bce_vhci_t *, void *);

#endif /* _APPLEBCE_VHCI_H */
