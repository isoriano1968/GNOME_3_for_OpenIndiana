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
 * Userland unit test of the Touch Bar display's message encoding
 * (src/appletbfb_proto.c, built as it is): the byte images Linux
 * appletbdrm's packed structures give (offsets and sizes worked out from
 * struct appletbdrm_msg_simple_request, _information, _fb_request,
 * _frame, _fb_request_footer and _fb_request_response), the coordinate
 * swap of appletbdrm_flush_damage() and its pixel conversion.
 */

#include <sys/types.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "appletbfb_proto.h"

static int failures, tests;

#define	CHECK(cond)	do {						\
	tests++;							\
	if (!(cond)) {							\
		(void) printf("FAIL line %d: %s\n", __LINE__, #cond);	\
		failures++;						\
	}								\
} while (0)

static uint32_t
le32(const uint8_t *p)
{
	return (p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24);
}

static uint16_t
le16(const uint8_t *p)
{
	return (p[0] | p[1] << 8);
}

int
main(void)
{
	uint8_t s[ATBFB_SIMPLE_LEN];
	static const uint8_t ginf[ATBFB_SIMPLE_LEN] = {
		0x02, 0x00, 0x12, 0x15, 0, 0, 0, 0, 0, 0, 0, 0,
		0x10, 0, 0, 0,			/* header size 16 */
		'F', 'N', 'I', 'G',		/* 0x47494e46 little-endian */
		0, 0, 0, 0, 0, 0, 0, 0,
		0x10, 0, 0, 0
	};
	uint8_t info[ATBFB_INFO_LEN];
	uint32_t w = 0, h = 0;

	/* sizes of appletbdrm's packed structures */
	CHECK(ATBFB_SIMPLE_LEN == 16 + 4 + 8 + 4);
	CHECK(ATBFB_INFO_LEN == 20 + 12 + 4 + 4 + 1 + 4 * 6);
	CHECK(ATBFB_UPD_HDR_LEN == 16 + 2 + 1 + 29);
	CHECK(ATBFB_FOOTER_LEN == 12 + 4 + 12 + 4 + 8 + 12 + 4 + 20 + 4);
	CHECK(ATBFB_UPD_RESP_LEN == 20 + 12 + 8);

	atbfb_simple_request(s, ATBFB_MSG_GINF);
	CHECK(memcmp(s, ginf, sizeof (s)) == 0);
	atbfb_simple_request(s, ATBFB_MSG_CLRD);
	CHECK(memcmp(s + 16, "DRLC", 4) == 0);
	atbfb_simple_request(s, ATBFB_MSG_REDY);
	CHECK(memcmp(s + 16, "YDER", 4) == 0);

	/* information: 2170 x 60, 24 bpp, format 0x52474241 */
	memset(info, 0, sizeof (info));
	memcpy(info + 16, "FNIG", 4);
	info[32] = 2170 & 0xff; info[33] = 2170 >> 8;
	info[36] = 60;
	info[40] = 24;
	memcpy(info + 53, "ABGR", 4);
	CHECK(atbfb_parse_info(info, sizeof (info), &w, &h) == 0);
	CHECK(w == 2170 && h == 60);
	CHECK(atbfb_parse_info(info, sizeof (info) - 1, &w, &h) ==
	    ATBFB_E_SHORT);
	info[40] = 32;
	CHECK(atbfb_parse_info(info, sizeof (info), &w, &h) == ATBFB_E_BPP);
	info[40] = 24;
	info[53] = 'X';
	CHECK(atbfb_parse_info(info, sizeof (info), &w, &h) ==
	    ATBFB_E_FORMAT);
	memcpy(info + 16, "YDER", 4);
	CHECK(atbfb_response_msg(info, sizeof (info)) == ATBFB_MSG_REDY);
	CHECK(atbfb_response_msg(info, 19) == 0);

	/* a whole frame: 48 + 12 + 60*2170*3 + 80 = 390740, padded 390752 */
	CHECK(atbfb_update_size(60, 2170) == 390752);
	CHECK(atbfb_update_size(1, 1) == 144);

	{
		/* framebuffer rect x 10, y 100, w 50, h 64 (a button) */
		const uint32_t x = 10, y = 100, rw = 50, rh = 64;
		const uint64_t ts = 0x1122334455667788ULL;
		size_t size = atbfb_update_size(rw, rh);
		uint8_t *buf = malloc(size), *f, *foot, *px;
		uint8_t src[8] = { 0x33, 0x22, 0x11, 0x00,	/* 0x00112233 */
		    0xcc, 0xbb, 0xaa, 0xff };			/* 0xffaabbcc */

		memset(buf, 0x5a, size);
		atbfb_update_build(buf, size, x, y, rw, rh, 60, ts);
		CHECK(size % 16 == 0);
		CHECK(le16(buf) == 2 && le16(buf + 2) == 0x12);
		CHECK(le32(buf + 4) == 9 && le32(buf + 8) == 0);
		CHECK(le32(buf + 12) == size - 16);
		CHECK(le16(buf + 16) == 1 && buf[18] == 0x88);
		f = buf + 48;
		CHECK(le16(f) == y);			/* begin_x = y1 */
		CHECK(le16(f + 2) == 60 - (x + rw));	/* height - x2 */
		CHECK(le16(f + 4) == rh && le16(f + 6) == rw);
		CHECK(le32(f + 8) == rw * rh * 3);
		foot = f + 12 + rw * rh * 3;
		CHECK(le32(foot + 12) == 0xfffe && le32(foot + 28) == 0x80001);
		CHECK(le32(foot + 32) == 0x55667788 &&
		    le32(foot + 36) == 0x11223344);
		CHECK(le32(foot + 52) == 0x80002 && le32(foot + 76) == 0xffff);
		CHECK(foot + 80 <= buf + size && buf[size - 1] == 0);
		px = atbfb_update_pixels(buf);
		CHECK(px == f + 12);
		atbfb_xrgb_to_bar(px, src, 2);
		CHECK(px[0] == 0x11 && px[1] == 0x22 && px[2] == 0x33);
		CHECK(px[3] == 0xaa && px[4] == 0xbb && px[5] == 0xcc);

		/* the answer */
		{
			uint8_t r[ATBFB_UPD_RESP_LEN];

			memset(r, 0, sizeof (r));
			memcpy(r + 16, "LCDU", 4);
			memcpy(r + 32, foot + 32, 8);
			CHECK(atbfb_check_update(r, sizeof (r), ts) == 0);
			CHECK(atbfb_check_update(r, sizeof (r), ts + 1) ==
			    ATBFB_E_STAMP);
			CHECK(atbfb_check_update(r, 39, ts) == ATBFB_E_SHORT);
			r[16] = 'X';
			CHECK(atbfb_check_update(r, sizeof (r), ts) ==
			    ATBFB_E_MSG);
		}
		free(buf);
	}

	(void) printf("appletbfb proto: %d tests, %d failures\n", tests,
	    failures);
	return (failures == 0 ? 0 : 1);
}
