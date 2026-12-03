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

#ifndef _APPLETBFB_PROTO_H
#define	_APPLETBFB_PROTO_H

#include <sys/types.h>

/* messages: four ASCII bytes as a little-endian u32 */
#define	ATBFB_MSG_CLRD		0x434c5244	/* clear the display */
#define	ATBFB_MSG_GINF		0x47494e46	/* get information */
#define	ATBFB_MSG_UDCL		0x5544434c	/* update complete */
#define	ATBFB_MSG_REDY		0x52454459	/* signal readiness */

#define	ATBFB_PIXEL_FORMAT	0x52474241
#define	ATBFB_BPP		24

#define	ATBFB_REQ_HDR_LEN	16
#define	ATBFB_RESP_HDR_LEN	20
#define	ATBFB_SIMPLE_LEN	32
#define	ATBFB_INFO_LEN		65
#define	ATBFB_UPD_HDR_LEN	48
#define	ATBFB_FRAME_HDR_LEN	12
#define	ATBFB_FOOTER_LEN	80
#define	ATBFB_UPD_RESP_LEN	40

#define	ATBFB_E_SHORT		1
#define	ATBFB_E_MSG		2
#define	ATBFB_E_BPP		3
#define	ATBFB_E_FORMAT		4
#define	ATBFB_E_STAMP		5

extern uint32_t atbfb_get32(const uint8_t *);
extern void atbfb_simple_request(uint8_t *, uint32_t);
extern uint32_t atbfb_response_msg(const uint8_t *, size_t);
extern int atbfb_parse_info(const uint8_t *, size_t, uint32_t *, uint32_t *);
extern size_t atbfb_update_size(uint32_t, uint32_t);
extern void atbfb_update_build(uint8_t *, size_t, uint32_t, uint32_t,
    uint32_t, uint32_t, uint32_t, uint64_t);
extern uint8_t *atbfb_update_pixels(uint8_t *);
extern void atbfb_xrgb_to_bar(uint8_t *, const uint8_t *, uint32_t);
extern int atbfb_check_update(const uint8_t *, size_t, uint64_t);

#endif /* _APPLETBFB_PROTO_H */
