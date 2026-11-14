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

BUILD_BITS=		64
include ../../../make-rules/shared-macros.mk

COMPONENT_NAME=		mikmod
COMPONENT_VERSION=	3.2.10
COMPONENT_REVISION=	1
COMPONENT_SUMMARY=	MikMod module player (MOD, S3M, XM, IT and more)
COMPONENT_CLASSIFICATION=	Applications/Sound and Video
COMPONENT_PROJECT_URL=	https://mikmod.sourceforge.net/
COMPONENT_SRC=		$(COMPONENT_NAME)-$(COMPONENT_VERSION)
COMPONENT_ARCHIVE=	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_HASH=	sha256:465e99d89d762608b7d0c0a103a58eec68c8c28ae6bbd196354c13433e40d20a
COMPONENT_ARCHIVE_URL=	https://sourceforge.net/projects/mikmod/files/mikmod/$(COMPONENT_VERSION)/$(COMPONENT_ARCHIVE)/download/
COMPONENT_FMRI=		media/mikmod
COMPONENT_LICENSE=	GPLv2
COMPONENT_LICENSE_FILE=	COPYING

include $(WS_MAKE_RULES)/common.mk

# OI's ncurses: ncurses.h lives in /usr/include/ncurses; without it the source
# includes the Solaris /usr/include/curses.h while linking -lncurses.
# configure.mk does not pass CPPFLAGS to configure, so it goes in explicitly
# (the preprocessor checks need it as well as the compiler).
CONFIGURE_ENV +=	CPPFLAGS="-I$(USRINCDIR)/ncurses"

# libmikmod's own test program links against the installed library only.
CONFIGURE_OPTIONS +=	--with-libmikmod-prefix=$(USRDIR)
CONFIGURE_OPTIONS +=	--with-libmikmod-exec-prefix=$(USRDIR)

# Desktop launcher (opens in the terminal, registered for module files) and
# our own icon (files/, MIT): upstream ships neither.
COMPONENT_POST_INSTALL_ACTION += \
	$(INSTALL) -D -m 0444 $(COMPONENT_DIR)/files/mikmod.desktop \
	    $(PROTO_DIR)/usr/share/applications/mikmod.desktop ; \
	$(INSTALL) -D -m 0444 $(COMPONENT_DIR)/files/mikmod.svg \
	    $(PROTO_DIR)/usr/share/icons/hicolor/scalable/apps/mikmod.svg ;

REQUIRED_PACKAGES += library/audio/libmikmod
REQUIRED_PACKAGES += library/ncurses
REQUIRED_PACKAGES += system/library
