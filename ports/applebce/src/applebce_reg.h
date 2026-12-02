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

#ifndef _APPLEBCE_REG_H
#define	_APPLEBCE_REG_H

/*
 * The T2's Buffer Copy Engine (PCI 106b:1801) and the virtual USB host
 * controller behind it: registers, mailbox messages, queue records and the
 * VHCI messages.  The register map and the protocol are those the t2linux
 * drivers (apple-bce, t2bce staging) document; see
 * notes/macbookpro16-1-t2-bce.md.  All structures are little endian, as the
 * T2 and the host.
 */

#include <sys/types.h>

/* BARs (register sets in the "reg" property are BAR order + 1). */
#define	BCE_BAR_DMA		2	/* doorbells */
#define	BCE_BAR_MBOX		4	/* mailbox and timestamp */

/* MSI vectors */
#define	BCE_INTR_MBOX		0
#define	BCE_INTR_DMA		4
#define	BCE_INTR_WANT		5	/* vectors the T2 asks for */

/* Mailbox window (BAR 4) */
#define	BCE_MB_REPLY_COUNT	0x108	/* bits 23:20 = replies waiting */
#define	BCE_MB_REPLY		0x810	/* 4 words per reply */
#define	BCE_MB_SEND		0x820	/* 4 words: lo, hi, 0, 0 */
#define	BCE_TS			0xc000	/* timestamp: +0 high, +8 low */

#define	BCE_MB_REPLY_N(v)	(((v) >> 20) & 0xf)

/* Timestamp sentinels written to BCE_TS + 8, then -1 to BCE_TS + 0 */
#define	BCE_TS_START_COLD	((uint32_t)-4)
#define	BCE_TS_START_RESUME	((uint32_t)-3)
#define	BCE_TS_STOP		((uint32_t)-2)
#define	BCE_TS_INTERVAL_NS	125000000LL

/* Doorbells (BAR 2): one 32-bit register per queue id */
#define	BCE_DOORBELL(qid)	(0x44000 + 4 * (qid))

/* Mailbox message: 6-bit type, 58-bit value */
#define	BCE_MB_MSG(t, v)	(((uint64_t)(t) << 58) | \
				((uint64_t)(v) & 0x03ffffffffffffffULL))
#define	BCE_MB_TYPE(m)		((uint32_t)((m) >> 58))
#define	BCE_MB_VALUE(m)		((m) & 0x03ffffffffffffffULL)

#define	BCE_MB_REGISTER_CMD_SQ		0x07
#define	BCE_MB_REGISTER_CMD_CQ		0x08
#define	BCE_MB_REGISTER_CMD_REPLY	0x0b
#define	BCE_MB_SET_FW_PROTOCOL_VERSION	0x0c
#define	BCE_MB_SLEEP_NO_STATE		0x14
#define	BCE_MB_RESTORE_NO_STATE		0x15

#define	BCE_PROTOCOL_VERSION		0x20001

/* Queues */
#define	BCE_QUEUE_MAX		256
#define	BCE_QID_CMD_CQ		0
#define	BCE_QID_CMD_SQ		1
#define	BCE_QID_USER_MIN	2
#define	BCE_CMD_QUEUE_LEN	32

/* Queue description handed to the mailbox for the two command queues */
typedef struct bce_memcfg {
	uint16_t	bm_qid;
	uint16_t	bm_count;
	uint16_t	bm_cq;		/* SQ: its CQ; CQ: 0 (vector) */
	uint16_t	bm_pad;
	uint64_t	bm_addr;
	uint64_t	bm_len;
} bce_memcfg_t;

/* Completion queue entry */
typedef struct bce_cqe {
	uint64_t	bc_result;
	uint64_t	bc_size;
	uint16_t	bc_qid;
	uint16_t	bc_index;
	uint16_t	bc_status;
	uint16_t	bc_flags;
} bce_cqe_t;

#define	BCE_CQE_PENDING		0x8000

#define	BCE_CQE_SUCCESS		0
#define	BCE_CQE_ERROR		1
#define	BCE_CQE_ABORTED		2
#define	BCE_CQE_NO_SPACE	3
#define	BCE_CQE_OVERRUN		4

/* Data submission queue entry */
typedef struct bce_sqe {
	uint64_t	bs_len;
	uint64_t	bs_addr;
	uint64_t	bs_segl_addr;	/* 0: a single segment */
	uint64_t	bs_segl_len;
} bce_sqe_t;

/* Command queue entries: 0x40 bytes each */
#define	BCE_CMD_SIZE		0x40

#define	BCE_CMD_REGISTER_QUEUE		0x20
#define	BCE_CMD_UNREGISTER_QUEUE	0x30
#define	BCE_CMD_FLUSH_QUEUE		0x40

#define	BCE_REGQ_TO_DEVICE	0x1	/* host to T2 */
#define	BCE_REGQ_NAMED		0x2

#define	BCE_QUEUE_NAME_MAX	0x20

typedef struct bce_cmd_regq {
	uint16_t	brq_cmd;
	uint16_t	brq_flags;
	uint16_t	brq_qid;
	uint16_t	brq_pad;
	uint16_t	brq_count;
	uint16_t	brq_cq;
	uint16_t	brq_pad2;
	uint16_t	brq_namelen;
	char		brq_name[BCE_QUEUE_NAME_MAX];
	uint64_t	brq_addr;
	uint64_t	brq_len;
} bce_cmd_regq_t;

typedef struct bce_cmd_queue {
	uint16_t	bcq_cmd;
	uint16_t	bcq_flags;
	uint16_t	bcq_qid;
} bce_cmd_queue_t;

/* VHCI messages: 16 bytes on every VHCI message and event queue */
typedef struct bce_vmsg {
	uint16_t	bv_cmd;
	uint16_t	bv_status;
	uint32_t	bv_param1;
	uint64_t	bv_param2;
} bce_vmsg_t;

#define	BCE_VMSG_REPLY		0x8000
#define	BCE_VMSG_CANCEL		0x4000

/* bv_status */
#define	BCE_VST_SUCCESS		1
#define	BCE_VST_ERROR		2
#define	BCE_VST_STALL		3
#define	BCE_VST_ABORT		4
#define	BCE_VST_BAD_ARGUMENT	5
#define	BCE_VST_OVERRUN		6
#define	BCE_VST_INTERNAL_ERROR	7
#define	BCE_VST_NO_POWER	8
#define	BCE_VST_UNSUPPORTED	9

/* bv_cmd */
#define	BCE_VCMD_CTRL_ENABLE		0x01	/* p1 0x7100 | bus; r p2 ports */
#define	BCE_VCMD_CTRL_DISABLE		0x02
#define	BCE_VCMD_CTRL_START		0x03
#define	BCE_VCMD_CTRL_PAUSE		0x04
#define	BCE_VCMD_PORT_POWER_ON		0x10
#define	BCE_VCMD_PORT_POWER_OFF		0x11
#define	BCE_VCMD_PORT_RESUME		0x12
#define	BCE_VCMD_PORT_SUSPEND		0x13
#define	BCE_VCMD_PORT_RESET		0x14
#define	BCE_VCMD_PORT_DISABLE		0x15
#define	BCE_VCMD_PORT_STATUS		0x16	/* p2 = bits to clear */
#define	BCE_VCMD_PORT_STATUS_CHANGE	0x18	/* from the T2 */
#define	BCE_VCMD_DEVICE_CREATE		0x30	/* p1 port; r p2 device id */
#define	BCE_VCMD_DEVICE_DESTROY		0x31
#define	BCE_VCMD_EP_CREATE		0x40
#define	BCE_VCMD_EP_DESTROY		0x41
#define	BCE_VCMD_EP_SET_STATE		0x42
#define	BCE_VCMD_EP_REQUEST_STATE	0x43	/* from the T2 */
#define	BCE_VCMD_EP_RESET		0x44
#define	BCE_VCMD_TRANSFER_REQUEST	0x1000	/* both ways */
#define	BCE_VCMD_CTRL_XFER_STATUS	0x1005	/* from the T2 */

#define	BCE_VCTRL_ENABLE_P1(bus)	(0x7100u | (bus))

/* PORT_STATUS reply (p2) */
#define	BCE_VPS_OVERCURRENT	0x00000002
#define	BCE_VPS_CONNECT		0x00000004
#define	BCE_VPS_RESET		0x00000008
#define	BCE_VPS_ENABLE		0x00000010	/* enabled, high speed */
#define	BCE_VPS_SUSPEND		0x00000060
#define	BCE_VPS_C_CONNECT	0x00040000
#define	BCE_VPS_CLEARABLE	0x00560000

/* Endpoint states */
#define	BCE_VEP_ACTIVE		0
#define	BCE_VEP_PAUSED		1
#define	BCE_VEP_STALLED		2

/* param1 of endpoint commands and transfer messages */
#define	BCE_VEP_P1(dev, epaddr)	((uint32_t)(dev) | \
				(((uint32_t)(epaddr) & 0x8f) << 8))
#define	BCE_VEP_P1_DEV(p1)	((p1) & 0xff)
#define	BCE_VEP_P1_EP(p1)	(((p1) >> 8) & 0xff)

/* EP_CREATE param2 */
#define	BCE_VEP_P2(type, actpow2, ival, maxp, burst) \
	((uint64_t)(type) | (((uint64_t)(actpow2) & 0xf) << 4) | \
	(((uint64_t)(ival) & 0xff) << 8) | ((uint64_t)(maxp) << 16) | \
	((uint64_t)(burst) << 32))

/* Bulk endpoints may have this many transfers on the T2 at once */
#define	BCE_VBULK_ACTIVE_POW2	2

#define	BCE_VQ_LEN		256	/* entries of every VHCI queue */
#define	BCE_VEVQ_POSTED		32	/* event buffers kept posted */
#define	BCE_VMAX_PORTS		16
#define	BCE_VMAX_DEVICES	16

/* Queue names the T2 knows */
#define	BCE_VQN_HOST_CMD	"VHC1HostCommands"
#define	BCE_VQN_HOST_SYS	"VHC1HostSystemEvents"
#define	BCE_VQN_HOST_ISOC	"VHC1HostIsochronousEvents"
#define	BCE_VQN_HOST_INTR	"VHC1HostInterruptEvents"
#define	BCE_VQN_HOST_ASYNC	"VHC1HostAsynchronousEvents"
#define	BCE_VQN_FW_CMD		"VHC1FirmwareCommands"
#define	BCE_VQN_FW_SYS		"VHC1FirmwareSystemEvents"
#define	BCE_VQN_FW_ISOC		"VHC1FirmwareIsochronousEvents"
#define	BCE_VQN_FW_INTR		"VHC1FirmwareInterruptEvents"
#define	BCE_VQN_FW_ASYNC	"VHC1FirmwareAsynchronousEvents"
/* endpoint queues: "VHC1-<dev>-<ep>", IN endpoints with 0x80 */

#endif /* _APPLEBCE_REG_H */
