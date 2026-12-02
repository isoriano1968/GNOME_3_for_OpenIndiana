/*
 * applesmc_mmio_test.c -- userland test of applesmc's T2 memory window
 * transport (smc_mmio_cmd, smc_mmio_xfer, taken from applesmc.c) against a
 * fake SMC that answers in the window as t2linux macsmc-acpi describes it.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>

typedef long clock_t;
#define	ASSERT(x)		((void)0)
#define	MUTEX_HELD(x)		1
#define	APPLESMC_KEYLEN		4
#define	SMC_CMD_READ		0x10
#define	SMC_CMD_WRITE		0x11
#define	SMC_CMD_KEYBYIDX	0x12
#define	SMC_CMD_KEYINFO		0x13
#define	drv_usectohz(x)		(x)
typedef struct applesmc {
	volatile uint8_t *smc_mmio;
	int smc_lock;
} applesmc_t;

static uint8_t win[0x4006];
static int fails, polls, busy_polls;
static uint8_t fan_mn[2] = { 0x1c, 0x20 };	/* fpe2 1800 rpm */

/* the fake SMC: runs the pending command after `busy_polls' waits */
static void
smc_step(void)
{
	char key[5] = { 0 };

	if (win[0x7f] == 0 || (win[0x4005] & 0x20) != 0)
		return;
	if (++polls <= busy_polls)
		return;
	memcpy(key, &win[0x78], 4);
	uint8_t cmd = win[0x7f];
	win[0x7f] = 0;
	if (win[0x7e] != 0)
		win[0x7f] = 0x84;
	else if (cmd == SMC_CMD_READ && strcmp(key, "#KEY") == 0) {
		uint8_t v[4] = { 0, 0, 0x04, 0xd2 };	/* 1234 keys */
		memcpy(win, v, 4);
	} else if (cmd == SMC_CMD_READ && strcmp(key, "F0Mn") == 0) {
		memcpy(win, fan_mn, 2);
	} else if (cmd == SMC_CMD_WRITE && strcmp(key, "F0Mn") == 0) {
		if (win[0x7d] != 2)
			win[0x7f] = 0x85;
		else
			memcpy(fan_mn, win, 2);
	} else if (cmd == SMC_CMD_KEYINFO && strcmp(key, "TC0P") == 0) {
		memcpy(win, "sp78", 4);
		win[5] = 2; win[6] = 0x80;
	} else if (cmd == SMC_CMD_KEYBYIDX) {
		uint32_t idx = (win[0x78] << 24) | (win[0x79] << 16) |
		    (win[0x7a] << 8) | win[0x7b];
		memcpy(win, idx == 7 ? "TC0P" : "XXXX", 4);
	} else {
		win[0x7f] = 0x84;	/* key not found */
	}
	win[0x4005] |= 0x20;
}

static void drv_usecwait(clock_t us) { (void)us; smc_step(); }
static void delay(clock_t t) { (void)t; smc_step(); }

#include "defs.inc"
#include "mmio.inc"

#define	CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %d: ", \
	__LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int
main(void)
{
	applesmc_t smc = { win, 0 };
	uint8_t b[8];
	int r;

	for (busy_polls = 0; busy_polls < 5; busy_polls++) {
		polls = 0; win[0x4005] = 0x20;	/* stale done bit */
		r = smc_mmio_xfer(&smc, SMC_CMD_READ, (const uint8_t *)"#KEY", b, 4);
		CHECK(r == 0 && b[2] == 0x04 && b[3] == 0xd2, "#KEY r=%d", r);
		polls = 0;
		r = smc_mmio_xfer(&smc, SMC_CMD_KEYINFO, (const uint8_t *)"TC0P", b, 6);
		CHECK(r == 0 && b[0] == 2 && memcmp(&b[1], "sp78", 4) == 0 &&
		    b[5] == 0x80, "keyinfo r=%d", r);
		polls = 0;
		uint8_t idx[4] = { 0, 0, 0, 7 };
		r = smc_mmio_xfer(&smc, SMC_CMD_KEYBYIDX, idx, b, 4);
		CHECK(r == 0 && memcmp(b, "TC0P", 4) == 0, "keybyidx r=%d", r);
		polls = 0;
		uint8_t w[2] = { 0x2e, 0xe0 };	/* 3000 rpm */
		r = smc_mmio_cmd(&smc, SMC_CMD_WRITE, (const uint8_t *)"F0Mn", w, 2);
		CHECK(r == 0 && fan_mn[0] == 0x2e && fan_mn[1] == 0xe0, "write r=%d", r);
		polls = 0;
		r = smc_mmio_xfer(&smc, SMC_CMD_READ, (const uint8_t *)"NOPE", b, 1);
		CHECK(r == EIO, "unknown key r=%d", r);
	}
	/* an SMC that never finishes: EIO, no hang */
	busy_polls = 1000; polls = 0;
	r = smc_mmio_xfer(&smc, SMC_CMD_READ, (const uint8_t *)"#KEY", b, 4);
	CHECK(r == EIO && polls == 24, "timeout r=%d polls=%d", r, polls);
	r = smc_mmio_xfer(&smc, SMC_CMD_READ, (const uint8_t *)"#KEY", b, 33);
	CHECK(r == EINVAL, "too long r=%d", r);
	printf("%s\n", fails ? "FAILED" : "all ok");
	return (fails != 0);
}
