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

# open-remote-ssh: VSCodium's Remote - SSH extension (jeanp413), patched so
# that it connects to SunOS (illumos, Solaris) hosts (patches/0001).  It runs
# in the VSCodium client, not on OpenIndiana, so this port builds a .vsix on
# the client machine (Linux; the build needs @vscode/vsce-sign and rolldown,
# which have no sunos binaries).  No IPS package: OpenIndiana has no VSCodium
# client yet.  Server side: editor/vscodium-server.  Plan and version table:
# notes/vscode-on-oi.md.
#
#   gmake            fetch, check, unpack, patch, npm ci, vsix
#   gmake check      the platform detection tests (vitest)
#   gmake clean
#
# To move to another version: set VERSION and ARCHIVE_HASH, then rebase
# patches/ (the version table in the notes names the commit of each working
# patch set).

VERSION=	0.6.1
SRC=		open-remote-ssh-$(VERSION)
ARCHIVE=	$(SRC).tar.gz
ARCHIVE_URL=	https://github.com/jeanp413/open-remote-ssh/archive/refs/tags/v$(VERSION).tar.gz
ARCHIVE_HASH=	3066caa804b38ddbb3cba57e6d4c293874ece9f906b37754d779fab0b4ce51ae
VSIX=		$(SRC)/open-remote-ssh-$(VERSION).vsix

PATCHES=	$(sort $(wildcard patches/*.patch))

# Keep npm's cache in the build tree, not in ~/.npm.
NPM_ENV=	npm_config_cache=$(CURDIR)/npm-cache

all: $(VSIX)

$(ARCHIVE):
	curl -fsSL -o $@.part $(ARCHIVE_URL)
	echo "$(ARCHIVE_HASH)  $@.part" | sha256sum -c -
	mv $@.part $@

$(SRC)/.patched: $(ARCHIVE) $(PATCHES)
	rm -rf $(SRC)
	mkdir $(SRC)
	tar xzf $(ARCHIVE) -C $(SRC) --strip-components 1
	for p in $(PATCHES); do patch -d $(SRC) -p1 < $$p || exit 1; done
	touch $@

$(SRC)/.installed: $(SRC)/.patched
	cd $(SRC) && $(NPM_ENV) npm ci --no-audit --no-fund
	touch $@

$(VSIX): $(SRC)/.installed
	cd $(SRC) && $(NPM_ENV) npm run package

check: $(SRC)/.installed
	cd $(SRC) && $(NPM_ENV) npx vitest run test/detect-platform.test.ts

clean:
	rm -rf $(SRC) $(ARCHIVE) $(ARCHIVE).part npm-cache

.PHONY: all check clean
