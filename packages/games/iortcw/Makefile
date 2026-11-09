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
# games/iortcw -- the iortcw engines for Return to Castle Wolfenstein,
# single player (SP) and multiplayer (MP, with its dedicated server), 64-bit,
# at the commit amix-userland's games/iortcw pins (without its AMIX
# patches).  The Solaris project ports the same commit (~/Sources/Solaris
# components/games/iortcw); keep the two in step.
#
# SP/ and MP/ are two trees with a GNU make Makefile each; both are built
# and installed into /usr/lib/iortcw (the file names do not overlap).  The
# game data is not part of this package: see files/iortcw.sh.
#

BUILD_BITS =		64
BUILD_STYLE =		justmake
USE_PARALLEL_BUILD =	yes

include ../../../make-rules/shared-macros.mk

IORTCW_COMMIT =		438e7d413b5f7277187c35b032eb0ef9093ae778

COMPONENT_NAME =	iortcw
# upstream calls it 1.51d; the commit is from 2024-05-26
COMPONENT_VERSION =	1.51.20240526
COMPONENT_REVISION =	2
COMPONENT_SUMMARY =	iortcw, the engines of Return to Castle Wolfenstein SP and MP (game data not included)
COMPONENT_PROJECT_URL =	https://github.com/iortcw/iortcw
COMPONENT_FMRI =	games/iortcw
COMPONENT_CLASSIFICATION = Applications/Games
COMPONENT_SRC =		iortcw-$(IORTCW_COMMIT)
COMPONENT_ARCHIVE =	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_URL =	https://github.com/iortcw/iortcw/archive/$(IORTCW_COMMIT).tar.gz
COMPONENT_ARCHIVE_HASH = sha256:e13b6e777f60163b2e0dbfd23be23606f7f3b933dcf0440b67d6457d7dc4d024
COMPONENT_LICENSE =	GPLv3 with additional terms
COMPONENT_LICENSE_FILE = iortcw.license

include $(WS_MAKE_RULES)/common.mk

PATH =			$(PATH.gnu)

RTCW_LIBDIR =		$(USRLIBDIR)/iortcw

# The system's libraries, not the copies in code/; curl and OpenAL are
# dlopen()ed.  The Opus codec needs opusfile, which OpenIndiana does not
# ship (VoIP uses libopus alone: patches/0002).  USE_XDG: the user's data
# and settings in ~/.local/share/iortcw, as ioquake3 does.
RTCW_ARGS =		USE_INTERNAL_LIBS=0 USE_LOCAL_HEADERS=0
RTCW_ARGS +=		USE_CODEC_OPUS=0 USE_CURL=1 USE_FREETYPE=1 USE_XDG=1
RTCW_ARGS +=		CC="$(CC)" CXX="$(CXX)" V=1
# the package's own strip and debug handling, not install -s
RTCW_ARGS +=		NO_STRIP=1

COMPONENT_BUILD_ACTION = \
	for d in SP MP; do \
		$(ENV) $(COMPONENT_BUILD_ENV) $(GMAKE) -C $(@D)/$$d \
			$(COMPONENT_BUILD_GMAKE_ARGS) $(RTCW_ARGS) release || exit 1; \
	done

COMPONENT_INSTALL_ACTION = \
	$(INSTALL) -d $(PROTO_DIR)$(RTCW_LIBDIR) ; \
	for d in SP MP; do \
		$(ENV) $(COMPONENT_INSTALL_ENV) $(GMAKE) -C $(@D)/$$d \
			$(RTCW_ARGS) COPYDIR=$(PROTO_DIR)$(RTCW_LIBDIR) \
			copyfiles || exit 1; \
	done

# The wrapper in /usr/bin (iortcw-sp, -mp, -ded are links to it) and the
# GNOME app grid entries with their icons.
COMPONENT_POST_INSTALL_ACTION += \
	$(INSTALL) -d $(PROTO_DIR)$(USRBINDIR) \
		$(PROTO_DIR)$(USRSHAREDIR)/applications \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/scalable/apps \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/512x512/apps \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/128x128/apps ; \
	$(INSTALL) -m 0555 $(COMPONENT_DIR)/files/iortcw.sh \
		$(PROTO_DIR)$(USRBINDIR)/iortcw ; \
	$(INSTALL) -m 0444 $(COMPONENT_DIR)/files/iortcw-sp.desktop \
		$(COMPONENT_DIR)/files/iortcw-mp.desktop \
		$(PROTO_DIR)$(USRSHAREDIR)/applications/ ; \
	$(INSTALL) -m 0444 $(SOURCE_DIR)/SP/misc/iortcw.svg \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/scalable/apps/iortcw.svg ; \
	$(INSTALL) -m 0444 $(SOURCE_DIR)/SP/misc/wolf512.png \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/512x512/apps/iortcw.png ; \
	$(INSTALL) -m 0444 $(SOURCE_DIR)/MP/misc/wolf128.png \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/128x128/apps/iortcw.png

# The engines dlopen() their renderers (GetRefAPI) and game modules
# (vmMain): fail the build unless those are GLOBAL, as they were not before
# patches/0005 (ioquake3: Q_EXPORT empty for gcc on SunOS).
EXPORT_CHECK = \
	set -e; for f in $(PROTO_DIR)$(RTCW_LIBDIR)/renderer_*.so; do \
		/usr/bin/elfdump -s $$f | /usr/gnu/bin/grep -Eq "FUNC +GLOB .* GetRefAPI$$" || \
			{ echo "$$f: GetRefAPI not exported" >&2; exit 1; }; done; \
	for f in $(PROTO_DIR)$(RTCW_LIBDIR)/main/*.so; do \
		/usr/bin/elfdump -s $$f | /usr/gnu/bin/grep -Eq "FUNC +GLOB .* vmMain$$" || \
			{ echo "$$f: vmMain not exported" >&2; exit 1; }; done
COMPONENT_POST_INSTALL_ACTION += ; $(EXPORT_CHECK)

TEST_TARGET =		$(NO_TESTS)

# Auto-generated dependencies
REQUIRED_PACKAGES += $(GCC_RUNTIME_PKG)
REQUIRED_PACKAGES += $(GXX_RUNTIME_PKG)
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
