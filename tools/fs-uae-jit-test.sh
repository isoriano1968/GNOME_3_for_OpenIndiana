#!/bin/bash
# fs-uae-jit-test.sh -- does FS-UAE's JIT work on OpenIndiana?  Runs on the
# OpenIndiana VM.
#
#   fs-uae-jit-test.sh build        build fs-uae 3.1.66 with --enable-jit in
#                                   ~/build/fs-uae-jit (not a package)
#   fs-uae-jit-test.sh run [secs]   start it on $DISPLAY (ssh -X from the P52
#                                   shows the window there) and print what
#                                   the log says about the JIT
#
# The sources and patches are oi-userland's components/encumbered/fs-uae
# (which builds with --disable-jit); only the configure options differ:
# --enable-jit, and the bundled libmpeg2 (library/video/libmpeg2 is in the
# hipster-encumbered publisher, not installed here).
#
# The machine is the Solaris session's JIT test (2026-11-08): an A1200 with a
# 68040, 32-bit addressing, JIT on, the AROS ROM that ships with fs-uae.
set -e
OIU="${OIU:-$HOME/src/oi-userland}"
COMP="$OIU/components/encumbered/fs-uae"
V=3.1.66
WORK="${WORK:-$HOME/build/fs-uae-jit}"
export PATH="/usr/gnu/bin:/usr/bin:/usr/sbin"

case "$1" in
build)
	rm -rf "$WORK"; mkdir -p "$WORK"; cd "$WORK"
	gtar -xJf "$OIU/archives/fs-uae-$V.tar.xz"
	cd "fs-uae-$V"
	for p in "$COMP"/patches/*.patch; do
		[ -f "$p" ] || continue
		echo "patch: $p"; gpatch -s -p1 < "$p"
	done
	# ours: the JIT's exception handler needs <sys/regset.h> on illumos
	echo "patch: fs-uae-jit-illumos.patch"
	gpatch -s -p1 < "$(dirname "$0")/fs-uae-jit-illumos.patch"
	# as the component's COMPONENT_PRE_CONFIGURE_ACTION
	mkdir -p dist/solaris; cp -r "$COMP"/files/* dist/solaris/
	autoreconf -fi > ../autoreconf.log 2>&1
	LDFLAGS="-lsocket -lnsl" CC=gcc CXX=g++ ./configure --prefix="$WORK/inst" \
		--enable-jit --with-libmpeg2=builtin > ../configure.log 2>&1
	grep -i "jit\|mpeg2" ../configure.log | tail -5
	gmake -j"${JOBS:-24}" > ../make.log 2>&1
	gmake install > ../install.log 2>&1
	ls -l "$WORK/inst/bin/fs-uae"
	;;
run)
	secs="${2:-40}"
	cd "$WORK"
	rom=$(find "$WORK/inst" -name 'aros-ext.bin' -o -name 'aros-rom.bin' | head -1)
	echo "AROS: $(dirname "${rom:-none}")"
	rm -rf home; mkdir -p home
	cat > jit.fs-uae <<EOF
[fs-uae]
amiga_model = A1200
accelerator = none
cpu = 68040
uae_cpu_24bit_addressing = false
jit_compiler = 1
fast_memory = 8192
zorro_iii_memory = 65536
base_dir = $WORK/home
log_flush = 1
EOF
	# The log goes to $WORK/home/Cache/Logs/fs-uae.log.txt.
	timeout "$secs" "$WORK/inst/bin/fs-uae" jit.fs-uae > run.out 2>&1 || true
	log=$(find "$WORK/home" -name 'fs-uae.log.txt' | head -1)
	echo "log: $log"
	grep -i -E "jit|natmem|canbang|compiler|cache|direct|SIGSEGV|segfault|exception" "$log" | head -40
	;;
*)
	echo "usage: $0 build | run [secs]" >&2; exit 2 ;;
esac
