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
 * The T2 Touch Bar display's message encoding (appletbfb(4D)): byte
 * buffers only, little-endian fields written byte by byte, so the same
 * code is right on any host byte order.  No kernel or libc calls: the
 * driver and the port's userland unit test (files/appletbfb_proto_test.c)
 * build this file as it is.
 *
 * The protocol, as Linux drivers/gpu/drm/tiny/appletbdrm.c (6.15) speaks
 * it on the display interface's bulk endpoints (a hardware description;
 * this is new code):
 *
 *   request header, 16 bytes: u16 2, u16 kind, u32 a, u32 0, u32 size of
 *   what follows the header.
 *   simple request (32 bytes, kind 0x1512): header (size 16), u32 msg,
 *   8 zero bytes, u32 16.  Messages: GINF (get information), REDY
 *   (signal readiness), CLRD (clear the display).
 *   response header, 20 bytes: 16 bytes, u32 msg.  The first request
 *   after the configuration is set may be answered by REDY first; then
 *   the real answer follows.
 *   information (65 bytes): header (GINF), 12 bytes, u32 width, u32
 *   height, u8 bits per pixel (24), u32 bytes per row, u32 orientation,
 *   u32 bitmap info, u32 pixel format ("ABGR" as a little-endian u32
 *   0x52474241), two floats (size in inches).
 *   frame update (kind 0x12, a 9): header, u16 1, u8 message id, 29 zero
 *   bytes, then frames { u16 x, u16 y, u16 w, u16 h, u32 size, size
 *   bytes of 3-byte pixels }, a footer of 80 bytes (u32 0xfffe at 12,
 *   0x80001 at 28, the u64 timestamp at 32, 0x80002 at 52, 0xffff at 76),
 *   zero padding to a multiple of 16 bytes.  Answer: UDCL with the
 *   timestamp at byte 32 (40 bytes).
 *
 * The bar's coordinates are the framebuffer's (60 x 2170) with the axes
 * swapped and its y counted from the other side: a framebuffer rectangle
 * (x, y, w, h) is the bar's (y, height - x - w, h, w), and its pixels go
 * row by row of the framebuffer.  Pixels: XRGB8888 in, three bytes out,
 * red first (Linux drm_fb_xrgb8888_to_bgr888()).
 */

#include <sys/types.h>
#include "appletbfb_proto.h"

/* appletbfb proto: begin */

static void
atbfb_put16(uint8_t *p, uint16_t v)
{
	p[0] = v & 0xff;
	p[1] = (v >> 8) & 0xff;
}

static void
atbfb_put32(uint8_t *p, uint32_t v)
{
	p[0] = v & 0xff;
	p[1] = (v >> 8) & 0xff;
	p[2] = (v >> 16) & 0xff;
	p[3] = (v >> 24) & 0xff;
}

static void
atbfb_put64(uint8_t *p, uint64_t v)
{
	atbfb_put32(p, (uint32_t)v);
	atbfb_put32(p + 4, (uint32_t)(v >> 32));
}

uint32_t
atbfb_get32(const uint8_t *p)
{
	return ((uint32_t)p[0] | (uint32_t)p[1] << 8 |
	    (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
}

static uint64_t
atbfb_get64(const uint8_t *p)
{
	return ((uint64_t)atbfb_get32(p) | (uint64_t)atbfb_get32(p + 4) << 32);
}

static void
atbfb_zero(uint8_t *p, size_t n)
{
	while (n-- > 0)
		*p++ = 0;
}

/* a simple request (GINF, REDY, CLRD) into buf[ATBFB_SIMPLE_LEN] */
void
atbfb_simple_request(uint8_t *buf, uint32_t msg)
{
	atbfb_zero(buf, ATBFB_SIMPLE_LEN);
	atbfb_put16(buf + 0, 2);
	atbfb_put16(buf + 2, 0x1512);
	atbfb_put32(buf + 12, ATBFB_SIMPLE_LEN - ATBFB_REQ_HDR_LEN);
	atbfb_put32(buf + 16, msg);
	atbfb_put32(buf + 28, ATBFB_SIMPLE_LEN - ATBFB_REQ_HDR_LEN);
}

/* the message of a response, 0 if it is too short to have one */
uint32_t
atbfb_response_msg(const uint8_t *buf, size_t len)
{
	if (len < ATBFB_RESP_HDR_LEN)
		return (0);
	return (atbfb_get32(buf + 16));
}

/*
 * The information response: 0, or ATBFB_E_SHORT, ATBFB_E_MSG,
 * ATBFB_E_BPP, ATBFB_E_FORMAT (the checks of appletbdrm).
 */
int
atbfb_parse_info(const uint8_t *buf, size_t len, uint32_t *width,
    uint32_t *height)
{
	if (len != ATBFB_INFO_LEN)
		return (ATBFB_E_SHORT);
	if (atbfb_get32(buf + 16) != ATBFB_MSG_GINF)
		return (ATBFB_E_MSG);
	if (buf[40] != ATBFB_BPP)
		return (ATBFB_E_BPP);
	if (atbfb_get32(buf + 53) != ATBFB_PIXEL_FORMAT)
		return (ATBFB_E_FORMAT);
	*width = atbfb_get32(buf + 32);
	*height = atbfb_get32(buf + 36);
	return (0);
}

/* the size of a frame update for one w x h rectangle, padded to 16 */
size_t
atbfb_update_size(uint32_t w, uint32_t h)
{
	size_t n = ATBFB_UPD_HDR_LEN + ATBFB_FRAME_HDR_LEN +
	    (size_t)w * h * 3 + ATBFB_FOOTER_LEN;

	return ((n + 15) & ~(size_t)15);
}

/*
 * The header, the one frame's header and the footer of a frame update of
 * the framebuffer rectangle (x, y, w, h) into buf (size bytes, from
 * atbfb_update_size(w, h)); the pixels go to atbfb_update_pixels(buf).
 * devh is the bar's height (60).
 */
void
atbfb_update_build(uint8_t *buf, size_t size, uint32_t x, uint32_t y,
    uint32_t w, uint32_t h, uint32_t devh, uint64_t ts)
{
	uint8_t *f = buf + ATBFB_UPD_HDR_LEN;
	uint8_t *foot;
	uint32_t pix = w * h * 3;

	atbfb_zero(buf, size);
	atbfb_put16(buf + 0, 2);
	atbfb_put16(buf + 2, 0x12);
	atbfb_put32(buf + 4, 9);
	atbfb_put32(buf + 12, (uint32_t)(size - ATBFB_REQ_HDR_LEN));
	atbfb_put16(buf + 16, 1);
	buf[18] = (uint8_t)ts;			/* message id */

	atbfb_put16(f + 0, (uint16_t)y);
	atbfb_put16(f + 2, (uint16_t)(devh - (x + w)));
	atbfb_put16(f + 4, (uint16_t)h);
	atbfb_put16(f + 6, (uint16_t)w);
	atbfb_put32(f + 8, pix);

	foot = f + ATBFB_FRAME_HDR_LEN + pix;
	atbfb_put32(foot + 12, 0xfffe);
	atbfb_put32(foot + 28, 0x80001);
	atbfb_put64(foot + 32, ts);
	atbfb_put32(foot + 52, 0x80002);
	atbfb_put32(foot + 76, 0xffff);
}

/* where the pixels of an update start */
uint8_t *
atbfb_update_pixels(uint8_t *buf)
{
	return (buf + ATBFB_UPD_HDR_LEN + ATBFB_FRAME_HDR_LEN);
}

/* n XRGB8888 pixels (little-endian words) to the bar's 3 bytes each */
void
atbfb_xrgb_to_bar(uint8_t *dst, const uint8_t *src, uint32_t n)
{
	while (n-- > 0) {
		uint32_t px = atbfb_get32(src);

		dst[0] = (px >> 16) & 0xff;	/* red */
		dst[1] = (px >> 8) & 0xff;	/* green */
		dst[2] = px & 0xff;		/* blue */
		dst += 3;
		src += 4;
	}
}

/* the update's answer: 0, ATBFB_E_SHORT, ATBFB_E_MSG or ATBFB_E_STAMP */
int
atbfb_check_update(const uint8_t *buf, size_t len, uint64_t ts)
{
	if (len != ATBFB_UPD_RESP_LEN)
		return (ATBFB_E_SHORT);
	if (atbfb_get32(buf + 16) != ATBFB_MSG_UDCL)
		return (ATBFB_E_MSG);
	if (atbfb_get64(buf + 32) != ts)
		return (ATBFB_E_STAMP);
	return (0);
}

/* appletbfb proto: end */
