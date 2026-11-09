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
# emulators/fs-uae-launcher -- the FS-UAE Launcher (Python 3, PyQt5), next
# to oi-userland's encumbered/fs-uae (emulators/fs-uae), the emulator it
# drives.  The Solaris project ports the same version (~/Sources/Solaris);
# keep the two in step.
#
# Pure Python.  Upstream's own Makefile does the work: "mo" builds the
# message catalogs, "install" runs setup.py (distutils) into
# $(prefix)/share/fs-uae-launcher and links $(prefix)/bin/fs-uae-launcher to
# it.  It calls python3, which is 3.9 on OpenIndiana -- the only Python with
# PyQt5 here (library/python/pyqt5-39), so the launcher is a 3.9 package.
#

BUILD_BITS =		NO_ARCH
BUILD_STYLE =		justmake

include ../../../make-rules/shared-macros.mk

COMPONENT_NAME =	fs-uae-launcher
COMPONENT_VERSION =	3.1.70
COMPONENT_REVISION =	1
COMPONENT_SUMMARY =	FS-UAE Launcher, the configuration front end of FS-UAE
COMPONENT_PROJECT_URL =	https://fs-uae.net/
COMPONENT_FMRI =	emulators/fs-uae-launcher
COMPONENT_CLASSIFICATION = Applications/System Utilities
COMPONENT_SRC =		$(COMPONENT_NAME)-$(COMPONENT_VERSION)
COMPONENT_ARCHIVE =	$(COMPONENT_SRC).tar.xz
COMPONENT_ARCHIVE_URL =	https://fs-uae.net/files/FS-UAE-Launcher/Stable/$(COMPONENT_VERSION)/$(COMPONENT_ARCHIVE)
COMPONENT_ARCHIVE_HASH = sha256:caf27cb1ae38575dd211427a0bd4a04be3766451f9fb6d134cbd88098f40dfa7
COMPONENT_LICENSE =	GPLv2
COMPONENT_LICENSE_FILE = fs-uae-launcher.license

include $(WS_MAKE_RULES)/encumbered.mk
include $(WS_MAKE_RULES)/common.mk

PATH =			$(PATH.gnu)

# A real copy of the source tree, not cloney's symlink farm: upstream's
# install-data does "cp -a share/*", which would deliver the symlinks.
CLONEY_MODE =		copy

# Upstream's Makefile: "mo" to build, "install" with DESTDIR and prefix.
COMPONENT_BUILD_TARGETS = mo
COMPONENT_INSTALL_TARGETS = install
COMPONENT_INSTALL_ARGS += prefix=$(USRDIR)

# setup.py writes "#!/usr/bin/python3" into the launcher script; pkgdepend
# refuses an executable Python script that names no version, and the
# package is a Python 3.9 one (PyQt5 exists only for 3.9 here).
COMPONENT_POST_INSTALL_ACTION += \
	$(GSED) -i '1s|^\#!/usr/bin/python3$$|\#!/usr/bin/python3.9|' \
		$(PROTO_DIR)$(USRSHAREDIR)/fs-uae-launcher/fs-uae-launcher

TEST_TARGET =		$(NO_TESTS)

# PyQt5 and requests are needed only at run time; the manifest names them
# with explicit depend actions (requests-39 is not needed to build, so it is
# not listed here, where prep would install it).
REQUIRED_PACKAGES += library/python/pyqt5-39
REQUIRED_PACKAGES += runtime/python-39
REQUIRED_PACKAGES += text/gnu-gettext
