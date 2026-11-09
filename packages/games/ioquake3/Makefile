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
# games/ioquake3 -- the ioquake3 engine for Quake III Arena (and Team
# Arena), 64-bit, at the commit amix-userland's games/ioquake3 pins (without
# its AMIX patches).  The Solaris project ports the same commit
# (~/Sources/Solaris components/games/ioquake3); keep the two in step.
#
# The game data is not part of this package: the wrapper /usr/bin/ioquake3
# looks for the user's own pak files (see files/ioquake3.sh).
#

BUILD_BITS =		64
BUILD_STYLE =		cmake
USE_PARALLEL_BUILD =	yes

include ../../../make-rules/shared-macros.mk

IOQ3_COMMIT =		87a99d18206e878a20289f05ac3c16005dcae5c3

COMPONENT_NAME =	ioquake3
# upstream calls it 1.36; the commit is from 2026-10-12
COMPONENT_VERSION =	1.36.20261012
COMPONENT_REVISION =	3
COMPONENT_SUMMARY =	ioquake3, the engine of Quake III Arena (game data not included)
COMPONENT_PROJECT_URL =	https://ioquake3.org/
COMPONENT_FMRI =	games/ioquake3
COMPONENT_CLASSIFICATION = Applications/Games
COMPONENT_SRC =		ioq3-$(IOQ3_COMMIT)
COMPONENT_ARCHIVE =	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_URL =	https://github.com/ioquake/ioq3/archive/$(IOQ3_COMMIT).tar.gz
COMPONENT_ARCHIVE_HASH = sha256:8c0c2cdc2326a5f303afe09914b445609780f1ff9337fab5224afc33607bf720
COMPONENT_LICENSE =	GPLv2
COMPONENT_LICENSE_FILE = ioquake3.license

include $(WS_MAKE_RULES)/common.mk

PATH =			$(PATH.gnu)

# Everything in one directory, as upstream installs it (the engine finds
# its renderers and game modules next to itself): /usr/lib/ioquake3.
CMAKE_PREFIX =		$(USRLIBDIR)/ioquake3

# The system's libraries, not the copies in code/thirdparty.
CMAKE_OPTIONS +=	-DUSE_INTERNAL_LIBS=OFF
# SDL2's CMake files are in /usr/lib/amd64/cmake, where find_package does
# not look on its own.
CMAKE_OPTIONS +=	-DSDL2_DIR=$(USRLIBDIR64)/cmake/SDL2
# The Opus codec needs opusfile, which OpenIndiana does not ship; no retail
# data uses .opus.  VoIP uses libopus alone (patches/0002).
CMAKE_OPTIONS +=	-DUSE_CODEC_OPUS=OFF
CMAKE_OPTIONS +=	-DUSE_FREETYPE=ON
CMAKE_OPTIONS +=	-DPRODUCT_VERSION=1.36_g$(shell echo $(IOQ3_COMMIT) | cut -c1-7)

# The wrapper in /usr/bin, the GNOME app grid entry with its icons, and
# upstream's AppStream metadata.
COMPONENT_POST_INSTALL_ACTION += \
	$(INSTALL) -d $(PROTO_DIR)$(USRBINDIR) \
		$(PROTO_DIR)$(USRSHAREDIR)/applications \
		$(PROTO_DIR)$(USRSHAREDIR)/metainfo \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/scalable/apps \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/256x256/apps \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/32x32/apps ; \
	$(INSTALL) -m 0555 $(COMPONENT_DIR)/files/ioquake3.sh \
		$(PROTO_DIR)$(USRBINDIR)/ioquake3 ; \
	$(INSTALL) -m 0444 $(COMPONENT_DIR)/files/ioquake3.desktop \
		$(PROTO_DIR)$(USRSHAREDIR)/applications/ioquake3.desktop ; \
	$(INSTALL) -m 0444 $(SOURCE_DIR)/misc/linux/org.ioquake3.ioquake3.metainfo.xml \
		$(PROTO_DIR)$(USRSHAREDIR)/metainfo/org.ioquake3.ioquake3.metainfo.xml ; \
	$(INSTALL) -m 0444 $(SOURCE_DIR)/misc/quake3.svg \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/scalable/apps/ioquake3.svg ; \
	$(INSTALL) -m 0444 $(SOURCE_DIR)/misc/linux/quake3-tango.png \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/256x256/apps/ioquake3.png ; \
	$(INSTALL) -m 0444 $(SOURCE_DIR)/misc/quake3.png \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/32x32/apps/ioquake3.png

# The engines dlopen() their renderers (GetRefAPI) and game modules
# (vmMain): fail the build unless those are GLOBAL, as they were not before
# patches/0005 (ioquake3: Q_EXPORT empty for gcc on SunOS).
EXPORT_CHECK = \
	set -e; for f in $(PROTO_DIR)$(CMAKE_PREFIX)/renderer_*.so; do \
		/usr/bin/elfdump -s $$f | /usr/gnu/bin/grep -Eq "FUNC +GLOB .* GetRefAPI$$" || \
			{ echo "$$f: GetRefAPI not exported" >&2; exit 1; }; done; \
	for f in $(PROTO_DIR)$(CMAKE_PREFIX)/*/*.so; do \
		/usr/bin/elfdump -s $$f | /usr/gnu/bin/grep -Eq "FUNC +GLOB .* vmMain$$" || \
			{ echo "$$f: vmMain not exported" >&2; exit 1; }; done
COMPONENT_POST_INSTALL_ACTION += ; $(EXPORT_CHECK)

TEST_TARGET =		$(NO_TESTS)

# Auto-generated dependencies
REQUIRED_PACKAGES += $(JPEG_IMPLEM_PKG)
REQUIRED_PACKAGES += library/audio/openal
REQUIRED_PACKAGES += library/libvorbis
REQUIRED_PACKAGES += library/opus
REQUIRED_PACKAGES += library/sdl2
REQUIRED_PACKAGES += library/zlib
REQUIRED_PACKAGES += shell/ksh93
REQUIRED_PACKAGES += system/library
REQUIRED_PACKAGES += system/library/freetype-2
REQUIRED_PACKAGES += system/library/math
REQUIRED_PACKAGES += web/curl
