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

# bwfm: Broadcom FullMAC Wi-Fi over PCIe (msgbuf protocol), first for the
# BCM4364 (PCI 14e4:4464, subsystem 106b:07bf) of the MacBook Pro 16,1
# and the other T2 Macs.  Plan: notes/mbp16-bcm4364-wifi.md.
#
# Stage 1 (this recipe now): the illumos attachment as a probe -- PCI
# function, BAR0/BAR2 mapping, chip id, OTP board parameters, Apple's
# ACPI firmware selection (module-instance, RWCV) and the firmware files
# found under /kernel/firmware/bwfm; no firmware download, DMA or
# interrupts.  Stage 2 adds OpenBSD's bwfm(4) (sys/dev/ic/bwfm.c,
# sys/dev/pci/if_bwfm_pci.c, ISC) as pristine files + patches/ and a
# GLDv3/net80211 attachment, as our urtwn port does for urtwn(4).
#
# The kernel headers come from the pristine illumos-gate snapshot of the
# osnet build the module is made for (as ports/applegmux: ACPICA headers
# are not installed).
#
# Run on OpenIndiana with GNU make:
#   gmake            extract headers, build ./build/bwfm
#   gmake check      OTP/board-type unit test; every undefined symbol
#                    must be in unix, genunix or misc/acpica
#   gmake publish    package driver/network/bwfm into $(REPO) (not before
#                    stage 2: the probe is loaded by hand for its test)
#   gmake clean      remove ./build

COMPONENT_NAME=		bwfm
GATE_COMMIT=		478432bc6ffb6e53c6cf827fefe887e539197106
GATE_SHORT=		478432bc6f
OSNET_VERSION=		0.5.11-2026.0.0.23512
COMPONENT_SRC=		illumos-gate-$(GATE_COMMIT)
COMPONENT_ARCHIVE=	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_HASH=	\
	sha256:882534774f359f847769a4ed1eb5a49ddbf2c0ea0a09aa622dd0281dacdb774e
COMPONENT_ARCHIVE_URL=	\
	https://github.com/illumos/illumos-gate/archive/$(GATE_COMMIT).tar.gz
COMPONENT_LICENSE=	CDDL-1.0
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license

# 23512.0: stage 1, the probe
PKG_VERSION=		$(OSNET_VERSION).0
REPO?=			$(HOME)/oi-local-repo
GATE?=			$(HOME)/src/oi-userland/tools/oi-manifest-gate
ARCHIVE_DIR?=		$(HOME)/src/oi-userland/archives
BUILD_DIR=		$(CURDIR)/build
HDR_DIR=		$(BUILD_DIR)/$(COMPONENT_SRC)/usr/src/uts
SRC=			$(CURDIR)/src
PROTO=			$(BUILD_DIR)/proto

CC=			/usr/gcc/14/bin/gcc
LD=			/usr/bin/ld
CTFCONVERT=		/opt/onbld/bin/i386/ctfconvert
GTAR=			/usr/bin/gtar

OBJS=		$(BUILD_DIR)/bwfm_illumos.o
HDRS=		$(SRC)/bwfm_illumos.h

# As ports/applegmux: the flags cw hands gcc for an amd64 kernel module.
CFLAGS=		-m64 -Ui386 -U__i386 -O2 -std=gnu99
# no build host paths in the objects (__FILE__, debug info)
CFLAGS+=	-ffile-prefix-map=$(HOME)=/build
CFLAGS+=	-ffile-prefix-map=$(CURDIR)=/usr/src/ports/bwfm
CFLAGS+=	-Wa,--debug-prefix-map,$(HOME)=/build
CFLAGS+=	-Wa,--debug-prefix-map,$(CURDIR)=/usr/src/ports/bwfm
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
		-D_ELF64 -D_DDI_STRICT -Dsun -D__sun -D__SVR4 \
		-I$(SRC) -nostdinc -I$(HDR_DIR)/i86pc -I$(HDR_DIR)/intel \
		-I$(HDR_DIR)/common
CWARN=		-Wall -Werror -Wno-missing-braces -Wno-sign-compare \
		-Wno-unused-parameter -Wno-missing-field-initializers \
		-Wno-empty-body -Wno-parentheses

all: $(BUILD_DIR)/bwfm

$(ARCHIVE_DIR)/$(COMPONENT_ARCHIVE):
	mkdir -p $(ARCHIVE_DIR)
	/usr/bin/curl -fL -o $@.part $(COMPONENT_ARCHIVE_URL)
	mv $@.part $@

# The kernel header trees of GATE_COMMIT
$(BUILD_DIR)/.headers: $(ARCHIVE_DIR)/$(COMPONENT_ARCHIVE)
	test "sha256:`/usr/bin/digest -a sha256 $<`" = \
	    "$(COMPONENT_ARCHIVE_HASH)" || \
	    { echo "$<: wrong sha256" >&2; exit 1; }
	mkdir -p $(BUILD_DIR)
	$(GTAR) -xzf $< -C $(BUILD_DIR) --wildcards \
	    '$(COMPONENT_SRC)/usr/src/uts/common/*.h' \
	    '$(COMPONENT_SRC)/usr/src/uts/intel/*.h' \
	    '$(COMPONENT_SRC)/usr/src/uts/i86pc/*.h'
	touch $@

$(BUILD_DIR)/%.o: $(SRC)/%.c $(HDRS) $(BUILD_DIR)/.headers
	$(CC) $(CFLAGS) $(CPPFLAGS) $(CWARN) -c -o $(@:$(CURDIR)/%=%) $<

$(BUILD_DIR)/bwfm: $(OBJS)
	# relative -o: ld -r names its output in a FILE symbol (no build path)
	cd $(@D) && $(LD) -r -dy -N misc/acpica -o $(@F).tmp \
	    $(OBJS:$(BUILD_DIR)/%=%)
	$(CTFCONVERT) -l $(COMPONENT_NAME) -o $@.tmp $@.tmp
	mv $@.tmp $@
	/usr/bin/digest -a sha256 $@

# The OTP parser and board-type list, cut out of src/bwfm_illumos.c, and
# their userland test (files/bwfm_otp_test.c).
$(BUILD_DIR)/bwfm_otp.h: $(SRC)/bwfm_illumos.c
	mkdir -p $(BUILD_DIR)
	/usr/bin/sed -n '/bwfm otp: begin/,/bwfm otp: end/p' $< > $@
	test -s $@

$(BUILD_DIR)/bwfm_otp_test: files/bwfm_otp_test.c $(BUILD_DIR)/bwfm_otp.h \
    $(HDRS)
	$(CC) -m64 -O2 -std=gnu99 -Wall -Wextra -Werror -Wno-sign-compare \
	    -Wno-unused-function -I$(SRC) -I$(BUILD_DIR) \
	    -o $(@:$(CURDIR)/%=%) files/bwfm_otp_test.c

# Every symbol the module leaves undefined must be defined by the running
# kernel (unix, genunix) or by misc/acpica.
# KERNEL_ROOT: the kernel to check against (default: the running one)
KERNEL_ROOT?=
KERNEL_OBJS=	$(KERNEL_ROOT)/platform/i86pc/kernel/amd64/unix \
		$(KERNEL_ROOT)/kernel/amd64/genunix \
		$(KERNEL_ROOT)/kernel/misc/amd64/acpica

check: $(BUILD_DIR)/bwfm $(BUILD_DIR)/bwfm_otp_test
	$(BUILD_DIR)/bwfm_otp_test
	/usr/bin/nm -u -h $(BUILD_DIR)/bwfm | awk '{print $$NF}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/undef.txt
	for k in $(KERNEL_OBJS); do /usr/bin/nm -h -g $$k; done | \
	    awk -F'|' '$$7 !~ /UNDEF/ {gsub(/ /,"",$$8); print $$8}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/kdefs.txt
	@missing=`LC_ALL=C comm -23 $(BUILD_DIR)/undef.txt $(BUILD_DIR)/kdefs.txt`; \
	if [ -n "$$missing" ]; then echo "undefined: $$missing"; exit 1; fi; \
	echo "check: all `wc -l < $(BUILD_DIR)/undef.txt` undefined symbols \
	    of bwfm are in unix, genunix or misc/acpica"
	/usr/bin/elfdump -d $(BUILD_DIR)/bwfm | grep NEEDED

publish: all check
	rm -rf $(PROTO)
	mkdir -p $(PROTO)
	cp $(BUILD_DIR)/bwfm $(COMPONENT_LICENSE_FILE) $(PROTO)/
	/usr/bin/pkgmogrify -D PKG_VERSION=$(PKG_VERSION) \
	    -D OSNET_VERSION=$(OSNET_VERSION) -D GATE_COMMIT=$(GATE_COMMIT) \
	    -D GATE_SHORT=$(GATE_SHORT) \
	    -D COMPONENT_LICENSE="$(COMPONENT_LICENSE)" \
	    $(COMPONENT_NAME).p5m > $(BUILD_DIR)/manifest
	/usr/bin/pkglint $(BUILD_DIR)/manifest
	$(GATE) $(REPO) $(BUILD_DIR)/manifest $(PROTO)
	/usr/bin/pkgsend -s $(REPO) publish -d $(PROTO) \
	    --fmri-in-manifest $(BUILD_DIR)/manifest

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all check publish clean
