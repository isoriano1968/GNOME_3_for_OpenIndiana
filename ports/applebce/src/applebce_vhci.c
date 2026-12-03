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
 * The T2's virtual USB host controller (VHCI), over the BCE queues.
 *
 * Messages (bce_vmsg_t, 16 bytes) go both ways in pairs of queues of the
 * same kind: the host writes to its "VHC1Host<kind>" queue (host to T2,
 * each with its own completion queue, which only frees the slot), the T2
 * writes to "VHC1Firmware<kind>" (T2 to host; the host keeps buffers
 * posted there, all on one completion queue).  A host command's reply
 * carries BCE_VMSG_REPLY; the 16,1's T2 sent the CONTROLLER_ENABLE reply
 * on the firmware system queue, so replies are taken from any queue.  A
 * request on the firmware command queue is answered on the host system
 * queue; port changes and transfer messages need no answer.
 *
 * The DMA interrupt runs the queue callbacks with the BCE queue lock held,
 * so they only copy messages: command replies wake the waiting command,
 * everything else goes to a ring that a task queue works off.
 *
 * This file: the queues, the commands, CONTROLLER_ENABLE (the port mask),
 * CONTROLLER_START, port power, and the routing of the T2's events.  The
 * USBA host controller (root hub, devices, endpoints, transfers) is
 * applebce_usba.c.
 */

#include <sys/types.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/cmn_err.h>
#include <sys/kmem.h>
#include <sys/sysmacros.h>
#include "applebce.h"
#include "applebce_vhci.h"

static const char *vq_host_name[VQ_N] = {
	BCE_VQN_HOST_CMD, BCE_VQN_HOST_SYS, BCE_VQN_HOST_ISOC,
	BCE_VQN_HOST_INTR, BCE_VQN_HOST_ASYNC
};
static const char *vq_fw_name[VQ_N] = {
	BCE_VQN_FW_CMD, BCE_VQN_FW_SYS, BCE_VQN_FW_ISOC,
	BCE_VQN_FW_INTR, BCE_VQN_FW_ASYNC
};


static void vh_ev_task(void *);

/*
 * Host message queues
 */
static void
vh_mq_cb(bce_sq_t *sq, void *arg)
{
	bce_done_t dn;

	while (bce_sq_next_done(sq, &dn))
		bce_sq_release(sq);
}

static int
vh_mq_create(bce_vhci_t *vh, vh_mq_t *mq, const char *name)
{
	applebce_t *ab = vh->vh_ab;

	mutex_init(&mq->mq_lock, NULL, MUTEX_DRIVER, NULL);
	if (bce_dma_alloc(ab, &mq->mq_data, BCE_VQ_LEN *
	    sizeof (bce_vmsg_t)) != 0)
		return (ENOMEM);
	if ((mq->mq_cq = bce_cq_create(ab, BCE_VQ_LEN)) == NULL)
		return (EIO);
	if ((mq->mq_sq = bce_sq_create(ab, mq->mq_cq, name, BCE_VQ_LEN,
	    B_TRUE, vh_mq_cb, vh)) == NULL)
		return (EIO);
	return (0);
}

static void
vh_mq_destroy(bce_vhci_t *vh, vh_mq_t *mq)
{
	applebce_t *ab = vh->vh_ab;

	if (mq->mq_sq != NULL)
		bce_sq_destroy(ab, mq->mq_sq);
	if (mq->mq_cq != NULL)
		bce_cq_destroy(ab, mq->mq_cq);
	bce_dma_free(&mq->mq_data);
	mutex_destroy(&mq->mq_lock);
	mq->mq_sq = NULL;
	mq->mq_cq = NULL;
}

/* Index of an SQ entry handed out by bce_sq_fill() */
uint_t
vh_sqe_index(bce_sq_t *sq, bce_sqe_t *e)
{
	return ((uint_t)(((caddr_t)e - sq->bsq_mem.bd_va) / sq->bsq_esize));
}

int
vh_mq_write(bce_vhci_t *vh, vq_kind_t k, const bce_vmsg_t *m)
{
	vh_mq_t *mq = &vh->vh_mq[k];
	bce_vmsg_t *slot;
	bce_sqe_t *e;
	uint_t i;

	if (bce_sq_reserve(mq->mq_sq, drv_usectohz(VH_CMD_TIMEOUT_US)) != 0)
		return (EAGAIN);
	mutex_enter(&mq->mq_lock);
	e = bce_sq_fill(mq->mq_sq);
	i = vh_sqe_index(mq->mq_sq, e);
	slot = (bce_vmsg_t *)mq->mq_data.bd_va + i;
	*slot = *m;
	(void) ddi_dma_sync(mq->mq_data.bd_dmah, i * sizeof (bce_vmsg_t),
	    sizeof (bce_vmsg_t), DDI_DMA_SYNC_FORDEV);
	e->bs_addr = mq->mq_data.bd_pa + i * sizeof (bce_vmsg_t);
	e->bs_len = sizeof (bce_vmsg_t);
	bce_sq_ring(mq->mq_sq);
	mutex_exit(&mq->mq_lock);
	return (0);
}

/*
 * Firmware event queues
 */
static void
vh_evq_post(vh_evq_t *eq)
{
	bce_sqe_t *e;
	uint_t i;

	if (bce_sq_reserve(eq->eq_sq, 0) != 0)
		return;
	e = bce_sq_fill(eq->eq_sq);
	i = vh_sqe_index(eq->eq_sq, e);
	e->bs_addr = eq->eq_data.bd_pa + i * sizeof (bce_vmsg_t);
	e->bs_len = sizeof (bce_vmsg_t);
}

/*
 * Queue an event for the task queue; any context, never blocks.
 */
void
vh_ev_post(bce_vhci_t *vh, vq_kind_t k, const bce_vmsg_t *m, void *ptr)
{
	boolean_t kick = B_FALSE;

	mutex_enter(&vh->vh_ev_lock);
	if ((vh->vh_ev_tail + 1) % VH_EV_RING == vh->vh_ev_head) {
		vh->vh_ev_lost++;
	} else {
		vh_ev_t *ev = &vh->vh_ev[vh->vh_ev_tail];

		ev->ve_kind = k;
		if (m != NULL)
			ev->ve_msg = *m;
		else
			bzero(&ev->ve_msg, sizeof (ev->ve_msg));
		ev->ve_ptr = ptr;
		vh->vh_ev_tail = (vh->vh_ev_tail + 1) % VH_EV_RING;
		if (!vh->vh_tq_queued) {
			vh->vh_tq_queued = B_TRUE;
			kick = B_TRUE;
		}
	}
	mutex_exit(&vh->vh_ev_lock);
	if (kick && ddi_taskq_dispatch(vh->vh_tq, vh_ev_task, vh,
	    DDI_NOSLEEP) != DDI_SUCCESS) {
		mutex_enter(&vh->vh_ev_lock);
		vh->vh_tq_queued = B_FALSE;
		mutex_exit(&vh->vh_ev_lock);
	}
}

/* Interrupt context, BCE queue lock held: copy, never block */
static void
vh_evq_cb(bce_sq_t *sq, void *arg)
{
	vh_evq_t *eq = arg;
	bce_vhci_t *vh = eq->eq_vh;
	bce_done_t dn;
	boolean_t posted = B_FALSE;

	while (bce_sq_next_done(sq, &dn)) {
		uint_t i = sq->bsq_head;
		bce_vmsg_t m;

		(void) ddi_dma_sync(eq->eq_data.bd_dmah,
		    i * sizeof (bce_vmsg_t), sizeof (bce_vmsg_t),
		    DDI_DMA_SYNC_FORKERNEL);
		m = ((bce_vmsg_t *)eq->eq_data.bd_va)[i];
		bce_sq_release(sq);
		vh_evq_post(eq);
		posted = B_TRUE;

		if (dn.bdn_status != BCE_CQE_SUCCESS)
			continue;
		if (vh->vh_dead) {
			mutex_enter(&vh->vh_cmd_lock);
			if (vh->vh_dead)
				dev_err(vh->vh_ab->ab_dip, CE_NOTE, "!the T2's USB "
				    "host answers again");
			vh->vh_dead = B_FALSE;
			vh->vh_noreply = 0;
			mutex_exit(&vh->vh_cmd_lock);
		}
		if (m.bv_cmd & BCE_VMSG_REPLY) {
			mutex_enter(&vh->vh_cmd_lock);
			if (vh->vh_cmd_wait != 0 &&
			    (m.bv_cmd & ~BCE_VMSG_REPLY) == vh->vh_cmd_wait) {
				vh->vh_cmd_reply = m;
				vh->vh_cmd_have = B_TRUE;
				cv_broadcast(&vh->vh_cmd_cv);
				mutex_exit(&vh->vh_cmd_lock);
				continue;
			}
			mutex_exit(&vh->vh_cmd_lock);
		}
		vh_ev_post(vh, eq->eq_kind, &m, NULL);
	}
	if (posted)
		bce_sq_ring(sq);
}

static int
vh_evq_create(bce_vhci_t *vh, vq_kind_t k)
{
	vh_evq_t *eq = &vh->vh_evq[k];
	uint_t i;

	eq->eq_vh = vh;
	eq->eq_kind = k;
	if (bce_dma_alloc(vh->vh_ab, &eq->eq_data, BCE_VQ_LEN *
	    sizeof (bce_vmsg_t)) != 0)
		return (ENOMEM);
	if ((eq->eq_sq = bce_sq_create(vh->vh_ab, vh->vh_evcq, vq_fw_name[k],
	    BCE_VQ_LEN, B_FALSE, vh_evq_cb, eq)) == NULL)
		return (EIO);
	for (i = 0; i < BCE_VEVQ_POSTED; i++)
		vh_evq_post(eq);
	bce_sq_ring(eq->eq_sq);
	return (0);
}

static void
vh_evq_destroy(bce_vhci_t *vh, vh_evq_t *eq)
{
	if (eq->eq_sq != NULL) {
		(void) bce_sq_flush(vh->vh_ab, eq->eq_sq);
		bce_sq_destroy(vh->vh_ab, eq->eq_sq);
	}
	bce_dma_free(&eq->eq_data);
	eq->eq_sq = NULL;
}

/*
 * Host commands: one at a time, the reply on the firmware command queue.
 */
int
vh_cmd(bce_vhci_t *vh, uint16_t cmd, uint32_t p1, uint64_t p2,
    uint64_t *rp2)
{
	bce_vmsg_t m;
	clock_t until;
	int ret;

	bzero(&m, sizeof (m));
	m.bv_cmd = cmd;
	m.bv_param1 = p1;
	m.bv_param2 = p2;

	if (vh->vh_dead)
		return (ETIMEDOUT);
	mutex_enter(&vh->vh_cmd_serial);
	mutex_enter(&vh->vh_cmd_lock);
	vh->vh_cmd_wait = cmd;
	vh->vh_cmd_have = B_FALSE;
	mutex_exit(&vh->vh_cmd_lock);

	if ((ret = vh_mq_write(vh, VQ_CMD, &m)) != 0) {
		mutex_enter(&vh->vh_cmd_lock);
		vh->vh_cmd_wait = 0;
		mutex_exit(&vh->vh_cmd_lock);
		mutex_exit(&vh->vh_cmd_serial);
		return (ret);
	}

	/* as the reference: controller and port power commands take long */
	switch (cmd) {
	case BCE_VCMD_CTRL_ENABLE:
	case BCE_VCMD_CTRL_DISABLE:
	case BCE_VCMD_CTRL_START:
	case BCE_VCMD_CTRL_PAUSE:
	case BCE_VCMD_PORT_RESUME:
	case BCE_VCMD_PORT_SUSPEND:
	case BCE_VCMD_DEVICE_DESTROY:
		until = ddi_get_lbolt() + drv_usectohz(VH_CMD_TIMEOUT_LONG_US);
		break;
	default:
		until = ddi_get_lbolt() + drv_usectohz(VH_CMD_TIMEOUT_US);
		break;
	}
	mutex_enter(&vh->vh_cmd_lock);
	while (!vh->vh_cmd_have) {
		if (cv_timedwait(&vh->vh_cmd_cv, &vh->vh_cmd_lock, until) < 0)
			break;
	}
	if (!vh->vh_cmd_have) {
		ret = ETIMEDOUT;
	} else if (vh->vh_cmd_reply.bv_status != BCE_VST_SUCCESS) {
		ret = EIO;
	} else if (rp2 != NULL) {
		*rp2 = vh->vh_cmd_reply.bv_param2;
	}
	m = vh->vh_cmd_reply;
	vh->vh_cmd_wait = 0;
	mutex_exit(&vh->vh_cmd_lock);
	mutex_exit(&vh->vh_cmd_serial);

	mutex_enter(&vh->vh_cmd_lock);
	if (ret == ETIMEDOUT) {
		if (++vh->vh_noreply >= VH_DEAD_AFTER && !vh->vh_dead) {
			vh->vh_dead = B_TRUE;
			dev_err(vh->vh_ab->ab_dip, CE_WARN, "the T2's USB host "
			    "does not answer (%u commands); its devices stop "
			    "until it does (late timestamp ticks: %u)",
			    vh->vh_noreply, bce_ts_late);
		}
	} else {
		vh->vh_noreply = 0;
	}
	mutex_exit(&vh->vh_cmd_lock);
	if (ret == ETIMEDOUT) {
		/* cancel it, so the T2 does not answer a later command */
		bzero(&m, sizeof (m));
		m.bv_cmd = cmd | BCE_VMSG_CANCEL;
		(void) vh_mq_write(vh, VQ_CMD, &m);
		dev_err(vh->vh_ab->ab_dip, CE_WARN, "!VHCI command 0x%x: no "
		    "reply", cmd);
	} else if (ret == EIO) {
		dev_err(vh->vh_ab->ab_dip, CE_WARN, "!VHCI command 0x%x: "
		    "status %u", cmd, m.bv_status);
	}
	return (ret);
}

/*
 * Events from the T2 (task queue).
 *
 * As the reference drivers do it: a request on the firmware command queue
 * (endpoint state requests) is answered on the host system queue, with
 * param2 0; the system queue's port status changes and the transfer
 * messages on the other queues get no answer.  A firmware request
 * followed at once by its cancellation (cmd | BCE_VMSG_CANCEL) is
 * answered with "abort".
 */
static void
vh_fw_reply(bce_vhci_t *vh, const bce_vmsg_t *m, uint16_t status)
{
	bce_vmsg_t r;

	bzero(&r, sizeof (r));
	r.bv_cmd = m->bv_cmd | BCE_VMSG_REPLY;
	r.bv_status = status;
	r.bv_param1 = m->bv_param1;
	(void) vh_mq_write(vh, VQ_SYS, &r);
}

static void
vh_ev_handle(bce_vhci_t *vh, vh_ev_t *ev)
{
	bce_vmsg_t *m = &ev->ve_msg;
	uint16_t st;

	if (ev->ve_kind == VQ_XFER) {
		if (vh->vh_usba != NULL)
			vhu_xfer_done(vh, ev->ve_ptr);
		return;
	}
	if (m->bv_cmd & BCE_VMSG_REPLY) {
		uint16_t c = m->bv_cmd & ~BCE_VMSG_REPLY;

		/* the T2's answer to a TRANSFER_REQUEST: only errors matter */
		if (c == BCE_VCMD_TRANSFER_REQUEST) {
			if (vh->vh_usba != NULL)
				vhu_usb_event(vh, ev->ve_kind, m);
			return;
		}
		dev_err(vh->vh_ab->ab_dip, CE_CONT, "?VHCI late reply q%d "
		    "cmd 0x%x status %u\n", ev->ve_kind, m->bv_cmd,
		    m->bv_status);
		return;
	}

	switch (ev->ve_kind) {
	case VQ_CMD:
		if (m->bv_cmd & BCE_VMSG_CANCEL) {
			bce_vmsg_t o = *m;

			o.bv_cmd &= ~BCE_VMSG_CANCEL;
			vh_fw_reply(vh, &o, BCE_VST_ABORT);
			return;
		}
		if (m->bv_cmd == BCE_VCMD_EP_REQUEST_STATE ||
		    m->bv_cmd == BCE_VCMD_EP_SET_STATE) {
			st = (vh->vh_usba != NULL) ?
			    vhu_ep_request_state(vh, m) : BCE_VST_BAD_ARGUMENT;
		} else {
			dev_err(vh->vh_ab->ab_dip, CE_CONT, "?VHCI firmware "
			    "request 0x%x p1 0x%x p2 0x%llx: not supported\n",
			    m->bv_cmd, m->bv_param1,
			    (u_longlong_t)m->bv_param2);
			st = BCE_VST_BAD_ARGUMENT;
		}
		vh_fw_reply(vh, m, st);
		return;
	case VQ_SYS:
		if (m->bv_cmd == BCE_VCMD_PORT_STATUS_CHANGE) {
			dev_err(vh->vh_ab->ab_dip, CE_CONT, "?VHCI port %u: "
			    "status change 0x%llx\n", m->bv_param1,
			    (u_longlong_t)m->bv_param2);
			if (vh->vh_usba != NULL)
				vhu_port_change(vh, m->bv_param1,
				    m->bv_param2);
			return;
		}
		break;
	default:
		if (m->bv_cmd == BCE_VCMD_TRANSFER_REQUEST ||
		    m->bv_cmd == BCE_VCMD_CTRL_XFER_STATUS) {
			if (vh->vh_usba != NULL)
				vhu_usb_event(vh, ev->ve_kind, m);
			return;
		}
		break;
	}
	dev_err(vh->vh_ab->ab_dip, CE_CONT, "?VHCI event q%d cmd 0x%x "
	    "status %u p1 0x%x p2 0x%llx: not handled\n", ev->ve_kind,
	    m->bv_cmd, m->bv_status, m->bv_param1,
	    (u_longlong_t)m->bv_param2);
}

static void
vh_ev_task(void *arg)
{
	bce_vhci_t *vh = arg;
	vh_ev_t ev;
	uint_t lost;

	for (;;) {
		mutex_enter(&vh->vh_ev_lock);
		lost = vh->vh_ev_lost;
		vh->vh_ev_lost = 0;
		if (vh->vh_ev_head == vh->vh_ev_tail) {
			vh->vh_tq_queued = B_FALSE;
			mutex_exit(&vh->vh_ev_lock);
			break;
		}
		ev = vh->vh_ev[vh->vh_ev_head];
		vh->vh_ev_head = (vh->vh_ev_head + 1) % VH_EV_RING;
		mutex_exit(&vh->vh_ev_lock);
		if (lost != 0) {
			dev_err(vh->vh_ab->ab_dip, CE_WARN, "!%u VHCI events "
			    "lost", lost);
		}
		vh_ev_handle(vh, &ev);
	}
}

/*
 * Bring-up and teardown
 */
static void
vh_teardown(bce_vhci_t *vh)
{
	int k;

	if (vh->vh_started)
		(void) vh_cmd(vh, BCE_VCMD_CTRL_PAUSE, 0, 0, NULL);
	if (vh->vh_port_mask != 0)
		(void) vh_cmd(vh, BCE_VCMD_CTRL_DISABLE, 0, 0, NULL);
	vh->vh_started = B_FALSE;
	vh->vh_port_mask = 0;
	for (k = 0; k < VQ_N; k++)
		vh_evq_destroy(vh, &vh->vh_evq[k]);
	if (vh->vh_evcq != NULL)
		bce_cq_destroy(vh->vh_ab, vh->vh_evcq);
	vh->vh_evcq = NULL;
	for (k = 0; k < VQ_N; k++)
		vh_mq_destroy(vh, &vh->vh_mq[k]);
	if (vh->vh_rtq != NULL) {
		ddi_taskq_wait(vh->vh_rtq);
		ddi_taskq_destroy(vh->vh_rtq);
	}
	if (vh->vh_tq != NULL) {
		ddi_taskq_wait(vh->vh_tq);
		ddi_taskq_destroy(vh->vh_tq);
	}
	mutex_destroy(&vh->vh_cmd_serial);
	mutex_destroy(&vh->vh_cmd_lock);
	cv_destroy(&vh->vh_cmd_cv);
	mutex_destroy(&vh->vh_ev_lock);
	kmem_free(vh, sizeof (*vh));
}

int
bce_vhci_attach(applebce_t *ab)
{
	bce_vhci_t *vh;
	uint64_t r;
	int k, ret, port;
	char tqn[32];

	vh = kmem_zalloc(sizeof (*vh), KM_SLEEP);
	vh->vh_ab = ab;
	mutex_init(&vh->vh_cmd_serial, NULL, MUTEX_DRIVER, NULL);
	mutex_init(&vh->vh_cmd_lock, NULL, MUTEX_DRIVER,
	    DDI_INTR_PRI(ab->ab_intr_pri));
	cv_init(&vh->vh_cmd_cv, NULL, CV_DRIVER, NULL);
	mutex_init(&vh->vh_ev_lock, NULL, MUTEX_DRIVER,
	    DDI_INTR_PRI(ab->ab_intr_pri));
	(void) snprintf(tqn, sizeof (tqn), "applebce%d_vhci", ab->ab_inst);
	vh->vh_tq = ddi_taskq_create(ab->ab_dip, tqn, 1, TASKQ_DEFAULTPRI, 0);
	if (vh->vh_tq == NULL) {
		ret = ENOMEM;
		goto fail;
	}
	(void) snprintf(tqn, sizeof (tqn), "applebce%d_vhci_rec", ab->ab_inst);
	vh->vh_rtq = ddi_taskq_create(ab->ab_dip, tqn, 1, TASKQ_DEFAULTPRI, 0);
	if (vh->vh_rtq == NULL) {
		ret = ENOMEM;
		goto fail;
	}

	for (k = 0; k < VQ_N; k++) {
		if ((ret = vh_mq_create(vh, &vh->vh_mq[k],
		    vq_host_name[k])) != 0)
			goto fail;
	}
	if ((vh->vh_evcq = bce_cq_create(ab, BCE_VQ_LEN)) == NULL) {
		ret = EIO;
		goto fail;
	}
	for (k = 0; k < VQ_N; k++) {
		if ((ret = vh_evq_create(vh, k)) != 0)
			goto fail;
	}
	dev_err(ab->ab_dip, CE_CONT, "?VHCI queues registered\n");

	if ((ret = vh_cmd(vh, BCE_VCMD_CTRL_ENABLE, BCE_VCTRL_ENABLE_P1(1),
	    0, &r)) != 0)
		goto fail;
	vh->vh_port_mask = (uint32_t)r;
	/* bit n is port n (the 16,1: 0x1ffe, ports 1 to 12) */
	vh->vh_nports = 0;
	for (port = 1; port < 32; port++) {
		if (vh->vh_port_mask & (1U << port))
			vh->vh_nports = port;
	}
	dev_err(ab->ab_dip, CE_CONT, "?VHCI enabled: port mask 0x%x, %u "
	    "ports\n", vh->vh_port_mask, vh->vh_nports);

	if ((ret = vh_cmd(vh, BCE_VCMD_CTRL_START, 0, 0, NULL)) != 0)
		goto fail;
	vh->vh_started = B_TRUE;

	for (port = 1; port <= vh->vh_nports; port++) {
		if ((vh->vh_port_mask & (1U << port)) == 0)
			continue;
		(void) vh_cmd(vh, BCE_VCMD_PORT_POWER_ON, port, 0, NULL);
	}
	delay(drv_usectohz(200000));
	for (port = 1; port <= vh->vh_nports; port++) {
		if ((vh->vh_port_mask & (1U << port)) == 0)
			continue;
		if (vh_cmd(vh, BCE_VCMD_PORT_STATUS, port, 0, &r) == 0) {
			dev_err(ab->ab_dip, CE_CONT, "?VHCI port %d: status "
			    "0x%llx%s\n", port, (u_longlong_t)r,
			    (r & BCE_VPS_CONNECT) ? " (device)" : "");
		}
	}
	ab->ab_vhci = (struct bce_vhci *)vh;

	/* the USBA host controller and its root hub: hubd takes over */
	if ((ret = vhu_attach(vh)) != 0) {
		ab->ab_vhci = NULL;
		goto fail;
	}
	return (0);

fail:
	dev_err(ab->ab_dip, CE_WARN, "!VHCI bring-up failed (%d)", ret);
	vh_teardown(vh);
	return (ret);
}

int
bce_vhci_detach(applebce_t *ab)
{
	bce_vhci_t *vh = (bce_vhci_t *)ab->ab_vhci;

	if (vh == NULL)
		return (0);
	if (vh->vh_usba != NULL && vhu_detach(vh) != 0)
		return (EBUSY);
	ab->ab_vhci = NULL;
	vh_teardown(vh);
	return (0);
}

/* Fast reboot: no locks, no waiting; the timestamp stop follows */
void
bce_vhci_quiesce(applebce_t *ab)
{
}
