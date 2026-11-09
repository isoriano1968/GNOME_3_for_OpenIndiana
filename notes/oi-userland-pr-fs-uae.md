# fs-uae: update to 3.2.35 and enable the JIT; add fs-uae-launcher 3.1.70

Two commits, one per component:

- `fs-uae: update to 3.2.35, enable the JIT compiler`
- `fs-uae-launcher: add 3.1.70`

## What

**encumbered/fs-uae 3.1.66 → 3.2.35** (current upstream stable, from the
GitHub release; the sha256 matches the digest GitHub publishes for the asset).

- 3.2.35 has a newer bundled slirp (top-level `slirp/`, libslirp 4.6.1), so
  the ten `src/slirp/*.h` prototype patches no longer apply and are dropped,
  as is `Makefile.in.patch` (autoreconf regenerates it).
  `configure.ac.patch` and `Makefile.am.patch` are refreshed (offsets only);
  `sysdeps.h.patch` and `bsdsocket_posix.cpp_fionread.patch` apply unchanged.
- `--enable-jit` instead of `--disable-jit`. The x86-64 68k JIT needs one
  illumos fix, `jit-exception-handler-regset.patch`: `<sys/regset.h>` for the
  `REG_RAX`… gregs indices (Solaris 11.4's `<sys/ucontext.h>` pulls it in,
  illumos' does not).
- New `serial-select-nfds.patch` (upstreamable): `readseravail()` polls the
  emulated serial port once per scanline with `select(FD_SETSIZE, …)`.
  FD_SETSIZE is 65536 for 64-bit illumos (1024 on Linux), so every call
  walked and copied three 8 KB fd_sets; now `select(fd + 1, …)`. The same
  fix for the parallel port in `vpar.cpp`.
- `USE_PARALLEL_BUILD = yes`.
- File list unchanged; REQUIRED_PACKAGES unchanged (`gmake REQUIRED_PACKAGES`);
  pkg5 regenerated (`gmake update-metadata`).

**encumbered/fs-uae-launcher 3.1.70** (new): the graphical front end of
FS-UAE, Python 3.9 + PyQt5.

- Upstream's 3.2.x launchers need PyQt6, which OpenIndiana does not have;
  3.1.70 is the last PyQt5 release.
- `BUILD_STYLE = justmake` with upstream's own Makefile: it is a standalone
  application that upstream installs into `/usr/share/fs-uae-launcher` (its
  `setup.py` refuses the default site-packages), with
  `/usr/bin/fs-uae-launcher` a link to it.
- `0001-no-pkg_resources.patch`: setuptools ≥ 81 no longer ships
  `pkg_resources`, so the launcher stopped at startup; the five imports use
  a small `importlib.resources` shim instead (`fsbc/pkgres.py`).
- The launcher script's shebang is pinned to `python3.9` (pkgdepend refuses
  an unversioned Python script) and it is delivered mode 0555.
- Run-time dependencies are explicit depend actions (pyqt5-39,
  requests-39, python-39, emulators/fs-uae), since pkgdepend cannot analyse
  the script through the vendored modules. It lives in encumbered because it
  depends on fs-uae.

## Why

- fs-uae 3.1.66 is from 2021; 3.2.35 is the current upstream release.
- Without the JIT, a 68040 Amiga runs 3.5–3.8 times slower (interpreter vs.
  JIT below). The JIT works on illumos with the one header fix.
- The launcher is how most people use FS-UAE.

## How it was tested

Builds and packaging, OpenIndiana Hipster VM (oi/hipster at 504f816c):
`gmake publish` clean for both components (in-build pkglint: no errors, only
the `action005.1 … check skipped` warnings of a workspace without a lint
cache). A second `publish` republished, a third did not ("rule of three
publishes"). pkglint against the hipster and hipster-encumbered repositories
as reference: fs-uae-launcher clean; fs-uae only
`userland.manifest1001.1` for `library/video/libmpeg2` coming from
hipster-encumbered, a dependency unchanged from 3.1.66.

On hardware: an iMac13,2 (Core i5-3470, Ivy Bridge, 3.2/3.6 GHz),
OpenIndiana Hipster 2026.10. The builds ran from their proto areas,
window-free (`SDL_VIDEODRIVER=offscreen`, `SDL_AUDIODRIVER=dummy`).
The machine was an A1200 with a 68040, 32-bit addressing, 8 MB fast and
64 MB Zorro III RAM, Kickstart 3.2 (47.115), warp mode, `uae_cpu_speed = max`.
A boot block runs a 100M-iteration loop, from fast RAM ("fast") or chip
RAM ("chip"), and writes `S`/`E` to the serial port, which is a file.
Seconds between the two, mean of 3 runs (spread under ±3%):

| fs-uae on the iMac13,2                        | JIT fast | JIT chip | interp. fast | interp. chip |
|-----------------------------------------------|---------:|---------:|-------------:|-------------:|
| 3.1.66, current package flags (-O3)           |     5.88 |     5.97 |        20.89 |        20.85 |
| 3.1.66, -O2                                   |     6.00 |     5.93 |        21.09 |        21.01 |
| 3.2.35, -O3                                   |     6.01 |     5.85 |        21.15 |        21.18 |
| 3.2.35, -O3 + serial-select-nfds (this PR)    | **5.22** | **5.22** |    **20.01** |    **20.10** |

The version and -O2/-O3 make no difference. The select() fix gains 12%
with the JIT and 4% interpreted, in this test, which keeps the serial port
open. The JIT is 3.8 times faster than the interpreter.

fs-uae-launcher 3.1.70 + fs-uae 3.2.35: on a private Xvfb with an empty
home, `fs-uae-launcher bench-fast.adf --config:amiga_model=A1200 …` wrote
its config, found the side-by-side 3.2.35 binary and started it. The log
said "JIT: Enabling JIT compiler", and the same boot-block loop ran to the
end.
