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
# usbkbm-ledid: illumos' usbkbm(4M) with the LED output report sent with
# its report id (patches/0001): the Caps Lock LED of the T2 Macs' internal
# keyboard, which stalls the bare boot-protocol byte.  Built out of tree
# from the pristine illumos-gate snapshot of the OS build (as
# ports/usbvc-v4l2), linked as uts/intel/usbkbm/Makefile
# (-N misc/usba -N misc/kbtrans -N misc/hidparser).  The module replaces
# /kernel/strmod/amd64/usbkbm (package driver/usb).
# Packaged as osnet-apple patch 0017 (driver/usb 23512.3); this port only
# builds the module for a test kit.
#
#   gmake / gmake check / gmake clean  (GNU make, on OI)

COMPONENT_NAME=		usbkbm-ledid
# OI 23395 (the MacBook Pro 16,1's osnet): illumos-gate 586678ac1b
GATE_COMMIT=		586678ac1bcbd77644a6ec4dac7f79d676cfb4ec
COMPONENT_ARCHIVE_HASH=	\
	sha256:ad278ac9dcb58e92e0a441a5a302c25692ca4c1ee435d7464b79858c04e40acf
COMPONENT_SRC=		illumos-gate-$(GATE_COMMIT)
COMPONENT_ARCHIVE=	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_URL=	\
	https://github.com/illumos/illumos-gate/archive/$(GATE_COMMIT).tar.gz
ARCHIVE_DIR?=		$(HOME)/src/oi-userland/archives

BUILD_DIR=		$(CURDIR)/build
SRC_DIR=		$(BUILD_DIR)/$(COMPONENT_SRC)
UTS_DIR=		$(SRC_DIR)/usr/src/uts/common
DRV_DIR=		$(UTS_DIR)/io/usb/clients/usbkbm
MODULE=			usbkbm

CC=			/usr/gcc/10/bin/gcc
LD=			/usr/bin/ld
CTFCONVERT=		/opt/onbld/bin/i386/ctfconvert
GTAR=			/usr/bin/gtar
GPATCH=			/usr/bin/gpatch

CFLAGS=		-m64 -Ui386 -U__i386 -O2 -std=gnu99
CFLAGS+=	-ffile-prefix-map=$(HOME)=/build
CFLAGS+=	-ffile-prefix-map=$(CURDIR)=/usr/src/ports/usbkbm-ledid
CFLAGS+=	-Wa,--debug-prefix-map,$(HOME)=/build
CFLAGS+=	-Wa,--debug-prefix-map,$(CURDIR)=/usr/src/ports/usbkbm-ledid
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
		-nostdinc -I$(SRC_DIR)/usr/src/uts/intel -I$(UTS_DIR)
CWARN=		-Wall -Werror -Wno-missing-braces -Wno-sign-compare \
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
	    $(COMPONENT_SRC)/usr/src/uts/common/io/usb/clients/usbkbm
	touch $@

$(BUILD_DIR)/.patched: $(BUILD_DIR)/.unpacked $(wildcard patches/*.patch)
	for p in patches/*.patch; do \
		echo "== $$p"; \
		$(GPATCH) -d $(SRC_DIR) -p1 -N --no-backup-if-mismatch < $$p || exit 1; \
	done
	touch $@

$(BUILD_DIR)/usbkbm.o: $(BUILD_DIR)/.patched
	$(CC) $(CFLAGS) $(CPPFLAGS) $(CWARN) -c -o $@ $(DRV_DIR)/usbkbm.c

$(BUILD_DIR)/$(MODULE): $(BUILD_DIR)/usbkbm.o
	# relative -o: ld -r names its output in a FILE symbol (no build path)
	cd $(@D) && $(LD) -r -dy -N misc/usba -N misc/kbtrans \
	    -N misc/hidparser -o $(@F).tmp usbkbm.o
	$(CTFCONVERT) -l $(COMPONENT_NAME) -o $@.tmp $@.tmp
	mv $@.tmp $@
	/usr/bin/digest -a sha256 $@

KERNEL_ROOT?=
KERNEL_OBJS=	$(KERNEL_ROOT)/platform/i86pc/kernel/amd64/unix \
		$(KERNEL_ROOT)/kernel/amd64/genunix \
		$(KERNEL_ROOT)/kernel/misc/amd64/usba \
		$(KERNEL_ROOT)/kernel/misc/amd64/kbtrans \
		$(KERNEL_ROOT)/kernel/misc/amd64/hidparser
check: $(BUILD_DIR)/$(MODULE)
	/usr/bin/nm -u -h $(BUILD_DIR)/$(MODULE) | awk '{print $$NF}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/undef.txt
	for k in $(KERNEL_OBJS); do /usr/bin/nm -h -g $$k; done | \
	    awk -F'|' '$$7 !~ /UNDEF/ {gsub(/ /,"",$$8); print $$8}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/kdefs.txt
	@missing=`LC_ALL=C comm -23 $(BUILD_DIR)/undef.txt $(BUILD_DIR)/kdefs.txt`; \
	if [ -n "$$missing" ]; then echo "undefined: $$missing"; exit 1; fi; \
	echo "check: all `wc -l < $(BUILD_DIR)/undef.txt` undefined symbols \
	    of usbkbm are in the kernel"

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all check clean
