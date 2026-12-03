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

# osnet-usb: driver/usb of our SPARC osnet build (OSNET, built from the
# illumos-gate commit GATE_BASE) with these illumos-gate commits (patches/,
# branch sparc-osnet-5-xhci of GATE):
#
#   0001 hid should give userland the report descriptor   (since .5.1)
#   0002 xhci byte order on big-endian hosts               (since .5.2)
#   0003 xhci DMA attributes fail on IOMMUs with pages larger than 4k
#   0004 build xhci for SPARC
#   0005 hid stops polling after one interrupt transfer error (since .5.3)
#
#   driver/usb   kernel/drv/sparcv9/hid, hid.4d replaced;
#                kernel/drv/sparcv9/xhci, xhci.conf, xhci.4d and the xhci
#                driver action (pciclass/pciexclass 0c0330) added
#
# This supersedes driver/usb of ../osnet-hid (0.5.11-2026.0.0.5.1, hid only).
# system/header/header-usb stays at .5.1 from osnet-hid: the xhci commits
# change no header.
#
# The package is our OSNET package (pkgrecv --raw from OSNET_REPO) with these
# files, at $(OSNET_VERSION).$(REV), tied to osnet-incorporation
# $(OSNET_VERSION) by an incorporate dependency, so a newer osnet build waits
# for a rebuild here.
#
# GATE must be the tree OSNET was built from plus only build-only commits and
# the commits above (the check target verifies that).  GATE need not have a
# full build: the module target borrows the tools proto and the sun4u
# genunix (ctfmerge uniquifies against it) of TOOLS_GATE, the full build of
# the same base.  The modules are built with the gate's environment file
# GATE_ENV (on the T4: inside the sparc-build boot environment, gcc 10):
#
#   gmake module      bldenv: uts/sparc/hid, uts/sparc/xhci, xhci.conf,
#                     hid.4d, xhci.4d into GATE's proto
#   gmake test        byte-order unit test of the xhci helpers (test/)
#   gmake check       gate commits, modules, no build paths
#   gmake publish     republish into REPO
#   gmake clean

OSNET?=			5
OSNET_BRANCH=		2026.0.0.$(OSNET)
OSNET_VERSION=		0.5.11,5.11-$(OSNET_BRANCH)
# .1: hid report descriptor ioctl (osnet-hid)
# .2: + xhci (USB 3 host controller) for SPARC
# .3: + hid polls with the endpoint packet size and again after transfer
#     errors (joystick input stopped after the first report)
REV=			3
PKG_VERSION=		$(OSNET_VERSION).$(REV)

GATE?=			$(HOME)/build/illumos-gate-xhci
TOOLS_GATE?=		$(HOME)/build/illumos-gate-klaus4
# the commit OSNET was built from (VERSION illumos-65a67a4719, packages of
# 2026-11-27) and the build-only commits after it that GATE may contain
GATE_BASE=		65a67a4719
GATE_ENV?=		./oi-sparc-test.sh
HID_FILES=		usr/src/man/man4d/hid.4d \
			usr/src/uts/common/io/usb/clients/hid/hid.c \
			usr/src/uts/common/sys/usb/clients/hid/hid.h \
			usr/src/uts/common/sys/usb/clients/hid/hidvar.h
XHCI_FILES=		usr/src/man/man4d/Makefile \
			usr/src/man/man4d/xhci.4d \
			usr/src/uts/common/io/usb/hcd/xhci/xhci_command.c \
			usr/src/uts/common/io/usb/hcd/xhci/xhci_context.c \
			usr/src/uts/common/io/usb/hcd/xhci/xhci_dma.c \
			usr/src/uts/common/io/usb/hcd/xhci/xhci_endpoint.c \
			usr/src/uts/common/io/usb/hcd/xhci/xhci_ring.c \
			usr/src/uts/common/io/usb/hcd/xhci/xhci_usba.c \
			usr/src/uts/sparc/Makefile.sparc \
			usr/src/uts/sparc/xhci/Makefile
# build-only commit after GATE_BASE: a comment in asm_linkage.h
BUILD_FILES=		usr/src/uts/sparc/sys/asm_linkage.h

MACH:=			$(shell uname -p)
KARCH=			$(if $(filter sparc,$(MACH)),sparcv9,amd64)
PROTO=			$(GATE)/proto/root_$(MACH)
PACKAGES=		driver/usb
REPLACE_driver/usb=	kernel/drv/$(KARCH)/hid usr/share/man/man4d/hid.4d
APPEND_driver/usb=	$(CURDIR)/xhci-sparc.p5m
GENUNIX=		usr/src/uts/sun4u/genunix/obj64/genunix

REPO?=			$(HOME)/oi-local-sparc-repo
# where the OSNET packages are (REPO unless publishing elsewhere to test)
OSNET_REPO?=		$(REPO)
BUILD_DIR=		$(CURDIR)/build-$(OSNET)
RAW_DIR=		$(BUILD_DIR)/raw
GIT=			/usr/bin/git
GGREP=			/usr/gnu/bin/grep
TEST_CC?=		/usr/gcc/13/bin/gcc

all: check

# Run inside the build environment of GATE (gcc 10 for this tree).
module:
	test -e $(GATE)/$(GENUNIX) || { mkdir -p `dirname $(GATE)/$(GENUNIX)` && \
	    cp -p $(TOOLS_GATE)/$(GENUNIX) $(GATE)/$(GENUNIX); }
	test -e $(GATE)/usr/src/tools/proto || \
	    ln -s $(TOOLS_GATE)/usr/src/tools/proto $(GATE)/usr/src/tools/proto
	mkdir -p $(PROTO)/kernel/drv/$(KARCH) $(PROTO)/usr/share/man/man4d
	cd $(GATE) && /opt/onbld/bin/bldenv $(GATE_ENV) \
	    "for m in hid xhci; do (cd usr/src/uts/$(MACH)/\$$m && \
	     dmake clean && dmake install) || exit 1; done && \
	     cd \$$SRC/man/man4d && dmake \$$ROOT/usr/share/man/man4d/hid.4d \
	     \$$ROOT/usr/share/man/man4d/xhci.4d"

test:
	test/run.sh $(GATE)/usr/src $(TEST_CC)

check: test
	# GATE = the OSNET commit + build-only commits + the patches, clean
	$(GIT) -C $(GATE) merge-base --is-ancestor $(GATE_BASE) HEAD
	test -z "`$(GIT) -C $(GATE) status --porcelain --untracked-files=no`"
	mkdir -p $(BUILD_DIR)
	$(GIT) -C $(GATE) diff --name-only $(GATE_BASE) HEAD -- usr/src/uts \
	    usr/src/man usr/src/head | LC_ALL=C sort > $(BUILD_DIR)/changed
	printf '%s\n' $(HID_FILES) $(XHCI_FILES) $(BUILD_FILES) | \
	    LC_ALL=C sort | diff - $(BUILD_DIR)/changed
	for p in patches/*.patch; do \
		$(GIT) -C $(GATE) apply --check -R $(CURDIR)/$$p || exit 1; done
	# the modules are the ones of this tree and commit
	for m in hid xhci; do \
		/usr/bin/mcs -p $(PROTO)/kernel/drv/$(KARCH)/$$m | $(GGREP) -q \
		    "illumos-`$(GIT) -C $(GATE) rev-parse --short=10 HEAD`" || \
		    exit 1; \
	done
	/usr/bin/nm $(PROTO)/kernel/drv/$(KARCH)/hid | $(GGREP) -q hid_ioctl_report_descr
	/usr/bin/elfdump -d $(PROTO)/kernel/drv/$(KARCH)/xhci | \
	    $(GGREP) -q 'NEEDED.*misc/usba'
	cmp $(GATE)/usr/src/uts/common/io/usb/hcd/xhci/xhci.conf \
	    $(PROTO)/kernel/drv/xhci.conf
	# no build paths, host or user names in what we ship
	for m in hid xhci; do ! /usr/bin/strings -a $(PROTO)/kernel/drv/$(KARCH)/$$m | \
	    $(GGREP) -E "$(GATE)|/export/home|`uname -n`|$(LOGNAME)" || exit 1; done
	@echo "check: OK"

$(BUILD_DIR)/.raw:
	rm -rf $(RAW_DIR)
	mkdir -p $(RAW_DIR)
	# exactly OSNET_VERSION: a pattern would also match our .N revisions
	for p in $(PACKAGES); do \
		f=`/usr/bin/pkgrepo list -s $(OSNET_REPO) -H -F tsv "$$p" | \
		    /usr/bin/nawk -F'\t' -v b="$(OSNET_BRANCH)" \
		    '$$6 == b { print $$8 }'`; \
		test `echo "$$f" | wc -w` -eq 1 || exit 1; \
		/usr/bin/pkgrecv -s $(OSNET_REPO) --raw -d $(RAW_DIR) "$$f" || \
		    exit 1; \
		n=`echo $$p | sed 's,/,%2F,g'`; \
		test `ls -d $(RAW_DIR)/$$n/* | wc -l` -eq 1 || exit 1; \
	done
	touch $@

# $(call republish,package): our manifest of the package, pkglint, publish
define republish
	r=`ls -d $(RAW_DIR)/$(subst /,%2F,$(1))/*` && \
	/usr/bin/perl republish-manifest.pl --version "$(PKG_VERSION)" \
	    --human "`$(GIT) -C $(GATE) rev-parse --short=10 HEAD`" \
	    --what "the hid report descriptor ioctl (HIDIOCGRDESC), hid input polling fixes and the xhci USB 3 host controller driver" \
	    --replace "$(REPLACE_$(1))" \
	    $(foreach f,$(APPEND_$(1)),--append $(f)) < $$r/manifest \
	    > $(BUILD_DIR)/$(subst /,%2F,$(1)).p5m
	/usr/bin/pkglint $(BUILD_DIR)/$(subst /,%2F,$(1)).p5m
	r=`ls -d $(RAW_DIR)/$(subst /,%2F,$(1))/*` && \
	/usr/bin/pkgsend -s $(REPO) publish -d $(PROTO) -d $$r \
	    --fmri-in-manifest $(BUILD_DIR)/$(subst /,%2F,$(1)).p5m

endef

publish: check $(BUILD_DIR)/.raw
	$(foreach p,$(PACKAGES),$(call republish,$(p)))
	/usr/bin/pkgrepo refresh -s $(REPO)

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all module test check publish clean
