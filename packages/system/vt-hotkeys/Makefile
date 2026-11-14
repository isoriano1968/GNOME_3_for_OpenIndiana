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
# Copyright 2026 Ignacio Soriano
#

# vt-hotkeys: an SMF site profile that turns on virtual console switching
# for desktops (vtdaemon with hotkeys, text logins on vt2..vt6).  Our own
# file in files/ (CDDL).  Nothing is built.

BUILD_BITS=		NO_ARCH
BUILD_STYLE=		pkg
include ../../../make-rules/shared-macros.mk

COMPONENT_NAME=		vt-hotkeys
COMPONENT_VERSION=	1.0
COMPONENT_SUMMARY=	Virtual console switching (Ctrl-Alt-Fn) and text logins on vt2-vt6
COMPONENT_PROJECT_URL=	https://www.openindiana.org/
COMPONENT_FMRI=		system/vt-hotkeys
COMPONENT_CLASSIFICATION=	System/Administration and Configuration
COMPONENT_LICENSE=	CDDL
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license

include $(WS_MAKE_RULES)/common.mk

COMPONENT_POST_INSTALL_ACTION += \
	$(INSTALL) -D -m 0444 $(COMPONENT_DIR)/files/vt-hotkeys.xml \
	    $(PROTO_DIR)/etc/svc/profile/site/vt-hotkeys.xml ;

REQUIRED_PACKAGES += SUNWcs
