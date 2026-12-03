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

# appletp: the multitouch trackpad of the T2 Macs (USB, behind applebce),
# as a VUID mouse with the gestures of atopcase (tap to click, two-finger
# right click, two-finger scrolling).  Our own driver (CDDL).
#
# Run on OpenIndiana with GNU make:
#   gmake            build ./build/appletp and the devfsadm link module
#   gmake check      every undefined symbol must be in the kernel
#   gmake publish    the package driver/input/appletp into $(REPO)

COMPONENT_NAME=		appletp
COMPONENT_LICENSE=	CDDL-1.0
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license

# USBA headers from the pristine gate of the target kernel (as applebce)
GATE_COMMIT=		478432bc6ffb6e53c6cf827fefe887e539197106
OSNET_VERSION=		0.5.11-2026.0.0.23512
COMPONENT_SRC=		illumos-gate-$(GATE_COMMIT)
COMPONENT_ARCHIVE=	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_HASH=	\
	sha256:882534774f359f847769a4ed1eb5a49ddbf2c0ea0a09aa622dd0281dacdb774e
COMPONENT_ARCHIVE_URL=	\
	https://github.com/illumos/illumos-gate/archive/$(GATE_COMMIT).tar.gz
ARCHIVE_DIR?=		$(HOME)/src/oi-userland/archives

# 23395.1: first package; 23512.1: the same driver on 478432bc6f (hipster
# osnet of 2026-12-01)
# 23512.2: disable while typing, /dev/appletp/ctl + appletpctl(8),
# palm off until calibrated (appletp 0a039701), appletp.conf (never
# auto-detached); 23512.3: disable while typing as libinput's dwt (only
# touches that begin while typing; key presses from applebce 23512.3, not
# held keys, shortcuts or non-typing keys; 200 ms after a single key,
# dwt-ms 500 during typing)
PKG_VERSION=		$(OSNET_VERSION).3
# the applebce with applebce_keypress_get()
APPLEBCE_VERSION=	$(OSNET_VERSION).3
REPO?=			$(HOME)/oi-local-repo
GATE?=			$(HOME)/src/oi-userland/tools/oi-manifest-gate

BUILD_DIR=		$(CURDIR)/build
PROTO=			$(BUILD_DIR)/proto
SRC=			$(CURDIR)/src
HDR_DIR=		$(BUILD_DIR)/$(COMPONENT_SRC)/usr/src/uts

CC=			/usr/gcc/14/bin/gcc
LD=			/usr/bin/ld
CTFCONVERT=		/opt/onbld/bin/i386/ctfconvert
LINKMOD=		appletp_link.so

CFLAGS=		-m64 -Ui386 -U__i386 -O2 -std=gnu99
CFLAGS+=	-ffile-prefix-map=$(HOME)=/build
CFLAGS+=	-ffile-prefix-map=$(CURDIR)=/usr/src/ports/appletp
CFLAGS+=	-Wa,--debug-prefix-map,$(HOME)=/build
CFLAGS+=	-Wa,--debug-prefix-map,$(CURDIR)=/usr/src/ports/appletp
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
		-I$(CURDIR)/../applebce/src \
		-I$(HDR_DIR)/common
CWARN=		-Wall -Werror -Wno-missing-braces -Wno-sign-compare \
		-Wno-unused-parameter -Wno-missing-field-initializers \
		-Wno-empty-body -Wno-parentheses

all: $(BUILD_DIR)/appletp $(BUILD_DIR)/$(LINKMOD) $(BUILD_DIR)/appletpctl

$(ARCHIVE_DIR)/$(COMPONENT_ARCHIVE):
	mkdir -p $(ARCHIVE_DIR)
	/usr/bin/curl -fL -o $@.part $(COMPONENT_ARCHIVE_URL)
	mv $@.part $@

$(BUILD_DIR)/.headers: $(ARCHIVE_DIR)/$(COMPONENT_ARCHIVE)
	test "sha256:`/usr/bin/digest -a sha256 $<`" = \
	    "$(COMPONENT_ARCHIVE_HASH)" || \
	    { echo "$<: wrong sha256" >&2; exit 1; }
	mkdir -p $(BUILD_DIR)
	/usr/bin/gtar -xzf $< -C $(BUILD_DIR) \
	    $(COMPONENT_SRC)/usr/src/uts/common/sys/usb
	touch $@

$(BUILD_DIR)/appletp.o: $(SRC)/appletp.c $(SRC)/appletp_io.h \
		$(CURDIR)/../applebce/src/applebce.h $(BUILD_DIR)/.headers
	$(CC) $(CFLAGS) $(CPPFLAGS) $(CWARN) -c -o $(@:$(CURDIR)/%=%) $<

$(BUILD_DIR)/appletp: $(BUILD_DIR)/appletp.o
	# relative -o: ld -r names its output in a FILE symbol (no build path)
	cd $(@D) && $(LD) -r -dy -N misc/usba -N drv/applebce -o $(@F).tmp \
	    appletp.o
	if [ -x $(CTFCONVERT) ]; then \
	    $(CTFCONVERT) -l $(COMPONENT_NAME) -o $@.tmp $@.tmp; fi
	mv $@.tmp $@
	/usr/bin/digest -a sha256 $@

$(BUILD_DIR)/appletpctl: files/appletpctl.c $(SRC)/appletp_io.h
	mkdir -p $(BUILD_DIR)
	$(CC) -m64 -O2 -std=gnu99 -Wall -Wextra -Werror -I$(SRC) \
	    -o $(@:$(CURDIR)/%=%) files/appletpctl.c

$(BUILD_DIR)/$(LINKMOD): files/appletp_link.c
	mkdir -p $(BUILD_DIR)
	$(CC) -m32 -O2 -std=gnu17 -Wall -Wextra -Werror -fPIC -shared \
	    -Wl,-h$(LINKMOD) -o $(@:$(CURDIR)/%=%) $< -ldevinfo -lc

KERNEL_ROOT?=
KERNEL_OBJS=	$(KERNEL_ROOT)/platform/i86pc/kernel/amd64/unix \
		$(KERNEL_ROOT)/kernel/amd64/genunix \
		$(KERNEL_ROOT)/kernel/drv/amd64/applebce \
		$(KERNEL_ROOT)/kernel/misc/amd64/usba

check: $(BUILD_DIR)/appletp
	/usr/bin/nm -u -h $(BUILD_DIR)/appletp | awk '{print $$NF}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/undef.txt
	for k in $(KERNEL_OBJS); do /usr/bin/nm -h -g $$k; done | \
	    awk -F'|' '$$7 !~ /UNDEF/ {gsub(/ /,"",$$8); print $$8}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/kdefs.txt
	@missing=`LC_ALL=C comm -23 $(BUILD_DIR)/undef.txt $(BUILD_DIR)/kdefs.txt`; \
	if [ -n "$$missing" ]; then echo "undefined: $$missing"; exit 1; fi; \
	echo "check: all `wc -l < $(BUILD_DIR)/undef.txt` undefined symbols \
	    of appletp are in unix, genunix, misc/usba or drv/applebce"

publish: all check
	rm -rf $(PROTO)
	mkdir -p $(PROTO)
	cp $(BUILD_DIR)/appletp $(BUILD_DIR)/$(LINKMOD) $(BUILD_DIR)/appletpctl \
	    $(COMPONENT_NAME).conf files/appletp.exec_attr \
	    $(COMPONENT_LICENSE_FILE) files/60-appletp-trackpad.conf \
	    files/appletp-xorg files/appletp-xorg.xml $(PROTO)/
	/usr/sbin/svccfg validate files/appletp-xorg.xml
	/usr/bin/pkgmogrify -D PKG_VERSION=$(PKG_VERSION) \
	    -D OSNET_VERSION=$(OSNET_VERSION) -D GATE_COMMIT=$(GATE_COMMIT) \
	    -D APPLEBCE_VERSION=$(APPLEBCE_VERSION) \
	    -D COMPONENT_LICENSE="$(COMPONENT_LICENSE)" \
	    $(COMPONENT_NAME).p5m > $(BUILD_DIR)/manifest
	/usr/bin/pkglint $(BUILD_DIR)/manifest
	$(GATE) $(REPO) $(BUILD_DIR)/manifest $(PROTO)
	/usr/bin/pkgsend -s $(REPO) publish -d $(PROTO) \
	    --fmri-in-manifest $(BUILD_DIR)/manifest

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all check publish clean
