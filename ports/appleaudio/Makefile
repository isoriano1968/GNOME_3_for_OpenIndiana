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

# appleaudio: the audio of the T2 Macs (speakers, headphone jack,
# microphones; PCI 106b:1803, talking over the T2's BCE queues of
# applebce) as an audio(4I) device.  Our own driver (CDDL).
#
# Run on OpenIndiana with GNU make:
#   gmake            build ./build/appleaudio
#   gmake check      every undefined symbol must be in the kernel
#   gmake publish    the package driver/audio/appleaudio into $(REPO)

COMPONENT_NAME=		appleaudio
COMPONENT_LICENSE=	CDDL-1.0
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license

# audio framework headers from the pristine gate of the target kernel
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
# (23512.1 was never published); 23512.2: appleaudio c1cd5a7e (input
# rings for every input stream and below 4 GB, never auto-detached, BAR 0
# uncached, no soft volume, no capture by default, settle after STOP_IO,
# message trace on); 23512.3: the position as aaudio's pointer (ring start
# of the last timestamp + host clock, no stall on a late timestamp, the
# period measured once), play-ahead 30 ms (appleaudio_playahead_ms),
# message trace off; PulseAudio asks for 3 fragments of 2048 bytes
# (30 ms with osnet-apple 23512.5's audio framework, patch 0019);
# 23512.4: START_IO/STOP_IO on the work task queue, never in the
# framework's start/stop (its periodic soft interrupt at DDI_IPL_8 blocked
# waiting for the T2's reply, which held back the BCE interrupt and the
# timestamp tick on that CPU: the T2 USB host gave up at the GDM
# greeter's first sound); 23512.5: the capture engine (Digital Mic) on by
# default and started on its own, as aaudio (the 12-03 "mic alone" T2
# death was the IPL 8 wait fixed in .4); without it PulseAudio had no
# macbook_mic (open of the input: ENODEV); 23512.6: a stop and a start
# that both reach the work task queue before it runs (a client closes,
# another opens; e.g. PulseAudio reopening for Cheese) restart the device
# with STOP_IO + START_IO; before, the position stayed frozen and reads
# (or writes) blocked for good: Cheese hung, parecord got 0 frames;
# 23512.7: the microphone level: the T2's 3 raw microphones (about -37
# dBFS for a -12 dBFS tone from the speakers, two with a DC offset) are
# mixed to their mean without DC and get a record-gain control (0 mute,
# 1..100 = -19.4..+40 dB, default 67 = +20 dB), which PulseAudio uses as
# the source's hardware volume
PKG_VERSION=		$(OSNET_VERSION).7
REPO?=			$(HOME)/oi-local-repo
GATE?=			$(HOME)/src/oi-userland/tools/oi-manifest-gate

BUILD_DIR=		$(CURDIR)/build
PROTO=			$(BUILD_DIR)/proto
SRC=			$(CURDIR)/src
HDR_DIR=		$(BUILD_DIR)/$(COMPONENT_SRC)/usr/src/uts

CC=			/usr/gcc/14/bin/gcc
LD=			/usr/bin/ld
CTFCONVERT=		/opt/onbld/bin/i386/ctfconvert

CFLAGS=		-m64 -Ui386 -U__i386 -O2 -std=gnu99
CFLAGS+=	-ffile-prefix-map=$(HOME)=/build
CFLAGS+=	-ffile-prefix-map=$(CURDIR)=/usr/src/ports/appleaudio
CFLAGS+=	-Wa,--debug-prefix-map,$(HOME)=/build
CFLAGS+=	-Wa,--debug-prefix-map,$(CURDIR)=/usr/src/ports/appleaudio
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

all: $(BUILD_DIR)/appleaudio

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
	    $(COMPONENT_SRC)/usr/src/uts/common/sys/usb \
	    $(COMPONENT_SRC)/usr/src/uts/common/sys/audio
	touch $@

$(BUILD_DIR)/appleaudio.o: $(SRC)/appleaudio.c $(BUILD_DIR)/.headers
	$(CC) $(CFLAGS) $(CPPFLAGS) $(CWARN) -c -o $(@:$(CURDIR)/%=%) $<

$(BUILD_DIR)/appleaudio: $(BUILD_DIR)/appleaudio.o
	# relative -o: ld -r names its output in a FILE symbol (no build path)
	cd $(@D) && $(LD) -r -dy -N drv/audio -N drv/applebce \
	    -o $(@F).tmp appleaudio.o
	if [ -x $(CTFCONVERT) ]; then \
	    $(CTFCONVERT) -l $(COMPONENT_NAME) -o $@.tmp $@.tmp; fi
	mv $@.tmp $@
	/usr/bin/digest -a sha256 $@

KERNEL_ROOT?=
KERNEL_OBJS=	$(KERNEL_ROOT)/platform/i86pc/kernel/amd64/unix \
		$(KERNEL_ROOT)/kernel/amd64/genunix \
		$(KERNEL_ROOT)/kernel/drv/amd64/audio \
		$(KERNEL_ROOT)/kernel/drv/amd64/applebce

check: $(BUILD_DIR)/appleaudio
	/usr/bin/nm -u -h $(BUILD_DIR)/appleaudio | awk '{print $$NF}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/undef.txt
	for k in $(KERNEL_OBJS); do /usr/bin/nm -h -g $$k; done | \
	    awk -F'|' '$$7 !~ /UNDEF/ {gsub(/ /,"",$$8); print $$8}' | \
	    LC_ALL=C sort -u > $(BUILD_DIR)/kdefs.txt
	@missing=`LC_ALL=C comm -23 $(BUILD_DIR)/undef.txt $(BUILD_DIR)/kdefs.txt`; \
	if [ -n "$$missing" ]; then echo "undefined: $$missing"; exit 1; fi; \
	echo "check: all `wc -l < $(BUILD_DIR)/undef.txt` undefined symbols \
	    of appleaudio are in unix, genunix, drv/audio or drv/applebce"

publish: all check
	rm -rf $(PROTO)
	mkdir -p $(PROTO)
	cp $(BUILD_DIR)/appleaudio $(COMPONENT_NAME).conf \
	    $(COMPONENT_LICENSE_FILE) $(PROTO)/
	mkdir -p $(PROTO)/files && cp files/appleaudio.pa $(PROTO)/files/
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
