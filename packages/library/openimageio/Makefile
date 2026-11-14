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

COMPONENT_NAME=		OpenImageIO
COMPONENT_VERSION=	3.1.13.1
COMPONENT_REVISION=	2
COMPONENT_SUMMARY=	Library and tools for reading, writing and processing images for VFX and animation
COMPONENT_PROJECT_URL=	https://github.com/AcademySoftwareFoundation/OpenImageIO
COMPONENT_SRC=		$(COMPONENT_NAME)-$(COMPONENT_VERSION)
COMPONENT_ARCHIVE=	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_HASH=	sha256:0fc59b8e2708ded02d3793b8f3331f037ed49bfcde38158f05ac0e876ebb85b7
COMPONENT_ARCHIVE_URL=	$(COMPONENT_PROJECT_URL)/archive/refs/tags/v$(COMPONENT_VERSION).tar.gz
COMPONENT_FMRI=		library/openimageio
COMPONENT_CLASSIFICATION= System/Libraries
COMPONENT_LICENSE=	Apache-2.0
COMPONENT_LICENSE_FILE=	LICENSE.md

include $(WS_MAKE_RULES)/common.mk

CMAKE_OPTIONS += -DCMAKE_SKIP_RPATH=TRUE
CMAKE_OPTIONS += -DCMAKE_CXX_STANDARD=17
# Use only the packaged libraries, never download or build missing ones.
CMAKE_OPTIONS += -DOpenImageIO_BUILD_MISSING_DEPS=none
CMAKE_OPTIONS += -DOIIO_BUILD_TESTS=OFF
CMAKE_OPTIONS += -DOIIO_DOWNLOAD_MISSING_TESTDATA=OFF
CMAKE_OPTIONS += -DUSE_EXTERNAL_PUGIXML=ON
CMAKE_OPTIONS += -DUSE_PYTHON=OFF
CMAKE_OPTIONS += -DUSE_QT=OFF
CMAKE_OPTIONS += -DSTOP_ON_WARNING=OFF
CMAKE_OPTIONS += -DINSTALL_DOCS=OFF

# Auto-generated dependencies
REQUIRED_PACKAGES += $(GCC_RUNTIME_PKG)
REQUIRED_PACKAGES += $(GXX_RUNTIME_PKG)
REQUIRED_PACKAGES += $(JPEG_IMPLEM_PKG)
REQUIRED_PACKAGES += image/library/libpng16
REQUIRED_PACKAGES += image/library/libraw
REQUIRED_PACKAGES += image/library/libtiff
REQUIRED_PACKAGES += image/library/openjpeg
REQUIRED_PACKAGES += library/giflib
REQUIRED_PACKAGES += library/onetbb
REQUIRED_PACKAGES += library/opencolorio
REQUIRED_PACKAGES += library/openexr
REQUIRED_PACKAGES += library/openjph
REQUIRED_PACKAGES += library/pugixml
REQUIRED_PACKAGES += library/zlib
REQUIRED_PACKAGES += system/library
REQUIRED_PACKAGES += system/library/freetype-2
REQUIRED_PACKAGES += system/library/math
# Build only (header-only or headers used by the public API)
REQUIRED_PACKAGES += developer/fmt
REQUIRED_PACKAGES += library/c++/robin-map
REQUIRED_PACKAGES += library/imath
