/*
 * Host test of the bulk payload decoder of patch 0014: usbvc_bulk_decode()
 * and its helpers, taken verbatim from the patched usbvc.c (gmake bulktest
 * extracts them to build/bulkdecode-extracted.c), run against a model of a
 * UVC bulk camera (payloads of dwMaxPayloadTransferSize, header, FID, EOF,
 * zero length packets) and of USB bulk IN requests (a request ends when
 * full or at a short packet); also lost requests and a full buffer queue.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <assert.h>

#ifdef __sun
#include <sys/types.h>
#else
typedef int boolean_t;
#define	B_TRUE	1
#define	B_FALSE	0
typedef unsigned char uchar_t;
typedef unsigned int uint_t;
typedef unsigned long ulong_t;
#endif
#ifndef MIN
#define	MIN(a, b)	((a) < (b) ? (a) : (b))
#endif
#define	ASSERT(x)	assert(x)
#define	mutex_owned(m)	1
#define	USB_DPRINTF_L3(...)	do { } while (0)

enum { USBVC_BUF_INIT = 0, USBVC_BUF_MAPPED = 1, USBVC_BUF_EMPTY = 2,
	USBVC_BUF_DONE = 4, USBVC_BUF_ERR = 8 };
#define	USBVC_STREAM_ERR	(1 << 6)
#define	USBVC_STREAM_EOF	(1 << 1)
#define	USBVC_STREAM_FID	(1 << 0)

typedef struct mblk { uchar_t *b_rptr, *b_wptr; } mblk_t;
#define	MBLKL(mp)	((mp)->b_wptr - (mp)->b_rptr)

typedef struct usbvc_buf {
	uchar_t *data;
	uint_t len, filled;
	uchar_t status;
	int seq;
	struct usbvc_buf *next;
} usbvc_buf_t;

typedef struct { usbvc_buf_t *head, *tail; } list_t;
static int list_is_empty(list_t *l) { return (l->head == NULL); }
static void *list_head(list_t *l) { return (l->head); }
static void list_insert_tail(list_t *l, usbvc_buf_t *b)
{ b->next = NULL; if (l->tail) l->tail->next = b; else l->head = b; l->tail = b; }
static void list_remove(list_t *l, usbvc_buf_t *b)
{ assert(l->head == b); l->head = b->next; if (!l->head) l->tail = NULL; }

typedef struct {
	list_t uv_buf_free, uv_buf_done;
	usbvc_buf_t *buf_filling;
} usbvc_buf_grp_t;

typedef struct {
	uchar_t fid, pkt_lost;
	uint32_t sequence;
	uint32_t bulk_max_payload, bulk_payload;
	uint8_t bulk_hdr_len, bulk_hdr_flag;
	boolean_t bulk_skip, bulk_resync;
	size_t bulk_req_len;
} usbvc_stream_if_t;

typedef struct { int usbvc_log_handle, usbvc_mutex; } usbvc_state_t;

static void
usbvc_buf_complete(usbvc_stream_if_t *s, usbvc_buf_t *b)
{
	b->seq = s->sequence++;
}

#include "bulkdecode-extracted.c"

/* ---- the model ---- */
#define	MAXP	512
#define	NBUF	4
#define	FRAME_MAX	(1382400 + 4096)

static usbvc_state_t st;
static usbvc_stream_if_t sif;
static usbvc_buf_grp_t grp;
static usbvc_buf_t bufs[NBUF];
static int frames_ok, frames_err, frames_bad_content, app_hold;
static uint32_t cur_len;	/* expected frame length */

static void
setup(uint32_t max_payload, uint32_t frame_len)
{
	memset(&sif, 0, sizeof (sif));
	memset(&grp, 0, sizeof (grp));
	sif.fid = 0xff;
	sif.bulk_max_payload = max_payload;
	for (int i = 0; i < NBUF; i++) {
		if (bufs[i].data == NULL)
			bufs[i].data = malloc(FRAME_MAX);
		bufs[i].len = frame_len;
		list_insert_tail(&grp.uv_buf_free, &bufs[i]);
	}
	frames_ok = frames_err = frames_bad_content = 0;
	cur_len = frame_len;
}

/* the application: takes done buffers, checks them, gives them back */
static void
app_drain(void)
{
	usbvc_buf_t *b;

	if (app_hold)
		return;
	while ((b = list_head(&grp.uv_buf_done)) != NULL) {
		list_remove(&grp.uv_buf_done, b);
		if (b->status == USBVC_BUF_ERR) {
			frames_err++;
		} else {
			/* content: byte i of frame f is (f * 7 + i) & 0xff */
			int f = b->data[0];
			int ok = (b->filled == cur_len);

			for (uint_t i = 0; ok && i < b->filled; i++)
				if (b->data[i] != (uchar_t)(f * 7 + i) &&
				    i != 0)
					ok = 0;
			if (ok)
				frames_ok++;
			else
				frames_bad_content++;
		}
		list_insert_tail(&grp.uv_buf_free, b);
	}
}

/* device side: a byte stream of packets, each packet <= MAXP, short ends */
typedef struct { uchar_t *d; size_t len; } pkt_t;
static pkt_t *pkts;
static size_t npkts, cap;
static void
pkt_add(const uchar_t *d, size_t len)
{
	if (npkts == cap) {
		cap = cap ? cap * 2 : 1024;
		pkts = realloc(pkts, cap * sizeof (*pkts));
	}
	pkts[npkts].d = malloc(len ? len : 1);
	memcpy(pkts[npkts].d, d, len);
	pkts[npkts].len = len;
	npkts++;
}

/* one payload: header + data, as packets; ZLP when needed */
static void
send_payload(uchar_t flag, const uchar_t *data, size_t dlen,
    uint32_t max_payload, int hlen)
{
	static uchar_t p[1 << 22];
	size_t plen = hlen + dlen, off;

	p[0] = hlen;
	p[1] = flag | 0x80;
	memset(p + 2, 0xee, hlen - 2);
	memcpy(p + hlen, data, dlen);
	for (off = 0; off < plen; off += MAXP)
		pkt_add(p + off, MIN((size_t)MAXP, plen - off));
	if (plen % MAXP == 0 && plen < max_payload)
		pkt_add(p, 0);
}

static void
send_frame(int f, uint32_t flen, uint32_t max_payload, int with_eof,
    int hlen)
{
	static uchar_t fr[FRAME_MAX];
	uint32_t per = max_payload ? max_payload - hlen : flen;
	uint32_t off = 0;

	for (uint32_t i = 0; i < flen; i++)
		fr[i] = (uchar_t)(f * 7 + i);
	fr[0] = (uchar_t)f;
	while (off < flen) {
		uint32_t n = MIN(per, flen - off);
		uchar_t flag = (f & 1) ? USBVC_STREAM_FID : 0;

		if (off + n == flen && with_eof)
			flag |= USBVC_STREAM_EOF;
		send_payload(flag, fr + off, n, max_payload, hlen);
		off += n;
	}
}

/*
 * Host side: bulk requests of req bytes; a request ends at req bytes or a
 * short packet.  fail_req: that request number comes back as an error and
 * its data is lost.
 */
static void
host_run(size_t req, long fail_req)
{
	static uchar_t buf[1 << 20];
	size_t i = 0;
	long rn = 0;

	while (i < npkts) {
		size_t got = 0;
		mblk_t mb;

		while (i < npkts) {
			memcpy(buf + got, pkts[i].d, pkts[i].len);
			got += pkts[i].len;
			i++;
			if (pkts[i - 1].len < MAXP || got >= req)
				break;
		}
		if (rn++ == fail_req) {
			/* as usbvc_bulk_exc_cb() */
			if (grp.buf_filling != NULL &&
			    grp.buf_filling->filled != 0)
				grp.buf_filling->status = USBVC_BUF_ERR;
			else
				sif.pkt_lost = 1;
			sif.bulk_hdr_len = 0;
			sif.bulk_hdr_flag = 0;
			sif.bulk_skip = B_FALSE;
			sif.bulk_payload = 0;
			sif.bulk_resync = sif.bulk_max_payload == 0 ||
			    sif.bulk_max_payload > req;
			continue;
		}
		mb.b_rptr = buf;
		mb.b_wptr = buf + got;
		(void) usbvc_bulk_decode(&st, &sif, &grp, &mb, req);
		app_drain();
	}
	for (i = 0; i < npkts; i++)
		free(pkts[i].d);
	npkts = 0;
}

static size_t
req_len(uint32_t payload)
{
	size_t len = MAXP * 32;

	if (payload != 0)
		len = MIN(len, (payload + MAXP - 1) / MAXP * MAXP);
	return (len);
}

static int fails;
static void
check(const char *name, int ok, int err, int bad)
{
	int pass = frames_ok == ok && frames_err == err &&
	    frames_bad_content == bad;

	printf("%-58s ok %3d err %d bad %d  %s\n", name, frames_ok,
	    frames_err, frames_bad_content, pass ? "PASS" : "FAIL");
	if (!pass)
		fails++;
}

static void
run(const char *name, uint32_t flen, uint32_t maxpl, int nfr, int eof,
    int hlen, long fail_req, int eok, int eerr)
{
	setup(maxpl, flen);
	for (int f = 0; f < nfr; f++)
		send_frame(f, flen, maxpl, eof, hlen);
	host_run(req_len(maxpl), fail_req);
	check(name, eok, eerr, 0);
}

int
main(void)
{
	uint32_t nv12 = 1280 * 720 * 3 / 2, yuy2s = 640 * 480 * 2;

	run("NV12 720p, payload 16 KB, EOF", nv12, 16384, 10, 1, 12, -1,
	    10, 0);
	run("NV12 720p, payload = whole frame + header, EOF", nv12, nv12 + 12,
	    10, 1, 12, -1, 10, 0);
	run("NV12 720p, payload 3072, EOF", nv12, 3072, 6, 1, 12, -1, 6, 0);
	run("NV12 720p, payload 20000 (not *512), EOF", nv12, 20000, 6, 1,
	    12, -1, 6, 0);
	run("NV12 720p, payload 0x8000 (> 16 KB request), EOF", nv12, 0x8000,
	    6, 1, 12, -1, 6, 0);
	run("NV12 720p, payload 1 MB (spans requests), EOF", nv12, 1 << 20, 6,
	    1, 12, -1, 6, 0);
	run("YUY2 640x480, payload 16 KB, 2-byte header", yuy2s, 16384, 8, 1,
	    2, -1, 8, 0);
	/* no EOF bit: a frame completes when the next FID starts */
	run("NV12, no EOF (FID toggle only): last frame pending", nv12, 16384,
	    6, 0, 12, -1, 5, 0);
	/* a lost request in frame 2: frame 2 broken, the rest fine */
	run("NV12, payload 16 KB, request 200 lost", nv12, 16384, 6, 1, 12,
	    200, 5, 1);
	run("NV12, payload 1 MB, request 100 lost (mid-payload resync)", nv12,
	    1 << 20, 6, 1, 12, 100, 5, 1);
	run("NV12, payload 0x8000, request 7 lost (mid-payload resync)", nv12,
	    0x8000, 6, 1, 12, 7, 5, 1);
	run("NV12, payload 0 (unknown), request 30 lost", nv12, 0, 6, 1, 12,
	    30, 5, 1);

	/* the application holds every buffer: frames dropped, then resync */
	setup(16384, nv12);
	app_hold = 1;
	for (int f = 0; f < 6; f++)
		send_frame(f, nv12, 16384, 1, 12);
	host_run(req_len(16384), -1);
	app_hold = 0;
	for (int f = 6; f < 10; f++)
		send_frame(f, nv12, 16384, 1, 12);
	host_run(req_len(16384), -1);
	check("app holds 4 buffers for 6 frames; 4 more (1st lost)", 7, 0, 0);

	printf(fails ? "%d FAILED\n" : "all passed\n", fails);
	return (fails != 0);
}
