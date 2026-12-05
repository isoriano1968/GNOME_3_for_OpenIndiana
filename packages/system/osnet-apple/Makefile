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

# osnet-apple: the OS packages of OpenIndiana's osnet build (OSNET_VERSION)
# that carry our Apple fixes, rebuilt as a whole from the illumos-gate commit
# of that build (GATE_COMMIT) plus patches/, and republished under their own
# names at OSNET_VERSION.APPLE_REV, one above OI's, for the OI-Apple
# installer, the updater and the Macs
# (notes/oi-apple-installer-eval.md, option a):
#
#   driver/usb                         0001 0002  hubd: root pool on USB
#                                      0017       usbkbm: LED output report
#                                                 with its report id (T2
#                                                 Macs' Caps Lock LED)
#                                      0018       hid: HIDIOCGRDESC, the
#                                                 report descriptor for
#                                                 userland (USB joysticks:
#                                                 libusbhid, SDL, VICE)
#                                      0020       hid: polls with the
#                                                 endpoint packet size and
#                                                 again after transfer errors
#                                      0021       xhci: address a device
#                                                 again after its port was
#                                                 reset (reconnects, cfgadm
#                                                 configure, usb_reset)
#   system/header/header-usb           0018       <sys/usb/clients/hid/hid.h>
#                                                 with HIDIOCGRDESC
#   driver/audio                       0019       audio: OSS SETFRAGMENT and
#                                                 POLICY size the stream's
#                                                 buffer (PulseAudio's
#                                                 module-oss latency)
#   system/kernel/platform             0003       console on the GPU that owns
#                                                 the UEFI framebuffer (unix,
#                                                 consconfig_dacf, gfx_private)
#                                      0004       AP-start reports (unix)
#                                      0005       boot_fb: fonts up to 32x64
#                                      0014       pciehpc: slot with a stuck
#                                                 power fault detector (misc/pcie,
#                                                 Mac Pro 2013 second GPU)
#   system/boot/loader                 0006       loadfont of a known size
#   SUNWcs                             0007       installboot: ESP on 4Kn disks
#                                      0016       installboot: with several
#                                                 ESPs (Mac multi-boot) only
#                                                 the one nearest the pool;
#                                                 -n writes nothing
#   system/extended-system-utilities   0008       mkfs pcfs: FAT16 on 4Kn ESPs
#   driver/network/bge                 0009-0011  BCM57766/57765 hardening
#   driver/storage/nvme                0015       Apple ANS2 (T2, 106b:2005)
#                                                 quirks: one vector, shared
#                                                 command IDs, 128-byte I/O
#                                                 SQEs, CNS 0/1 only
#                                                 (MacBook Pro 16,1); replaces
#                                                 nvme, no second driver
#
# Every package is the nightly's own package of the patched tree, never a
# single file.  osnet-apple.p5m (a pkgmogrify transform) lowers their
# dependencies on the other osnet packages to OI's OSNET_VERSION and ties each
# one to osnet-incorporation OSNET_VERSION (incorporate): a newer osnet build then waits for
# a rebuild here instead of silently putting the stock modules back.
#
# Pristine source: the GitHub snapshot of the commit (as ports/bge-57766).
# OI does not build that tree as it is: oi-userland's
# components/openindiana/illumos-gate adds its patches (useradd, passwd,
# DEFAULT_MAXPID, TCP buffers, gettext, ...), build settings (Perl, Python,
# boot banner), overlay files (loader branding, /etc/profile, ...) and
# publish transforms.  They are taken from oi-userland at the commit OI's
# OSNET_VERSION packages name (userland.info.git-rev, OI_USERLAND_REV), from a local
# oi-userland clone (OI_USERLAND), and applied first, then patches/.
# The nightly runs with illumos.sh from the same tree plus osnet-apple.env.
#
# Run on OpenIndiana with GNU make (about 45 min at -j14; an LLVM-size build
# must not run at the same time):
#   gmake prep      download, verify, extract, patch (git repo for nightly)
#   gmake resolve-image  user image of hipster at the target build, for
#                   pkgdepend resolve (also done by gmake build)
#   gmake build     nightly -> build/.../packages/i386/nightly-nd/repo.redist
#   gmake publish   the packages above, transformed, into $(REPO)
#   gmake compare   file lists against OI's own OSNET_VERSION packages
#   gmake check     userland tests of patched code (files/*_test.c)
#   gmake lint      pkglint of the transformed manifests (hipster cache)
#   gmake clean

COMPONENT_NAME=		osnet-apple
# OSNET_LINE: the osnet build the packages are made for.  23512 is the
# default (hipster of 2026-12-01: the Macs follow the official packages
# again, with userland-incorporation 35693); 23464 is the Mac Pro's build;
# 23395 is the build of the OI-Mac r1 set (the MacBook Pro 14,3, and with
# it the 16,1 until 23512), whose oi-local packages (service/hal, audiohd,
# the apple groups, userland-incorporation 35449) require 23395:
#   gmake OSNET_LINE=23395 prep build compare lint publish
# Each line has its own build directory and revision.
OSNET_LINE?=		23512
# OI's publish transforms that changed between the lines: until 23464 OI
# dropped the dependencies on the GCC compat links (oi-userland 42941cba,
# "no more GCC compat links", removed that transform for 23512).
OI_PUBLISH_OLD=		oi-publish-gcc-compat.p5m
ifeq ($(OSNET_LINE),23512)
# hipster osnet 23512 (2026-12-01): illumos-gate 478432bc6f, oi-userland
# f0453fca (osnet-incorporation's illumos-gate.info.git-rev and
# userland.info.git-rev).
GATE_COMMIT=		478432bc6ffb6e53c6cf827fefe887e539197106
GATE_SHORT=		478432bc6f
OSNET_VERSION=		0.5.11-2026.0.0.23512
OSNET_BRANCH=		2026.0.0.23512
# .1: first build on 23512 (patches 0001-0015); userland.info.git-rev set
# (until 23464.4 and 23395.4 it was the unexpanded "$(OI_USERLAND_REV)");
# .2: patch 0016 (installboot: ESP nearest the pool, dry run);
# .3: patch 0017 (usbkbm: LED report with its report id; was
# ports/usbkbm-ledid as a hand-copied module);
# .4: patch 0018 (hid: HIDIOCGRDESC report descriptor ioctl) and
# system/header/header-usb, which delivers its header;
# .5: patch 0019 (audio: OSS fragment hints take effect) and driver/audio;
# .6: patch 0020 (hid: input stopped after one interrupt transfer error);
# .7: patch 0021 (xhci: a device whose port was reset kept a stale slot
# address, every transfer a USB Transaction Error)
APPLE_REV=		7
COMPONENT_ARCHIVE_HASH=	\
	sha256:882534774f359f847769a4ed1eb5a49ddbf2c0ea0a09aa622dd0281dacdb774e
OI_USERLAND_REV=	f0453fcac9c78997b37c7213123490ac423f58d4
# hipster's userland when OI published 23512 (2026-12-01 22:31)
USERLAND_VERSION=	0.5.11-2026.0.0.35687
OI_PUBLISH_OLD=
BUILD_DIR=		$(CURDIR)/build-23512
else ifeq ($(OSNET_LINE),23464)
# hipster osnet 23464 (2026-11-27): illumos-gate e01c3f9b46, oi-userland
# 6945a247 (osnet-incorporation's illumos-gate.info.git-rev and
# userland.info.git-rev).
GATE_COMMIT=		e01c3f9b46a15b85e34bcc4c9d7fb31fb1f350ca
GATE_SHORT=		e01c3f9b46
OSNET_VERSION=		0.5.11-2026.0.0.23464
OSNET_BRANCH=		2026.0.0.23464
# .1: first build on 23464 (patches 0001-0014); .2: dependencies resolved
# against an image of the target build (RESOLVE_IMAGE), not the build host;
# .3: patch 0015 (ANS2 NVMe) and driver/storage/nvme; .4: 0015 with the
# alias pciex106b,2005 (the ANS2's class is 0x018002, not NVMe's)
APPLE_REV=		4
COMPONENT_ARCHIVE_HASH=	\
	sha256:5e9cbe14e35bd81195bbefcaf68c5584927701f8f94c265444c22020178edde4
# oi-userland commit of OI's own build (its packages'
# userland.info.git-rev); https://github.com/OpenIndiana/oi-userland
OI_USERLAND_REV=	6945a2472e3145430bd4e37193e4eddfcfd70928
# the userland hipster had when OI built OSNET_VERSION (RESOLVE_IMAGE)
USERLAND_VERSION=	0.5.11-2026.0.0.35657
BUILD_DIR=		$(CURDIR)/build
else ifeq ($(OSNET_LINE),23395)
# hipster osnet 23395: illumos-gate 586678ac1b, oi-userland 221d36b0.
GATE_COMMIT=		586678ac1bcbd77644a6ec4dac7f79d676cfb4ec
GATE_SHORT=		586678ac1b
OSNET_VERSION=		0.5.11-2026.0.0.23395
OSNET_BRANCH=		2026.0.0.23395
# .1 r1, .2 patch 0012, .3 patch 0013 (loader and SUNWcs only on the r1
# media); .4: patches 0014 and 0015 (ANS2 NVMe, with the alias
# pciex106b,2005), driver/storage/nvme, dependencies resolved against an
# image of 23395 + userland 35449; .5: patch 0016 (installboot: ESP
# nearest the pool, dry run)
APPLE_REV=		5
COMPONENT_ARCHIVE_HASH=	\
	sha256:ad278ac9dcb58e92e0a441a5a302c25692ca4c1ee435d7464b79858c04e40acf
OI_USERLAND_REV=	221d36b0d4eb91c42667184ce7f76b06806f84dd
USERLAND_VERSION=	0.5.11-2026.0.0.35449
BUILD_DIR=		$(CURDIR)/build-23395
else
$(error OSNET_LINE must be 23512, 23464 or 23395)
endif
COMPONENT_SRC=		illumos-gate-$(GATE_COMMIT)
COMPONENT_ARCHIVE=	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_URL=	\
	https://github.com/illumos/illumos-gate/archive/$(GATE_COMMIT).tar.gz
COMPONENT_LICENSE=	CDDL-1.0
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license

OI_USERLAND?=		$(HOME)/src/oi-userland
OI_COMPONENT=		components/openindiana/illumos-gate

PACKAGES=	driver/usb system/kernel/platform system/boot/loader SUNWcs \
		system/extended-system-utilities driver/network/bge \
		driver/storage/nvme system/header/header-usb driver/audio

ARCHIVE_DIR?=		$(HOME)/src/oi-userland/archives
SRC_DIR=		$(BUILD_DIR)/$(COMPONENT_SRC)
OI_DIR=			$(BUILD_DIR)/oi
NIGHTLY_REPO=		$(SRC_DIR)/packages/i386/nightly-nd/repo.redist
REPO?=			$(HOME)/oi-local-repo
# the oi-userland publish gate (tools/oi-manifest-gate.sh, installed by
# tools/oi-sync.sh): new version, no build-host names
GATE?=			$(HOME)/src/oi-userland/tools/oi-manifest-gate
PUBLISHER=		oi-local
LINT_CACHE?=		$(HOME)/src/lint-cache-hipster
GTAR=			/usr/bin/gtar
GPATCH=			/usr/bin/gpatch
GIT=			/usr/bin/git

all: build

$(ARCHIVE_DIR)/$(COMPONENT_ARCHIVE):
	mkdir -p $(ARCHIVE_DIR)
	/usr/bin/curl -fL -o $@.part $(COMPONENT_ARCHIVE_URL)
	mv $@.part $@

$(BUILD_DIR)/.unpacked: $(ARCHIVE_DIR)/$(COMPONENT_ARCHIVE)
	test "sha256:`/usr/bin/digest -a sha256 $<`" = \
	    "$(COMPONENT_ARCHIVE_HASH)" || \
	    { echo "$<: wrong sha256" >&2; exit 1; }
	rm -rf $(SRC_DIR)
	mkdir -p $(BUILD_DIR)
	$(GTAR) -xzf $< -C $(BUILD_DIR)
	touch $@

# OI's recipe for the same build: its patches, overlay files, ignored
# packages and the runtime/perl manifest, from oi-userland at OI_USERLAND_REV.
$(BUILD_DIR)/.oi:
	$(GIT) -C $(OI_USERLAND) cat-file -e $(OI_USERLAND_REV)^{commit}
	rm -rf $(OI_DIR)
	mkdir -p $(OI_DIR)
	$(GIT) -C $(OI_USERLAND) archive $(OI_USERLAND_REV) \
	    $(OI_COMPONENT) tools/runtime-perl.p5m | $(GTAR) -xf - -C $(OI_DIR)
	ln -s $(OI_COMPONENT) $(OI_DIR)/component
	touch $@

# nightly takes the workspace from git (CODEMGR_WS, BUILDVERSION): the
# pristine tree is one commit, each patch one more, so `git log` in the
# build tree shows what the packages carry.
# Always from a freshly extracted tree, so a changed patch never meets an
# already patched one.
# OI's patches go in as OI's Makefile applies them, which ignores gpatch's
# status: at 586678ac and at e01c3f9b46 the useradd.8 hunks of its 0002
# fail, so OI's 23395 and 23464 were built without them, and so is this
# one.  Our own patches must apply.
$(BUILD_DIR)/.patched: $(BUILD_DIR)/.unpacked $(BUILD_DIR)/.oi \
		$(wildcard patches/*.patch) \
		$(COMPONENT_NAME).env
	rm -rf $(SRC_DIR)
	$(GTAR) -xzf $(ARCHIVE_DIR)/$(COMPONENT_ARCHIVE) -C $(BUILD_DIR)
	cd $(SRC_DIR) && rm -rf .git && $(GIT) init -q && \
	    $(GIT) -c user.name=osnet-apple -c user.email=osnet-apple@localhost \
	    add -A -f . >/dev/null && \
	    $(GIT) -c user.name=osnet-apple -c user.email=osnet-apple@localhost \
	    commit -q -m "illumos-gate $(GATE_COMMIT) (pristine)"
	for p in `ls $(OI_DIR)/component/patches/*.patch | LC_ALL=C sort` \
	    patches/*.patch; do \
		echo "== $$p"; \
		case $$p in \
		*/component/*) \
			$(GPATCH) -d $(SRC_DIR) -p1 -N --no-backup-if-mismatch \
			    --reject-file=- < $$p || \
			    echo "== failed hunks dropped, as in OI's own build";; \
		*) \
			$(GPATCH) -d $(SRC_DIR) -p1 -N --no-backup-if-mismatch \
			    < $$p || exit 1;; \
		esac; \
		(cd $(SRC_DIR) && $(GIT) add -A -f . && \
		    $(GIT) -c user.name=osnet-apple \
		    -c user.email=osnet-apple@localhost commit -q -m "`echo $$p | sed 's,.*/component/,oi-userland: ,'`") \
		    || exit 1; \
	done
	cp $(SRC_DIR)/usr/src/tools/env/illumos.sh $(SRC_DIR)/illumos.sh
	cat $(COMPONENT_NAME).env >> $(SRC_DIR)/illumos.sh
	touch $@

prep: $(BUILD_DIR)/.patched

# The image pkgdepend resolves the packages' dependencies on non-ON
# packages against (usr/src/pkg/Makefile: PKGDEP_RESOLVE_IMAGE, default /):
# a dependency gets the version installed there.  The build host's own
# image is another OS build than the target (the OI VM: userland 35449,
# zlib 1.3.2; 23464.1 required zlib 1.3.2 where OI's 23464 requires 1.4),
# so the dependencies are resolved against a user image of hipster at the
# target build instead: OI's osnet-incorporation OSNET_VERSION and
# userland-incorporation USERLAND_VERSION (the userland hipster had when
# OI built OSNET_VERSION), plus the packages outside ON that ON's
# manifests depend on (RESOLVE_PKGS; the build fails when the nightly
# depends on one that is missing here).  No root needed.
HIPSTER=		https://pkg.openindiana.org/hipster
RESOLVE_IMAGE=		$(BUILD_DIR)/resolve-image
RESOLVE_PKGS=	library/expat/32 library/glib2 library/glib2/32 \
		library/libxml2 library/libxml2/32 library/nspr library/nspr/32 \
		library/security/openssl library/security/trousers \
		library/security/trousers/32 library/zlib package/pkg \
		runtime/java/openjdk8 runtime/perl runtime/python-314 \
		runtime/python-39 shell/bash system/library/dbus \
		system/library/g++-10-runtime system/library/gcc-10-runtime \
		system/library/libdbus system/library/libdbus-glib \
		system/library/libdbus/32 system/library/mozilla-nss \
		system/management/snmp/net-snmp system/management/snmp/net-snmp/32

$(BUILD_DIR)/.resolve-image:
	rm -rf $(RESOLVE_IMAGE)
	mkdir -p $(BUILD_DIR)
	/usr/bin/pkg image-create -U -p openindiana.org=$(HIPSTER) $(RESOLVE_IMAGE)
	/usr/bin/pkg -R $(RESOLVE_IMAGE) install --no-index \
	    consolidation/osnet/osnet-incorporation@$(OSNET_VERSION) \
	    consolidation/userland/userland-incorporation@$(USERLAND_VERSION) \
	    $(RESOLVE_PKGS)
	/usr/bin/pkg -R $(RESOLVE_IMAGE) list -H \
	    consolidation/osnet/osnet-incorporation \
	    consolidation/userland/userland-incorporation
	touch $@

resolve-image: $(BUILD_DIR)/.resolve-image

# NIGHTLY_ARGS=-i: incremental (no clobber) after a fix to a failed build.
NIGHTLY_ARGS?=

$(BUILD_DIR)/.built: $(BUILD_DIR)/.patched $(BUILD_DIR)/.resolve-image
	cd $(SRC_DIR) && \
	    OSNET_APPLE_RESOLVE_IMAGE=$(RESOLVE_IMAGE) \
	    OSNET_APPLE_BRANCH=$(OSNET_BRANCH).$(APPLE_REV) \
	    OSNET_APPLE_VERSION="illumos-$(GATE_SHORT)-apple$(APPLE_REV)" \
	    /opt/onbld/bin/nightly $(NIGHTLY_ARGS) ./illumos.sh; \
	    tail -40 log/latest/nightly.log
	test -d $(NIGHTLY_REPO)
	for p in $(PACKAGES); do \
		/usr/bin/pkgrepo list -s $(NIGHTLY_REPO) $$p >/dev/null || \
		    { echo "nightly made no $$p" >&2; exit 1; }; \
	done
	# every package outside ON that the nightly depends on is in RESOLVE_PKGS
	/usr/bin/pkgrepo list -s $(NIGHTLY_REPO) -H | \
	    /usr/bin/awk '{print $$2}' | LC_ALL=C sort -u > $(BUILD_DIR)/on.names
	/usr/bin/pkg contents -g $(NIGHTLY_REPO) -r -m '*' | \
	    /usr/gnu/bin/grep -oE '^depend .*fmri=pkg:/[^@ ]+' | \
	    /usr/gnu/bin/sed 's,.*fmri=pkg:/,,' | LC_ALL=C sort -u > $(BUILD_DIR)/on.deps
	echo $(RESOLVE_PKGS) | tr ' ' '\n' | LC_ALL=C sort -u > $(BUILD_DIR)/resolve.names
	missing=`LC_ALL=C comm -23 $(BUILD_DIR)/on.deps $(BUILD_DIR)/on.names | \
	    LC_ALL=C comm -23 - $(BUILD_DIR)/resolve.names`; \
	test -z "$$missing" || \
	    { echo "not in RESOLVE_PKGS: $$missing" >&2; exit 1; }
	touch $@

build: $(BUILD_DIR)/.built

# The nightly's packages, as they are, into a raw directory; each manifest
# through osnet-apple.p5m; then republished with its own files.
RAW=	$(BUILD_DIR)/raw
MANIFESTS=	$(BUILD_DIR)/manifests
OVERLAY=	$(BUILD_DIR)/overlay

$(BUILD_DIR)/.transformed: $(BUILD_DIR)/.built $(COMPONENT_NAME).p5m oi-publish.p5m \
		$(OI_PUBLISH_OLD)
	rm -rf $(RAW) $(MANIFESTS) $(OVERLAY)
	mkdir -p $(RAW) $(MANIFESTS)
	cp -RP $(OI_DIR)/component/overlay $(OVERLAY)
	cp $(OVERLAY)/boot/splashimage.xpm $(OVERLAY)/boot/solaris.xpm
	( for i in `cd $(OVERLAY) && find . -type f | cut -c 3- | LC_ALL=C sort`; do \
		echo "<transform file path=$$i -> set action.hash $$i >"; \
		echo "<transform file path=$$i -> delete chash .* >"; \
	  done; \
	  sed 's,.*,<transform depend fmri=pkg:/&@.* -> drop>,' \
	    $(OI_DIR)/component/packages.ignore.in ) > $(BUILD_DIR)/oi-overlay.p5m
	/usr/bin/pkgrecv -s $(NIGHTLY_REPO) -d $(RAW) --raw -m latest $(PACKAGES)
	for m in $(RAW)/*/*/manifest; do \
		n=`echo $$m | sed 's,^$(RAW)/,,; s,/manifest$$,,; s,/,@,'`; \
		/usr/bin/pkgmogrify -D OSNET_VERSION=$(OSNET_VERSION) \
		    -D OSNET_BRANCH=$(OSNET_BRANCH) -D APPLE_REV=$(APPLE_REV) \
		    -D GATE_COMMIT=$(GATE_COMMIT) -D GATE_SHORT=$(GATE_SHORT) \
		    -D OI_USERLAND_REV=$(OI_USERLAND_REV) \
		    $$m oi-publish.p5m $(OI_PUBLISH_OLD) $(BUILD_DIR)/oi-overlay.p5m \
		    $(COMPONENT_NAME).p5m | /usr/bin/sed '/^#/d; /^$$/d' \
		    > $(MANIFESTS)/$$n.p5m || exit 1; \
		ln -sf `dirname $$m` $(MANIFESTS)/$$n.dir; \
	done
	ls $(MANIFESTS)/*.p5m | wc -l | grep -qw `echo $(PACKAGES) | wc -w`
	touch $@

# Same paths and dependencies as OI's own OSNET_VERSION packages (a difference means
# the build or the transforms differ from OI's), apart from the incorporate
# dependency osnet-apple.p5m adds.
PATHS=	sed -n 's/.* path=\([^ ]*\).*/\1/p' | LC_ALL=C sort -u
DEPS=	sed -n '/^depend /{/type=incorporate/d;s/:[0-9TZ]*\( \|$$\)/\1/g;p;}' | \
	tr ' ' '\n' | sed -n 's/^fmri=//p' | LC_ALL=C sort -u
compare: $(BUILD_DIR)/.transformed
	for p in $(PACKAGES); do \
		n=`echo $$p | sed 's,/,%2F,g'`; m=`ls $(MANIFESTS)/$$n@*.p5m`; \
		stock=`sed -n 's,.*name=pkg.fmri value=pkg://$(PUBLISHER)/\(.*\)\.$(APPLE_REV):.*,\1,p' $$m`; \
		/usr/bin/pkg contents -m -r pkg://openindiana.org/$$stock \
		    > $(BUILD_DIR)/stock.p5m; \
		echo "== $$p (against $$stock)"; \
		cat $(BUILD_DIR)/stock.p5m | $(PATHS) > $(BUILD_DIR)/stock.paths; \
		cat $$m | $(PATHS) > $(BUILD_DIR)/ours.paths; \
		diff $(BUILD_DIR)/stock.paths $(BUILD_DIR)/ours.paths; \
		cat $(BUILD_DIR)/stock.p5m | $(DEPS) > $(BUILD_DIR)/stock.deps; \
		cat $$m | $(DEPS) > $(BUILD_DIR)/ours.deps; \
		diff $(BUILD_DIR)/stock.deps $(BUILD_DIR)/ours.deps; \
	done; true

lint: $(BUILD_DIR)/.transformed
	/usr/bin/pkglint -c $(LINT_CACHE) $(MANIFESTS)/*.p5m

publish: $(BUILD_DIR)/.transformed
	test -d $(REPO) || { echo "no repository $(REPO)" >&2; exit 1; }
	for m in $(MANIFESTS)/*.p5m; do \
		OI_GATE_SKIP='^usr/share/man/' $(GATE) $(REPO) $$m \
		    $(OVERLAY) $${m%.p5m}.dir || exit 1; \
		/usr/bin/pkgsend -s $(REPO) publish -d $(OVERLAY) -d $${m%.p5m}.dir \
		    --fmri-in-manifest $$m || exit 1; \
	done
	/usr/bin/pkgrepo refresh -s $(REPO)

# Userland tests of patched kernel code, taken from the patched tree (no
# nightly needed, only gmake prep): the nvme alias for the ANS2, and
# nvme_ans2_test.c, which runs nvme_next_cid()
# and NVME_SQ_ENTRY() of patch 0015 through the command ID ring and the
# submission queue stride of an ANS2 I/O queue and of other controllers.
NVME_SRC=	$(SRC_DIR)/usr/src/uts/common/io/nvme
TEST_DIR=	$(BUILD_DIR)/test
TEST_CC=	/usr/gcc/10/bin/gcc -m64 -O2 -std=gnu99 -Wall -Wextra -Werror \
		-Wno-unused-parameter
check: $(BUILD_DIR)/.patched
	rm -rf $(TEST_DIR)
	mkdir -p $(TEST_DIR)
	/usr/bin/nawk '/^static uint16_t$$/ { h = $$0; next } \
	    h != "" && /^nvme_next_cid\(/ { p = 1; print h } { h = "" } \
	    p { print } p && /^}/ { p = 0 }' \
	    $(NVME_SRC)/nvme.c > $(TEST_DIR)/next_cid.inc
	/usr/bin/sed -n '/^#define[	 ]*NVME_SQ_ENTRY/,/^$$/p' \
	    $(NVME_SRC)/nvme_var.h > $(TEST_DIR)/sq_entry.inc
	test -s $(TEST_DIR)/next_cid.inc && test -s $(TEST_DIR)/sq_entry.inc
	# the ANS2 (class 0x018002) binds by its ID
	grep -q 'alias=pciex106b,2005' \
	    $(SRC_DIR)/usr/src/pkg/manifests/driver-storage-nvme.p5m
	cd $(TEST_DIR) && $(TEST_CC) -I. -o nvme_ans2_test \
	    $(CURDIR)/files/nvme_ans2_test.c && ./nvme_ans2_test

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all prep resolve-image build check compare lint publish clean
