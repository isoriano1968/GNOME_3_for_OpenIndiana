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


# driver/input/appletb: the Touch Bar of the MacBook Pro 2016-2017 (Apple T1
# "iBridge", USB 05ac:8600) and 2018-2020 (T2).  On the T1 it binds both
# HID interfaces of the iBridge: the Touch Bar interface (mode, keys: it
# is their keyboard) and the light sensor interface (display state).  See src/appletb.c and
# notes/macbookpro-2017-drivers.md 5f.  New code (CDDL); the Linux
# apple-ib-tb driver was a reference for the protocol only.
#
# Run on OpenIndiana with GNU make:
#   gmake            build ./build/appletb
#   gmake check      unit test of the descriptor lookup; every undefined
#                    symbol must be in the kernel or misc/usba
#   gmake publish    package driver/input/appletb into $(REPO)
#   gmake clean      remove ./build

COMPONENT_NAME=		appletb
COMPONENT_LICENSE=	CDDL-1.0
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license
# The kernel headers (uts/common, intel) come from the pristine
# illumos-gate snapshot of the osnet build the module is made for
# (GATE_COMMIT), and only from there (-nostdinc, as the gate's own uts
# builds with CCYFLAG; as ports/atopcase): the build host's system/header
# may be another osnet build than the target's.  23395.1-.3 were built
# against the build host's system/header 23395.
# GATE_COMMIT: the illumos-gate commit of hipster's osnet build
# OSNET_VERSION (osnet-incorporation's illumos-gate.info.git-rev)
GATE_COMMIT=		478432bc6ffb6e53c6cf827fefe887e539197106
OSNET_VERSION=		0.5.11-2026.0.0.23512
COMPONENT_SRC=		illumos-gate-$(GATE_COMMIT)
COMPONENT_ARCHIVE=	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_HASH=	\
	sha256:882534774f359f847769a4ed1eb5a49ddbf2c0ea0a09aa622dd0281dacdb774e
COMPONENT_ARCHIVE_URL=	\
	https://github.com/illumos/illumos-gate/archive/$(GATE_COMMIT).tar.gz
ARCHIVE_DIR?=		$(HOME)/src/oi-userland/archives
GTAR=			/usr/bin/gtar
# 23464.1: the same driver on e01c3f9b46, gate headers only; 23512.1:
# that driver on 478432bc6f (hipster osnet of 2026-12-01); 23512.2: the
# Touch Bar driver (keys, mode, backlight, /dev/appletb/ctl, appletbctl);
# 23512.3: only the Touch Bar's interfaces (8302 if 0, 8102 if 0), never
# the internal keyboard (0340 stays with hid); Fn from applebce switches
# the mode as Linux appletb-kbd (one mode request per edge); only changed
# settings are sent, SET_REPORT once without stall retries; special keys
# (media) by default; 23512.4: SET_REPORT with a 30 s limit (usbhid sets
# none) instead of the host's 5 s, never auto-detached; 23512.5:
# appletbfb, the T2 Touch Bar as a display drawn by the host and its
# digitizer (the second USB configuration of 05ac:8302, as Linux
# appletbdrm + hid-multitouch), /dev/appletb/display and
# /dev/appletb/touch, appletb-display(8) to select the configuration;
# appletb also binds the keyboard interface of that configuration; the
# HID descriptor lookups shared in src/appletb_hid.c; 23512.6: the T1's
# Touch Bar interface bound too (no longer hid's) and appletb its
# keyboard: the bar sends F1-F12 in every mode, which through usbkbm did
# nothing in the special-keys mode; F10-F12 there become Mute/Volume
# Down/Volume Up as on the T2; Fn of atopcase switches the mode; each T1
# instance drives only its own interface; 23512.7: in the special-keys
# mode F1/F2, F5/F6 and F7-F9 give screen brightness, keyboard backlight
# and previous/play/next (Linux hid-appletb-kbd's keymap) as keyboard
# codes the X keyboard driver and xkb map to XF86MonBrightness*,
# XF86KbdBrightness* and XF86Audio*; the 8302's second configuration has
# only two interfaces (0 = digitizer, 1 = display, seen on the
# MacBookPro16,1): config2.0 goes to appletbfb, not appletb; 23512.8:
# the T2 keyboard backlight (the 8102's magic backlight interface, as
# Linux hid-apple) through /dev/appletb/ctl settings version 2 and
# appletbctl kbd-backlight; 23512.9: /dev/appletb/keys, a virtual
# keyboard on the 8102's instance for the keys of the bar the host draws
# (appletb-dock), the counterpart of tiny-dfr's uinput device;
# 23512.10: the T1's Touch Bar drawn by the host (the iBridge's second
# configuration): appletbfb binds its digitizer and display with the T1's
# protocol differences (endpoint halt cleared, answer preambles read over,
# the previous frame's timestamp) and sends macOS's wake requests
# (appletbfb_t1_activate); appletb binds the light sensor interface there
# and is the virtual keyboard of /dev/appletb/keys; Fn from atopcase's
# listeners (atopcase 23512.3); appletb-display(8) selects the T1's
# configuration too; 23512.11: appletb-display only records the choice
# in /etc/usb/config_map.conf for the next boot, never resets the device
# (the live switch hung the 14,3's session and took its camera away);
# appletbfb finds the T1's light sensor interface by its display usage
# (its first application is the sensor page's, so .10 sent no feature
# report 3), turns the panel on in the wake sequence (touchbar-activate's
# order) and sends what did not go at attach again at open; 23512.12:
# no ddi_modclose() in a detach: appletbfb took atopcase's Fn listener
# with ddi_modopen() and closed it at detach, which unloaded atopcase
# inside the iBridge's unconfiguration and deadlocked the 14,3 at login;
# appletbfb now links against drv/appletb and gets Fn from appletb
# (appletb_fn_add()), appletb opens the keyboard driver's module once and
# closes it only in _fini; appletbfb is never auto-detached (as appletb)
PKG_VERSION=		$(OSNET_VERSION).12
REPO?=			$(HOME)/oi-local-repo
# the publish gate (tools/oi-manifest-gate.sh): new version, no
# build-host paths or names
GATE?=		$(HOME)/src/oi-userland/tools/oi-manifest-gate

# The iBridge's HID interfaces in configuration 1: the Touch Bar (2, a
# boot keyboard with the mode report) and the light sensor (3, with the
# display report); camera 0 and 1.  Seen on the MacBookPro14,3 with
# prtconf -v (usb-raw-cfg-descriptors) on 2026-12-06.
TB_IF?=			2
ALS_IF?=		3
# The iBridge's second configuration (bConfigurationValue 2, cfgadm
# configuration index 1): digitizer 2, display 3 (class 0x10), light
# sensor 6; camera 0 and 1, CDC-NCM 4 and 5, Secure Enclave 7.  From the
# MacBookPro13,2's descriptors (github.com/Seborider/mbp-t1-touchbar
# docs/protocol.md); to be checked on the MacBookPro14,3 when that
# configuration is first selected (prtconf -v).
T1_TOUCH_IF?=		2
T1_DISP_IF?=		3
T1_ALS_IF?=		6

BUILD_DIR=		$(CURDIR)/build
HDR_DIR=		$(BUILD_DIR)/$(COMPONENT_SRC)/usr/src/uts
PROTO=			$(BUILD_DIR)/proto
SRC=			$(CURDIR)/src

CC=			/usr/gcc/10/bin/gcc
LD=			/usr/bin/ld
CTFCONVERT=		/opt/onbld/bin/i386/ctfconvert

# As ports/atopcase: uts/Makefile.uts + uts/intel/Makefile.intel flags.
CFLAGS=		-m64 -Ui386 -U__i386 -O2 -std=gnu99
# no build host paths in the objects (__FILE__, debug info): the port
# maps to /usr/src/ports/appletb, the rest of $(HOME) to /build
CFLAGS+=	-ffile-prefix-map=$(HOME)=/build
CFLAGS+=	-ffile-prefix-map=$(CURDIR)=/usr/src/ports/appletb
CFLAGS+=	-Wa,--debug-prefix-map,$(HOME)=/build
CFLAGS+=	-Wa,--debug-prefix-map,$(CURDIR)=/usr/src/ports/appletb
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
		-nostdinc -I$(HDR_DIR)/intel -I$(HDR_DIR)/common
CWARN=		-Wall -Werror -Wno-missing-braces -Wno-sign-compare \
		-Wno-unused-parameter -Wno-missing-field-initializers \
		-Wno-empty-body -Wno-parentheses

OBJS=		appletb.o appletb_kbd.o appletb_hid.o
FB_OBJS=	appletbfb.o appletbfb_proto.o appletb_hid.o
HDRS=		$(SRC)/appletb.h $(SRC)/appletb_io.h $(SRC)/appletb_hid.h \
		$(SRC)/appletbfb_io.h $(SRC)/appletbfb_proto.h $(SRC)/appletb_fn.h

all: $(BUILD_DIR)/appletb $(BUILD_DIR)/appletbfb $(BUILD_DIR)/appletb_link.so \
    $(BUILD_DIR)/appletbctl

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
	    '$(COMPONENT_SRC)/usr/src/uts/intel/*.h'
	touch $@

$(BUILD_DIR)/%.o: $(SRC)/%.c $(HDRS) $(BUILD_DIR)/.headers
	mkdir -p $(BUILD_DIR)
	$(CC) $(CFLAGS) $(CPPFLAGS) $(CWARN) -c -o $@ $<

$(BUILD_DIR)/appletb: $(OBJS:%=$(BUILD_DIR)/%)
	# relative -o: ld -r names its output in a FILE symbol (no build path)
	cd $(@D) && $(LD) -r -dy -N misc/usba -N misc/kbtrans -o $(@F).tmp \
	    $(OBJS)
	$(CTFCONVERT) -l $(COMPONENT_NAME) -o $@.tmp $@.tmp
	mv $@.tmp $@
	/usr/bin/digest -a sha256 $@

$(BUILD_DIR)/appletbfb: $(FB_OBJS:%=$(BUILD_DIR)/%)
	# drv/appletb: the Fn state (appletb_fn_add()); appletbfb opens no
	# other module itself
	cd $(@D) && $(LD) -r -dy -N misc/usba -N drv/appletb -o $(@F).tmp \
	    $(FB_OBJS)
	$(CTFCONVERT) -l appletbfb -o $@.tmp $@.tmp
	mv $@.tmp $@
	/usr/bin/digest -a sha256 $@

# relative -o: ld names its output in a FILE symbol (no build path)
$(BUILD_DIR)/appletb_link.so: files/appletb_link.c
	mkdir -p $(BUILD_DIR)
	cd $(@D) && $(CC) -m32 -O2 -std=gnu17 -Wall -Wextra -Werror -fPIC \
	    -shared -ffile-prefix-map=$(CURDIR)=/usr/src/ports/appletb \
	    -Wl,-happletb_link.so -o $(@F) $(CURDIR)/files/appletb_link.c \
	    -ldevinfo -lc

$(BUILD_DIR)/appletbctl: files/appletbctl.c $(SRC)/appletb_io.h
	mkdir -p $(BUILD_DIR)
	cd $(@D) && $(CC) -m64 -O2 -std=gnu99 -Wall -Wextra -Werror \
	    -ffile-prefix-map=$(CURDIR)=/usr/src/ports/appletb -I$(SRC) \
	    -o $(@F) $(CURDIR)/files/appletbctl.c

# The descriptor lookup, cut out of src/appletb.c, and its unit test.
$(BUILD_DIR)/appletb_hid_lookup.h: $(SRC)/appletb_hid.c
	mkdir -p $(BUILD_DIR)
	/usr/bin/sed -n '/appletb hid lookup: begin/,/appletb hid lookup: end/p' \
	    $(SRC)/appletb_hid.c > $@
	test -s $@

$(BUILD_DIR)/appletb_hid_test: files/appletb_hid_test.c \
    $(BUILD_DIR)/appletb_hid_lookup.h
	$(CC) -m64 -O2 -std=gnu99 -Wall -Wextra -Werror -Wno-sign-compare \
	    -I$(BUILD_DIR) -o $@ files/appletb_hid_test.c

# the display protocol encoding, the driver's own source file
$(BUILD_DIR)/appletbfb_proto_test: files/appletbfb_proto_test.c \
    $(SRC)/appletbfb_proto.c $(SRC)/appletbfb_proto.h
	mkdir -p $(BUILD_DIR)
	$(CC) -m64 -O2 -std=gnu99 -Wall -Wextra -Werror -I$(SRC) -o $@ \
	    files/appletbfb_proto_test.c $(SRC)/appletbfb_proto.c

# KERNEL_ROOT: the kernel to check against (default: the running one; for
# another osnet build its proto root, e.g. osnet-apple's)
KERNEL_ROOT?=
KERNEL_OBJS=	$(KERNEL_ROOT)/platform/i86pc/kernel/amd64/unix \
		$(BUILD_DIR)/appletb \
		$(KERNEL_ROOT)/kernel/amd64/genunix \
		$(KERNEL_ROOT)/kernel/misc/amd64/usba \
		$(KERNEL_ROOT)/kernel/misc/amd64/kbtrans
check: $(BUILD_DIR)/appletb $(BUILD_DIR)/appletbfb \
    $(BUILD_DIR)/appletb_hid_test $(BUILD_DIR)/appletbfb_proto_test
	$(BUILD_DIR)/appletb_hid_test
	$(BUILD_DIR)/appletbfb_proto_test
	/usr/bin/nm -u -h $(BUILD_DIR)/appletb $(BUILD_DIR)/appletbfb | \
	    awk 'NF > 0 && $$0 !~ /:$$/ {print $$NF}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/undef.txt
	for k in $(KERNEL_OBJS); do /usr/bin/nm -h -g $$k; done | \
	    awk -F'|' '$$7 !~ /UNDEF/ {gsub(/ /,"",$$8); print $$8}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/kdefs.txt
	@missing=`LC_ALL=C comm -23 $(BUILD_DIR)/undef.txt $(BUILD_DIR)/kdefs.txt`; \
	if [ -n "$$missing" ]; then echo "undefined: $$missing"; exit 1; fi; \
	echo "check: all `wc -l < $(BUILD_DIR)/undef.txt` undefined symbols \
	    of appletb and appletbfb are in unix, genunix, misc/usba or \
	    misc/kbtrans"
	/usr/bin/elfdump -d $(BUILD_DIR)/appletb | grep NEEDED
	/usr/bin/elfdump -d $(BUILD_DIR)/appletbfb | grep NEEDED

publish: check
	rm -rf $(PROTO)
	mkdir -p $(PROTO)
	cp $(BUILD_DIR)/appletb $(BUILD_DIR)/appletbfb \
	    $(BUILD_DIR)/appletb_link.so files/appletb-display \
	    $(BUILD_DIR)/appletbctl $(COMPONENT_LICENSE_FILE) \
	    files/appletb-settings files/appletb-settings.xml \
	    files/appletb-idle files/appletb-idle.desktop \
	    files/appletb.exec_attr $(PROTO)/
	/usr/sbin/svccfg validate files/appletb-settings.xml
	/usr/bin/pkgmogrify -D PKG_VERSION=$(PKG_VERSION) \
	    -D OSNET_VERSION=$(OSNET_VERSION) -D ALS_IF=$(ALS_IF) -D TB_IF=$(TB_IF) \
	    -D T1_TOUCH_IF=$(T1_TOUCH_IF) -D T1_DISP_IF=$(T1_DISP_IF) \
	    -D T1_ALS_IF=$(T1_ALS_IF) \
	    -D COMPONENT_LICENSE="$(COMPONENT_LICENSE)" \
	    $(COMPONENT_NAME).p5m > $(BUILD_DIR)/manifest
	/usr/bin/pkglint $(BUILD_DIR)/manifest
	$(GATE) $(REPO) $(BUILD_DIR)/manifest $(PROTO)
	/usr/bin/pkgsend -s $(REPO) publish -d $(PROTO) \
	    --fmri-in-manifest $(BUILD_DIR)/manifest

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all check publish clean
