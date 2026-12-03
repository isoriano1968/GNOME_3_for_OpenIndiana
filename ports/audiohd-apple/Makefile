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

# audiohd-apple: illumos' audiohd driver with the speaker/headphone amplifier
# GPIOs of Apple's Cirrus CS4206/CS4207/CS4208 turned on (patches/0001: iMac,
# MacBook, Mac mini, Mac Pro Late 2013), and HDMI/DisplayPort output on the
# GPU codecs' digital pins (patches/0002, 0003: e.g. DP audio on the Mac
# Pro), output only on GPU HDMI/DP controllers (patches/0004), the
# connected monitor's name and presence (patches/0005), the Haswell/Broadwell
# display audio powered and clocked by i915n (patches/0006), no node past the
# end of a function group (patches/0007), and all converters and pins of
# Intel's Haswell..Kaby Lake HDMI codecs (patches/0008): HDMI audio on the
# iMac14,1; and the MacBook Pro 14,3's speakers and headphones behind its
# Cirrus CS8409 bridge (patches/0009, notes/audiohd-macbookpro-cs8409.md).
# See notes/imac2019-network.md ("Sound").
#
# Pristine source: the illumos-gate snapshot the iMac's kernel was built
# from (uname -v: illumos-08e59b676b).  Only the audiohd directory is
# extracted, with the kernel header trees (uts/common, intel).  Built out of
# tree against those headers only (-nostdinc, as the gate's uts builds with
# CCYFLAG; 23395.1-.11 used the build host's system headers), with
# the flags of usr/src/uts/Makefile.uts + uts/intel/Makefile.intel, linked
# as uts/intel/audiohd/Makefile (ld -r -dy -N drv/audio).  Same method as
# ports/bge-57766; same reason for having no IPS package (the file belongs
# to driver/audio/audiohd).  Tested in its own boot environment.
#
#   gmake / gmake check / gmake clean     (GNU make, on OpenIndiana)

COMPONENT_NAME=		audiohd-apple
GATE_COMMIT=		478432bc6ffb6e53c6cf827fefe887e539197106
COMPONENT_SRC=		illumos-gate-$(GATE_COMMIT)
COMPONENT_ARCHIVE=	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_HASH=	\
	sha256:882534774f359f847769a4ed1eb5a49ddbf2c0ea0a09aa622dd0281dacdb774e
COMPONENT_ARCHIVE_URL=	\
	https://github.com/illumos/illumos-gate/archive/$(GATE_COMMIT).tar.gz
COMPONENT_LICENSE=	CDDL-1.0
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license

ARCHIVE_DIR?=		$(HOME)/src/oi-userland/archives
BUILD_DIR=		$(CURDIR)/build
SRC_DIR=		$(BUILD_DIR)/$(COMPONENT_SRC)
DRV_DIR=		$(SRC_DIR)/usr/src/uts/common/io/audio/drv/audiohd
MODULE=			audiohd

CC=			/usr/gcc/10/bin/gcc
LD=			/usr/bin/ld
CTFCONVERT=		/opt/onbld/bin/i386/ctfconvert
GTAR=			/usr/bin/gtar
GPATCH=			/usr/bin/gpatch

OBJS=		audiohd.o

# As ports/bge-57766 (Makefile.master + uts/Makefile.uts + Makefile.intel).
CFLAGS=		-m64 -Ui386 -U__i386 -O2 -std=gnu99
# no build host paths in the objects (__FILE__, debug info): the port
# maps to /usr/src/ports/audiohd-apple, the rest of $(HOME) to /build
CFLAGS+=	-ffile-prefix-map=$(HOME)=/build
CFLAGS+=	-ffile-prefix-map=$(CURDIR)=/usr/src/ports/audiohd-apple
CFLAGS+=	-Wa,--debug-prefix-map,$(HOME)=/build
CFLAGS+=	-Wa,--debug-prefix-map,$(CURDIR)=/usr/src/ports/audiohd-apple
CFLAGS+=	-mcmodel=kernel -mno-red-zone -ffreestanding -mno-mmx -mno-sse
CFLAGS+=	-msave-args -fno-shrink-wrap
CFLAGS+=	-mindirect-branch=thunk-extern -mindirect-branch-register
CFLAGS+=	-fno-asynchronous-unwind-tables -fstack-protector-strong
CFLAGS+=	-fno-inline-small-functions -fno-inline-functions-called-once
CFLAGS+=	-fno-ipa-cp -fno-ipa-icf -fno-clone-functions
CFLAGS+=	-fno-reorder-functions -fno-reorder-blocks-and-partition
CFLAGS+=	-fno-aggressive-loop-optimizations
CFLAGS+=	--param=max-inline-insns-single=450
CFLAGS+=	-fno-builtin -fident -gdwarf-2
CPPFLAGS=	-D_ASM_INLINES -D_KERNEL -D_SYSCALL32 -D_SYSCALL32_IMPL \
		-D_ELF64 -D_DDI_STRICT -Dsun -D__sun -D__SVR4 -I$(DRV_DIR)
# the kernel headers of GATE_COMMIT only (<sys/beep.h> is kernel-private,
# system/header does not ship it)
CPPFLAGS+=	-nostdinc -I$(SRC_DIR)/usr/src/uts/intel \
		-I$(SRC_DIR)/usr/src/uts/common
# CERRWARN of uts/Makefile.uts (release) and uts/intel/audiohd/Makefile
CWARN=		-Wall -Werror -Winline -Wno-missing-braces -Wno-sign-compare \
		-Wno-unused-parameter -Wno-missing-field-initializers \
		-Wno-unused -Wno-empty-body -Wno-maybe-uninitialized \
		-Wno-switch -Wno-parentheses

all: $(BUILD_DIR)/$(MODULE)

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
	$(GTAR) -xzf $< -C $(BUILD_DIR) --wildcards \
	    '$(COMPONENT_SRC)/usr/src/uts/common/*.h' \
	    '$(COMPONENT_SRC)/usr/src/uts/intel/*.h' \
	    $(COMPONENT_SRC)/usr/src/uts/common/io/audio/drv/audiohd \
	    $(COMPONENT_SRC)/usr/src/man/man4d/audiohd.4d
	touch $@

$(BUILD_DIR)/.patched: $(BUILD_DIR)/.unpacked $(wildcard patches/*.patch)
	for p in patches/*.patch; do \
		echo "== $$p"; \
		$(GPATCH) -d $(SRC_DIR) -p1 -N --no-backup-if-mismatch < $$p || exit 1; \
	done
	touch $@

$(BUILD_DIR)/%.o: $(BUILD_DIR)/.patched
	$(CC) $(CFLAGS) $(CPPFLAGS) $(CWARN) -c -o $@ $(DRV_DIR)/$*.c

$(BUILD_DIR)/$(MODULE): $(OBJS:%=$(BUILD_DIR)/%)
	# relative -o: ld -r names its output in a FILE symbol (no build path)
	cd $(@D) && $(LD) -r -dy -N drv/audio -o $(@F).tmp $(OBJS:%=$(BUILD_DIR)/%)
	$(CTFCONVERT) -l $(COMPONENT_NAME) -o $@.tmp $@.tmp
	mv $@.tmp $@
	/usr/bin/digest -a sha256 $@

# Every symbol the module leaves undefined must be defined by the running
# kernel (unix, genunix) or by drv/audio (its -N dependency).
# KERNEL_ROOT: the kernel to check against (default: the running one; for
# another osnet build its proto root, e.g. osnet-apple's)
KERNEL_ROOT?=
KERNEL_OBJS=	$(KERNEL_ROOT)/platform/i86pc/kernel/amd64/unix \
		$(KERNEL_ROOT)/kernel/amd64/genunix \
		$(KERNEL_ROOT)/kernel/drv/amd64/audio
check: $(BUILD_DIR)/$(MODULE)
	/usr/bin/nm -u -h $(BUILD_DIR)/$(MODULE) | awk '{print $$NF}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/undef.txt
	for k in $(KERNEL_OBJS); do /usr/bin/nm -h -g $$k; done | \
	    awk -F'|' '$$7 !~ /UNDEF/ {gsub(/ /,"",$$8); print $$8}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/kdefs.txt
	@missing=`LC_ALL=C comm -23 $(BUILD_DIR)/undef.txt $(BUILD_DIR)/kdefs.txt`; \
	if [ -n "$$missing" ]; then echo "undefined: $$missing"; exit 1; fi; \
	echo "check: all `wc -l < $(BUILD_DIR)/undef.txt` undefined symbols \
	    of $(MODULE) are in unix, genunix or drv/audio"
	/usr/bin/elfdump -d $(BUILD_DIR)/$(MODULE) | grep NEEDED

# The IPS package: our driver/audio/audiohd, same name and contents as
# OpenIndiana's, at $(OSNET_VERSION).1 in our publisher (audiohd-apple.p5m).
# OSNET_VERSION is the target OS build, whose illumos-gate commit
# (pkg contents -m driver/audio/audiohd: illumos-gate.info.git-rev) must be
# GATE_COMMIT.  For a new OS build: set both, the archive hash, gmake
# clean publish, then pkg install the new version (notes, section 6).
OSNET_VERSION=	0.5.11-2026.0.0.23512
# .1 GPIO fix; .2 + HDMI/DP pins (0002); .3 + HDMI setup with a bring-up pin log;
# .4 HDMI setup on ATI/AMD codecs (0003) without the log; .5 HDMI/DP output
# only on GPU controllers without streams in GCAP (0004: O_RDWR was silent);
# .6 monitor name and presence of HDMI/DP outputs (0005, hdmi-connected);
# .7 0005 with "HDMI: "/"DisplayPort: " before each name;
# .8 Haswell/Broadwell display audio: i915n's power and CDCLK (0006), the
# function group's node range without a node past its end (0007), all
# converters and pins of Intel's Haswell..Kaby Lake HDMI codecs, in D0 (0008)
# .9 MacBook Pro 14,3: Cirrus CS8409 bridge, MAX98706 amplifiers, CS42L83
# headphones, 44.1 kHz/24 bit (0009; speakers play on the machine, final6)
# .10 speakers at -6 dB by default (0010; -24 dB was too quiet); .11 last
# on 23395 (586678ac)
# 23464.1: 0001-0010 on e01c3f9b46, gate headers only; 23512.1: 0001-0010
# on 478432bc6f (hipster osnet of 2026-12-01)
PKG_VERSION=	$(OSNET_VERSION).1
GATE_SHORT=	$(shell echo $(GATE_COMMIT) | cut -c1-10)
REPO?=		$(HOME)/oi-local-repo
# the publish gate (tools/oi-manifest-gate.sh): new version, no
# build-host paths or names
GATE?=		$(HOME)/src/oi-userland/tools/oi-manifest-gate
PUBLISHER?=	oi-local
PROTO=		$(BUILD_DIR)/proto

publish: check
	rm -rf $(PROTO)
	mkdir -p $(PROTO)
	cp $(BUILD_DIR)/$(MODULE) $(PROTO)/audiohd
	cp $(DRV_DIR)/audiohd.conf $(PROTO)/audiohd.conf
	cp $(SRC_DIR)/usr/src/man/man4d/audiohd.4d $(PROTO)/audiohd.4d
	cp $(COMPONENT_LICENSE_FILE) $(PROTO)/
	/usr/bin/pkgmogrify -D PKG_VERSION=$(PKG_VERSION) \
	    -D OSNET_VERSION=$(OSNET_VERSION) -D GATE_COMMIT=$(GATE_COMMIT) \
	    -D GATE_SHORT=$(GATE_SHORT) $(COMPONENT_NAME).p5m > $(BUILD_DIR)/manifest
	/usr/bin/pkglint $(BUILD_DIR)/manifest
	$(GATE) $(REPO) $(BUILD_DIR)/manifest $(PROTO)
	/usr/bin/pkgsend -s $(REPO) publish -d $(PROTO) \
	    --fmri-in-manifest $(BUILD_DIR)/manifest

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all check clean publish
