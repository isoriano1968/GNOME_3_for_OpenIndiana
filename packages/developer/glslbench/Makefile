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

# glslbench: runs Shadertoy-style GLSL shaders locally (X11, GLX, OpenGL 3.3
# core through libepoxy) and measures frames per second. Our own source in
# files/ (MIT). Shaders are not part of the package except our own example.

BUILD_BITS=		64
BUILD_STYLE=		pkg
include ../../../make-rules/shared-macros.mk

COMPONENT_NAME=		glslbench
COMPONENT_VERSION=	1.1
COMPONENT_SUMMARY=	Run and benchmark Shadertoy-style GLSL shaders locally
COMPONENT_PROJECT_URL=	https://github.com/isoriano1968
COMPONENT_FMRI=		developer/graphics/glslbench
COMPONENT_CLASSIFICATION=	Development/X11
COMPONENT_LICENSE=	MIT
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license

include $(WS_MAKE_RULES)/common.mk

COMPONENT_POST_INSTALL_ACTION += \
	$(MKDIR) $(BUILD_DIR_64) ; \
	$(CC) $(CC_BITS) $(CFLAGS) -std=c11 -D_POSIX_C_SOURCE=200809L \
	    -D__EXTENSIONS__ -Wall -o $(BUILD_DIR_64)/glslbench \
	    $(COMPONENT_DIR)/files/glslbench.c $(LDFLAGS) -lepoxy -lX11 ; \
	$(INSTALL) -D -m 0555 $(BUILD_DIR_64)/glslbench \
	    $(PROTO_DIR)/usr/bin/glslbench ; \
	$(INSTALL) -D -m 0444 $(COMPONENT_DIR)/files/glslbench.1 \
	    $(PROTO_DIR)/usr/share/man/man1/glslbench.1 ; \
	$(INSTALL) -D -m 0444 $(COMPONENT_DIR)/files/examples/rings.glsl \
	    $(PROTO_DIR)/usr/share/glslbench/examples/rings.glsl ; \
	$(INSTALL) -D -m 0444 $(COMPONENT_DIR)/files/examples/rings.conf \
	    $(PROTO_DIR)/usr/share/glslbench/examples/rings.conf ; \
	$(INSTALL) -D -m 0444 $(COMPONENT_DIR)/files/examples/show.glsl \
	    $(PROTO_DIR)/usr/share/glslbench/examples/show.glsl ;

REQUIRED_PACKAGES += system/library
REQUIRED_PACKAGES += x11/library/libepoxy
REQUIRED_PACKAGES += x11/library/libx11
