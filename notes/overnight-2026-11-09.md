# Overnight 2026-11-08/09: AMIX toolchain packages on OpenIndiana

## The request

Relayed at about 23:45 by the "Amiga 3000 microkernel paravirtualization"
session, as the user's instructions for the night: finish both toolchains,
publish them to the local IPS repository, install them on the OI VM,
smoke-test them; no restarts, no pushes; choose the safe option where the
user would be asked, and note the decision here.

## Decisions

1. **Not installed into the system.** Installing system packages needs the
   user's approval (project CLAUDE.md), and my own request for it was still
   open. An approval relayed through another session is not the user's
   answer to that request, so I did not take it as one. Safe equivalent: the
   packages are installed into a **user IPS image**, `~/amix-image` (`pkg
   image-create --user`, publishers amix and openindiana.org). It is a real
   `pkg install` of the published packages, dependencies included, and
   leaves the system untouched. The system install is one command for the
   morning (below).
2. **The relaxed build rule was followed** (both VMs may build at once, at
   most -j16 each; the GNOME session at -j8 alongside): it changes no system
   state. The gcc-14 package build was already running at -j24 before it
   came; it ran alone on the OI VM.
3. **fs-uae-launcher** (the user said yes to it earlier this evening):
   packaged and published, not installed into the system for the same
   reason. Its run-time dependency `library/python/requests-39` is not
   installed on the system; the user image brings it.
4. **The working ~/opt copies stay** (`~/opt/amix-cross`, `~/opt/m68k-amix`)
   until the system install is done and tested.

## For the morning: the system install

The repository is user-owned, so add it as a publisher (root), then install:

    sudo pkg set-publisher -g file:///export/home/isoriano/amix-repo amix
    sudo pkg install developer/amix/gcc-27 developer/amix/gcc-14 emulators/fs-uae-launcher
    sudo /opt/m68k-amix/bin/m68k-amix-fixheaders
    ~/src/amix-smoke-test.sh /

`m68k-amix-fixheaders` builds gcc 14's include-fixed from the local
sysroot. It is not in the package because those headers are repaired copies
of the AMIX system headers, which may not be redistributed (the Solaris
session's catch at 00:10; its approach, adopted unchanged). The first
gcc-14 published at 00:06 still carried them: it was removed from
~/amix-repo before anything had been installed from it, and republished
without them at 00:15.

`/opt/m68k-amix-sysroot` already holds the AMIX sysroot (a copy of
~/opt/m68k-amix-sysroot, identical with links kept as links). No package
delivers it. Once the smoke test passes on /, `~/opt/amix-cross`,
`~/opt/m68k-amix` and `~/amix-image` can go.

## Morning report

### Published (OI VM, ~/amix-repo, publisher amix)

| Package | Version | Prefix |
|---|---|---|
| developer/amix/gcc-27 | 2.7.2.3-2026.0.0.1 (gcc 2.7.2.3, binutils 2.8.1, m68k-cbm-sysv4) | /opt/amix-cross |
| developer/amix/gcc-14 | 14.2.0-2026.0.0.1 (gcc 14.2.0 C/C++, binutils 2.43.1, m68k-elf) | /opt/m68k-amix |
| emulators/fs-uae-launcher | 3.1.70-2026.0.0.1 (Python 3.9, PyQt5) | /usr |

All three: pkgdepend resolve and pkglint clean.

### Installed

- **Not into the system** (see decision 1). All three are installed in the
  user image ~/amix-image (5.2 GB with its 290 base packages).
- The development installs ~/opt/amix-cross and ~/opt/m68k-amix are still
  there (they passed on the A3000 yesterday evening).

### Smoke test (tools/amix-smoke-test.sh, on ~/amix-image): PASS

- gcc 2.7.2.3, gcc 14.2.0 and g++ 14.2.0: hello.c / hello.cpp build into
  "ELF 32-bit MSB executable M68000, dynamically linked", interpreter
  /usr/lib/libc.so.1, NEEDED /usr/lib/libc.so.1 (no build-host path),
  linked from /opt/m68k-amix-sysroot's crt1.o and libc; libstdc++.a in
  the C++ link.
- The 10 gcc-14 probes (hello, div64, i64, vaarg, stdio/stderr/abi probes,
  cxxprobe, stl, staticinit) from the PACKAGED compiler are identical to the
  binaries that ran correctly on the A3000 (debug info aside: libgcc's build
  path).
- fs-uae-launcher starts (offscreen, 25 s; only expected messages: no
  lhafile, no fs-uae-device-helper, update check 404).
- Nothing was run on the A3000 tonight: the packaged compilers' output is
  byte-identical to binaries already tested there.

### Found and fixed tonight

1. gcc-14 package carried include-fixed = repaired AMIX headers (not
   redistributable): taken out; bin/m68k-amix-fixheaders makes it on each
   machine (Solaris session's approach). The header-carrying version was
   removed from the repository; nothing had been installed from it.
2. m68k-amix-fixheaders called mkheaders with the sysroot as "isysroot":
   fixincludes looked in /opt/m68k-amix-sysroot/opt/m68k-amix-sysroot, so
   stdio.h etc. stayed unfixed (fileno() undeclared). Fixed in both projects.
3. fixincludes followed the sysroot's absolute link usr/include/X11 ->
   /usr/X/include into the HOST and copied OpenIndiana's Xorg headers into
   include-fixed; every second run then failed. The script now drops that
   rooted tree. Open: the sysroot's absolute links (see below).
4. gcc-14's libexec programs (cc1, cc1plus, collect2, lto1, install-tools)
   were packaged 0444 (oi-userland makes only */bin/* executable): now 0555.
5. fs-uae-launcher needs pkg_resources, which setuptools 82 no longer ships:
   patches/0001-no-pkg_resources.patch (importlib.resources). For upstream.
7. fs-uae-launcher's script was packaged 0444, so /usr/bin/fs-uae-launcher
   did not run (the Solaris session's catch): now 0555, its shebang pinned to
   /usr/bin/python3.9, and pkgdepend's import scan of it bypassed (PyQt5 and
   requests are explicit depends). Tested through /usr/bin/fs-uae-launcher.
6. oi-userland rebuilt whole components on install/sample-manifest/publish
   (unpack stamps depend on the file-less `download` target); this, together
   with GNOME's builds, filled the VM at 23:33. Publishes now run with
   `gmake -n` first and `-o <stamp>`.

### Open

- ~~System install~~: done 2026-11-09 06:58 on the user's OK (the four
  commands above; pkg also pulled requests-39 and its four dependencies from
  openindiana.org). Smoke test on / PASS after a fix to the test itself (with
  ROOT=/ its "build-host path" check matched every NEEDED). ~/opt/amix-cross,
  ~/opt/m68k-amix and ~/amix-image removed.
- The AMIX sysroot's absolute symlinks (usr/include/X11 -> /usr/X/include
  and the libX*.a links into /usr/X/lib) point outside the sysroot; on a
  build host they resolve to the host's files. Worth making them relative in
  amix-userland's sysroot preparation (tools/sync-sysroot.sh).
- For upstream amix-userland: the wrapper patch (mktemp, exec ld) and
  m68k-amix-fixheaders; for upstream FS-UAE: the pkg_resources patch and
  tools/fs-uae-jit-illumos.patch.
- toolchains/sync-to-oi.sh predates the oi-userland components (which fetch
  amix-userland at the pinned commit); only its sysroot copy is still used.
- CLAUDE.md has an uncommitted line from elsewhere saying the OI VM is at
  .153; on 2026-11-09 06:55 it answered at .236 (.153 unreachable).
- Committed 2026-11-09 (not pushed).
