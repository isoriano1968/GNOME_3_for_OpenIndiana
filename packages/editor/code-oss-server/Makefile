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

BUILD_BITS =		64
BUILD_STYLE =		justmake

include ../../../make-rules/shared-macros.mk

COMPONENT_NAME =	code-oss-server
COMPONENT_VERSION =	1.146.0
COMPONENT_SUMMARY =	Code - OSS server: the VS Code editor, served to a web browser
COMPONENT_DESCRIPTION =	The server part of Code - OSS (the open source build of Visual Studio Code), built as the reh-web target. It runs on Node.js and serves the full editor to a browser; it also hosts remote clients.
COMPONENT_PROJECT_URL =	https://github.com/microsoft/vscode
COMPONENT_SRC =		vscode-$(COMPONENT_VERSION)
COMPONENT_ARCHIVE =	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_URL =	https://github.com/microsoft/vscode/archive/refs/tags/$(COMPONENT_VERSION).tar.gz
COMPONENT_ARCHIVE_HASH = sha256:7a2fadb7ba458eaac03da1be1d70aa70903fa9377f7f3a367facef3e237c1bb0
COMPONENT_FMRI =	editor/code-oss-server
COMPONENT_CLASSIFICATION = Development/Integrated Development Environments
COMPONENT_LICENSE =	MIT
COMPONENT_LICENSE_FILE = LICENSE.txt

# The commit of the tag: the build stamps it into product.json, and remote
# clients must match it. A release tarball has no .git to read it from.
VSCODE_COMMIT =		69047191fc427f2f92828279aae1d90d8eeda7ab

NODE_VERSION =		24
NODE_DIR =		$(USRDIR)/node/$(NODE_VERSION)
PNPM =			$(USRBINDIR)/pnpm

# The build runs in a copy of the source: pnpm writes node_modules into it.
CLONEY_MODE =		copy

TEST_TARGET =		$(NO_TESTS)

include $(WS_MAKE_RULES)/common.mk

# pnpm install fetches the npm packages at build time, pinned by sha512 in
# pnpm-lock.yaml (as make-rules/cargo-vendor.mk fetches crates). The native
# modules are built from source with gcc against the Node.js headers.
VSCODE_BUILD_ENV =	PATH=$(NODE_DIR)/bin:$(USRBINDIR):$(GNUBIN)
VSCODE_BUILD_ENV +=	CC=$(CC) CXX=$(CXX) MAKE=$(GMAKE) PYTHON=$(PYTHON)
# pnpm 12 reads pnpm_config_* (not npm_config_*); keep its store and cache in
# the build directory instead of ~/.local/share/pnpm and ~/.cache/pnpm.
VSCODE_BUILD_ENV +=	pnpm_config_store_dir=$(BUILD_DIR)/pnpm-store
VSCODE_BUILD_ENV +=	pnpm_config_cache_dir=$(BUILD_DIR)/pnpm-cache
VSCODE_BUILD_ENV +=	npm_config_cache=$(BUILD_DIR)/npm-cache
VSCODE_BUILD_ENV +=	ELECTRON_SKIP_BINARY_DOWNLOAD=1
VSCODE_BUILD_ENV +=	PLAYWRIGHT_SKIP_BROWSER_DOWNLOAD=1
VSCODE_BUILD_ENV +=	VSCODE_SKIP_PRELAUNCH=1
VSCODE_BUILD_ENV +=	BUILD_SOURCEVERSION=$(VSCODE_COMMIT)

COMPONENT_PRE_BUILD_ACTION += \
	( cd $(@D) && $(ENV) $(VSCODE_BUILD_ENV) $(PNPM) install --frozen-lockfile ) ;

COMPONENT_BUILD_ENV +=	$(VSCODE_BUILD_ENV)
COMPONENT_BUILD_CMD =	$(PNPM)
COMPONENT_BUILD_ARGS =	run gulp vscode-reh-web-sunos-x64-min
COMPONENT_BUILD_TARGETS =

# The build writes the server next to the source tree.
SERVER_BUILD =		$(BUILD_DIR)/vscode-reh-web-sunos-x64
SERVER_DIR =		$(USRLIBDIR)/$(COMPONENT_NAME)

# The bin scripts run $$ROOT/node: link it to the system's Node.js, and give
# @vscode/ripgrep-universal the system's rg (it ships no illumos binary).
COMPONENT_INSTALL_ACTION = \
	$(RM) -r $(PROTO_DIR)$(SERVER_DIR) && \
	$(MKDIR) $(PROTO_DIR)$(USRLIBDIR) && \
	$(CP) -rp $(SERVER_BUILD) $(PROTO_DIR)$(SERVER_DIR) && \
	$(RM) -r $(PROTO_DIR)$(SERVER_DIR)/node_modules/@vscode/sandbox-runtime/vendor/seccomp && \
	$(RM) $(PROTO_DIR)$(SERVER_DIR)/extensions/ms-vscode.js-debug/src/win32-*.node && \
	$(FIND) $(PROTO_DIR)$(SERVER_DIR)/node_modules -path '*/build/Release/obj.target' -prune -exec $(RM) -r {} + && \
	$(SYMLINK) ../../node/$(NODE_VERSION)/bin/node $(PROTO_DIR)$(SERVER_DIR)/node && \
	$(MKDIR) $(PROTO_DIR)$(SERVER_DIR)/node_modules/@vscode/ripgrep-universal/bin/sunos-x64 && \
	$(SYMLINK) ../../../../../../../bin/rg $(PROTO_DIR)$(SERVER_DIR)/node_modules/@vscode/ripgrep-universal/bin/sunos-x64/rg && \
	$(MKDIR) $(PROTO_DIR)$(USRBINDIR) && \
	$(RM) $(PROTO_DIR)$(USRBINDIR)/code-server-oss && \
	$(SYMLINK) ../lib/$(COMPONENT_NAME)/bin/code-server-oss $(PROTO_DIR)$(USRBINDIR)/code-server-oss ;

# Auto-generated dependencies
REQUIRED_PACKAGES += $(GCC_RUNTIME_PKG)
REQUIRED_PACKAGES += $(GXX_RUNTIME_PKG)
REQUIRED_PACKAGES += SUNWcs
REQUIRED_PACKAGES += runtime/nodejs-24
REQUIRED_PACKAGES += service/security/kerberos-5
REQUIRED_PACKAGES += shell/bash
REQUIRED_PACKAGES += shell/ksh93
REQUIRED_PACKAGES += system/library
REQUIRED_PACKAGES += system/library/math
REQUIRED_PACKAGES += system/library/security/gss
REQUIRED_PACKAGES += text/ripgrep
