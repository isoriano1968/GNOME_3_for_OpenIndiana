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

# mac-input: "Keyboard & Trackpad", a GTK 4 app for the MacBooks' internal
# keyboard and trackpad (atopcase(4D) settings through atopcasectl(8):
# tap to click, two-finger right click, natural and horizontal scrolling,
# speeds, palm width, the ISO key swap, the keyboard backlight), the screen
# brightness (gmuxctl(8) of driver/graphics/applegmux) and the keyboard
# layout (GNOME input source, and for the whole system the console keymap
# and the login screen through set-system-layout).  Root steps run with
# pfexec through the rights profile "Mac Input Settings", which
# prof_attr.d adds to "Console User".
#
# This project's own code: the source is this directory (no upstream
# archive), as ports/mac-sensors.
#
#   gmake check / gmake publish / gmake clean   (GNU make, on OpenIndiana)

COMPONENT_NAME=		mac-input
COMPONENT_VERSION=	1.0
COMPONENT_LICENSE=	CDDL-1.0
COMPONENT_LICENSE_FILE=	$(COMPONENT_NAME).license
APP_ID=			org.openindiana.MacInput

PYVER=			3.9
PYTHON=			/usr/bin/python$(PYVER)

BUILD_DIR=		$(CURDIR)/build
PROTO=			$(BUILD_DIR)/proto
REPO?=			$(HOME)/oi-local-repo
GATE?=			$(HOME)/src/oi-userland/tools/oi-manifest-gate
# .2: rebuilt, no real name in the delivered files; publish through the gate
# .3: Touch Bar section, appletp trackpad with Disable while typing
# .4: no palm setting for appletp until it is calibrated
PKG_VERSION=		$(COMPONENT_VERSION)-2026.0.0.4

all: $(BUILD_DIR)/.built

$(BUILD_DIR)/.built: mac-input.py set-system-layout mac-input.exec_attr \
    mac-input.prof_attr $(APP_ID).desktop $(APP_ID).svg
	rm -rf $(PROTO)
	mkdir -p $(PROTO)/usr/bin $(PROTO)/usr/lib/mac-input \
	    $(PROTO)/usr/share/applications \
	    $(PROTO)/usr/share/icons/hicolor/scalable/apps \
	    $(PROTO)/etc/security/exec_attr.d $(PROTO)/etc/security/prof_attr.d
	sed -e '1s|^#!.*|#!$(PYTHON)|' -e 's|@LIBDIR@|/usr/lib|' \
	    mac-input.py > $(PROTO)/usr/bin/mac-input
	chmod 0555 $(PROTO)/usr/bin/mac-input
	cp set-system-layout $(PROTO)/usr/lib/mac-input/set-system-layout
	chmod 0555 $(PROTO)/usr/lib/mac-input/set-system-layout
	sed -e 's|@LIBDIR@|/usr/lib|' mac-input.exec_attr \
	    > $(PROTO)/etc/security/exec_attr.d/mac-input
	cp mac-input.prof_attr $(PROTO)/etc/security/prof_attr.d/mac-input
	cp $(APP_ID).desktop $(PROTO)/usr/share/applications/
	cp $(APP_ID).svg $(PROTO)/usr/share/icons/hicolor/scalable/apps/
	touch $@

check: all
	$(PYTHON) -m py_compile $(PROTO)/usr/bin/mac-input
	rm -rf $(PROTO)/usr/bin/__pycache__
	/usr/bin/sh -n $(PROTO)/usr/lib/mac-input/set-system-layout
	/usr/bin/desktop-file-validate $(PROTO)/usr/share/applications/$(APP_ID).desktop
	/usr/bin/xmllint --noout $(PROTO)/usr/share/icons/hicolor/scalable/apps/$(APP_ID).svg

publish: check
	cp $(COMPONENT_LICENSE_FILE) $(PROTO)/
	/usr/bin/pkgmogrify -D PKG_VERSION=$(PKG_VERSION) -D PYVER=$(PYVER) \
	    -D APP_ID=$(APP_ID) -D COMPONENT_VERSION=$(COMPONENT_VERSION) \
	    $(COMPONENT_NAME).p5m > $(BUILD_DIR)/manifest
	/usr/bin/pkglint $(BUILD_DIR)/manifest
	$(GATE) $(REPO) $(BUILD_DIR)/manifest $(PROTO)
	/usr/bin/pkgsend -s $(REPO) publish -d $(PROTO) \
	    --fmri-in-manifest $(BUILD_DIR)/manifest

clean:
	rm -rf $(BUILD_DIR)

.PHONY: all check clean publish
