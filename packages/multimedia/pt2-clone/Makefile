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
# audio/pt2-clone -- 8bitbubsy's ProTracker 2.3D clone (SDL 2), 64-bit, at
# the commit amix-userland's audio/pt2-clone pins (without its AMIX and
# sdl2-amix patches).  The Solaris project ports the same commit
# (~/Sources/Solaris components/multimedia/pt2-clone); keep the two in step.
#
# Sound goes through SDL 2's audio (PulseAudio, or SunAudio /dev/audio when
# no PulseAudio server runs).  pt2-clone has no MIDI.
#

BUILD_BITS =		64
BUILD_STYLE =		cmake
USE_PARALLEL_BUILD =	yes

include ../../../make-rules/shared-macros.mk

PT2_COMMIT =		18954f23c3d0ebd8583e61b65fe4507ae8aff4bd

COMPONENT_NAME =	pt2-clone
# upstream calls it 1.92; the commit is from 2026-09-17
COMPONENT_VERSION =	1.92.20260917
COMPONENT_SUMMARY =	ProTracker 2 clone, an Amiga MOD music tracker
COMPONENT_PROJECT_URL =	https://16-bits.org/pt2.php
COMPONENT_FMRI =	audio/pt2-clone
COMPONENT_CLASSIFICATION = Applications/Sound and Video
COMPONENT_SRC =		$(COMPONENT_NAME)-$(PT2_COMMIT)
COMPONENT_ARCHIVE =	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_URL =	https://github.com/8bitbubsy/pt2-clone/archive/$(PT2_COMMIT).tar.gz
COMPONENT_ARCHIVE_HASH = sha256:da236c2ae600684351d86f186242e3b4eebf421badaaa68eee884efe7f523b23
COMPONENT_LICENSE =	BSD-3-Clause
COMPONENT_LICENSE_FILE = pt2-clone.license

include $(WS_MAKE_RULES)/common.mk

PATH =			$(PATH.gnu)

# The executable goes to /usr/lib/pt2-clone; /usr/bin/pt2-clone is the
# wrapper (files/pt2-clone.sh) that gives a new user the default
# protracker.ini.  Upstream installs to <prefix>/bin (hard-coded, not
# CMAKE_INSTALL_BINDIR): moved up one level below.
CMAKE_PREFIX =		$(USRLIBDIR)/pt2-clone
# Release: upstream's own build (make-linux.sh) uses -DNDEBUG.
CMAKE_OPTIONS +=	-DCMAKE_BUILD_TYPE=Release
# SDL2's CMake files are in /usr/lib/amd64/cmake, where find_package does
# not look on its own.
CMAKE_OPTIONS +=	-DSDL2_DIR=$(USRLIBDIR64)/cmake/SDL2

# The wrapper, the default configuration, upstream's help texts, the GNOME
# app grid entry and its icon.
PT2_FDO =		$(SOURCE_DIR)/release/other/Freedesktop.org Resources
COMPONENT_POST_INSTALL_ACTION += \
	$(MV) $(PROTO_DIR)$(CMAKE_PREFIX)/bin/pt2-clone \
		$(PROTO_DIR)$(CMAKE_PREFIX)/pt2-clone ; \
	/usr/bin/rmdir $(PROTO_DIR)$(CMAKE_PREFIX)/bin ; \
	$(INSTALL) -d $(PROTO_DIR)$(USRBINDIR) \
		$(PROTO_DIR)$(USRSHAREDIR)/pt2-clone \
		$(PROTO_DIR)$(USRSHAREDIR)/doc/pt2-clone \
		$(PROTO_DIR)$(USRSHAREDIR)/applications \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/512x512/apps ; \
	$(INSTALL) -m 0555 $(COMPONENT_DIR)/files/pt2-clone.sh \
		$(PROTO_DIR)$(USRBINDIR)/pt2-clone ; \
	$(INSTALL) -m 0444 $(SOURCE_DIR)/release/other/protracker.ini \
		$(PROTO_DIR)$(USRSHAREDIR)/pt2-clone/protracker.ini ; \
	for f in help.txt keybindings.txt effects.txt ; do \
		$(INSTALL) -m 0444 $(SOURCE_DIR)/release/$$f \
			$(PROTO_DIR)$(USRSHAREDIR)/doc/pt2-clone/$$f ; \
	done ; \
	$(INSTALL) -m 0444 $(COMPONENT_DIR)/files/pt2-clone.desktop \
		$(PROTO_DIR)$(USRSHAREDIR)/applications/pt2-clone.desktop ; \
	$(INSTALL) -m 0444 "$(PT2_FDO)/ProTracker 2 clone.png" \
		$(PROTO_DIR)$(USRSHAREDIR)/icons/hicolor/512x512/apps/pt2-clone.png

TEST_TARGET =		$(NO_TESTS)

# Auto-generated dependencies
REQUIRED_PACKAGES += library/sdl2
REQUIRED_PACKAGES += shell/ksh93
REQUIRED_PACKAGES += system/library
REQUIRED_PACKAGES += system/library/math
