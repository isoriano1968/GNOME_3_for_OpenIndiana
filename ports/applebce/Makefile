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

# applebce: the Apple T2's Buffer Copy Engine (PCI 106b:1801) and the
# virtual USB host controller behind it (internal keyboard, trackpad,
# Touch Bar, camera of the 2018-2020 T2 Macs).  Our own driver (CDDL); the
# register map and the protocol are those the Linux t2linux drivers
# document.  See notes/macbookpro16-1-t2-bce.md.
#
# Engine bring-up, the VHCI queues and commands, and a USBA host
# controller (root hub, devices, control/bulk/interrupt transfers).  For
# osnet 23512 (hipster of 2026-12-01; 23395.1 was for the OI-Mac r1 kernel).
#
# Run on OpenIndiana with GNU make:
#   gmake            build ./build/applebce
#   gmake check      every undefined symbol must be in the kernel
#   gmake publish    the IPS package driver/usb/applebce into REPO
#   gmake clean      remove ./build

COMPONENT_NAME=		applebce
COMPONENT_LICENSE=	CDDL-1.0
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license
OSNET_VERSION=		0.5.11-2026.0.0.23512
# 23395.1: first package (VHCI host, selective suspend, quiet by default);
# 23512.1: the same driver on 478432bc6f (hipster osnet of 2026-12-01);
# 23512.2: applebce 11faf069 (timestamp at soft interrupt level, wedged
# VHCI fails fast, autosuspend off, last key press for appletp's disable
# while typing) and applebce.conf (attach at boot, never auto-detached);
# 23512.3: key presses as edges (keys held or sent again are no presses)
# with their modifiers and held keys, applebce_keypress_get() for
# appletp's libinput-style disable while typing;
# 23512.4: the internal keyboard's Fn key for appletb
# (applebce_fn_register()), so appletb no longer takes the keyboard;
# 23512.6 (.5 is taken by the appletbfb work): endpoint recovery (abort
# halt, reset) on its own task queue, so the event task queue always
# answers the T2's requests; a control timeout is a cancel only (no
# ENDPOINT_RESET), as the reference;
# 23512.7 (.6 and the appletbfb work; .5 not published): more Fn
# listeners (applebce_fn_add/remove(), for appletbfb's Touch Bar daemon)
# and bulk transfers up to 512 KB (a whole Touch Bar frame in one
# transfer, as Linux appletbdrm sends it);
# 23512.8: bulk IN keeps up to four requests on the T2 (as many as
# ENDPOINT_CREATE declares, as the reference's transfer queues), posted
# again after the T2 pauses and resumes the endpoint; ENDPOINT_RESET
# only after a stall; the endpoint state log is debug only (FaceTime
# camera stream stopped after a pause/resume storm);
# 23512.9: the internal keyboard's Fn combinations as Linux hid-apple
# (Fn+Backspace = Delete, Fn+Return = Insert, Fn+arrows = Page Up/Down,
# Home/End), chosen when a key goes down (applebce_fn_keys = 0 turns
# them off);
# 23512.10: endpoints stay on the T2 after their pipe closes (until the
# device goes, SET_INTERFACE/SET_CONFIGURATION or another alternate
# setting replaces them), as Linux; the T2's TRANSFER_REQUEST after
# appletbfb's detach no longer gets lost, so the Touch Bar display
# attaches again (its first bulk OUT timed out before)
PKG_VERSION=		$(OSNET_VERSION).10
REPO?=			$(HOME)/oi-local-repo
GATE?=			$(HOME)/src/oi-userland/tools/oi-manifest-gate
PROTO=			$(BUILD_DIR)/proto

BUILD_DIR=		$(CURDIR)/build
SRC=			$(CURDIR)/src

CC=			/usr/gcc/14/bin/gcc
LD=			/usr/bin/ld
CTFCONVERT=		/opt/onbld/bin/i386/ctfconvert

OBJS=		$(BUILD_DIR)/applebce.o $(BUILD_DIR)/applebce_bce.o \
		$(BUILD_DIR)/applebce_vhci.o $(BUILD_DIR)/applebce_usba.o
HDRS=		$(SRC)/applebce.h $(SRC)/applebce_reg.h $(SRC)/applebce_vhci.h

# The USBA headers are not installed (system/header has no sys/usb): they
# come from the pristine illumos-gate snapshot of the kernel the module is
# built for (as ports/applegmux's ACPI headers): 478432bc6f = osnet 23512.
GATE_COMMIT=		478432bc6ffb6e53c6cf827fefe887e539197106
COMPONENT_SRC=		illumos-gate-$(GATE_COMMIT)
COMPONENT_ARCHIVE=	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_HASH=	\
	sha256:882534774f359f847769a4ed1eb5a49ddbf2c0ea0a09aa622dd0281dacdb774e
COMPONENT_ARCHIVE_URL=	\
	https://github.com/illumos/illumos-gate/archive/$(GATE_COMMIT).tar.gz
ARCHIVE_DIR?=		$(HOME)/src/oi-userland/archives
HDR_DIR=		$(BUILD_DIR)/$(COMPONENT_SRC)/usr/src/uts

# As ports/applegmux: the flags cw hands gcc for an amd64 kernel module.
CFLAGS=		-m64 -Ui386 -U__i386 -O2 -std=gnu99
# no build host paths in the objects (__FILE__, debug info)
CFLAGS+=	-ffile-prefix-map=$(HOME)=/build
CFLAGS+=	-ffile-prefix-map=$(CURDIR)=/usr/src/ports/applebce
CFLAGS+=	-Wa,--debug-prefix-map,$(HOME)=/build
CFLAGS+=	-Wa,--debug-prefix-map,$(CURDIR)=/usr/src/ports/applebce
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
		-D_ELF64 -D_DDI_STRICT -Dsun -D__sun -D__SVR4 -I$(SRC) \
		-I$(HDR_DIR)/common
CWARN=		-Wall -Werror -Wno-missing-braces -Wno-sign-compare \
		-Wno-unused-parameter -Wno-missing-field-initializers \
		-Wno-empty-body -Wno-parentheses

all: $(BUILD_DIR)/applebce

$(ARCHIVE_DIR)/$(COMPONENT_ARCHIVE):
	mkdir -p $(ARCHIVE_DIR)
	/usr/bin/curl -fL -o $@.part $(COMPONENT_ARCHIVE_URL)
	mv $@.part $@

# Only the headers the system does not install
$(BUILD_DIR)/.headers: $(ARCHIVE_DIR)/$(COMPONENT_ARCHIVE)
	test "sha256:`/usr/bin/digest -a sha256 $<`" = \
	    "$(COMPONENT_ARCHIVE_HASH)" || \
	    { echo "$<: wrong sha256" >&2; exit 1; }
	mkdir -p $(BUILD_DIR)
	/usr/bin/gtar -xzf $< -C $(BUILD_DIR) \
	    $(COMPONENT_SRC)/usr/src/uts/common/sys/usb
	touch $@

$(BUILD_DIR)/%.o: $(SRC)/%.c $(HDRS) $(BUILD_DIR)/.headers
	mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(CWARN) -c -o $(@:$(CURDIR)/%=%) $<

$(BUILD_DIR)/applebce: $(OBJS)
	# relative -o: ld -r names its output in a FILE symbol (no build path)
	cd $(@D) && $(LD) -r -dy -N misc/usba -o $(@F).tmp $(OBJS:$(BUILD_DIR)/%=%)
	if [ -x $(CTFCONVERT) ]; then \
	    $(CTFCONVERT) -l $(COMPONENT_NAME) -o $@.tmp $@.tmp; fi
	mv $@.tmp $@
	/usr/bin/digest -a sha256 $@

# Every symbol the module leaves undefined must be defined by the running
# kernel (unix, genunix) or by misc/usba.
KERNEL_ROOT?=
KERNEL_OBJS=	$(KERNEL_ROOT)/platform/i86pc/kernel/amd64/unix \
		$(KERNEL_ROOT)/kernel/amd64/genunix \
		$(KERNEL_ROOT)/kernel/misc/amd64/usba

check: $(BUILD_DIR)/applebce
	/usr/bin/nm -u -h $(BUILD_DIR)/applebce | awk '{print $$NF}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/undef.txt
	for k in $(KERNEL_OBJS); do /usr/bin/nm -h -g $$k; done | \
	    awk -F'|' '$$7 !~ /UNDEF/ {gsub(/ /,"",$$8); print $$8}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/kdefs.txt
	@missing=`LC_ALL=C comm -23 $(BUILD_DIR)/undef.txt $(BUILD_DIR)/kdefs.txt`; \
	if [ -n "$$missing" ]; then echo "undefined: $$missing"; exit 1; fi; \
	echo "check: all `wc -l < $(BUILD_DIR)/undef.txt` undefined symbols \
	    of applebce are in unix, genunix or misc/usba"

publish: all check
	rm -rf $(PROTO)
	mkdir -p $(PROTO)
	cp $(BUILD_DIR)/applebce $(COMPONENT_NAME).conf \
	    $(COMPONENT_LICENSE_FILE) $(PROTO)/
	/usr/bin/pkgmogrify -D PKG_VERSION=$(PKG_VERSION) \
	    -D OSNET_VERSION=$(OSNET_VERSION) -D GATE_COMMIT=$(GATE_COMMIT) \
	    -D COMPONENT_LICENSE="$(COMPONENT_LICENSE)" \
	    $(COMPONENT_NAME).p5m > $(BUILD_DIR)/manifest
	/usr/bin/pkglint $(BUILD_DIR)/manifest
	$(GATE) $(REPO) $(BUILD_DIR)/manifest $(PROTO)
	/usr/bin/pkgsend -s $(REPO) publish -d $(PROTO) \
	    --fmri-in-manifest $(BUILD_DIR)/manifest

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all check publish clean
