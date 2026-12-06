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
 * appleaudio: the audio of the T2 Macs (2018-2020): speakers, headphone
 * jack and microphones, which sit behind the T2 and are offered through
 * its audio function (PCI 106b:1803, function 3 of the T2) as an
 * audio(4I) device.
 *
 * The protocol, in our words (the t2linux driver "aaudio", part of
 * apple-bce, documents it; no code of it is used here):
 *
 *  - Messages go over two BCE queues of the T2 (applebce):
 *    "com.apple.BridgeAudio.IntelToARM" (host to T2) and
 *    "com.apple.BridgeAudio.ARMToIntel" (T2 to host), 4 KB per message.
 *    A message: tag[4], type (1 command, 2 response, 3 notification),
 *    device id (u64), message number (u32), status (u32), payload; all
 *    little endian, packed.  Our commands carry tags "S000".."S999"; the
 *    reply carries the same tag.  A T2 command (the timestamp) is
 *    answered with its own tag.
 *  - Start: the host sends the notification ALIVE (100, protocol 1,
 *    messages 3) and waits for the T2's ALIVE; GET_DEVICE_LIST gives the
 *    T2's audio devices ("Speaker", "Codec Output" = headphone jack,
 *    "Digital Mic", "Codec Input", "Bridge Loopback"); their properties
 *    (GET_PROPERTY: 'uid ', 'ltnc', the stream format 'pft ', 'jack')
 *    and stream lists come by command.
 *  - The sample buffers: BAR 4 + 0xC000 holds three registers (version
 *    >= 3, signature 0x19870423, the offset of the "buffer struct" in
 *    BAR 0).  The buffer struct lists per device its streams and their
 *    buffers: output buffers are in BAR 0 (the host writes the samples
 *    there); for an input stream the host puts a DMA buffer of its own
 *    in the struct and tells the T2 with SET_INPUT_STREAM_ADDRESS_RANGES.
 *    SET_REMOTE_ACCESS (on) then enables it all.
 *  - START_IO / STOP_IO per device run its ring buffer.  While running,
 *    the T2 sends an UPDATE_TIMESTAMP command each time it begins its ring
 *    (the first one at the start, then one per ring: 16640 frames, 347 ms
 *    on the MacBook Pro 16,1).  There is no position register: as aaudio's
 *    pointer, the position is the ring start of the last timestamp plus
 *    the host clock since it arrived.  START_IO clears the output buffer.
 *
 * illumos side: one play engine (stereo, 24-bit) that goes to the
 * speakers, or to the headphones when the jack is plugged (chosen when
 * the engine opens), and one record engine (the built-in microphones).
 * The framework's ring is ours in host memory; ae_sync() converts each
 * new fragment to the T2's format (float32 or integer, any number of
 * channels, L/R alternating over the speakers) into the T2's ring, and
 * back for recording.  The kernel has no floating point: the float
 * conversion is done on the bits.
 *
 * Recording: the "Digital Mic" is the T2's raw 3-microphone array (24
 * bits right-justified in 32, no gain of its own: aaudio sets none and
 * offers the 3 channels unchanged; macOS amplifies and processes in its
 * own software).  Its level is low (a -12 dBFS tone from the speakers
 * reads about -37 dBFS per microphone) and two of the three carry a DC
 * offset (about -43 dBFS).  So the record engine gets the mean of the
 * microphones on both channels, without DC (a 7.5 Hz high-pass), and a
 * gain: the record-gain control (0 mute, 1..100 = -19.4..+40 dB in 0.6
 * dB steps, appleaudio_recgain at attach, default 67 = +20 dB), applied
 * on the 24-bit samples before the framework converts them for the
 * application.  PulseAudio's module-oss takes it as the source's
 * hardware volume (MIXF_RECVOL), so the desktop's input level is it.
 */

#include <sys/types.h>
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/kmem.h>
#include <sys/conf.h>
#include <sys/modctl.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/pci.h>
#include <sys/sysmacros.h>
#include <sys/audio/audio_driver.h>
#include "applebce.h"

#define	AA_NAME			"appleaudio"

#define	AA_MSG_SIZE		0x1000
#define	AA_MSG_COUNT		20
#define	AA_CQ_LEN		0x80
#define	AA_TAGS			1000
#define	AA_REPLY_US		(2 * 1000000)
#define	AA_HDR			13	/* tag 4, type 1, device id 8 */
#define	AA_BASE			(AA_HDR + 8)	/* + msg, status */

#define	AA_QN_OUT		"com.apple.BridgeAudio.IntelToARM"
#define	AA_QN_IN		"com.apple.BridgeAudio.ARMToIntel"

/* message types and numbers */
#define	AA_T_COMMAND		1
#define	AA_T_RESPONSE		2
#define	AA_T_NOTIFY		3

#define	AA_M_START_IO		0
#define	AA_M_STOP_IO		2
#define	AA_M_UPDATE_TS		4
#define	AA_M_GET_PROP		7
#define	AA_M_SET_PROP		9
#define	AA_M_PROP_LISTENER	11
#define	AA_M_PROP_CHANGED	13
#define	AA_M_SET_IN_RANGES	18
#define	AA_M_GET_IN_STREAMS	24
#define	AA_M_GET_OUT_STREAMS	26
#define	AA_M_SET_REMOTE		32
#define	AA_M_UPDATE_TS_RESP	34
#define	AA_M_ALIVE		100
#define	AA_M_GET_DEVICES	101
#define	AA_M_BOOT		104

#define	AA_REMOTE_ON		2
#define	AA_REMOTE_OFF		0

#define	AA_SC_GLOBAL		0x676c6f62	/* 'glob' */
#define	AA_SC_INPUT		0x696e7074	/* 'inpt' */
#define	AA_SC_OUTPUT		0x6f757470	/* 'outp' */
#define	AA_P_UID		0x75696420	/* 'uid ' */
#define	AA_P_JACK		0x6a61636b	/* 'jack' */
#define	AA_P_LATENCY		0x6c746e63	/* 'ltnc' */
#define	AA_P_FORMAT		0x70667420	/* 'pft ' */

/* stream format ('pft ', 40 bytes) */
#define	AA_FMT_LPCM		0x6c70636d	/* 'lpcm' */
#define	AA_FF_FLOAT		0x01
#define	AA_FF_BIG_ENDIAN	0x02
#define	AA_FF_SIGNED		0x04
#define	AA_FF_ALIGNED_HIGH	0x10
#define	AA_FF_NON_INTERLEAVED	0x20

/* the registers and the buffer struct */
#define	AA_GPR			0xc000	/* in BAR 4 */
#define	AA_SIG			0x19870423
#define	AA_BS_NDEV		12	/* u8 */
#define	AA_BS_DEV0		16
#define	AA_BS_DEVSZ		48620
#define	AA_BSD_NAME		0	/* char[128] */
#define	AA_BSD_NIN		128	/* u8 */
#define	AA_BSD_NOUT		129	/* u8 */
#define	AA_BSD_IN0		132
#define	AA_BS_STRSZ		4836
#define	AA_BSD_OUT0		(AA_BSD_IN0 + 5 * AA_BS_STRSZ)
#define	AA_BSS_NBUF		0	/* u8 */
#define	AA_BSS_BUF0		4	/* u64 address, u64 size, pad */
#define	AA_BS_MAXDEV		20

#define	AA_MAXDEV		8
#define	AA_UID_MAX		128
#define	AA_IN_FRAMES		16640	/* host input buffer, as the T2 wants */
#define	AA_RECGAIN_MAX		100
#define	AA_GAIN_SHIFT		12	/* aa_recgain_q12: 4096 = 0 dB */
#define	AA_ENG_FRAMES		4096	/* the framework's ring */

typedef struct aa_fmt {
	uint32_t	af_rate;
	uint32_t	af_id;
	uint32_t	af_flags;
	uint32_t	af_bpp;		/* bytes per packet */
	uint32_t	af_fpp;		/* frames per packet */
	uint32_t	af_bpf;		/* bytes per frame */
	uint32_t	af_ch;
	uint32_t	af_bits;
} aa_fmt_t;

typedef struct aa_stream {
	boolean_t	as_valid;
	uint64_t	as_id;
	aa_fmt_t	as_fmt;
	uint32_t	as_latency;
	/* its ring: in BAR 0 (output) or our DMA buffer (input) */
	size_t		as_off;		/* BAR 0 offset (output) */
	size_t		as_size;
	uint_t		as_frames;
} aa_stream_t;

typedef struct aa_dev {
	uint64_t	ad_id;
	char		ad_uid[AA_UID_MAX + 1];
	uint32_t	ad_lat_in, ad_lat_out;
	aa_stream_t	ad_in, ad_out;
	int		ad_bufid;
	boolean_t	ad_has_in;	/* an input stream (any format) */

	/* the host ring of its input stream (every device with one) */
	ddi_dma_handle_t ad_indmah;
	ddi_acc_handle_t ad_inacch;
	caddr_t		ad_inbuf;
	uint64_t	ad_inpa;
	size_t		ad_inlen;

	/* position from the T2's timestamps (aa_lock) */
	boolean_t	ad_running;
	hrtime_t	ad_t0;		/* START_IO done */
	hrtime_t	ad_tstop;	/* STOP_IO answered (or failed) */
	uint64_t	ad_ts_n;	/* timestamps since the start */
	hrtime_t	ad_ts_first;	/* the first one arrived */
	hrtime_t	ad_anchor_t;	/* the last one arrived */
	uint64_t	ad_anchor_pos;	/* the frame it marks (a ring start) */
	uint64_t	ad_period;	/* frames between timestamps */
	boolean_t	ad_measured;	/* ad_period measured (4th timestamp) */
} aa_dev_t;

typedef struct aa_pending {
	boolean_t	ap_used;
	boolean_t	ap_done;
	uint8_t		*ap_buf;
	size_t		ap_len;
} aa_pending_t;

typedef struct aa_port {
	struct aa		*ap_aa;
	boolean_t		ap_play;
	audio_engine_t		*ap_engine;
	aa_dev_t		*ap_dev;	/* the T2 device in use */
	int32_t			*ap_ring;	/* the framework's ring */
	uint_t			ap_nframes;
	uint64_t		ap_head;	/* frames converted so far */
	uint64_t		ap_count;	/* last count reported */
	/* recording: the DC high-pass on the microphones' sum */
	int64_t			ap_hp_x;	/* last input */
	int64_t			ap_hp_y;	/* last output, << 8 */
	boolean_t		ap_started;	/* T2 running, position valid */
	/*
	 * Start and stop are asked for by the framework from its periodic
	 * callback (soft interrupt at audio_priority, DDI_IPL_8) and with
	 * its engine lock held, where nothing may wait for the T2: an
	 * interrupt thread that blocks keeps the CPU's base priority at its
	 * level, so the BCE interrupt that carries the reply and applebce's
	 * timestamp tick (level 1) cannot run on that CPU, and the T2's USB
	 * host gives up (2026-12-03 23:49, START_IO "no reply" at the GDM
	 * greeter's first sound).  Linux runs aaudio's trigger nonatomic
	 * (process context).  So start/stop only record ap_want (aa_lock)
	 * and the START_IO/STOP_IO run in aa_io_task on aa_worktq.
	 */
	boolean_t		ap_want;	/* the framework started it */
	/*
	 * The framework stopped it since aa_io_task last looked (aa_lock).
	 * A stop and the next start (a client closes, another opens) often
	 * both come before aa_io_task runs: it is one thread and may sit in
	 * another device's restart gap.  It then sees the port wanted and
	 * the T2 running, but aa_eng_stop has already frozen the position
	 * (ap_started) and the framework has reset its count (aa_eng_open):
	 * without a STOP_IO and START_IO the position never moves again.
	 */
	boolean_t		ap_stopped;
	boolean_t		ap_io;		/* START_IO done, no STOP_IO */
	struct aa_dev		*ap_iodev;	/* the device ap_io refers to */
} aa_port_t;

typedef struct aa {
	dev_info_t		*aa_dip;
	applebce_t		*aa_ab;
	ddi_acc_handle_t	aa_cfgh;
	ddi_acc_handle_t	aa_bsh;		/* BAR 0 */
	caddr_t			aa_bs;
	ddi_acc_handle_t	aa_regh;	/* BAR 4 */
	caddr_t			aa_reg;
	size_t			aa_bsbase;	/* buffer struct in BAR 0 */

	bce_cq_t		*aa_cq;
	bce_sq_t		*aa_sqout, *aa_sqin;
	bce_dma_t		aa_dout, aa_din;
	uint_t			aa_out_tail;
	uint_t			aa_in_head, aa_in_tail;
	ddi_taskq_t		*aa_rxtq;
	ddi_taskq_t		*aa_worktq;
	boolean_t		aa_rx_queued;

	kmutex_t		aa_lock;
	kcondvar_t		aa_cv;
	uint_t			aa_tagn;
	aa_pending_t		aa_pend[AA_TAGS];
	boolean_t		aa_alive;
	/*
	 * The T2's audio stopped answering: commands fail at once (no
	 * caller waits again, the framework's engine lock included) until
	 * the T2 sends something again.
	 */
	boolean_t		aa_dead;
	boolean_t		aa_jack;


	uint_t			aa_ndev;
	aa_dev_t		aa_dev[AA_MAXDEV];
	aa_dev_t		*aa_spk, *aa_hp, *aa_mic;

	audio_dev_t		*aa_adev;
	aa_port_t		aa_play, aa_rec;
	uint32_t		aa_rate;	/* the engines' rate */
	audio_ctrl_t		*aa_recctl;	/* record-gain */
	volatile uint32_t	aa_recgain;	/* its value, 0..100 */
} aa_t;

int appleaudio_debug = 0;
/*
 * Every message to and from the T2 (but only each 64th timestamp and its
 * answer) to the system log with its time, for the watcher: 1 on.
 */
int appleaudio_trace = 0;
/*
 * How far the framework stays ahead of the T2's estimated read position
 * (its play-ahead), in ms, on top of the T2's own output latency.  At
 * least the framework's 1.5 fragments (15 ms) are always kept.
 */
int appleaudio_playahead_ms = 30;
static uint_t aa_ts_count;
int appleaudio_softvol = 0;	/* 1: a framework soft volume control */
/*
 * Capture engine (Digital Mic): 1 on, 0 off.  It was off from 2026-12-03,
 * when a START_IO for the mic alone got no reply and the T2 went down;
 * that START_IO was sent from the framework's periodic soft interrupt at
 * DDI_IPL_8 and waited there, which held back the BCE interrupt with the
 * reply and the timestamp tick (the T2 deaths fixed in 23512.4, the same
 * for the speaker).  START_IO/STOP_IO now run on aa_worktq, and the mic
 * starts on its own, as aaudio's capture PCM (nonatomic trigger).
 */
int appleaudio_record = 1;
/*
 * The record gain at attach (record-gain control, 0..100): 0 mutes,
 * v = 1..100 gives 0.6 * v - 20 dB (-19.4 .. +40 dB); 33 is about 0 dB.
 */
int appleaudio_recgain = 67;
/* 10^((0.6 v - 20) / 20) * 4096, v = 0..100 (0: mute) */
static const uint32_t aa_recgain_q12[AA_RECGAIN_MAX + 1] = {
	0, 439, 470, 504, 540, 579, 620, 664,
	712, 763, 817, 876, 938, 1005, 1077, 1154,
	1237, 1325, 1420, 1522, 1631, 1747, 1872, 2006,
	2150, 2303, 2468, 2645, 2834, 3036, 3254, 3486,
	3736, 4003, 4289, 4596, 4924, 5277, 5654, 6058,
	6492, 6956, 7453, 7987, 8558, 9170, 9826, 10528,
	11281, 12088, 12953, 13879, 14872, 15935, 17075, 18296,
	19605, 21007, 22509, 24119, 25844, 27692, 29673, 31795,
	34069, 36506, 39116, 41914, 44912, 48124, 51566, 55254,
	59205, 63440, 67977, 72838, 78048, 83630, 89611, 96020,
	102887, 110245, 118130, 126579, 135631, 145332, 155726, 166863,
	178797, 191584, 205286, 219968, 235700, 252557, 270620, 289975,
	310713, 332935, 356747, 382261, 409600
};
/* Minimum time from a device's STOP_IO reply to its next START_IO. */
int appleaudio_restart_ms = 500;
static void *aa_statep;

static ddi_device_acc_attr_t aa_reg_attr = {
	DDI_DEVICE_ATTR_V1, DDI_STRUCTURE_LE_ACC, DDI_STRICTORDER_ACC,
	DDI_DEFAULT_ACC
};
/*
 * BAR 0 (the buffer struct and the output rings in the T2's memory):
 * uncached and in order, as the reference maps it (pci_iomap; the PCM
 * ring as noncached I/O memory).  Write combining reorders and merges
 * the stores to the T2's memory.
 */
static ddi_device_acc_attr_t aa_bs_attr = {
	DDI_DEVICE_ATTR_V1, DDI_STRUCTURE_LE_ACC, DDI_STRICTORDER_ACC,
	DDI_DEFAULT_ACC
};
static ddi_device_acc_attr_t aa_mem_attr = {
	DDI_DEVICE_ATTR_V0, DDI_NEVERSWAP_ACC, DDI_STRICTORDER_ACC
};
/*
 * Input rings below 4 GB: the reference leaves the audio function at the
 * default 32-bit DMA mask, so the T2 has never been handed a higher
 * address for them (this machine has 64 GB).
 */
static ddi_dma_attr_t aa_dma_attr = {
	DMA_ATTR_V0, 0, 0xffffffffULL, 0xffffffffULL, 0x1000, 0xfff, 1,
	0xffffffffULL, 0xffffffffULL, 1, 1, 0
};

/*
 * Little-endian, unaligned message fields
 */
static void
put32(uint8_t *p, uint32_t v)
{
	p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static void
put64(uint8_t *p, uint64_t v)
{
	put32(p, (uint32_t)v);
	put32(p + 4, (uint32_t)(v >> 32));
}

static uint32_t
get32(const uint8_t *p)
{
	return (p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24));
}

static uint64_t
get64(const uint8_t *p)
{
	return (get32(p) | ((uint64_t)get32(p + 4) << 32));
}

/* header and base of a message; returns the payload offset */
static size_t
aa_msg_start(uint8_t *m, uint8_t type, uint64_t dev, uint32_t msg)
{
	bzero(m, AA_BASE);
	m[4] = type;
	put64(m + 5, dev);
	put32(m + AA_HDR, msg);
	return (AA_BASE);
}

/*
 * The BCE queues
 */
static void
aa_out_cb(bce_sq_t *sq, void *arg)
{
	bce_done_t dn;

	/* interrupt context: the T2 took the message */
	while (bce_sq_next_done(sq, &dn))
		bce_sq_release(sq);
}

static void aa_rx_task(void *);

static void
aa_in_cb(bce_sq_t *sq, void *arg)
{
	aa_t *aa = arg;

	/* interrupt context: the task queue reads the messages */
	(void) ddi_taskq_dispatch(aa->aa_rxtq, aa_rx_task, aa, DDI_NOSLEEP);
}

static void
aa_in_post(aa_t *aa, uint_t n)
{
	bce_sqe_t *e;

	while (n-- > 0) {
		if (bce_sq_reserve(aa->aa_sqin, 0) != 0)
			break;
		e = bce_sq_fill(aa->aa_sqin);
		e->bs_addr = aa->aa_din.bd_pa + aa->aa_in_tail * AA_MSG_SIZE;
		e->bs_len = AA_MSG_SIZE;
		aa->aa_in_tail = (aa->aa_in_tail + 1) % AA_MSG_COUNT;
	}
	bce_sq_ring(aa->aa_sqin);
}

/*
 * Send a message.  rtag: answer a T2 command with its tag; otherwise a
 * new tag, and with reply != NULL wait for the response (copied there,
 * *rlen bytes at most, set to what came).
 */
static int
aa_send(aa_t *aa, uint8_t *m, size_t len, const uint8_t *rtag,
    uint8_t *reply, size_t *rlen)
{
	clock_t until;
	bce_sqe_t *e;
	uint_t slot, tagn = 0;
	char tag[8];
	int ret = 0;

	if (len > AA_MSG_SIZE)
		return (EINVAL);
	if (aa->aa_dead && reply != NULL)
		return (EIO);
	if (bce_sq_reserve(aa->aa_sqout, drv_usectohz(AA_REPLY_US)) != 0) {
		mutex_enter(&aa->aa_lock);
		aa->aa_dead = B_TRUE;
		mutex_exit(&aa->aa_lock);
		dev_err(aa->aa_dip, CE_WARN, "!message queue full: the T2's "
		    "audio does not take messages");
		return (EAGAIN);
	}
	mutex_enter(&aa->aa_lock);
	if (rtag != NULL) {
		bcopy(rtag, m, 4);
	} else {
		tagn = aa->aa_tagn;
		aa->aa_tagn = (aa->aa_tagn + 1) % AA_TAGS;
		(void) snprintf(tag, sizeof (tag), "S%03u", tagn);
		bcopy(tag, m, 4);
		if (reply != NULL) {
			aa->aa_pend[tagn].ap_used = B_TRUE;
			aa->aa_pend[tagn].ap_done = B_FALSE;
			aa->aa_pend[tagn].ap_buf = reply;
			aa->aa_pend[tagn].ap_len = *rlen;
		}
	}
	slot = aa->aa_out_tail;
	aa->aa_out_tail = (slot + 1) % AA_MSG_COUNT;
	bcopy(m, aa->aa_dout.bd_va + slot * AA_MSG_SIZE, len);
	(void) ddi_dma_sync(aa->aa_dout.bd_dmah, slot * AA_MSG_SIZE, len,
	    DDI_DMA_SYNC_FORDEV);
	e = bce_sq_fill(aa->aa_sqout);
	e->bs_addr = aa->aa_dout.bd_pa + slot * AA_MSG_SIZE;
	e->bs_len = len;
	bce_sq_ring(aa->aa_sqout);
	if (appleaudio_trace && (get32(m + AA_HDR) != AA_M_UPDATE_TS_RESP ||
	    (aa_ts_count & 63) == 1)) {
		dev_err(aa->aa_dip, CE_CONT, "?tx %.4s type %u msg %u dev %llx "
		    "len %lu\n", (char *)m, m[4], get32(m + AA_HDR),
		    (u_longlong_t)get64(m + 5), (ulong_t)len);
	}

	if (rtag == NULL && reply != NULL) {
		until = ddi_get_lbolt() + drv_usectohz(AA_REPLY_US);
		while (!aa->aa_pend[tagn].ap_done) {
			if (cv_timedwait(&aa->aa_cv, &aa->aa_lock, until) < 0)
				break;
		}
		if (aa->aa_pend[tagn].ap_done) {
			*rlen = aa->aa_pend[tagn].ap_len;
		} else {
			ret = ETIMEDOUT;
			aa->aa_dead = B_TRUE;
		}
		aa->aa_pend[tagn].ap_used = B_FALSE;
	}
	mutex_exit(&aa->aa_lock);
	if (ret != 0) {
		dev_err(aa->aa_dip, CE_WARN, "!message %u: no reply",
		    get32(m + AA_HDR));
	}
	return (ret);
}

/* A command and its response, whose message number must be msg + 1 */
static int
aa_cmd(aa_t *aa, uint8_t *m, size_t len, uint8_t *r, size_t *rlen)
{
	uint32_t want = get32(m + AA_HDR) + 1;
	int ret;

	if ((ret = aa_send(aa, m, len, NULL, r, rlen)) != 0)
		return (ret);
	if (*rlen < AA_BASE || get32(r + AA_HDR) != want) {
		dev_err(aa->aa_dip, CE_WARN, "!message %u: answer %u",
		    want - 1, *rlen >= AA_BASE ? get32(r + AA_HDR) : 0);
		return (EPROTO);
	}
	return (0);
}

static int
aa_cmd_simple(aa_t *aa, uint64_t dev, uint32_t msg)
{
	uint8_t m[AA_BASE], r[64];
	size_t rlen = sizeof (r);

	(void) aa_msg_start(m, AA_T_COMMAND, dev, msg);
	return (aa_cmd(aa, m, AA_BASE, r, &rlen));
}

/*
 * GET_PROPERTY: the value (at most *len bytes) into val; *len = its size.
 */
static int
aa_get_prop(aa_t *aa, uint64_t dev, uint64_t obj, uint32_t scope,
    uint32_t sel, void *val, size_t *len)
{
	uint8_t m[AA_BASE + 32];
	uint8_t *r;
	size_t o, rlen = AA_MSG_SIZE;
	uint64_t n;
	int ret;

	o = aa_msg_start(m, AA_T_COMMAND, dev, AA_M_GET_PROP);
	put64(m + o, obj);
	put32(m + o + 8, 0);		/* element */
	put32(m + o + 12, scope);
	put32(m + o + 16, sel);
	put64(m + o + 20, 0);		/* no qualifier */
	r = kmem_zalloc(AA_MSG_SIZE, KM_SLEEP);
	if ((ret = aa_cmd(aa, m, o + 28, r, &rlen)) == 0) {
		/* obj 8, element 4, scope 4, selector 4, size 8, data */
		if (rlen < AA_BASE + 28) {
			ret = EPROTO;
		} else {
			n = get64(r + AA_BASE + 20);
			n = MIN(n, rlen - (AA_BASE + 28));
			bcopy(r + AA_BASE + 28, val, MIN(n, *len));
			*len = (size_t)n;
		}
	}
	kmem_free(r, AA_MSG_SIZE);
	return (ret);
}

static int
aa_get_u32(aa_t *aa, uint64_t dev, uint64_t obj, uint32_t scope,
    uint32_t sel, uint32_t *v)
{
	uint8_t b[4];
	size_t len = sizeof (b);
	int ret;

	if ((ret = aa_get_prop(aa, dev, obj, scope, sel, b, &len)) != 0)
		return (ret);
	if (len != 4)
		return (EPROTO);
	*v = get32(b);
	return (0);
}

/* a list of ids (device list, stream lists): count u64, ids */
static int
aa_get_list(aa_t *aa, uint64_t dev, uint32_t msg, uint64_t *ids, uint_t max,
    uint_t *n)
{
	uint8_t m[AA_BASE];
	uint8_t *r;
	size_t rlen = AA_MSG_SIZE;
	uint64_t cnt, i;
	int ret;

	(void) aa_msg_start(m, AA_T_COMMAND, dev, msg);
	r = kmem_zalloc(AA_MSG_SIZE, KM_SLEEP);
	if ((ret = aa_cmd(aa, m, AA_BASE, r, &rlen)) == 0) {
		cnt = rlen >= AA_BASE + 8 ? get64(r + AA_BASE) : 0;
		for (i = 0; i < cnt && i < max &&
		    AA_BASE + 16 + i * 8 <= rlen; i++)
			ids[i] = get64(r + AA_BASE + 8 + i * 8);
		*n = (uint_t)i;
	}
	kmem_free(r, AA_MSG_SIZE);
	return (ret);
}

/*
 * Messages from the T2 (task queue)
 */
static void aa_timestamp(aa_t *, uint64_t);
static void aa_jack_task(void *);

static void
aa_rx_msg(aa_t *aa, uint8_t *m, size_t len)
{
	uint8_t type, resp[AA_BASE];
	uint32_t msg;
	uint_t tagn;

	if (len < AA_BASE)
		return;
	type = m[4];
	msg = get32(m + AA_HDR);
	if (msg == AA_M_UPDATE_TS)
		aa_ts_count++;
	if (appleaudio_trace && (msg != AA_M_UPDATE_TS ||
	    (aa_ts_count & 63) == 1)) {
		dev_err(aa->aa_dip, CE_CONT, "?rx %.4s type %u msg %u status %u "
		    "dev %llx len %lu%s\n", (char *)m, type, msg,
		    get32(m + AA_HDR + 4), (u_longlong_t)get64(m + 5),
		    (ulong_t)len, msg == AA_M_UPDATE_TS ? " (each 64th)" : "");
	}
	switch (type) {
	case AA_T_RESPONSE:
		if (m[0] != 'S' || m[1] < '0' || m[1] > '9' || m[2] < '0' ||
		    m[2] > '9' || m[3] < '0' || m[3] > '9')
			break;
		tagn = (m[1] - '0') * 100 + (m[2] - '0') * 10 + (m[3] - '0');
		mutex_enter(&aa->aa_lock);
		if (aa->aa_pend[tagn].ap_used && !aa->aa_pend[tagn].ap_done) {
			size_t n = MIN(len, aa->aa_pend[tagn].ap_len);

			bcopy(m, aa->aa_pend[tagn].ap_buf, n);
			aa->aa_pend[tagn].ap_len = n;
			aa->aa_pend[tagn].ap_done = B_TRUE;
			cv_broadcast(&aa->aa_cv);
		}
		mutex_exit(&aa->aa_lock);
		break;
	case AA_T_COMMAND:
		if (msg == AA_M_UPDATE_TS) {
			aa_timestamp(aa, get64(m + 5));
			(void) aa_msg_start(resp, AA_T_RESPONSE, 0,
			    AA_M_UPDATE_TS_RESP);
			(void) aa_send(aa, resp, AA_BASE, m, NULL, NULL);
		} else {
			dev_err(aa->aa_dip, CE_CONT, "?T2 command %u\n", msg);
		}
		break;
	case AA_T_NOTIFY:
		if (msg == AA_M_ALIVE) {
			mutex_enter(&aa->aa_lock);
			aa->aa_alive = B_TRUE;
			cv_broadcast(&aa->aa_cv);
			mutex_exit(&aa->aa_lock);
		} else if (msg == AA_M_BOOT) {
			uint8_t a[AA_BASE + 8];
			size_t o;

			dev_err(aa->aa_dip, CE_CONT, "?T2 audio booted\n");
			o = aa_msg_start(a, AA_T_NOTIFY, 0, AA_M_ALIVE);
			put32(a + o, 1);
			put32(a + o + 4, 3);
			(void) aa_send(aa, a, o + 8, NULL, NULL, NULL);
		} else if (msg == AA_M_PROP_CHANGED) {
			(void) ddi_taskq_dispatch(aa->aa_worktq, aa_jack_task,
			    aa, DDI_NOSLEEP);
		}
		break;
	default:
		break;
	}
}

static void
aa_rx_task(void *arg)
{
	aa_t *aa = arg;
	bce_done_t dn;
	uint_t n = 0, slot;

	while (bce_sq_next_done(aa->aa_sqin, &dn)) {
		if (aa->aa_dead && dn.bdn_status == BCE_CQE_SUCCESS) {
			mutex_enter(&aa->aa_lock);
			aa->aa_dead = B_FALSE;	/* it talks again */
			mutex_exit(&aa->aa_lock);
		}
		slot = aa->aa_in_head;
		aa->aa_in_head = (slot + 1) % AA_MSG_COUNT;
		if (dn.bdn_status == BCE_CQE_SUCCESS) {
			(void) ddi_dma_sync(aa->aa_din.bd_dmah,
			    slot * AA_MSG_SIZE, AA_MSG_SIZE,
			    DDI_DMA_SYNC_FORKERNEL);
			aa_rx_msg(aa, (uint8_t *)aa->aa_din.bd_va +
			    slot * AA_MSG_SIZE, MIN(dn.bdn_size, AA_MSG_SIZE));
		}
		bce_sq_release(aa->aa_sqin);
		n++;
	}
	if (n > 0)
		aa_in_post(aa, n);
}

/*
 * Ring positions
 */

/*
 * Frames of the device's ring the T2 has gone through, at time now: the
 * ring start of the last timestamp plus the host clock since it arrived,
 * as aaudio's pointer (t2linux apple-bce audio/pcm.c).  The clock is not
 * held at the next ring start while a timestamp is late (it goes on as in
 * aaudio), so a late timestamp never stalls the framework.  Before the
 * first timestamp (or if the T2 sends none) the host clock since START_IO
 * counts, so a drain or close always ends.  The caller keeps the count
 * monotonic (aa_eng_count), as aaudio's frame_min.
 */
static uint64_t
aa_dev_pos(aa_dev_t *d, uint32_t rate, hrtime_t now)
{
	hrtime_t dt;

	if (d->ad_ts_n == 0) {
		dt = now - d->ad_t0;
		return (dt > 0 ? (uint64_t)dt * rate / NANOSEC : 0);
	}
	dt = now - d->ad_anchor_t;
	return (d->ad_anchor_pos +
	    (dt > 0 ? (uint64_t)dt * rate / NANOSEC : 0));
}

/*
 * UPDATE_TIMESTAMP from the T2 (task queue): the T2 begins its ring.  The
 * first one is frame 0 (aaudio: waiting_for_first_ts).  Each later one is
 * the ring start nearest to the clock's estimate, so a timestamp that
 * arrives late or one that is lost does not shift the position by whole
 * rings.  Its time: aaudio takes the arrival, so the position lags by
 * however late the message was handled (interrupt, task queue: tens of ms
 * under load).  Here a timestamp earlier than the clock expects moves the
 * anchor to it (the T2's clock is ahead), a later one only by an eighth of
 * the difference: the delays of single messages hardly count, while a
 * slower T2 clock is followed within a few periods.  The period between
 * them is measured once, over the first three, and set to a whole fraction
 * of the ring, so the position follows the T2's clock and not the host's.
 */
static void
aa_timestamp(aa_t *aa, uint64_t devid)
{
	hrtime_t now = gethrtime();
	aa_dev_t *d = NULL;
	aa_stream_t *s;
	uint64_t period, est, k;
	uint32_t rate;
	hrtime_t pred;
	uint_t i;

	for (i = 0; i < aa->aa_ndev; i++) {
		if (aa->aa_dev[i].ad_id == devid)
			d = &aa->aa_dev[i];
	}
	if (d == NULL)
		return;
	mutex_enter(&aa->aa_lock);
	if (!d->ad_running) {
		mutex_exit(&aa->aa_lock);
		return;
	}
	s = d->ad_out.as_valid ? &d->ad_out : &d->ad_in;
	rate = s->as_fmt.af_rate;
	period = d->ad_period != 0 ? d->ad_period : s->as_frames;
	if (d->ad_ts_n == 0 || period == 0 || rate == 0) {
		d->ad_ts_first = now;
		d->ad_anchor_pos = 0;
		d->ad_anchor_t = now;
	} else {
		est = aa_dev_pos(d, rate, now);
		k = (est + period / 2) / period;
		if (k * period < d->ad_anchor_pos)
			k = d->ad_anchor_pos / period;
		/* when the clock says that ring start was */
		pred = d->ad_anchor_t + (hrtime_t)((k * period -
		    d->ad_anchor_pos) * NANOSEC / rate);
		d->ad_anchor_t = now <= pred ? now : pred + (now - pred) / 8;
		d->ad_anchor_pos = k * period;
	}
	d->ad_ts_n++;

	if (d->ad_ts_n == 4 && !d->ad_measured && s->as_frames > 0) {
		uint64_t p, n;

		/* frames per period from the first three periods */
		p = (uint64_t)(now - d->ad_ts_first) * s->as_fmt.af_rate /
		    NANOSEC / 3;
		n = p > 0 ? (s->as_frames + p / 2) / p : 0;
		if (n >= 1 && (s->as_frames / n) * 8 > p * 7 &&
		    (s->as_frames / n) * 8 < p * 9)
			d->ad_period = s->as_frames / n;
		else
			d->ad_period = p;
		d->ad_measured = B_TRUE;
		if (d->ad_period != 0 && d->ad_period != period) {
			/* not one per ring: count from here in periods */
			d->ad_anchor_pos = 3 * d->ad_period;
			d->ad_anchor_t = now;
		}
		if (appleaudio_trace || d->ad_period != s->as_frames) {
			dev_err(aa->aa_dip, CE_CONT, "?%s: timestamp every "
			    "%llu frames (ring %u)\n", d->ad_uid,
			    (u_longlong_t)d->ad_period, s->as_frames);
		}
	}
	mutex_exit(&aa->aa_lock);
}

/*
 * Sample conversion.  The framework's samples are 24-bit in int32
 * (AUDIO_FORMAT_S24_NE).
 */
static uint32_t
aa_s24_to_f32(int32_t v)
{
	uint32_t sign = 0, mag, e;
	int p;

	if (v == 0)
		return (0);
	if (v < 0) {
		sign = 0x80000000U;
		mag = (uint32_t)-v;
	} else {
		mag = (uint32_t)v;
	}
	p = highbit(mag) - 1;		/* 0..23 */
	e = 127 + p - 23;
	return (sign | (e << 23) | ((mag << (23 - p)) & 0x7fffff));
}

static int32_t
aa_f32_to_s24(uint32_t b)
{
	int e = (int)((b >> 23) & 0xff) - 127;
	uint32_t m = (b & 0x7fffff) | 0x800000;
	int32_t v;

	if (((b >> 23) & 0xff) == 0)
		return (0);
	if (e >= 0)
		v = 0x7fffff;		/* |x| >= 1.0: full scale */
	else if (e < -24)
		v = 0;
	else
		v = (int32_t)(m >> -e);
	if (v > 0x7fffff)
		v = 0x7fffff;
	return ((b & 0x80000000U) ? -v : v);
}

/* one sample of the T2's format at BAR 0 offset off */
static void
aa_put_sample(aa_t *aa, size_t off, const aa_fmt_t *f, int32_t v)
{
	if (f->af_flags & AA_FF_FLOAT) {
		ddi_put32(aa->aa_bsh, (uint32_t *)(aa->aa_bs + off),
		    aa_s24_to_f32(v));
	} else if (f->af_bits == 16) {
		ddi_put16(aa->aa_bsh, (uint16_t *)(aa->aa_bs + off),
		    (uint16_t)(v >> 8));
	} else if (f->af_bits == 24 && f->af_bpf / f->af_ch == 4 &&
	    !(f->af_flags & AA_FF_ALIGNED_HIGH)) {
		ddi_put32(aa->aa_bsh, (uint32_t *)(aa->aa_bs + off),
		    (uint32_t)v);
	} else {
		ddi_put32(aa->aa_bsh, (uint32_t *)(aa->aa_bs + off),
		    (uint32_t)v << 8);
	}
}

static int32_t
aa_get_sample(const uint8_t *p, const aa_fmt_t *f)
{
	if (f->af_flags & AA_FF_FLOAT)
		return (aa_f32_to_s24(get32(p)));
	if (f->af_bits == 16)
		return ((int32_t)(int16_t)(p[0] | (p[1] << 8)) << 8);
	if (f->af_bits == 24 && f->af_bpf / f->af_ch == 4 &&
	    !(f->af_flags & AA_FF_ALIGNED_HIGH))
		return (((int32_t)(get32(p) << 8)) >> 8);
	return ((int32_t)get32(p) >> 8);
}

static boolean_t
aa_fmt_ok(const aa_fmt_t *f)
{
	if (f->af_id != AA_FMT_LPCM || f->af_ch == 0 || f->af_ch > 16 ||
	    (f->af_flags & (AA_FF_NON_INTERLEAVED | AA_FF_BIG_ENDIAN)))
		return (B_FALSE);
	if (f->af_flags & AA_FF_FLOAT)
		return (f->af_bits == 32 && f->af_bpf == 4 * f->af_ch);
	return ((f->af_bits == 16 && f->af_bpf == 2 * f->af_ch) ||
	    ((f->af_bits == 24 || f->af_bits == 32) &&
	    f->af_bpf == 4 * f->af_ch));
}

/*
 * The audio engines
 */
static int
aa_eng_format(void *arg)
{
	return (AUDIO_FORMAT_S24_NE);
}

static int
aa_eng_channels(void *arg)
{
	return (2);
}

static int
aa_eng_rate(void *arg)
{
	aa_port_t *p = arg;

	return (p->ap_aa->aa_rate);
}

static int
aa_eng_open(void *arg, int flag, uint_t *nframes, caddr_t *buf)
{
	aa_port_t *p = arg;
	aa_t *aa = p->ap_aa;

	if (p->ap_play) {
		/* the headphones while plugged, else the speakers */
		p->ap_dev = (aa->aa_jack && aa->aa_hp != NULL) ? aa->aa_hp :
		    aa->aa_spk;
	} else {
		p->ap_dev = aa->aa_mic;
	}
	if (p->ap_dev == NULL)
		return (ENXIO);
	bzero(p->ap_ring, p->ap_nframes * 2 * sizeof (int32_t));
	p->ap_head = 0;
	p->ap_count = 0;
	p->ap_hp_x = 0;
	p->ap_hp_y = 0;
	*nframes = p->ap_nframes;
	*buf = (caddr_t)p->ap_ring;
	if (appleaudio_debug) {
		dev_err(aa->aa_dip, CE_CONT, "?%s opened\n",
		    p->ap_dev->ad_uid);
	}
	return (0);
}

static void
aa_eng_close(void *arg)
{
}

/*
 * aa_worktq: bring the T2 in line with what the framework asked for.
 * Idempotent, so every start or stop just dispatches it; the single
 * thread of aa_worktq keeps START_IO/STOP_IO in order.
 */
static void
aa_io_task(void *arg)
{
	aa_port_t *p = arg;
	aa_t *aa = p->ap_aa;
	aa_dev_t *d;
	boolean_t want, stopped;
	hrtime_t wait;
	int ret;

	mutex_enter(&aa->aa_lock);
	want = p->ap_want;
	stopped = p->ap_stopped;
	p->ap_stopped = B_FALSE;
	d = p->ap_dev;
	mutex_exit(&aa->aa_lock);

	/*
	 * Stop what runs if it is no longer wanted, is another device, or
	 * was stopped and started again meanwhile (a new run, as aaudio's
	 * trigger stop and start: STOP_IO, then START_IO)
	 */
	if (p->ap_io && (!want || p->ap_iodev != d || stopped)) {
		aa_dev_t *od = p->ap_iodev;

		mutex_enter(&aa->aa_lock);
		od->ad_running = B_FALSE;
		p->ap_started = B_FALSE;
		mutex_exit(&aa->aa_lock);
		(void) aa_cmd_simple(aa, od->ad_id, AA_M_STOP_IO);
		od->ad_tstop = gethrtime();
		p->ap_io = B_FALSE;
		p->ap_iodev = NULL;
	}
	if (!want || p->ap_io || d == NULL)
		return;

	/* Let the T2 settle after this device's last STOP_IO. */
	wait = d->ad_tstop + MSEC2NSEC(appleaudio_restart_ms) - gethrtime();
	if (d->ad_tstop != 0 && wait > 0) {
		if (appleaudio_trace)
			dev_err(aa->aa_dip, CE_NOTE, "!%s: START_IO in %lld ms",
			    d->ad_uid, (longlong_t)(wait / MICROSEC));
		delay(drv_usectohz(wait / 1000 + 1));
	}

	/*
	 * START_IO clears the output ring (the reference keeps what an
	 * application put there before the start; the framework's preload
	 * is lost, about a play-ahead of silence or sound).
	 */
	if ((ret = aa_cmd_simple(aa, d->ad_id, AA_M_START_IO)) != 0) {
		dev_err(aa->aa_dip, CE_WARN, "!%s: START_IO failed (%d)",
		    d->ad_uid, ret);
		return;
	}
	p->ap_io = B_TRUE;
	p->ap_iodev = d;
	mutex_enter(&aa->aa_lock);
	d->ad_t0 = gethrtime();
	d->ad_ts_n = 0;
	d->ad_period = 0;
	d->ad_measured = B_FALSE;
	/* stopped meanwhile: its own task, queued behind, sends STOP_IO */
	if (p->ap_want) {
		d->ad_running = B_TRUE;
		p->ap_started = B_TRUE;
	}
	mutex_exit(&aa->aa_lock);
}

/* Framework context (periodic soft interrupt, engine lock): never waits */
static int
aa_eng_start(void *arg)
{
	aa_port_t *p = arg;
	aa_t *aa = p->ap_aa;

	if (p->ap_dev == NULL)
		return (EIO);
	mutex_enter(&aa->aa_lock);
	p->ap_want = B_TRUE;
	mutex_exit(&aa->aa_lock);
	if (ddi_taskq_dispatch(aa->aa_worktq, aa_io_task, p, DDI_NOSLEEP) !=
	    DDI_SUCCESS) {
		mutex_enter(&aa->aa_lock);
		p->ap_want = B_FALSE;
		mutex_exit(&aa->aa_lock);
		return (EIO);
	}
	return (0);
}

/* Framework context (engine lock, close or suspend): never waits */
static void
aa_eng_stop(void *arg)
{
	aa_port_t *p = arg;
	aa_t *aa = p->ap_aa;

	mutex_enter(&aa->aa_lock);
	if (!p->ap_want) {
		mutex_exit(&aa->aa_lock);
		return;
	}
	p->ap_want = B_FALSE;
	p->ap_stopped = B_TRUE;
	/* the position stands still from here, as after STOP_IO */
	p->ap_started = B_FALSE;
	if (p->ap_dev != NULL)
		p->ap_dev->ad_running = B_FALSE;
	mutex_exit(&aa->aa_lock);
	/* DDI_SLEEP: never from the soft interrupt, and a stop must run */
	(void) ddi_taskq_dispatch(aa->aa_worktq, aa_io_task, p, DDI_SLEEP);
}

static uint64_t
aa_eng_count(void *arg)
{
	aa_port_t *p = arg;
	aa_t *aa = p->ap_aa;
	aa_dev_t *d = p->ap_dev;
	aa_stream_t *s;
	uint64_t pos, c;

	if (d == NULL || !p->ap_started)
		return (p->ap_count);
	s = p->ap_play ? &d->ad_out : &d->ad_in;
	mutex_enter(&aa->aa_lock);
	pos = aa_dev_pos(d, s->as_fmt.af_rate, gethrtime());
	mutex_exit(&aa->aa_lock);
	/* playing: the T2 reads its latency ahead; recording: behind */
	if (p->ap_play)
		c = pos + s->as_latency;
	else
		c = pos > s->as_latency ? pos - s->as_latency : 0;
	if (c > p->ap_count)
		p->ap_count = c;
	return (p->ap_count);
}

/* convert the frames the framework just wrote / is about to read */
static void
aa_eng_sync(void *arg, uint_t nframes)
{
	aa_port_t *p = arg;
	aa_t *aa = p->ap_aa;
	aa_dev_t *d = p->ap_dev;
	aa_stream_t *s;
	const aa_fmt_t *f;
	uint_t i, c, ss;
	int64_t gain;

	if (d == NULL)
		return;
	s = p->ap_play ? &d->ad_out : &d->ad_in;
	f = &s->as_fmt;
	if (s->as_frames == 0)
		return;
	ss = f->af_bpf / f->af_ch;
	if (!p->ap_play) {
		(void) ddi_dma_sync(d->ad_indmah, 0, 0,
		    DDI_DMA_SYNC_FORKERNEL);
	}
	gain = aa_recgain_q12[MIN(aa->aa_recgain, AA_RECGAIN_MAX)];
	for (i = 0; i < nframes; i++) {
		uint64_t fr = p->ap_head + i;
		int32_t *h = &p->ap_ring[(fr % p->ap_nframes) * 2];
		size_t doff = (size_t)(fr % s->as_frames) * f->af_bpf;

		if (p->ap_play) {
			/* L and R alternate over the T2's channels */
			for (c = 0; c < f->af_ch; c++)
				aa_put_sample(aa, s->as_off + doff + c * ss, f,
				    h[c & 1]);
		} else {
			const uint8_t *src = (uint8_t *)d->ad_inbuf + doff;
			int64_t x = 0, y;

			/* the microphones' sum, its DC removed */
			for (c = 0; c < f->af_ch; c++)
				x += aa_get_sample(src + c * ss, f);
			p->ap_hp_y += (x - p->ap_hp_x) * 256 -
			    (p->ap_hp_y >> 10);
			p->ap_hp_x = x;
			/* their mean, with the record gain */
			y = (p->ap_hp_y >> 8) * gain /
			    ((int64_t)f->af_ch << AA_GAIN_SHIFT);
			if (y > 0x7fffff)
				y = 0x7fffff;
			else if (y < -0x7fffff)
				y = -0x7fffff;
			h[0] = h[1] = (int32_t)y;
		}
	}
	p->ap_head += nframes;
}

static uint_t
aa_eng_playahead(void *arg)
{
	aa_port_t *p = arg;
	aa_dev_t *d = p->ap_dev;
	uint_t pa = p->ap_aa->aa_rate * MAX(appleaudio_playahead_ms, 0) / 1000;

	if (d != NULL && p->ap_play)
		pa += d->ad_out.as_latency;
	return (MIN(pa, p->ap_nframes / 2));
}

static audio_engine_ops_t aa_engine_ops = {
	AUDIO_ENGINE_VERSION,
	aa_eng_open,
	aa_eng_close,
	aa_eng_start,
	aa_eng_stop,
	aa_eng_count,
	aa_eng_format,
	aa_eng_channels,
	aa_eng_rate,
	aa_eng_sync,
	NULL,
	NULL,
	aa_eng_playahead
};

/*
 * The record gain (record-gain control)
 */
static int
aa_recgain_rd(void *arg, uint64_t *v)
{
	aa_t *aa = arg;

	*v = aa->aa_recgain;
	return (0);
}

static int
aa_recgain_wr(void *arg, uint64_t v)
{
	aa_t *aa = arg;

	if (v > AA_RECGAIN_MAX)
		return (EINVAL);
	aa->aa_recgain = (uint32_t)v;
	return (0);
}

/*
 * The headphone jack (work task queue)
 */
static void
aa_jack_read(aa_t *aa)
{
	uint32_t v = 0;

	if (aa->aa_hp == NULL)
		return;
	if (aa_get_u32(aa, aa->aa_hp->ad_id, aa->aa_hp->ad_id, AA_SC_OUTPUT,
	    AA_P_JACK, &v) != 0)
		return;
	mutex_enter(&aa->aa_lock);
	if (aa->aa_jack != (v != 0)) {
		dev_err(aa->aa_dip, CE_CONT, "?headphones %s\n",
		    v != 0 ? "plugged in" : "unplugged");
	}
	aa->aa_jack = (v != 0);
	mutex_exit(&aa->aa_lock);
}

static void
aa_jack_task(void *arg)
{
	aa_jack_read(arg);
}

/*
 * Bring-up
 */
static void
aa_read_fmt(aa_t *aa, aa_dev_t *d, aa_stream_t *s)
{
	uint8_t b[40];
	size_t len = sizeof (b);
	uint64_t dbl;
	int exp;

	if (aa_get_prop(aa, d->ad_id, s->as_id, AA_SC_GLOBAL, AA_P_FORMAT, b,
	    &len) != 0 || len != sizeof (b)) {
		dev_err(aa->aa_dip, CE_WARN, "!%s: no stream format",
		    d->ad_uid);
		return;
	}
	/* the rate is an IEEE double: the integer part */
	dbl = get64(b);
	exp = (int)((dbl >> 52) & 0x7ff) - 1023;
	if ((dbl >> 63) == 0 && exp >= 0 && exp < 52) {
		s->as_fmt.af_rate = (uint32_t)((1ULL << exp) +
		    ((dbl & ((1ULL << 52) - 1)) >> (52 - exp)));
	}
	s->as_fmt.af_id = get32(b + 8);
	s->as_fmt.af_flags = get32(b + 12);
	s->as_fmt.af_bpp = get32(b + 16);
	s->as_fmt.af_fpp = get32(b + 20);
	s->as_fmt.af_bpf = get32(b + 24);
	s->as_fmt.af_ch = get32(b + 28);
	s->as_fmt.af_bits = get32(b + 32);
	(void) aa_get_u32(aa, d->ad_id, s->as_id, AA_SC_GLOBAL, AA_P_LATENCY,
	    &s->as_latency);
	s->as_valid = aa_fmt_ok(&s->as_fmt);
	dev_err(aa->aa_dip, CE_CONT, "?%s %s: %u Hz, flags 0x%x, %u ch, %u "
	    "bits, %u bytes/frame, %u bytes/packet, latency %u%s\n",
	    d->ad_uid, s == &d->ad_out ? "out" : "in", s->as_fmt.af_rate,
	    s->as_fmt.af_flags, s->as_fmt.af_ch, s->as_fmt.af_bits,
	    s->as_fmt.af_bpf, s->as_fmt.af_bpp, s->as_latency,
	    s->as_valid ? "" : " (not supported)");
}

static void
aa_init_dev(aa_t *aa, aa_dev_t *d)
{
	uint64_t ids[4];
	uint_t n;
	size_t len = AA_UID_MAX;

	d->ad_bufid = -1;
	if (aa_get_prop(aa, d->ad_id, d->ad_id, AA_SC_GLOBAL, AA_P_UID,
	    d->ad_uid, &len) == 0)
		d->ad_uid[MIN(len, AA_UID_MAX)] = '\0';
	(void) aa_get_u32(aa, d->ad_id, d->ad_id, AA_SC_INPUT, AA_P_LATENCY,
	    &d->ad_lat_in);
	(void) aa_get_u32(aa, d->ad_id, d->ad_id, AA_SC_OUTPUT, AA_P_LATENCY,
	    &d->ad_lat_out);
	if (aa_get_list(aa, d->ad_id, AA_M_GET_IN_STREAMS, ids, 4, &n) == 0 &&
	    n > 0) {
		d->ad_has_in = B_TRUE;
		d->ad_in.as_id = ids[0];
		aa_read_fmt(aa, d, &d->ad_in);
		d->ad_in.as_latency += d->ad_lat_in;
	}
	if (aa_get_list(aa, d->ad_id, AA_M_GET_OUT_STREAMS, ids, 4, &n) ==
	    0 && n > 0) {
		d->ad_out.as_id = ids[0];
		aa_read_fmt(aa, d, &d->ad_out);
		d->ad_out.as_latency += d->ad_lat_out;
	}
	dev_err(aa->aa_dip, CE_CONT, "?T2 audio device %llx \"%s\"\n",
	    (u_longlong_t)d->ad_id, d->ad_uid);
}

static uint8_t
bs_get8(aa_t *aa, size_t off)
{
	return (ddi_get8(aa->aa_bsh, (uint8_t *)(aa->aa_bs + aa->aa_bsbase +
	    off)));
}

static uint64_t
bs_get64(aa_t *aa, size_t off)
{
	caddr_t p = aa->aa_bs + aa->aa_bsbase + off;

	return (ddi_get32(aa->aa_bsh, (uint32_t *)p) |
	    ((uint64_t)ddi_get32(aa->aa_bsh, (uint32_t *)(p + 4)) << 32));
}

static void
bs_put8(aa_t *aa, size_t off, uint8_t v)
{
	ddi_put8(aa->aa_bsh, (uint8_t *)(aa->aa_bs + aa->aa_bsbase + off), v);
}

static void
bs_put64(aa_t *aa, size_t off, uint64_t v)
{
	caddr_t p = aa->aa_bs + aa->aa_bsbase + off;

	ddi_put32(aa->aa_bsh, (uint32_t *)p, (uint32_t)v);
	ddi_put32(aa->aa_bsh, (uint32_t *)(p + 4), (uint32_t)(v >> 32));
}

static int aa_dma_in_alloc(aa_t *, aa_dev_t *, size_t);

/* The buffer struct: output rings in BAR 0, our input rings */
static int
aa_init_bs(aa_t *aa)
{
	uint32_t ver, sig;
	uint_t ndev, i, j;
	size_t bsz;

	ver = ddi_get32(aa->aa_regh, (uint32_t *)(aa->aa_reg + AA_GPR));
	sig = ddi_get32(aa->aa_regh, (uint32_t *)(aa->aa_reg + AA_GPR + 4));
	aa->aa_bsbase = ddi_get32(aa->aa_regh,
	    (uint32_t *)(aa->aa_reg + AA_GPR + 8));
	(void) ddi_dev_regsize(aa->aa_dip, 1, (off_t *)&bsz);
	if (ver < 3 || sig != AA_SIG || aa->aa_bsbase + AA_BS_DEV0 +
	    AA_BS_MAXDEV * AA_BS_DEVSZ > bsz) {
		dev_err(aa->aa_dip, CE_WARN, "!buffer struct: version %u, "
		    "signature 0x%x, offset 0x%lx", ver, sig,
		    (ulong_t)aa->aa_bsbase);
		return (EPROTO);
	}
	if (ddi_get32(aa->aa_bsh, (uint32_t *)(aa->aa_bs + aa->aa_bsbase +
	    4)) != AA_SIG) {
		dev_err(aa->aa_dip, CE_WARN, "!buffer struct signature");
		return (EPROTO);
	}
	ndev = MIN(bs_get8(aa, AA_BS_NDEV), AA_BS_MAXDEV);
	for (i = 0; i < ndev; i++) {
		size_t dv = AA_BS_DEV0 + i * AA_BS_DEVSZ;
		char name[AA_UID_MAX + 1];
		aa_dev_t *d = NULL;

		for (j = 0; j < AA_UID_MAX; j++)
			name[j] = (char)bs_get8(aa, dv + AA_BSD_NAME + j);
		name[AA_UID_MAX] = '\0';
		for (j = 0; j < aa->aa_ndev; j++) {
			if (strcmp(aa->aa_dev[j].ad_uid, name) == 0)
				d = &aa->aa_dev[j];
		}
		dev_err(aa->aa_dip, CE_CONT, "?buffer struct device %u \"%s\": "
		    "%u out streams\n", i, name, bs_get8(aa, dv + AA_BSD_NOUT));
		if (d == NULL)
			continue;
		d->ad_bufid = i;
		bs_put8(aa, dv + AA_BSD_NIN, 0);
		if (bs_get8(aa, dv + AA_BSD_NOUT) > 0 && d->ad_out.as_valid &&
		    bs_get8(aa, dv + AA_BSD_OUT0 + AA_BSS_NBUF) > 0) {
			size_t b = dv + AA_BSD_OUT0 + AA_BSS_BUF0;

			d->ad_out.as_off = (size_t)bs_get64(aa, b);
			d->ad_out.as_size = (size_t)bs_get64(aa, b + 8);
			if (d->ad_out.as_off + d->ad_out.as_size > bsz) {
				d->ad_out.as_valid = B_FALSE;
				continue;
			}
			d->ad_out.as_frames = d->ad_out.as_size /
			    d->ad_out.as_fmt.af_bpf;
			dev_err(aa->aa_dip, CE_CONT, "?%s: output ring 0x%lx, "
			    "%lu bytes\n", d->ad_uid, (ulong_t)d->ad_out.as_off,
			    (ulong_t)d->ad_out.as_size);
		}
	}

	/* devices the struct does not list yet get an entry */
	for (j = 0; j < aa->aa_ndev && ndev < AA_BS_MAXDEV; j++) {
		aa_dev_t *d = &aa->aa_dev[j];
		size_t dv = AA_BS_DEV0 + ndev * AA_BS_DEVSZ;
		uint_t k;

		if (d->ad_bufid >= 0)
			continue;
		d->ad_bufid = ndev;
		for (k = 0; k < AA_UID_MAX; k++)
			bs_put8(aa, dv + AA_BSD_NAME + k, (uint8_t)d->ad_uid[k]);
		bs_put8(aa, dv + AA_BSD_NIN, 0);
		bs_put8(aa, dv + AA_BSD_NOUT, 0);
		bs_put8(aa, AA_BS_NDEV, ++ndev);
	}

	/*
	 * Every device with an input stream gets a host ring and SET_INPUT_
	 * STREAM_ADDRESS_RANGES, as the reference does (not only the
	 * microphones: the speaker amplifiers' sense streams and the
	 * loopback too; the T2 may count on them while it plays).
	 */
	for (j = 0; j < aa->aa_ndev; j++) {
		aa_dev_t *d = &aa->aa_dev[j];
		size_t dv;
		uint8_t m[AA_BASE], r[64];
		size_t rlen = sizeof (r);

		if (!d->ad_has_in || d->ad_bufid < 0 ||
		    d->ad_in.as_fmt.af_bpp == 0 ||
		    aa_dma_in_alloc(aa, d, AA_IN_FRAMES *
		    d->ad_in.as_fmt.af_bpp) != 0)
			continue;
		dv = AA_BS_DEV0 + d->ad_bufid * AA_BS_DEVSZ;
		if (d->ad_in.as_fmt.af_bpf != 0) {
			d->ad_in.as_size = d->ad_inlen;
			d->ad_in.as_frames = d->ad_inlen /
			    d->ad_in.as_fmt.af_bpf;
		}
		bs_put64(aa, dv + AA_BSD_IN0 + AA_BSS_BUF0, d->ad_inpa);
		bs_put64(aa, dv + AA_BSD_IN0 + AA_BSS_BUF0 + 8, d->ad_inlen);
		bs_put8(aa, dv + AA_BSD_IN0 + AA_BSS_NBUF, 1);
		bs_put8(aa, dv + AA_BSD_NIN, 1);
		membar_producer();
		(void) aa_msg_start(m, AA_T_COMMAND, d->ad_id,
		    AA_M_SET_IN_RANGES);
		if (aa_cmd(aa, m, AA_BASE, r, &rlen) != 0) {
			dev_err(aa->aa_dip, CE_WARN, "!%s: input ring refused",
			    d->ad_uid);
			d->ad_in.as_valid = B_FALSE;
		} else {
			dev_err(aa->aa_dip, CE_CONT, "?%s: input ring %lu "
			    "bytes\n", d->ad_uid, (ulong_t)d->ad_inlen);
		}
	}
	return (0);
}

static int
aa_bar_rnumber(dev_info_t *dip, uint_t bar)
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

static int
aa_dma_in_alloc(aa_t *aa, aa_dev_t *d, size_t len)
{
	ddi_dma_cookie_t c;
	uint_t nc;
	size_t rlen;

	if (ddi_dma_alloc_handle(aa->aa_dip, &aa_dma_attr, DDI_DMA_SLEEP, NULL,
	    &d->ad_indmah) != DDI_SUCCESS) {
		d->ad_indmah = NULL;
		return (ENOMEM);
	}
	if (ddi_dma_mem_alloc(d->ad_indmah, len, &aa_mem_attr,
	    DDI_DMA_CONSISTENT, DDI_DMA_SLEEP, NULL, &d->ad_inbuf, &rlen,
	    &d->ad_inacch) != DDI_SUCCESS) {
		ddi_dma_free_handle(&d->ad_indmah);
		d->ad_indmah = NULL;
		return (ENOMEM);
	}
	bzero(d->ad_inbuf, rlen);
	if (ddi_dma_addr_bind_handle(d->ad_indmah, NULL, d->ad_inbuf, rlen,
	    DDI_DMA_READ | DDI_DMA_CONSISTENT, DDI_DMA_SLEEP, NULL, &c, &nc) !=
	    DDI_DMA_MAPPED) {
		ddi_dma_mem_free(&d->ad_inacch);
		ddi_dma_free_handle(&d->ad_indmah);
		d->ad_indmah = NULL;
		return (ENOMEM);
	}
	d->ad_inpa = c.dmac_laddress;
	d->ad_inlen = len;
	return (0);
}

static void
aa_dma_in_free(aa_dev_t *d)
{
	if (d->ad_indmah == NULL)
		return;
	(void) ddi_dma_unbind_handle(d->ad_indmah);
	ddi_dma_mem_free(&d->ad_inacch);
	ddi_dma_free_handle(&d->ad_indmah);
	d->ad_indmah = NULL;
	d->ad_inpa = 0;
}

static int
aa_add_engine(aa_t *aa, aa_port_t *p, boolean_t play)
{
	p->ap_aa = aa;
	p->ap_play = play;
	p->ap_nframes = AA_ENG_FRAMES;
	p->ap_ring = kmem_zalloc(p->ap_nframes * 2 * sizeof (int32_t),
	    KM_SLEEP);
	p->ap_engine = audio_engine_alloc(&aa_engine_ops,
	    play ? ENGINE_OUTPUT_CAP : ENGINE_INPUT_CAP);
	if (p->ap_engine == NULL)
		return (ENOMEM);
	audio_engine_set_private(p->ap_engine, p);
	audio_dev_add_engine(aa->aa_adev, p->ap_engine);
	return (0);
}

static void aa_teardown(aa_t *);

static int
aa_attach(dev_info_t *dip, ddi_attach_cmd_t cmd)
{
	aa_t *aa;
	uint64_t ids[AA_MAXDEV];
	uint8_t m[AA_BASE + 16];
	uint8_t r[64];
	size_t o, rlen;
	uint_t i, n = 0;
	int rbs, rreg;
	clock_t until;

	if (cmd != DDI_ATTACH)
		return (DDI_FAILURE);
	if (ddi_soft_state_zalloc(aa_statep, ddi_get_instance(dip)) !=
	    DDI_SUCCESS)
		return (DDI_FAILURE);
	aa = ddi_get_soft_state(aa_statep, ddi_get_instance(dip));
	aa->aa_dip = dip;
	mutex_init(&aa->aa_lock, NULL, MUTEX_DRIVER, NULL);
	cv_init(&aa->aa_cv, NULL, CV_DRIVER, NULL);

	/* the T2's engine (applebce attaches first, being function 1) */
	if ((aa->aa_ab = applebce_hold()) == NULL) {
		dev_err(dip, CE_WARN, "!the T2's BCE (applebce) is not "
		    "attached");
		goto fail;
	}
	if (pci_config_setup(dip, &aa->aa_cfgh) != DDI_SUCCESS)
		goto fail;
	pci_config_put16(aa->aa_cfgh, PCI_CONF_COMM,
	    pci_config_get16(aa->aa_cfgh, PCI_CONF_COMM) | PCI_COMM_MAE |
	    PCI_COMM_ME);
	if ((rbs = aa_bar_rnumber(dip, 0)) < 0 ||
	    (rreg = aa_bar_rnumber(dip, 4)) < 0 ||
	    ddi_regs_map_setup(dip, rbs, &aa->aa_bs, 0, 0, &aa_bs_attr,
	    &aa->aa_bsh) != DDI_SUCCESS ||
	    ddi_regs_map_setup(dip, rreg, &aa->aa_reg, 0, 0, &aa_reg_attr,
	    &aa->aa_regh) != DDI_SUCCESS) {
		dev_err(dip, CE_WARN, "!cannot map BAR 0 and 4");
		goto fail;
	}

	aa->aa_rxtq = ddi_taskq_create(dip, "appleaudio_rx", 1,
	    TASKQ_DEFAULTPRI, 0);
	aa->aa_worktq = ddi_taskq_create(dip, "appleaudio_work", 1,
	    TASKQ_DEFAULTPRI, 0);
	if (aa->aa_rxtq == NULL || aa->aa_worktq == NULL)
		goto fail;

	/* the message queues */
	if (bce_dma_alloc(aa->aa_ab, &aa->aa_dout, AA_MSG_COUNT *
	    AA_MSG_SIZE) != 0 || bce_dma_alloc(aa->aa_ab, &aa->aa_din,
	    AA_MSG_COUNT * AA_MSG_SIZE) != 0)
		goto fail;
	if ((aa->aa_cq = bce_cq_create(aa->aa_ab, AA_CQ_LEN)) == NULL ||
	    (aa->aa_sqout = bce_sq_create(aa->aa_ab, aa->aa_cq, AA_QN_OUT,
	    AA_MSG_COUNT + 1, B_TRUE, aa_out_cb, aa)) == NULL ||
	    (aa->aa_sqin = bce_sq_create(aa->aa_ab, aa->aa_cq, AA_QN_IN,
	    AA_MSG_COUNT + 1, B_FALSE, aa_in_cb, aa)) == NULL) {
		dev_err(dip, CE_WARN, "!cannot create the audio queues");
		goto fail;
	}
	aa_in_post(aa, AA_MSG_COUNT);

	/* hello: ALIVE both ways */
	o = aa_msg_start(m, AA_T_NOTIFY, 0, AA_M_ALIVE);
	put32(m + o, 1);
	put32(m + o + 4, 3);
	(void) aa_send(aa, m, o + 8, NULL, NULL, NULL);
	until = ddi_get_lbolt() + drv_usectohz(AA_REPLY_US);
	mutex_enter(&aa->aa_lock);
	while (!aa->aa_alive) {
		if (cv_timedwait(&aa->aa_cv, &aa->aa_lock, until) < 0)
			break;
	}
	mutex_exit(&aa->aa_lock);
	if (!aa->aa_alive) {
		dev_err(dip, CE_WARN, "!the T2's audio does not answer");
		goto fail;
	}

	/* the T2's audio devices */
	if (aa_get_list(aa, 0, AA_M_GET_DEVICES, ids, AA_MAXDEV, &n) != 0 ||
	    n == 0) {
		dev_err(dip, CE_WARN, "!no T2 audio devices");
		goto fail;
	}
	aa->aa_ndev = n;
	for (i = 0; i < n; i++) {
		aa_dev_t *d = &aa->aa_dev[i];

		d->ad_id = ids[i];
		aa_init_dev(aa, d);
		if (strcmp(d->ad_uid, "Speaker") == 0 && d->ad_out.as_valid)
			aa->aa_spk = d;
		else if (strcmp(d->ad_uid, "Codec Output") == 0 &&
		    d->ad_out.as_valid)
			aa->aa_hp = d;
		else if (strcmp(d->ad_uid, "Digital Mic") == 0 &&
		    d->ad_in.as_valid)
			aa->aa_mic = d;
	}

	if (aa_init_bs(aa) != 0)
		goto fail;
	if (aa->aa_mic != NULL && aa->aa_mic->ad_indmah == NULL)
		aa->aa_mic = NULL;	/* no input ring */

	o = aa_msg_start(m, AA_T_COMMAND, 0, AA_M_SET_REMOTE);
	put64(m + o, AA_REMOTE_ON);
	rlen = sizeof (r);
	if (aa_cmd(aa, m, o + 8, r, &rlen) != 0) {
		dev_err(dip, CE_WARN, "!remote access refused");
		goto fail;
	}

	/* the jack: told when it changes */
	if (aa->aa_hp != NULL) {
		o = aa_msg_start(m, AA_T_COMMAND, aa->aa_hp->ad_id,
		    AA_M_PROP_LISTENER);
		put64(m + o, aa->aa_hp->ad_id);
		put32(m + o + 8, 0);
		put32(m + o + 12, AA_SC_OUTPUT);
		put32(m + o + 16, AA_P_JACK);
		rlen = sizeof (r);
		(void) aa_cmd(aa, m, o + 20, r, &rlen);
		aa_jack_read(aa);
	}

	/* the audio device */
	if (aa->aa_spk == NULL && aa->aa_hp == NULL) {
		dev_err(dip, CE_WARN, "!no usable output");
		goto fail;
	}
	aa->aa_rate = (aa->aa_spk != NULL ? aa->aa_spk :
	    aa->aa_hp)->ad_out.as_fmt.af_rate;
	if (aa->aa_hp != NULL && aa->aa_spk != NULL &&
	    aa->aa_hp->ad_out.as_fmt.af_rate != aa->aa_rate) {
		dev_err(dip, CE_NOTE, "!headphones at %u Hz, speakers at %u "
		    "Hz: speakers only", aa->aa_hp->ad_out.as_fmt.af_rate,
		    aa->aa_rate);
		aa->aa_hp = NULL;
	}
	if (aa->aa_mic != NULL && aa->aa_mic->ad_in.as_fmt.af_rate !=
	    aa->aa_rate)
		aa->aa_mic = NULL;	/* one rate per audio device */

	if ((aa->aa_adev = audio_dev_alloc(dip, 0)) == NULL)
		goto fail;
	audio_dev_set_description(aa->aa_adev, "Apple T2 Audio");
	audio_dev_set_version(aa->aa_adev, "T2");
	if (aa_add_engine(aa, &aa->aa_play, B_TRUE) != 0)
		goto fail;
	if (aa->aa_mic != NULL && appleaudio_record) {
		audio_ctrl_desc_t desc;

		if (aa_add_engine(aa, &aa->aa_rec, B_FALSE) != 0)
			goto fail;
		aa->aa_recgain = MIN((uint_t)MAX(appleaudio_recgain, 0),
		    AA_RECGAIN_MAX);
		bzero(&desc, sizeof (desc));
		desc.acd_name = AUDIO_CTRL_ID_RECGAIN;
		desc.acd_type = AUDIO_CTRL_TYPE_MONO;
		desc.acd_minvalue = 0;
		desc.acd_maxvalue = AA_RECGAIN_MAX;
		desc.acd_flags = AUDIO_CTRL_FLAG_RW | AUDIO_CTRL_FLAG_REC |
		    AUDIO_CTRL_FLAG_RECVOL;
		aa->aa_recctl = audio_dev_add_control(aa->aa_adev, &desc,
		    aa_recgain_rd, aa_recgain_wr, aa);
	}
	/*
	 * No volume control of our own by default: with the framework's
	 * soft volume, PulseAudio's module-oss maps its (cubic) volume onto
	 * that mixer, which attenuates again on its own curve: the speakers
	 * were clearly quieter than on Linux at the same setting.  Without
	 * it PulseAudio uses its own software volume, as on Linux.
	 */
	if (appleaudio_softvol)
		audio_dev_add_soft_volume(aa->aa_adev);
	if (audio_dev_register(aa->aa_adev) != DDI_SUCCESS) {
		dev_err(dip, CE_WARN, "!audio_dev_register failed");
		goto fail;
	}
	ddi_report_dev(dip);
	dev_err(dip, CE_CONT, "?T2 audio attached\n");
	return (DDI_SUCCESS);

fail:
	aa_teardown(aa);
	return (DDI_FAILURE);
}

static void
aa_teardown(aa_t *aa)
{
	dev_info_t *dip = aa->aa_dip;
	aa_port_t *ports[2] = { &aa->aa_play, &aa->aa_rec };
	uint_t i;

	if (aa->aa_adev != NULL) {
		for (i = 0; i < 2; i++) {
			if (ports[i]->ap_engine != NULL) {
				audio_dev_remove_engine(aa->aa_adev,
				    ports[i]->ap_engine);
				audio_engine_free(ports[i]->ap_engine);
			}
		}
		if (aa->aa_recctl != NULL)
			audio_dev_del_control(aa->aa_recctl);
		audio_dev_free(aa->aa_adev);
	}
	for (i = 0; i < 2; i++) {
		if (ports[i]->ap_ring != NULL)
			kmem_free(ports[i]->ap_ring, ports[i]->ap_nframes * 2 *
			    sizeof (int32_t));
	}
	/* the engines are gone: their last START_IO/STOP_IO tasks end */
	if (aa->aa_worktq != NULL)
		ddi_taskq_wait(aa->aa_worktq);
	if (aa->aa_sqin != NULL && aa->aa_alive) {
		uint8_t m[AA_BASE + 8], r[64];
		size_t o, rlen = sizeof (r);

		/* nothing runs, and the T2 forgets our input ring */
		for (i = 0; i < aa->aa_ndev; i++) {
			if (aa->aa_dev[i].ad_running) {
				aa->aa_dev[i].ad_running = B_FALSE;
				(void) aa_cmd_simple(aa, aa->aa_dev[i].ad_id,
				    AA_M_STOP_IO);
			}
		}
		for (i = 0; i < aa->aa_ndev; i++) {
			aa_dev_t *d = &aa->aa_dev[i];
			size_t dv;

			if (d->ad_indmah == NULL || d->ad_bufid < 0 ||
			    aa->aa_bsh == NULL)
				continue;
			dv = AA_BS_DEV0 + d->ad_bufid * AA_BS_DEVSZ;
			bs_put8(aa, dv + AA_BSD_NIN, 0);
			bs_put8(aa, dv + AA_BSD_IN0 + AA_BSS_NBUF, 0);
			bs_put64(aa, dv + AA_BSD_IN0 + AA_BSS_BUF0, 0);
			bs_put64(aa, dv + AA_BSD_IN0 + AA_BSS_BUF0 + 8, 0);
			membar_producer();
			(void) aa_msg_start(m, AA_T_COMMAND, d->ad_id,
			    AA_M_SET_IN_RANGES);
			rlen = sizeof (r);
			(void) aa_cmd(aa, m, AA_BASE, r, &rlen);
		}
		rlen = sizeof (r);

		o = aa_msg_start(m, AA_T_COMMAND, 0, AA_M_SET_REMOTE);
		put64(m + o, AA_REMOTE_OFF);
		(void) aa_cmd(aa, m, o + 8, r, &rlen);
	}
	if (aa->aa_sqin != NULL) {
		(void) bce_sq_flush(aa->aa_ab, aa->aa_sqin);
		if (aa->aa_rxtq != NULL)
			ddi_taskq_wait(aa->aa_rxtq);
		bce_sq_destroy(aa->aa_ab, aa->aa_sqin);
	}
	if (aa->aa_sqout != NULL)
		bce_sq_destroy(aa->aa_ab, aa->aa_sqout);
	if (aa->aa_cq != NULL)
		bce_cq_destroy(aa->aa_ab, aa->aa_cq);
	bce_dma_free(&aa->aa_dout);
	bce_dma_free(&aa->aa_din);
	if (aa->aa_rxtq != NULL)
		ddi_taskq_destroy(aa->aa_rxtq);
	if (aa->aa_worktq != NULL)
		ddi_taskq_destroy(aa->aa_worktq);
	for (i = 0; i < aa->aa_ndev; i++)
		aa_dma_in_free(&aa->aa_dev[i]);
	if (aa->aa_regh != NULL)
		ddi_regs_map_free(&aa->aa_regh);
	if (aa->aa_bsh != NULL)
		ddi_regs_map_free(&aa->aa_bsh);
	if (aa->aa_cfgh != NULL)
		pci_config_teardown(&aa->aa_cfgh);
	if (aa->aa_ab != NULL)
		applebce_rele(aa->aa_ab);
	cv_destroy(&aa->aa_cv);
	mutex_destroy(&aa->aa_lock);
	ddi_soft_state_free(aa_statep, ddi_get_instance(dip));
}

static int
aa_detach(dev_info_t *dip, ddi_detach_cmd_t cmd)
{
	aa_t *aa = ddi_get_soft_state(aa_statep, ddi_get_instance(dip));

	if (cmd != DDI_DETACH || aa == NULL)
		return (DDI_FAILURE);
	if (audio_dev_unregister(aa->aa_adev) != DDI_SUCCESS)
		return (DDI_FAILURE);
	dev_err(dip, CE_NOTE, "!T2 audio detaching");
	aa_teardown(aa);
	return (DDI_SUCCESS);
}

static struct dev_ops aa_dev_ops = {
	.devo_rev = DEVO_REV,
	.devo_refcnt = 0,
	.devo_getinfo = NULL,		/* the audio framework's */
	.devo_identify = nulldev,
	.devo_probe = nulldev,
	.devo_attach = aa_attach,
	.devo_detach = aa_detach,
	.devo_reset = nodev,
	.devo_cb_ops = NULL,
	.devo_bus_ops = NULL,
	.devo_power = NULL,
	.devo_quiesce = ddi_quiesce_not_needed
};

static struct modldrv aa_modldrv = {
	&mod_driverops,
	"Apple T2 audio",
	&aa_dev_ops
};

static struct modlinkage aa_modlinkage = {
	MODREV_1,
	{ &aa_modldrv, NULL }
};

int
_init(void)
{
	int ret;

	if ((ret = ddi_soft_state_init(&aa_statep, sizeof (aa_t), 1)) != 0)
		return (ret);
	audio_init_ops(&aa_dev_ops, AA_NAME);
	if ((ret = mod_install(&aa_modlinkage)) != 0) {
		audio_fini_ops(&aa_dev_ops);
		ddi_soft_state_fini(&aa_statep);
	}
	return (ret);
}

int
_fini(void)
{
	int ret;

	if ((ret = mod_remove(&aa_modlinkage)) == 0) {
		audio_fini_ops(&aa_dev_ops);
		ddi_soft_state_fini(&aa_statep);
	}
	return (ret);
}

int
_info(struct modinfo *modinfop)
{
	return (mod_info(&aa_modlinkage, modinfop));
}
