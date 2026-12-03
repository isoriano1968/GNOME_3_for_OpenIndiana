#!/bin/sh
#
# Regenerate ../patches/ from the pristine OpenBSD files and the edit
# scripts of this directory.  Run from ports/bwfm/devel after
# 'gmake unpack' (pristine files in ../build/openbsd-src).
#
#   ed_bwfmvar_h.py  bwfmvar.h: illumos softc fields, shared prototypes
#   ed_bwfm_c.py     bwfm.c: illumos net80211/GLDv3 in place of ifnet and
#                    OpenBSD's net80211, Apple firmware names, locking
#   ed_pci_c.py      if_bwfm_pci.c: DDI attachment, DDI DMA, mutex/cv
#                    in place of spl/tsleep, OTP on every platform
#   edlib.py         the small editing helper they share
#
set -e
SRC=${SRC:-../build/openbsd-src}
W=${TMPDIR:-/tmp}/bwfm-mkpatches.$$
FILES="sys/dev/ic/bwfmvar.h sys/dev/ic/bwfm.c sys/dev/pci/if_bwfm_pci.c"
rm -rf $W
mkdir -p $W/a $W/b
for f in $FILES; do
	mkdir -p $W/a/$(dirname $f) $W/b/$(dirname $f)
	cp $SRC/$f $W/a/$f
	cp $SRC/$f $W/b/$f
done
python3 -I -B ed_bwfmvar_h.py $W/b/sys/dev/ic/bwfmvar.h "$PWD"
python3 -I -B ed_bwfm_c.py $W/b/sys/dev/ic/bwfm.c "$PWD"
python3 -I -B ed_pci_c.py $W/b/sys/dev/pci/if_bwfm_pci.c "$PWD"
mkdir -p ../patches
n=1
for f in $FILES; do
	b=$(basename $f | tr . -)
	out=../patches/000$n-$b-illumos.patch
	(cd $W && diff -u --label a/$f --label b/$f a/$f b/$f) > $out || true
	echo "$out: $(grep -c '^[-+][^-+]' $out) changed lines"
	n=$((n+1))
done
rm -rf $W
