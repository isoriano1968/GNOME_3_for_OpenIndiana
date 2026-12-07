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

#ifndef _APPLETB_H
#define	_APPLETB_H

#include <sys/types.h>
#include <sys/stream.h>
#include <sys/kbd.h>
#include <sys/kbtrans.h>
#include <sys/consdev.h>
#include <sys/usb/usba.h>
#include "appletb_io.h"
#include "appletb_hid.h"

#define	APPLETB_KBD_NKEYS	6

/*
 * minors, per instance: the keyboard (the Touch Bar's keys, or the
 * virtual keyboard of /dev/appletb/keys), the settings node and the
 * keys node (the T2 backlight device's instance)
 */
#define	APPLETB_MINOR_KBD(i)	((minor_t)(i) << 2)
#define	APPLETB_MINOR_CTL(i)	(((minor_t)(i) << 2) | 1)
#define	APPLETB_MINOR_KEYS(i)	(((minor_t)(i) << 2) | 2)
#define	APPLETB_MINOR_INST(m)	((int)((m) >> 2))
#define	APPLETB_MINOR_IS_CTL(m)	(((m) & 3) == 1)
#define	APPLETB_MINOR_IS_KEYS(m)	(((m) & 3) == 2)

/* the T2 Touch Bar's keys, delivered by appletb itself (appletb_kbd.c) */
typedef struct appletb_kbd {
	boolean_t		ak_present;	/* this instance is the keys */
	boolean_t		ak_virtual;	/* fed by /dev/appletb/keys */
	boolean_t		ak_keys_open;
	uint8_t			ak_vdown[32];	/* keys down by it, by usage */
	usb_ep_descr_t		ak_ep;
	usb_pipe_handle_t	ak_ph;
	uint8_t			ak_rid;		/* input report id, 0 none */
	kmutex_t		ak_lock;
	boolean_t		ak_open;
	queue_t			*ak_rq;
	struct kbtrans		*ak_kbtrans;
	struct cons_polledio	ak_polledio;
	int			ak_vkbd_type;
	int			ak_layout;
	uint8_t			ak_last_mods;
	uint8_t			ak_last_raw[APPLETB_KBD_NKEYS];
	uint8_t			ak_last_emit[APPLETB_KBD_NKEYS];
	uint_t			ak_nlog;
} appletb_kbd_t;


typedef struct appletb_report {
	uint8_t		ar_type;
	uint8_t		ar_rid;
	uint_t		ar_bits;	/* without the report id */
	int		ar_pos;		/* the value field, -1 if unknown */
	uint_t		ar_size;
	int		ar_aux;		/* T2 display: field set to 1 */
	uint_t		ar_auxsize;
} appletb_report_t;

/* a report of the keyboard backlight: value field 0, flags field 1 */
typedef struct appletb_kbl_report {
	uint8_t		kr_rid;
	uint_t		kr_bits;	/* without the report id */
	uint_t		kr_pos0, kr_size0;
	uint_t		kr_pos1, kr_size1;
} appletb_kbl_report_t;

typedef struct appletb {
	dev_info_t		*atb_dip;
	int			atb_inst;
	usb_client_dev_data_t	*atb_dev_data;
	kmutex_t		atb_lock;
	int			atb_own_if;
	boolean_t		atb_t2;		/* a T2 Mac: 05ac:8302/8102 */
	int			atb_tb_if;	/* mode: -1 not found */
	appletb_field_t		atb_mode;
	appletb_report_t	atb_mode_rep;
	int			atb_disp_if;	/* display: -1 not found */
	appletb_field_t		atb_disp;
	appletb_report_t	atb_disp_rep;
	appletb_kbd_t		atb_kbd;
	usb_pipe_handle_t	atb_out_ph;	/* own interrupt OUT, if any */
	int			atb_sent_mode;	/* last sent, -1 none */
	int			atb_sent_state;	/* last display state, -1 */
	boolean_t		atb_fn_reg;	/* receives applebce's Fn */
	/* the T2 keyboard backlight (8102): -1 not found */
	int			atb_kbl_if;
	appletb_kbl_report_t	atb_kbl_bright;	/* feature report 1 */
	appletb_kbl_report_t	atb_kbl_power;	/* feature report 3 */
	int32_t			atb_kbl_max;
	int			atb_kbl_sent;	/* last sent, -1 none */
} appletb_t;



extern int appletb_mode;
extern int appletb_bright;
extern int appletb_kbd_bl;

/* appletb.c */
extern void appletb_apply_all(void);
extern void appletb_apply_async(void);
extern int appletb_effective_mode(void);
extern volatile boolean_t appletb_fn_held;
extern int appletb_send_report(appletb_t *, int, uint8_t, uint8_t,
    const uint8_t *, uint16_t);
extern appletb_t *appletb_from_minor(minor_t);
extern int appletb_ctl_get(appletb_settings_t *);
extern int appletb_ctl_set(const appletb_settings_t *);

/* appletb_kbd.c */
extern struct streamtab appletb_str_info;
extern int appletb_kbd_setup(appletb_t *);
extern int appletb_vkbd_setup(appletb_t *);
extern int appletb_drain_start(appletb_t *);
extern void appletb_drain_stop(appletb_t *);
extern void appletb_kbd_fini(appletb_t *);
extern int appletb_kbd_busy(appletb_t *);
extern void appletb_kbd_modinit(void);
extern void appletb_kbd_modfini(void);

#endif /* _APPLETB_H */
