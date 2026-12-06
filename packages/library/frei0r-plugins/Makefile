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

# frei0r 3.7.1: the frei0r video effect plugins (as Debian's
# frei0r-plugins), loaded at run time from /usr/lib/amd64/frei0r-1 by
# GStreamer's frei0r element (gst-plugins-bad), so that the frei0r effects
# of gnome-video-effects (Cartoon, Che Guevara, Chrome, Distortion,
# Inversion, Scanlines, Sobel, Time delay) work in Cheese. Plus frei0r.h
# and frei0r.pc for programs that load them.
#
# Without the OpenCV plugins (facebl0r, facedetect) and the gavl plugins
# (rgbparade, scale0tilt, vectorscope): OpenIndiana has neither library.
# shadert0y is built by upstream on Linux only.

BUILD_BITS=		64
BUILD_STYLE=		cmake
USE_DEFAULT_TEST_TRANSFORMS=	yes

include ../../../make-rules/shared-macros.mk

COMPONENT_NAME=		frei0r
COMPONENT_VERSION=	3.7.1
COMPONENT_REVISION=	1
COMPONENT_SUMMARY=	frei0r - minimalistic plugin API and collection of video effects
COMPONENT_PROJECT_URL=	https://frei0r.dyne.org/
COMPONENT_SRC=		$(COMPONENT_NAME)-$(COMPONENT_VERSION)
COMPONENT_ARCHIVE=	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_HASH=	\
	sha256:5543917de48d2e8cc2fa02794240a3613447d00458bc2cf606aef20f4b8da515
COMPONENT_ARCHIVE_URL=	\
	https://github.com/dyne/frei0r/archive/refs/tags/v$(COMPONENT_VERSION).tar.gz
COMPONENT_FMRI=		library/video/frei0r-plugins
COMPONENT_CLASSIFICATION=	System/Multimedia Libraries
COMPONENT_LICENSE=	GPL-2.0-or-later
COMPONENT_LICENSE_FILE=	COPYING

include $(WS_MAKE_RULES)/common.mk

# the project version comes from the release workflow upstream (default
# 3.0.0); frei0r.pc carries it
CMAKE_OPTIONS +=	-DFREI0R_VERSION=$(COMPONENT_VERSION)
# no build type: only the userland CFLAGS (upstream's default adds -g)
CMAKE_OPTIONS +=	-DCMAKE_BUILD_TYPE=None
CMAKE_OPTIONS +=	-DWITHOUT_OPENCV=ON
CMAKE_OPTIONS +=	-DWITHOUT_GAVL=ON

# The tests' symbol audits read nm output in the GNU format, the release
# package test uses GNU install and find.
CMAKE_OPTIONS +=	-DCMAKE_NM=$(GNUBIN)/nm
COMPONENT_TEST_ENV +=	PATH="$(GNUBIN):$(PATH)"
# Three tests fail as expected (test/results-all.master): two configure the
# experimental static bundle with every plugin and need OpenCV; the bundle
# symbol audit sees _DYNAMIC and the other linker symbols that the illumos
# link-editor always exports.  The bundle is not built or shipped.

# Auto-generated dependencies
REQUIRED_PACKAGES += $(GCC_RUNTIME_PKG)
REQUIRED_PACKAGES += $(GXX_RUNTIME_PKG)
REQUIRED_PACKAGES += library/desktop/cairo
REQUIRED_PACKAGES += system/library
REQUIRED_PACKAGES += system/library/math
