#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL)". You may
# only use this file in accordance with the terms of the CDDL.
#
# A full copy of the text of the CDDL should have accompanied this
# source. A copy of the CDDL is also available via the Internet at
# http://www.illumos.org/license/CDDL.
#

#
# Copyright 2026 Ignacio Soriano
#

BUILD_BITS=		64
BUILD_STYLE=		cmake
USE_PARALLEL_BUILD=	yes

include ../../../make-rules/shared-macros.mk

COMPONENT_NAME=		oneTBB
COMPONENT_VERSION=	2022.3.0
COMPONENT_SUMMARY=	oneAPI Threading Building Blocks, a C++ parallel programming library
COMPONENT_PROJECT_URL=	https://github.com/uxlfoundation/oneTBB
COMPONENT_SRC=		$(COMPONENT_NAME)-$(COMPONENT_VERSION)
COMPONENT_ARCHIVE=	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_HASH=	sha256:01598a46c1162c27253a0de0236f520fd8ee8166e9ebb84a4243574f88e6e50a
COMPONENT_ARCHIVE_URL=	$(COMPONENT_PROJECT_URL)/archive/refs/tags/v$(COMPONENT_VERSION).tar.gz
COMPONENT_FMRI=		library/onetbb
COMPONENT_CLASSIFICATION= System/Libraries
COMPONENT_LICENSE=	Apache-2.0
COMPONENT_LICENSE_FILE=	LICENSE.txt

include $(WS_MAKE_RULES)/common.mk

CMAKE_OPTIONS += -DCMAKE_SKIP_RPATH=TRUE
CMAKE_OPTIONS += -DTBB_STRICT=OFF
CMAKE_OPTIONS += -DTBB_EXAMPLES=OFF
CMAKE_OPTIONS += -DTBBMALLOC_BUILD=ON
# The malloc replacement proxy works by symbol interposition on Linux only.
CMAKE_OPTIONS += -DTBBMALLOC_PROXY_BUILD=OFF
CMAKE_OPTIONS += -DTBB_TEST=ON

COMPONENT_TEST_TARGETS = test
# Auto-generated dependencies
REQUIRED_PACKAGES += $(GCC_RUNTIME_PKG)
REQUIRED_PACKAGES += $(GXX_RUNTIME_PKG)
REQUIRED_PACKAGES += system/library
