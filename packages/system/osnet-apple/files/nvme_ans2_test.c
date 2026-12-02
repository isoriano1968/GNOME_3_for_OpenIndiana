/*
 * nvme_ans2_test.c -- userland test of the ANS2 quirks in the patched
 * nvme.c: the command ID ring of a SHARED_TAGS I/O queue and the 128-byte
 * submission queue stride.  nvme_next_cid() and NVME_SQ_ENTRY are taken
 * from the patched sources (extracted by the build line below), the rest
 * models nvme_submit_cmd()/nvme_unqueue_cmd().
 *
 *   gmake check (osnet-apple Makefile: extracts the .inc files, builds, runs)
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <assert.h>

typedef unsigned int uint_t;
typedef char *caddr_t;
typedef struct { uint8_t b[64]; } nvme_sqe_t;
typedef struct nvme_qpair {
	size_t nq_nentry;
	void *nq_sq;
	uint_t nq_sqes;
	uint_t nq_sqtail;
	void **nq_cmd;
	uint16_t nq_next_cmd;
	uint16_t nq_first_cid;
} nvme_qpair_t;

#include "sq_entry.inc"
#include "next_cid.inc"

static int fails;
#define	CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", \
	__FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* one queue: nentry slots, first_cid reserved, sqes shift */
static void
run(size_t nentry, uint16_t first_cid, uint_t sqes, unsigned seed)
{
	nvme_qpair_t q = { 0 };
	size_t sqbytes = nentry << sqes;
	uint8_t *sq = calloc(1, sqbytes);
	int *out = calloc(nentry, sizeof (int));	/* outstanding cids */
	size_t nout = 0, limit = nentry - 1 - first_cid;
	long submitted = 0;
	int fails0 = fails;

	q.nq_nentry = nentry; q.nq_sq = sq; q.nq_sqes = sqes;
	q.nq_cmd = calloc(nentry, sizeof (void *));
	q.nq_first_cid = first_cid; q.nq_next_cmd = first_cid;
	srand(seed);
	for (int step = 0; step < 200000; step++) {
		if (nout < limit && (nout == 0 || rand() % 3 != 0)) {
			/* submit, as nvme_submit_cmd() */
			while (q.nq_cmd[q.nq_next_cmd] != NULL)
				q.nq_next_cmd = nvme_next_cid(&q, q.nq_next_cmd);
			uint16_t cid = q.nq_next_cmd;
			CHECK(cid >= first_cid && cid < nentry,
			    "cid %u outside [%u,%zu)", cid, first_cid, nentry);
			q.nq_cmd[cid] = &q;
			out[nout++] = cid;
			nvme_sqe_t e; memset(&e, 0xa5, sizeof (e));
			uint8_t *slot = NVME_SQ_ENTRY(&q, q.nq_sqtail);
			CHECK(slot - sq == (long)q.nq_sqtail << sqes &&
			    slot + (1 << sqes) <= sq + sqbytes,
			    "slot of tail %u at %ld", q.nq_sqtail, (long)(slot - sq));
			memcpy(slot, &e, sizeof (e));
			/* upper half of a 128-byte entry stays zero */
			for (int i = 64; i < (1 << sqes); i++)
				CHECK(slot[i] == 0, "byte %d of entry set", i);
			q.nq_next_cmd = nvme_next_cid(&q, q.nq_next_cmd);
			q.nq_sqtail = (q.nq_sqtail + 1) % nentry;
			submitted++;
		} else {
			/* complete a random outstanding one, out of order */
			size_t k = rand() % nout;
			uint16_t cid = out[k];
			CHECK(!(cid < first_cid || cid >= nentry), "bad cid");
			CHECK(q.nq_cmd[cid] != NULL, "cid %u not active", cid);
			q.nq_cmd[cid] = NULL;
			out[k] = out[--nout];
		}
		/* all outstanding cids unique (every 97 steps: a bitmap) */
		if (step % 97 == 0) {
			uint8_t *seen = calloc(nentry, 1);
			for (size_t i = 0; i < nout; i++) {
				CHECK(!seen[out[i]], "duplicate cid %d", out[i]);
				seen[out[i]] = 1;
			}
			free(seen);
		}
		if (fails - fails0 > 10)
			break;
	}
	printf("nentry %4zu first_cid %3u sqes %u: %ld commands, %s\n",
	    nentry, first_cid, sqes, submitted, fails != fails0 ? "FAILED" : "ok");
	free(sq); free(out); free(q.nq_cmd);
}

int
main(void)
{
	/* ANS2 I/O queue: admin 32, I/O raised to 34 or the default 1024 */
	run(34, 32, 7, 1);
	run(64, 32, 7, 2);
	run(1024, 32, 7, 3);
	/* every other controller: admin and I/O as before */
	run(256, 0, 6, 4);
	run(1024, 0, 6, 5);
	/* the admin queue of the ANS2 */
	run(32, 0, 6, 6);
	return (fails != 0);
}
