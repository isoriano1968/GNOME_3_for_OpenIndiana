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
# developer/amix/kernel-kit-tools -- what the AMIX Installer needs around the
# driver kits, all MIT, from amix-gate (no AMIX, Commodore or NetBSD file):
#  - kit-tools/: the shared pieces every kit relink uses (make-kit-tools.sh:
#    patch_io_init.py, patch_int2.py, check_relink_relocs.py, the
#    amixdrv_init/amixdrv_int2 stub templates, KIT.sha256), plus
#    stamp-rootcard.py (root and swap on another SCSI card/unit) and
#    kernel-nswap.py (a kernel's swapfile.nswap; the 2.1c code check), which
#    KIT.sha256 does not list (it stays make-kit-tools.sh's own);
#  - kernel-040/: the kernel-040 kit (make-kernel-040-kit.sh): amix-kernel-040,
#    which makes our 68040/68060 kernel (generic or z3660) from the user's own
#    stock AMIX 2.1c kernel, with the port's relink chain and the z3660
#    variant's MIT driver sources under io/.  The FPSP/060SP code is extracted
#    at build time from the pinned NetBSD 10.1 syssrc.tgz, never shipped.
# Nothing is compiled here: no AMIX kernel is included.
#
# amix-gate eca59c1 (pushed).  The local amix-gate commit with the hydra-040
# and rtgfb-040 kits and kit-relink.sh's same-object rule is not pushed yet:
# when it is, bump AMIX_GATE_COMMIT here and in the kit recipes.
#

BUILD_BITS =		NO_ARCH
BUILD_STYLE =		justmake

include ../../../make-rules/shared-macros.mk

COMPONENT_NAME =	amix-kernel-kit-tools
COMPONENT_VERSION =	0.3
COMPONENT_SUMMARY =	kernel kit tools and the 68040/68060 kernel kit for the AMIX Installer
COMPONENT_PROJECT_URL =	https://github.com/isoriano1968/amix-gate
COMPONENT_FMRI =	developer/amix/kernel-kit-tools
COMPONENT_CLASSIFICATION = Development/System
COMPONENT_LICENSE =	MIT
COMPONENT_LICENSE_FILE = amix-kernel-kit-tools.license

AMIX_GATE_COMMIT =	eca59c195bcf7ee6d2255568d7529f06d0d9acd7
COMPONENT_SRC =		amix-gate-$(AMIX_GATE_COMMIT)
COMPONENT_ARCHIVE =	$(COMPONENT_SRC).tar.gz
COMPONENT_ARCHIVE_HASH = sha256:49d201b366ebc1a06a5fae9f643a88655d714065f561210ca46493d34b0e59b3
COMPONENT_ARCHIVE_URL =	https://github.com/isoriano1968/amix-gate/archive/$(AMIX_GATE_COMMIT).tar.gz

include $(WS_MAKE_RULES)/common.mk

PATH =			/opt/amix-cross/bin:/opt/m68k-amix/bin:$(PATH.gnu)

AMIX_SYSROOT =		/opt/m68k-amix-sysroot
KIT_PORT =		$(SOURCE_DIR)/usr/src/uts/amiga/port
KIT_DIR =		/usr/share/amix-installer/kit-tools

COMPONENT_COPY_ACTION =
COMPONENT_CONFIGURE_ACTION = true
COMPONENT_BUILD_ACTION = true

K040_DIR =		/usr/share/amix-installer/kernel-040

define COMPONENT_INSTALL_ACTION
$(RM) -r $(PROTO_DIR)$(KIT_DIR) $(PROTO_DIR)$(K040_DIR)
AMIX_ROOT=$(AMIX_SYSROOT) $(SHELL) $(KIT_PORT)/make-kit-tools.sh $(PROTO_DIR)$(KIT_DIR)
cd $(PROTO_DIR)$(KIT_DIR) && /usr/bin/sha256sum -c KIT.sha256
$(CP) $(KIT_PORT)/tools/stamp-rootcard.py $(KIT_PORT)/tools/kernel-nswap.py $(PROTO_DIR)$(KIT_DIR)/
$(SHELL) $(KIT_PORT)/make-kernel-040-kit.sh $(PROTO_DIR)$(K040_DIR)
cd $(PROTO_DIR)$(K040_DIR) && /usr/bin/sha256sum -c KIT.sha256
$(RM) -r $(KIT_PORT)/build
endef

COMPONENT_TEST_ACTION = true
COMPONENT_TEST_TARGETS =

REQUIRED_PACKAGES += developer/amix/gcc-14
REQUIRED_PACKAGES += developer/amix/gcc-27
REQUIRED_PACKAGES += developer/amix/sysroot
