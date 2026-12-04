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

# moviecat: a private catalog of the video files on your disks (which disk,
# which folder, studio, performers, duplicates across disks), searched from
# the command line or the GTK 4 / libadwaita app "Movie Catalog".  Python
# stdlib + sqlite3 (FTS5 trigram) only; nothing leaves the machine.  Only
# local files (files/), no upstream source, built like apple-media-keys.
# User-level install without IPS: files/install-user.sh.

include ../../../make-rules/shared-macros.mk

COMPONENT_NAME=		moviecat
COMPONENT_VERSION=	1.2
COMPONENT_SUMMARY=	Private catalog of the movies on your disks
COMPONENT_FMRI=		media/moviecat
COMPONENT_CLASSIFICATION=	Applications/Sound and Video
COMPONENT_LICENSE=	CDDL
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license

include $(WS_MAKE_RULES)/prep-download.mk
include $(WS_MAKE_RULES)/justmake.mk
include $(WS_MAKE_RULES)/ips.mk

PATH=$(PATH.gnu)

download::

$(BUILD_DIR)/.prep: Makefile $(COMPONENT_NAME).p5m
	$(MKDIR) -p "$(@D)"
	$(TOUCH) $@

prep::	$(BUILD_DIR)/.prep

clean::
	$(RM) -r $(BUILD_DIR)

clobber:: clean

build:: $(BUILD_DIR)/.prep

install: $(BUILD_DIR)/.prep

# unit tests (synthetic names only): scan safety, disk identity, studio
# aliases, re-release similarity
test: $(BUILD_DIR)/.prep
	/usr/bin/python3.9 $(COMPONENT_DIR)/tests/test_moviecat.py

REQUIRED_PACKAGES += runtime/python-39
REQUIRED_PACKAGES += library/python/pygobject-39
REQUIRED_PACKAGES += library/desktop/gtk4
REQUIRED_PACKAGES += library/desktop/libadwaita
REQUIRED_PACKAGES += desktop/xdg/xdg-utils
