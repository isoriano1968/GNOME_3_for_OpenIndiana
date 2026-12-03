#!/bin/ksh93
#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
# You may only use this file in accordance with the terms of version
# 1.0 of the CDDL.
#
# Copyright 2026 isoriano1968
#
# mk-mbp16-be.sh -- the OpenIndiana root for the MacBook Pro 16,1, made from
# packages only on an OI build host, as a zfs send stream for a pool that
# Ubuntu creates on the Mac (phase 2: README.phase2 in the output).
#
#   sudo USERNAME=... KEY=file.pub OI_LOCAL=url AMIX=url [TIMEZONE=zone] \
#       ksh93 mk-mbp16-be.sh CONFDIR OUTDIR
#
# CONFDIR: this directory (notes/macbookpro16-1): mbp16-packages.txt,
#          be-config/.
# KEY:     the public key the user logs in with over ssh.
# OI_LOCAL, AMIX: origins of the release repositories: the OI-Mac r1
#          oi-local (oi-mac-r1-v2) plus the 16,1's new packages
#          (osnet-apple 23395.4, applesmc 6), and r1's amix.  Not the
#          development oi-local: it has newer builds (libusb-1 2026.0.0.1,
#          ...) that the r1 userland incorporation excludes, and pkg takes
#          them from the higher-ranked publisher.
# OUTDIR:  stream, manifest, loader and ESP files.
#
# Steps: a pool on a sparse file (removed at the end), the BE layout of the
# OI installer (POOL/ROOT/BE, export/home/USER, swap, dump), pkg image-create
# + pkg install of mbp16-packages.txt from the oi-local, amix, hipster and
# hipster-encumbered publishers (as the 14,3), the documented configuration
# below, bootadm update-archive, then zfs send -R.
#
# Configuration written into the image (nothing else is copied in):
#  - /etc/svc/profile/site/macbookpro16-1.xml (NWAM, ssh, gdm off,
#    applesmc-fancurve and applesmc-fan off: the fan preset write fails with
#    an I/O error over the T2 SMC, German keymap) and the profile links the OI installer makes (generic.xml ->
#    generic_limited_net.xml, name_service.xml -> ns_dns.xml,
#    inetd_services.xml -> inetd_generic.xml, platform.xml ->
#    platform_none.xml), nsswitch.conf from nsswitch.dns;
#  - /boot/conf.d/zz-macbookpro16-1 (console=text, Spleen 16x32);
#  - /etc/nodename, /etc/inet/hosts, TZ (TIMEZONE, default UTC) and LANG
#    in /etc/default/init;
#  - the user (uid 101, gid 10 staff, roles=root, sudo), with no password
#    and expired: the first console login asks for a new one (PASSREQ=NO
#    in /etc/default/login, as OI's PAM refuses empty passwords otherwise); ~/.ssh/authorized_keys with KEY; root a role with no
#    password (set it with passwd root after the first login);
#  - swap in /etc/vfstab, /etc/dumpadm.conf, /reconfigure;
#  - publishers as on the 14,3 (oi-local and amix sticky first, without an
#    origin: no build-host paths in the image), pkg cache and history empty.
set -eu
export LC_ALL=C PATH=/usr/bin:/usr/sbin:/sbin

CONF=${1:?CONFDIR} OUT=${2:?OUTDIR}
POOL=${POOL:-mbp16pool}
BE=${BE:-openindiana-mbp16}
USERNAME=${USERNAME:?} KEY=${KEY:?} USERID=${USERID:-101} GROUPID=${GROUPID:-10}
NODENAME=${NODENAME:-oi-mbpro16}
TIMEZONE=${TIMEZONE:-UTC}
WORK=${WORK:-/var/tmp/mbp16}
POOLFILE=$WORK/pool.img
ALT=$WORK/alt
SNAP=${SNAP:-mbp16-1}
OI_LOCAL=${OI_LOCAL:?}
AMIX=${AMIX:?}
HIPSTER=https://pkg.openindiana.org/hipster/
ENCUMBERED=https://pkg.openindiana.org/hipster-encumbered/

[[ $(id -u) == 0 ]] || { print -u2 "run as root"; exit 1; }
[[ -f $CONF/mbp16-packages.txt && -d $CONF/be-config ]] || exit 1
[[ -s $KEY ]] || { print -u2 "no key $KEY"; exit 1; }
zpool list $POOL >/dev/null 2>&1 && { print -u2 "$POOL exists"; exit 1; }
mkdir -p $WORK $OUT

log() { print "== $(date '+%T') $*"; }

log "pool $POOL on a sparse file"
mkfile -n 120g $POOLFILE
# every feature this illumos has (zpool create's default); phase 2 creates
# the real pool on Ubuntu with the same list (README.phase2)
zpool create -R $ALT -O compression=lz4 -O atime=off -m none $POOL $POOLFILE
zfs create -o canmount=off -o mountpoint=legacy $POOL/ROOT
zfs create -o canmount=noauto -o mountpoint=/ $POOL/ROOT/$BE
zfs set org.opensolaris.libbe:uuid=$(python3 -c "import uuid; print(uuid.uuid4())") $POOL/ROOT/$BE
zfs mount $POOL/ROOT/$BE
# OI installer layout: swap with the page size as block size, and dump
zfs create -V 16g -b 4k $POOL/swap
zfs create -V 16g $POOL/dump

log "pkg image-create + install"
pkg image-create -F --no-refresh -p oi-local=$OI_LOCAL $ALT
P="pkg -R $ALT"
$P set-publisher --no-refresh -g $AMIX amix
$P set-publisher --no-refresh -g $HIPSTER openindiana.org
$P set-publisher --no-refresh -g $ENCUMBERED hipster-encumbered
$P set-publisher --sticky --search-first oi-local
$P set-publisher --sticky --search-after=oi-local amix
$P set-publisher --sticky openindiana.org
$P publisher
$P install --no-index --accept $(grep -v '^#' $CONF/mbp16-packages.txt)
$P list -v > $OUT/packages-v.txt

# after the install: pkg refuses to deliver into another file system
# (SUNWcs delivers /export and /export/home)
zfs create -o mountpoint=/export $POOL/export
zfs create $POOL/export/home
zfs create $POOL/export/home/$USERNAME

log "configuration"
C=$CONF/be-config
# the SMF repository: the seed, as a zone install does (cp nonglobal.db);
# pkg's actuators leave a near-empty /etc/svc/repository.db in a new image,
# and svc.startd then exits at once (init respawns it for ever, no output)
install -m 0600 -u root -g sys -f $ALT/etc/svc $ALT/lib/svc/seed/global.db
mv $ALT/etc/svc/global.db $ALT/etc/svc/repository.db
# /dev: the pseudo device links (console, msglog, null, ...) that init needs
# before SMF runs; pkg delivers none.  The hardware links come from the
# reconfiguration boot on the Mac.
devfsadm -r $ALT -c pseudo
ls -l $ALT/dev/console $ALT/dev/msglog $ALT/dev/null
install -m 0444 -u root -g sys -f $ALT/etc/svc/profile/site \
    $C/etc/svc/profile/site/macbookpro16-1.xml
( cd $ALT/etc/svc/profile
  ln -sf generic_limited_net.xml generic.xml
  ln -sf ns_dns.xml name_service.xml
  ln -sf inetd_generic.xml inetd_services.xml
  ln -sf platform_none.xml platform.xml )
cp -p $ALT/etc/nsswitch.dns $ALT/etc/nsswitch.conf
install -m 0444 -u root -g sys -f $ALT/boot/conf.d \
    $C/boot/conf.d/zz-macbookpro16-1
print $NODENAME > $ALT/etc/nodename
/usr/gnu/bin/sed -i "s/^\(127\.0\.0\.1[[:space:]].*\)\$/\1 $NODENAME/; s/^\(::1[[:space:]].*\)\$/\1 $NODENAME/" \
    $ALT/etc/inet/hosts
/usr/gnu/bin/sed -i "s,^TZ=.*,TZ=$TIMEZONE," $ALT/etc/default/init
grep -q '^LANG=' $ALT/etc/default/init || print 'LANG=en_US.UTF-8' >> $ALT/etc/default/init

# the user: as the OI installer makes it (uid 101, staff, root role, sudo)
grep -q "^$USERNAME:" $ALT/etc/passwd && exit 1
print "$USERNAME:x:$USERID:$GROUPID:$USERNAME:/export/home/$USERNAME:/bin/bash" \
    >> $ALT/etc/passwd
# no password, expired (lastchg 0): login(1) lets the user in without one
# and makes them choose one at once.  OI's PAM refuses an empty password
# while PASSREQ=YES ("empty password not allowed", QEMU test), so
# PASSREQ=NO; with every account given a password it has no effect.
print "$USERNAME::0::::::" >> $ALT/etc/shadow
/usr/gnu/bin/sed -i 's/^PASSREQ=YES/PASSREQ=NO/' $ALT/etc/default/login
grep '^PASSREQ=NO' $ALT/etc/default/login
print "$USERNAME::::roles=root" >> $ALT/etc/user_attr
# root: a role, no password until the user sets one
/usr/gnu/bin/sed -i 's/^root:[^:]*:/root::/' $ALT/etc/shadow
grep -q '^root::::.*type=role' $ALT/etc/user_attr || \
    /usr/gnu/bin/sed -i 's/^\(root::::\)\(.*\)$/\1type=role;\2/' $ALT/etc/user_attr
print "$USERNAME ALL=(ALL) ALL" > $ALT/etc/sudoers.d/$USERNAME
chmod 0440 $ALT/etc/sudoers.d/$USERNAME
H=$ALT/export/home/$USERNAME
mkdir -p $H/.ssh
cp $KEY $H/.ssh/authorized_keys
chmod 0600 $H/.ssh/authorized_keys
cp $ALT/etc/skel/.bashrc $ALT/etc/skel/.profile $H/ 2>/dev/null || true
chmod 0700 $H/.ssh
chown -R $USERID:$GROUPID $H
chmod 0755 $H

print '/dev/zvol/dsk/rpool/swap\t-\t-\tswap\t-\tno\t-' >> $ALT/etc/vfstab
install -m 0644 -u root -g other -f $ALT/etc $C/etc/dumpadm.conf
touch $ALT/reconfigure

log "publishers without build-host origins, no pkg history"
$P set-publisher -G '*' oi-local
$P set-publisher -G '*' amix
$P publisher
rm -rf $ALT/var/pkg/cache/*
$P purge-history

log "boot archive"
# cpio, the format of svc:/system/boot-archive:default/config/format; the
# alt root has no SMF repository yet, and bootadm's fallback (ufs, each file
# gzipped) under-estimates the image for this set (amdgpu, drm_core) and
# leaves files out ("gzip: No space left on device")
bootadm update-archive -R $ALT -F cpio
ls -l $ALT/platform/i86pc/amd64/boot_archive

log "loader and ESP files"
# The loader goes only on OI's own ESP (p3, "OpenIndiana"); GRUB chainloads
# it there.  installboot (beadm create/activate) updates it on that ESP
# only with osnet-apple's SUNWcs (patch 0016, ESP nearest the pool): the
# image must have SUNWcs 23395.5 / 23512.2 or later, else every beadm
# activate overwrites Ubuntu's EFI/Boot/BOOTX64.EFI on p1.
pkg -R $ALT list -v SUNWcs
mkdir -p $OUT/esp-openindiana/EFI/BOOT
cp $ALT/boot/loader64.efi $OUT/esp-openindiana/EFI/BOOT/BOOTX64.EFI
cp $C/esp/.VolumeIcon.icns $OUT/esp-openindiana/.VolumeIcon.icns
cp $C/40_custom.openindiana $CONF/README.phase2 $OUT/

log "snapshot and stream"
zfs snapshot $POOL/ROOT/$BE@install
zfs umount $POOL/export/home/$USERNAME
zfs umount $POOL/export/home
zfs umount $POOL/export
zfs umount $POOL/ROOT/$BE
zfs snapshot -r $POOL@$SNAP
zfs list -r -t all -o name,used,refer,volsize,mountpoint,canmount $POOL \
    > $OUT/datasets.txt
zfs send -R -L -e -c $POOL@$SNAP > $OUT/$BE.zstream
digest -a sha256 $OUT/$BE.zstream > $OUT/$BE.zstream.sha256
ls -l $OUT
log "done; the pool stays imported for checks: zpool destroy $POOL; rm $POOLFILE"
