#!/bin/bash
# oi-sync.sh -- copy this repo's oi-userland-style components (packages/)
# into the oi-userland checkout on the OpenIndiana VM, so they build with
# OI's own make-rules.  Runs on the P52 (or the X7-2 host).
#
#   packages/<category>/<name>/  ->  ~/src/oi-userland/components/<category>/<name>/
#
# Only directories that hold a Makefile are copied, each with --delete
# inside its own directory; the rest of the oi-userland tree is never
# touched.  Build trees and downloads on the VM side are kept.
#
# Usage:  tools/oi-sync.sh [component-path ...]   (default: all)
#         OI_HOST=192.168.0.236 OI_USERLAND=src/oi-userland tools/oi-sync.sh
set -e
HOST="${OI_HOST:-192.168.0.236}"
DEST="${OI_USERLAND:-src/oi-userland}"
TOP="$(cd "$(dirname "$0")/.." && pwd)"
E="ssh -i $HOME/.ssh/id_ed25519_x72 -o IdentitiesOnly=yes -o BatchMode=yes"

cd "$TOP/packages"
if [ $# -gt 0 ]; then
	comps=("$@")
else
	mapfile -t comps < <(find . -name Makefile -not -path '*/patches/*' \
		-printf '%h\n' | sed 's|^\./||' | sort)
fi
[ ${#comps[@]} -gt 0 ] || { echo "oi-sync.sh: no components in packages/"; exit 0; }

$E "isoriano@$HOST" "test -f $DEST/make-rules/shared-macros.mk" ||
	{ echo "oi-sync.sh: no oi-userland checkout at $HOST:$DEST" >&2; exit 1; }

# pkglint (userland.manifest1001) refuses dependencies on packages from
# publishers other than OI's.  Our components depend on each other through
# the local publisher oi-gnome (e.g. polkit -> library/duktape), so allow it
# in the checkout's tools/pkglintrc (the make-rules hard-code that path).
# Idempotent; the only local change to the oi-userland tree.
$E "isoriano@$HOST" "cd $DEST/tools && grep -q '^userland.manifest.allowed_pubs = .* oi-gnome' pkglintrc ||
	sed -i 's/^\(userland.manifest.allowed_pubs = .*\)\$/\1 oi-gnome/' pkglintrc"
# The same for the AMIX cross development packages (publisher amix,
# ~/amix-repo): metapackages/amix-cross-dev and the toolchains depend on
# developer/amix/sysroot.
# (grep -w: the earlier \(\$\| \) pattern never matched through ssh and
# appended amix on every run.)
$E "isoriano@$HOST" "cd $DEST/tools && grep '^userland.manifest.allowed_pubs = ' pkglintrc | grep -qw amix ||
	sed -i 's/^\(userland.manifest.allowed_pubs = .*\)\$/\1 amix/' pkglintrc"

# The same for the one publisher of the OI-Apple work (oi-local,
# ~/oi-local-repo; notes/oi-apple-installer-eval.md, step 2).

$E "isoriano@$HOST" "cd $DEST/tools && grep '^userland.manifest.allowed_pubs = ' pkglintrc | grep -qw oi-local ||
	sed -i 's/^\(userland.manifest.allowed_pubs = .*\)\$/\1 oi-local/' pkglintrc"
# Neutral build paths in make-rules (tools/oi-userland-neutral-paths.patch):
# no home directory or workspace path in any object.  Idempotent.
# The publish gate that ips.mk (patched below) runs before every pkgsend.
$E "isoriano@$HOST" "cat > $DEST/tools/oi-manifest-gate && chmod 0755 $DEST/tools/oi-manifest-gate" \
	< "$TOP/tools/oi-manifest-gate.sh"
# dtrace -G without the build host's name in the object (DTRACE= for
# components with USDT probes, e.g. xorg-server).
$E "isoriano@$HOST" "cat > $DEST/tools/dtrace-neutral && chmod 0755 $DEST/tools/dtrace-neutral" \
	< "$TOP/tools/dtrace-neutral.sh"
$E "isoriano@$HOST" "cat > /var/tmp/oi-userland-neutral-paths.patch" \
	< "$TOP/tools/oi-userland-neutral-paths.patch"
$E "isoriano@$HOST" "cd $DEST && { git apply --reverse --check \
	/var/tmp/oi-userland-neutral-paths.patch 2>/dev/null ||
	git apply /var/tmp/oi-userland-neutral-paths.patch; } &&
	rm -f /var/tmp/oi-userland-neutral-paths.patch"
for c in "${comps[@]}"; do
	c="${c#packages/}"; c="${c%/}"
	[ -f "$c/Makefile" ] || { echo "oi-sync.sh: $c: no Makefile" >&2; exit 1; }
	$E "isoriano@$HOST" "mkdir -p $DEST/components/$c"
	# 'P /*/': top-level directories that exist only on the VM (the sources
	# "gmake prep" unpacked: gcc-2.7.2.3/, binutils-2.8.1/, ...) are never
	# deleted; without it a re-sync removed them and pkgdepend, which reads
	# the source directory, failed at publish.  Our own directories
	# (patches/, files/) are still synced exactly.
	rsync -a --delete --filter 'P /*/' \
		--exclude '/build' --exclude '/*.log' --exclude '/*.tar.*' \
		--exclude '/*.zip' --exclude '/*.tgz' --exclude '/*.mog.*' \
		-e "$E" "$c/" "isoriano@$HOST:$DEST/components/$c/"
	echo "oi-sync.sh: $c"
done
echo "oi-sync.sh: $(git -C "$TOP" rev-parse --short HEAD)$(git -C "$TOP" diff --quiet -- packages || echo +dirty) -> $HOST:$DEST"
