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
 * applebce: the Apple T2's Buffer Copy Engine (PCI 106b:1801) and the
 * virtual USB host controller behind it, which carries the internal
 * keyboard, trackpad, Touch Bar and camera of the T2 Macs (2018-2020).
 * See notes/macbookpro16-1-t2-bce.md.  The register map and the VHCI
 * protocol follow what Linux's apple-bce driver (the t2linux project,
 * GPL-2.0) documents, used as a hardware description only; no code of it
 * is copied.
 *
 * This file: the driver's entry points.  applebce_bce.c is the engine
 * (mailbox, timestamp, DMA queues), applebce_vhci.c the virtual host
 * controller.
 */

#include <sys/types.h>
#include <sys/conf.h>
#include <sys/modctl.h>
#include <sys/ddi.h>
#include <sys/sunddi.h>
#include <sys/cmn_err.h>
#include <sys/kmem.h>
#include <sys/usb/usba.h>
#include <sys/usb/usba/hubdi.h>
#include "applebce.h"

static void *applebce_state;

/*
 * The engine other drivers of the T2 use (appleaudio: the T2's audio
 * function talks over BCE queues too): the first attached instance, with
 * a user count that keeps it attached.
 */
static kmutex_t applebce_users_lock;
static applebce_t *applebce_first;
static uint_t applebce_nusers;

applebce_t *
applebce_hold(void)
{
	applebce_t *ab;

	mutex_enter(&applebce_users_lock);
	if ((ab = applebce_first) != NULL)
		applebce_nusers++;
	mutex_exit(&applebce_users_lock);
	return (ab);
}

void
applebce_rele(applebce_t *ab)
{
	mutex_enter(&applebce_users_lock);
	ASSERT(applebce_nusers > 0);
	applebce_nusers--;
	mutex_exit(&applebce_users_lock);
}

/* The driver-private slot of the node belongs to USBA (usba_hcdi_register) */
applebce_t *
applebce_from_dip(dev_info_t *dip)
{
	return (ddi_get_soft_state(applebce_state, ddi_get_instance(dip)));
}

static int
applebce_attach(dev_info_t *dip, ddi_attach_cmd_t cmd)
{
	applebce_t *ab;
	int inst, ret;

	if (cmd != DDI_ATTACH)
		return (DDI_FAILURE);

	inst = ddi_get_instance(dip);
	if (ddi_soft_state_zalloc(applebce_state, inst) != DDI_SUCCESS)
		return (DDI_FAILURE);
	ab = ddi_get_soft_state(applebce_state, inst);
	ab->ab_dip = dip;
	ab->ab_inst = inst;

	if ((ret = bce_init(ab)) != 0) {
		dev_err(dip, CE_WARN, "T2 engine bring-up failed (%d)", ret);
		goto fail;
	}
	if ((ret = bce_vhci_attach(ab)) != 0) {
		dev_err(dip, CE_WARN, "T2 USB host controller failed (%d)",
		    ret);
		goto fail;
	}
	mutex_enter(&applebce_users_lock);
	if (applebce_first == NULL)
		applebce_first = ab;
	mutex_exit(&applebce_users_lock);
	ddi_report_dev(dip);
	return (DDI_SUCCESS);

fail:
	bce_fini(ab);
	ddi_soft_state_free(applebce_state, inst);
	return (DDI_FAILURE);
}

static int
applebce_detach(dev_info_t *dip, ddi_detach_cmd_t cmd)
{
	applebce_t *ab = applebce_from_dip(dip);

	if (cmd != DDI_DETACH || ab == NULL)
		return (DDI_FAILURE);
	mutex_enter(&applebce_users_lock);
	if (applebce_first == ab && applebce_nusers > 0) {
		mutex_exit(&applebce_users_lock);
		return (DDI_FAILURE);	/* appleaudio uses it */
	}
	mutex_exit(&applebce_users_lock);
	if (bce_vhci_detach(ab) != 0)
		return (DDI_FAILURE);
	mutex_enter(&applebce_users_lock);
	if (applebce_first == ab)
		applebce_first = NULL;
	mutex_exit(&applebce_users_lock);
	bce_fini(ab);
	ddi_soft_state_free(applebce_state, ab->ab_inst);
	return (DDI_SUCCESS);
}

/*
 * Fast reboot: the T2 stops talking to us (controller off, timestamp
 * stopped), without locks or allocations.
 */
static int
applebce_quiesce(dev_info_t *dip)
{
	applebce_t *ab = applebce_from_dip(dip);

	if (ab == NULL)
		return (DDI_SUCCESS);
	bce_vhci_quiesce(ab);
	bce_quiesce(ab);
	return (DDI_SUCCESS);
}

/*
 * The root hub's devctl/hotplug node, as every USBA host controller:
 * minor = instance | HUBD_IS_ROOT_HUB.
 */
static dev_info_t *
applebce_dip(dev_t dev)
{
	applebce_t *ab = ddi_get_soft_state(applebce_state,
	    getminor(dev) & ~HUBD_IS_ROOT_HUB);

	return (ab != NULL ? ab->ab_dip : NULL);
}

static int
applebce_getinfo(dev_info_t *dip, ddi_info_cmd_t cmd, void *arg, void **outp)
{
	dev_t dev = (dev_t)arg;

	switch (cmd) {
	case DDI_INFO_DEVT2DEVINFO:
		if ((*outp = applebce_dip(dev)) == NULL)
			return (DDI_FAILURE);
		return (DDI_SUCCESS);
	case DDI_INFO_DEVT2INSTANCE:
		*outp = (void *)(uintptr_t)(getminor(dev) & ~HUBD_IS_ROOT_HUB);
		return (DDI_SUCCESS);
	default:
		return (DDI_FAILURE);
	}
}

static int
applebce_open(dev_t *devp, int flags, int otyp, cred_t *credp)
{
	dev_info_t *dip = applebce_dip(*devp);

	if (dip == NULL)
		return (ENXIO);
	return (usba_hubdi_open(dip, devp, flags, otyp, credp));
}

static int
applebce_close(dev_t dev, int flag, int otyp, cred_t *credp)
{
	dev_info_t *dip = applebce_dip(dev);

	if (dip == NULL)
		return (ENXIO);
	return (usba_hubdi_close(dip, dev, flag, otyp, credp));
}

static int
applebce_ioctl(dev_t dev, int cmd, intptr_t arg, int mode, cred_t *credp,
    int *rvalp)
{
	dev_info_t *dip = applebce_dip(dev);

	if (dip == NULL)
		return (ENXIO);
	return (usba_hubdi_ioctl(dip, dev, cmd, arg, mode, credp, rvalp));
}

static struct cb_ops applebce_cb_ops = {
	.cb_open =	applebce_open,
	.cb_close =	applebce_close,
	.cb_strategy =	nodev,
	.cb_print =	nodev,
	.cb_dump =	nodev,
	.cb_read =	nodev,
	.cb_write =	nodev,
	.cb_ioctl =	applebce_ioctl,
	.cb_devmap =	nodev,
	.cb_mmap =	nodev,
	.cb_segmap =	nodev,
	.cb_chpoll =	nochpoll,
	.cb_prop_op =	ddi_prop_op,
	.cb_str =	NULL,
	.cb_flag =	D_MP | D_HOTPLUG,
	.cb_rev =	CB_REV,
	.cb_aread =	nodev,
	.cb_awrite =	nodev
};

static struct dev_ops applebce_dev_ops = {
	.devo_rev =		DEVO_REV,
	.devo_refcnt =		0,
	.devo_getinfo =		applebce_getinfo,
	.devo_identify =	nulldev,
	.devo_probe =		nulldev,
	.devo_attach =		applebce_attach,
	.devo_detach =		applebce_detach,
	.devo_reset =		nodev,
	.devo_cb_ops =		&applebce_cb_ops,
	.devo_bus_ops =		&usba_hubdi_busops,
	.devo_power =		usba_hubdi_root_hub_power,
	.devo_quiesce =		applebce_quiesce
};

static struct modldrv applebce_modldrv = {
	&mod_driverops,
	"Apple T2 BCE and USB host",
	&applebce_dev_ops
};

static struct modlinkage applebce_modlinkage = {
	MODREV_1,
	{ &applebce_modldrv, NULL }
};

int
_init(void)
{
	int ret;

	if ((ret = ddi_soft_state_init(&applebce_state, sizeof (applebce_t),
	    1)) != 0)
		return (ret);
	mutex_init(&applebce_users_lock, NULL, MUTEX_DRIVER, NULL);
	mutex_init(&applebce_kp_lock, NULL, MUTEX_DRIVER, NULL);
	if ((ret = mod_install(&applebce_modlinkage)) != 0) {
		mutex_destroy(&applebce_kp_lock);
		mutex_destroy(&applebce_users_lock);
		ddi_soft_state_fini(&applebce_state);
	}
	return (ret);
}

int
_info(struct modinfo *mi)
{
	return (mod_info(&applebce_modlinkage, mi));
}

int
_fini(void)
{
	int ret;

	if ((ret = mod_remove(&applebce_modlinkage)) == 0) {
		mutex_destroy(&applebce_kp_lock);
		mutex_destroy(&applebce_users_lock);
		ddi_soft_state_fini(&applebce_state);
	}
	return (ret);
}
