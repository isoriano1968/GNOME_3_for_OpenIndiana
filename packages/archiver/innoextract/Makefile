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
# archiver/innoextract -- unpacks Inno Setup installers (GOG's offline
# installers among them) without running them.  Not in OpenIndiana.
#
# At an upstream commit, not the 1.9 release (2020): GOG's current
# installers are Inno Setup 6.1+ and GOG Galaxy builds, which 1.9 cannot
# read; master has handled them since 2021-2025 (last commit 2025-02-06).
#

BUILD_BITS =		64
BUILD_STYLE =		cmake
USE_PARALLEL_BUILD =	yes

include ../../../make-rules/shared-macros.mk

INNOEXTRACT_COMMIT =	6e9e34ed0876014fdb46e684103ef8c3605e382e

COMPONENT_NAME =	innoextract
# VERSION says 1.10-dev: 1.9 plus master up to 2025-02-06
COMPONENT_VERSION =	1.9.20250206
COMPONENT_REVISION =	1
COMPONENT_SUMMARY =	innoextract - unpack installers made with Inno Setup
COMPONENT_PROJECT_URL =	https://constexpr.org/innoextract/
COMPONENT_FMRI =	archiver/innoextract
COMPONENT_CLASSIFICATION = Applications/System Utilities
COMPONENT_SRC =		innoextract-$(INNOEXTRACT_COMMIT)
COMPONENT_ARCHIVE =	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_URL =	https://github.com/dscharrer/innoextract/archive/$(INNOEXTRACT_COMMIT).tar.gz
COMPONENT_ARCHIVE_HASH = sha256:4d885b27e452dcb137a9d97736b19478447f172bcfed1aa98d80138e9a4c08ae
COMPONENT_LICENSE =	Zlib
COMPONENT_LICENSE_FILE = innoextract.license

include $(WS_MAKE_RULES)/common.mk

PATH =			$(PATH.gnu)

# liblzma, zlib, bzip2 from the system, shared.  Boost statically, from
# developer/boost's archives (upstream links its own release builds that
# way): OpenIndiana's shared Boost runtime, library/boost-1920, needs a newer
# osnet than the build VM's (2026.0.0.23346 > 23344), and innoextract uses
# only a little of Boost.
CMAKE_OPTIONS +=	-DUSE_STATIC_LIBS=OFF
CMAKE_OPTIONS +=	-DBoost_USE_STATIC_LIBS=ON

TEST_TARGET =		$(NO_TESTS)

# Build dependencies
REQUIRED_PACKAGES += developer/boost

# Auto-generated dependencies
REQUIRED_PACKAGES += $(GCC_RUNTIME_PKG)
REQUIRED_PACKAGES += $(GXX_RUNTIME_PKG)
REQUIRED_PACKAGES += compress/bzip2
REQUIRED_PACKAGES += compress/xz
REQUIRED_PACKAGES += library/zlib
REQUIRED_PACKAGES += system/library
REQUIRED_PACKAGES += system/library/math
