#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
# You may only use this file in accordance with the terms of version
# 1.0 of the CDDL.
#
# A full copy of the text of the CDDL should have accompanied this
# source.  A copy of the CDDL is also available via the Internet at
# http://www.illumos.org/license/CDDL.
#

#
# Copyright 2026 isoriano1968
#

# Xorg configuration for AMD GPUs on illumos-drm's amdgpu (Polaris, Navi 14):
# the modesetting driver with glamor on /dev/dri/card0.  Without it Xorg
# finds no device (no udev/platform probe on illumos).  Tested on the
# MacBook Pro 16,1 (Radeon Pro 5500M, radeonsi, OpenGL 4.6).  No upstream
# source: the package is files/.

include ../../../make-rules/shared-macros.mk

COMPONENT_NAME=		amdgpu-kms-config
COMPONENT_VERSION=	1.0
COMPONENT_REVISION=	0
COMPONENT_SUMMARY=	Xorg modesetting and glamor for illumos-drm amdgpu
COMPONENT_FMRI=		x11/server/xorg/config/amdgpu-kms
COMPONENT_CLASSIFICATION=	System/X11
COMPONENT_LICENSE=	CDDL
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license

include $(WS_MAKE_RULES)/prep-download.mk
include $(WS_MAKE_RULES)/justmake.mk
include $(WS_MAKE_RULES)/ips.mk

PATH=$(PATH.gnu)

XORG_CONF_D=	$(PROTO_DIR)/etc/X11/xorg.conf.d

download::
$(BUILD_DIR)/.prep: Makefile
	$(MKDIR) -p "$(@D)"
	$(TOUCH) $@
prep::	$(BUILD_DIR)/.prep
clean::
	$(RM) -r $(BUILD_DIR)
clobber:: clean
build:: $(BUILD_DIR)/.prep

install: $(BUILD_DIR)/.installed
$(BUILD_DIR)/.installed: $(BUILD_DIR)/.prep $(wildcard files/*)
	$(MKDIR) -p $(XORG_CONF_D)
	$(CP) files/10-amdgpu-modesetting.conf $(XORG_CONF_D)/
	$(TOUCH) $@

test: $(NO_TESTS)

REQUIRED_PACKAGES += x11/server/xorg
