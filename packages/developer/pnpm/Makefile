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

BUILD_STYLE = cargo

include ../../../make-rules/shared-macros.mk

COMPONENT_NAME =		pnpm
COMPONENT_VERSION =		12.16.0
COMPONENT_SUMMARY =		pnpm - fast, disk space efficient package manager for Node.js
COMPONENT_DESCRIPTION =		pnpm installs Node.js packages from a content-addressable store. Since version 12 it is a native Rust program; VS Code and other projects pin it as their package manager.
COMPONENT_PROJECT_URL =		https://pnpm.io/
COMPONENT_SRC =			$(COMPONENT_NAME)-$(COMPONENT_VERSION)
COMPONENT_ARCHIVE =		$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_URL =		https://github.com/pnpm/pnpm/archive/refs/tags/v$(COMPONENT_VERSION).tar.gz
COMPONENT_ARCHIVE_HASH =	sha256:65508adc7022933ecc52af8c33d49ca019fc8f30e757feb8beaf61a4813e8cb9
COMPONENT_FMRI =		developer/pnpm
COMPONENT_CLASSIFICATION =	Development/Other Languages
COMPONENT_LICENSE =		MIT
COMPONENT_LICENSE_FILE =	LICENSE

# The npm package of the same release: its dist/ holds the node-gyp that pnpm
# runs for native modules. The binary finds it in dist/node-gyp-bin beside
# itself (pnpm/crates/executor/src/bundled_node_gyp.rs).
COMPONENT_SRC_1 =		package
COMPONENT_ARCHIVE_1 =		$(COMPONENT_NAME)-$(COMPONENT_VERSION).tgz
COMPONENT_ARCHIVE_URL_1 =	https://registry.npmjs.org/pnpm/-/$(COMPONENT_ARCHIVE_1)
COMPONENT_ARCHIVE_HASH_1 =	sha256:27711dcf64784549d4d617fcc114062e25c2b5d49d5ee53fede8895541967670

# The test suite needs the npm registry mock and network access.
TEST_TARGET = $(NO_TESTS)

include $(WS_MAKE_RULES)/common.mk

PNPM_LIBDIR = $(USRLIBDIR)/pnpm

# The workspace root is virtual; the pnpm binary is the pnpm-cli crate.
COMPONENT_BUILD_ARGS += --locked -p pnpm-cli --bin pnpm
# cargo.mk installs into /usr; pnpm goes to /usr/lib/pnpm, next to the dist/
# directory (the bundled node-gyp) it looks for beside its own binary.
COMPONENT_INSTALL_ARGS := $(filter-out --path . --root $(PROTOUSRDIR),$(COMPONENT_INSTALL_ARGS))
COMPONENT_INSTALL_ARGS += --path pnpm/crates/cli --bin pnpm
COMPONENT_INSTALL_ARGS += --root $(PROTO_DIR)$(PNPM_LIBDIR)

COMPONENT_POST_INSTALL_ACTION += \
	$(MV) $(PROTO_DIR)$(PNPM_LIBDIR)/bin/pnpm $(PROTO_DIR)$(PNPM_LIBDIR)/pnpm && \
	$(RM) -r $(PROTO_DIR)$(PNPM_LIBDIR)/bin && \
	$(RM) -r $(PROTO_DIR)$(PNPM_LIBDIR)/dist && \
	$(CP) -rp $(SOURCE_DIR_1)/dist $(PROTO_DIR)$(PNPM_LIBDIR)/dist && \
	$(MKDIR) $(PROTOUSRBINDIR) && \
	$(RM) $(PROTOUSRBINDIR)/pnpm && \
	$(SYMLINK) ../lib/pnpm/pnpm $(PROTOUSRBINDIR)/pnpm ;

# Auto-generated dependencies
REQUIRED_PACKAGES += $(GCC_RUNTIME_PKG)
REQUIRED_PACKAGES += SUNWcs
REQUIRED_PACKAGES += shell/ksh93
REQUIRED_PACKAGES += system/library
REQUIRED_PACKAGES += system/library/math
