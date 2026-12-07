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

# desktop/appletb-dock: the T2 Touch Bar drawn from the GNOME session (the
# OpenIndiana logo, the dock's apps, the media keys; Fn: Esc and F1-F12),
# over appletbfb(4D) of driver/input/appletb.  The counterpart of Linux's
# tiny-dfr (whose DRM/libinput/uinput/udev parts have no illumos
# equivalent and which knows no dock); new code (CDDL).
#
# Run on OpenIndiana with GNU make:
#   gmake            the proto area in ./build
#   gmake check      unit tests (HID parsing, rotation, layout) and a PNG
#                    of both layers (build/appletb-dock.png)
#   gmake publish    package desktop/appletb-dock into $(REPO)
#   gmake clean      remove ./build

COMPONENT_NAME=		appletb-dock
COMPONENT_VERSION=	1.0
COMPONENT_LICENSE=	CDDL-1.0
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license
PYVER=			3.9
PYTHON=			/usr/bin/python$(PYVER)
OSNET_VERSION=		0.5.11-2026.0.0.23512
# the appletb with appletbfb
APPLETB_VERSION=	$(OSNET_VERSION).9
BUILD_DIR=		$(CURDIR)/build
PROTO=			$(BUILD_DIR)/proto
REPO?=			$(HOME)/oi-local-repo
GATE?=			$(HOME)/src/oi-userland/tools/oi-manifest-gate
# 1.0-2026.0.0.1: first package
# 1.0-2026.0.0.2: the bar's length from the display (2008 on the 16,1,
# not a fixed 2170): drawing, layout and touch scaling
# 1.0-2026.0.0.3: tiny-dfr's layers (media keys, Fn: F1-F12, appletbctl
# mode=fn the other way round, Esc only without a physical one), the apps
# as a layer behind the apps key, keys through /dev/appletb/keys (appletb
# 23512.9), /etc/appletb/dock.conf, appletb-dock(8)
# 1.0-2026.0.0.4: the T1 Touch Bar (appletb 23512.10): unit test of the
# T1 digitizer's reports (no report id, X 0..32767, Y 0..127)
PKG_VERSION=		$(COMPONENT_VERSION)-2026.0.0.4

all: $(BUILD_DIR)/.built

$(BUILD_DIR)/.built: files/appletb-dock files/appletb-dock.desktop \
    files/dock.conf files/appletb-dock.8
	rm -rf $(PROTO)
	mkdir -p $(PROTO)/usr/lib/appletb $(PROTO)/etc/xdg/autostart \
	    $(PROTO)/etc/appletb $(PROTO)/usr/share/man/man8
	sed -e '1s|^#!.*|#!$(PYTHON)|' files/appletb-dock \
	    > $(PROTO)/usr/lib/appletb/appletb-dock
	chmod 0555 $(PROTO)/usr/lib/appletb/appletb-dock
	cp files/appletb-dock.desktop $(PROTO)/etc/xdg/autostart/
	cp files/dock.conf $(PROTO)/etc/appletb/
	cp files/appletb-dock.8 $(PROTO)/usr/share/man/man8/
	touch $@

check: all
	$(PYTHON) -m py_compile $(PROTO)/usr/lib/appletb/appletb-dock
	rm -rf $(PROTO)/usr/lib/appletb/__pycache__
	$(PYTHON) $(PROTO)/usr/lib/appletb/appletb-dock --self-test
	$(PYTHON) $(PROTO)/usr/lib/appletb/appletb-dock --png \
	    $(BUILD_DIR)/appletb-dock.png \
	    org.gnome.Nautilus.desktop,org.gnome.Terminal.desktop
	/usr/bin/desktop-file-validate $(PROTO)/etc/xdg/autostart/appletb-dock.desktop
	/usr/bin/mandoc -Tlint -W warning files/appletb-dock.8

publish: check
	cp $(COMPONENT_LICENSE_FILE) $(PROTO)/
	/usr/bin/pkgmogrify -D PKG_VERSION=$(PKG_VERSION) -D PYVER=$(PYVER) \
	    -D APPLETB_VERSION=$(APPLETB_VERSION) \
	    -D COMPONENT_VERSION=$(COMPONENT_VERSION) \
	    -D COMPONENT_LICENSE="$(COMPONENT_LICENSE)" \
	    $(COMPONENT_NAME).p5m > $(BUILD_DIR)/manifest
	/usr/bin/pkglint $(BUILD_DIR)/manifest
	$(GATE) $(REPO) $(BUILD_DIR)/manifest $(PROTO)
	/usr/bin/pkgsend -s $(REPO) publish -d $(PROTO) \
	    --fmri-in-manifest $(BUILD_DIR)/manifest

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all check clean publish
