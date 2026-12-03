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

# osnet-hid: the osnet packages of our SPARC osnet build (OSNET, built from
# the illumos-gate tree GATE) that change with the illumos-gate commit
# "NNNNN hid should give userland the report descriptor"
# (0001-*.patch, branch sparc-osnet-4-hid of GATE):
#
#   driver/usb                 kernel/drv/$(KARCH)/hid, hid.4d
#   system/header/header-usb   <sys/usb/clients/hid/hid.h> (HIDIOCGRDESC)
#
# hid(4D) keeps the report descriptor it reads at attach and returns it with
# the transparent ioctls HIDIOCGRDESCSIZE / HIDIOCGRDESC, so libusbhid, SDL
# and VICE can parse a USB joystick's input reports.
#
# Each package is our OSNET package with these files replaced (pkgrecv --raw
# from REPO), at $(OSNET_VERSION).$(REV), and tied to osnet-incorporation
# $(OSNET_VERSION) by an incorporate dependency, so a newer osnet build waits
# for a rebuild here.  The x86 Macs get the same commit through
# osnet-apple (patch 0018), which republishes whole nightly packages.
#
# GATE must be the tree OSNET was built from plus only the hid commit (the
# check target verifies that), with a complete proto area from that build.
# The module is built with the gate's own tools and environment file (on the
# T4: inside the sparc-build boot environment, which has gcc 10):
#
#   gmake module      bldenv: uts/$(MACH)/hid, hid.h, hid.4d into the proto
#   gmake check       gate commit, ioctl in the header and module, no build
#                     paths in the module
#   gmake publish     republish into REPO
#   gmake clean

OSNET?=			5
OSNET_VERSION=		0.5.11,5.11-2026.0.0.$(OSNET)
# .1: first build with the hid report descriptor ioctl
REV=			1
PKG_VERSION=		$(OSNET_VERSION).$(REV)

GATE?=			$(HOME)/build/illumos-gate-klaus4
# the commit OSNET was built from (VERSION illumos-65a67a4719, packages of
# 2026-11-27) and the build-only commits after it that GATE may contain
GATE_BASE=		65a67a4719
GATE_ENV?=		./oi-sparc-test.sh
HID_FILES=		usr/src/man/man4d/hid.4d \
			usr/src/uts/common/io/usb/clients/hid/hid.c \
			usr/src/uts/common/sys/usb/clients/hid/hid.h \
			usr/src/uts/common/sys/usb/clients/hid/hidvar.h

MACH:=			$(shell uname -p)
KARCH=			$(if $(filter sparc,$(MACH)),sparcv9,amd64)
PROTO=			$(GATE)/proto/root_$(MACH)
PACKAGES=		driver/usb system/header/header-usb
REPLACE_driver/usb=	kernel/drv/$(KARCH)/hid usr/share/man/man4d/hid.4d
REPLACE_system/header/header-usb= usr/include/sys/usb/clients/hid/hid.h

REPO?=			$(HOME)/oi-local-sparc-repo
# where the OSNET packages are (REPO unless publishing elsewhere to test)
OSNET_REPO?=		$(REPO)
BUILD_DIR=		$(CURDIR)/build-$(OSNET)
RAW_DIR=		$(BUILD_DIR)/raw
GIT=			/usr/bin/git
GGREP=			/usr/gnu/bin/grep

all: check

# Run inside the build environment of GATE (gcc 10 for this tree).
module:
	cd $(GATE) && /opt/onbld/bin/bldenv $(GATE_ENV) \
	    "cd usr/src/uts/$(MACH)/hid && dmake install && \
	     cd \$$SRC/uts/common/sys && \
	     dmake \$$ROOT/usr/include/sys/usb/clients/hid/hid.h && \
	     cd \$$SRC/man/man4d && dmake \$$ROOT/usr/share/man/man4d/hid.4d"

check:
	# GATE = the OSNET commit + build-only commits + the hid commit, clean
	$(GIT) -C $(GATE) merge-base --is-ancestor $(GATE_BASE) HEAD
	test -z "`$(GIT) -C $(GATE) status --porcelain --untracked-files=no`"
	# (besides the hid commit only a comment in asm_linkage.h)
	mkdir -p $(BUILD_DIR)
	$(GIT) -C $(GATE) diff --name-only $(GATE_BASE) HEAD -- usr/src/uts \
	    usr/src/man usr/src/head | LC_ALL=C sort > $(BUILD_DIR)/changed
	printf '%s\n' $(HID_FILES) usr/src/uts/sparc/sys/asm_linkage.h | \
	    LC_ALL=C sort | diff - $(BUILD_DIR)/changed
	$(GIT) -C $(GATE) apply --check -R $(CURDIR)/0001-*.patch
	# the proto files are the ones of this tree
	for f in hid.h hidvar.h; do cmp $(GATE)/usr/src/uts/common/sys/usb/clients/hid/$$f \
	    $(PROTO)/usr/include/sys/usb/clients/hid/$$f || exit 1; done
	$(GGREP) -q 'define	HIDIOCGRDESC	' $(PROTO)/usr/include/sys/usb/clients/hid/hid.h
	test $(PROTO)/kernel/drv/$(KARCH)/hid -nt $(GATE)/usr/src/uts/common/io/usb/clients/hid/hid.c
	/usr/bin/nm $(PROTO)/kernel/drv/$(KARCH)/hid | $(GGREP) -q hid_ioctl_report_descr
	# no build paths, host or user names in what we ship
	! /usr/bin/strings -a $(PROTO)/kernel/drv/$(KARCH)/hid | \
	    $(GGREP) -E "$(GATE)|/export/home|`uname -n`|$(LOGNAME)"
	@echo "check: OK"

$(BUILD_DIR)/.raw:
	rm -rf $(RAW_DIR)
	mkdir -p $(RAW_DIR)
	for p in $(PACKAGES); do \
		/usr/bin/pkgrecv -s $(OSNET_REPO) --raw -d $(RAW_DIR) \
		    "$$p@$(OSNET_VERSION)" || exit 1; \
		n=`echo $$p | sed 's,/,%2F,g'`; \
		test `ls -d $(RAW_DIR)/$$n/* | wc -l` -eq 1 || exit 1; \
	done
	touch $@

# $(call republish,package): our manifest of the package, pkglint, publish
define republish
	r=`ls -d $(RAW_DIR)/$(subst /,%2F,$(1))/*` && \
	/usr/bin/perl republish-manifest.pl --version "$(PKG_VERSION)" \
	    --human "`$(GIT) -C $(GATE) rev-parse --short=10 HEAD`" \
	    --what "the hid report descriptor ioctl (HIDIOCGRDESC)" \
	    --replace "$(REPLACE_$(1))" < $$r/manifest \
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

.PHONY: all module check publish clean
