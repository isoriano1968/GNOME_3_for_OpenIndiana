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

# gnome45-oi-local: the GNOME 45 stack of the open oi-userland PRs, built
# on oi-x7 against hipster (x7/gnome3 in ~/src/oi-x7-gnome, build BE
# gnome-build, 2026-12-02), republished unchanged to oi-local for the Macs
# with userland-incorporation 35693: same files, dependencies and
# metadata; only the publisher and the branch revision change
# (gnome45.list), so each package is a new version above the 35449-era
# oi-local builds it replaces.  These builds require the packages hipster
# ships under the PR names (library/gnome/gnome-autoar, libspelling) and
# ours under the PR names (library/gnome/evolution-data-server,
# tinysparql); history-oi-local renames the old oi-local names onto them.
#
# Pristine source: the packages of the userland repository the PR branches
# were built into (SRC_REPO), newest publication of each version.
#
#   gmake            fetch, transform -> build/manifests
#   gmake publish    into $(REPO), through the publish gate

SRC_REPO?=		$(HOME)/src/oi-x7-gnome/i386/repo
SRC_REPO_CLEAN?=	$(HOME)/src/oi-x7-gnome-clean/i386/repo
REPO?=			$(HOME)/oi-local-repo
GATE?=			$(HOME)/src/oi-userland/tools/oi-manifest-gate
BUILD_DIR=		$(CURDIR)/build
LIST=			$(CURDIR)/gnome45.list

all: $(BUILD_DIR)/.transformed

$(BUILD_DIR)/.fetched: $(LIST)
	mkdir -p $(BUILD_DIR)/raw
	/usr/bin/pkgrecv -s $(SRC_REPO) -d $(BUILD_DIR)/raw --raw -m latest \
	    `/usr/bin/nawk '!/^#/ && NF == 3 { print $$1 "@" $$2 }' $(LIST)`
	/usr/bin/pkgrecv -s $(SRC_REPO_CLEAN) -d $(BUILD_DIR)/raw --raw -m latest \
	    `/usr/bin/nawk '!/^#/ && NF == 4 && $$4 == "clean" { print $$1 "@" $$2 }' $(LIST)`
	touch $@

# one manifest per line of the list: publisher oi-local, branch revision
# from the list (2026.0.0.0 -> 2026.0.0.N)
$(BUILD_DIR)/.transformed: $(BUILD_DIR)/.fetched
	mkdir -p $(BUILD_DIR)/manifests
	/usr/bin/nawk '!/^#/ && NF >= 3' $(LIST) | while read n v r c; do \
		e=`echo $$n | sed 's,/,%2F,g'`; \
		m=`ls -d $(BUILD_DIR)/raw/$$e/*/manifest`; \
		test -f "$$m" || { echo "$$n@$$v not fetched" >&2; exit 1; }; \
		b=`echo $$v | sed 's/-.*//'`; \
		echo "<transform set name=pkg.fmri -> edit value 'pkg://[^/]*/' 'pkg://oi-local/'>" > $(BUILD_DIR)/rev.mog; \
		echo "<transform set name=pkg.fmri -> edit value '@$$b,5.11-2026\.0\.0\.0:' '@$$b,5.11-2026.0.0.$$r:'>" >> $(BUILD_DIR)/rev.mog; \
		/usr/bin/pkgmogrify $$m $(BUILD_DIR)/rev.mog > $(BUILD_DIR)/manifests/$$e.p5m || exit 1; \
		ln -sf `dirname $$m` $(BUILD_DIR)/manifests/$$e.dir; \
		grep -q "name=pkg.fmri value=pkg://oi-local/$$n@$$b,5.11-2026.0.0.$$r:" \
		    $(BUILD_DIR)/manifests/$$e.p5m || \
		    { echo "$$n: version not set" >&2; exit 1; }; \
	done
	grep -h "name=pkg.fmri" $(BUILD_DIR)/manifests/*.p5m
	touch $@

publish: $(BUILD_DIR)/.transformed
	for m in $(BUILD_DIR)/manifests/*.p5m; do \
		f=`sed -n 's,^set name=pkg.fmri value=pkg://[^/]*/\([^:]*\):.*,\1,p' $$m`; \
		if /usr/bin/pkgrepo list -s $(REPO) "$$f" >/dev/null 2>&1; then \
			echo "$$f: already in $(REPO)"; continue; fi; \
		$(GATE) $(REPO) $$m $${m%.p5m}.dir || exit 1; \
		/usr/bin/pkgsend -s $(REPO) publish -d $${m%.p5m}.dir \
		    --fmri-in-manifest $$m || exit 1; \
	done
	/usr/bin/pkgrepo refresh -s $(REPO)

clean:
	rm -r -f build

.PHONY: all publish clean
