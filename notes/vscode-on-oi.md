# VS Code (Code - OSS / VSCodium) on OpenIndiana: the plan

## 2026-11-15: webviews from the local server (vscodium-server revision 1)

- Symptom (Mac Pro): extension details pages (AMIX) and other webviews stayed
  empty. Cause: the browser client loads webviews from product.json's
  webviewContentExternalBaseUrlTemplate, on VSCodium
  `https://{{uuid}}.vscode-cdn.net/insider/ef65ac1b…/…/pre/`, an old Microsoft
  build whose service worker does not match ("Found unexpected service worker
  version. Found: 4. Expected: 6"). Offline it cannot load at all.
- Fix: patches/16-webview-local.patch_1 (server passes webviewEndpoint on its
  /static route; client makes it absolute; pre/index.html accepts the same
  origin, CSP hash updated; as code-server does). COMPONENT_REVISION = 1.
  Tested in headless Firefox (BiDi, scratch wv-test.mjs): before, details empty;
  after, the AMIX readme and the Markdown preview show. The user confirmed it on
  the Mac Pro (pkg 1.143.17232-2026.0.0.1:20261115T055621Z, p5p sha256
  a7ae2cfb…7c96127).
- Trap after an update: an old server still on 127.0.0.1:8800 makes the new one
  die with EADDRINUSE, and the browser keeps talking to the old code. Kill the
  old server first (pid in ~/.vscodium-server/web-server.pid). To do with the
  next rebuild: vscodium-web should notice a running server whose build differs
  from /usr/lib/vscodium-server (or a port held by a stale server) and restart
  it. Not done now: any files/ change rebuilds VSCodium.
- Build time trap: the rebuild took 10 h (normally about 1 h) because a parallel
  gcc-14 build with an unlimited -j exhausted VM memory; the VM did not answer
  ssh from about 21:00 to 06:35. Start long builds with nohup on the VM.
- clang-23 with lld (Track B): published to oi-gnome as
  developer/clang-23@23.1.5-2026.0.0.1:20261114T195741Z (patches 01 clang
  Solaris -fuse-ld=lld, 02 lld *_sol2 emulation, default PT_INTERP, illumos
  static TLS offset; 32 lld paths added to clang.p5m). The proto clang links
  with -fuse-ld=lld and the TLS test passes (normal and PIE). Build: 4 h 10 min
  at -j36, VM unreachable during it.
  Installed on the OI VM 2026-11-15 08:18 (user's yes): the userland
  incorporation locks clang-23 to 2026.0.0.0, so first
  `pkg change-facet version-lock.developer/clang-23=false
  version-lock.runtime/clang-23=false` (as for the GNOME/libdrm rebuilds), then
  `pkg update pkg://oi-gnome/{developer,runtime}/clang-23@23.1.5-2026.0.0.1`
  (backup BEs hipster-20261113-backup-5/-6). The installed
  /usr/clang/23/bin/clang -fuse-ld=lld passes the TLS test (normal and PIE).

## 2026-11-14 15:45: vscodium-server is now reh-web (browser + Open VSX + AMIX)

Asked through the Amiga 3000 session: a server the user can open in Firefox
on the Mac Pro, with the Open VSX gallery, and the AMIX extension
(amix-userland components/developer/vscode) working.
- editor/vscodium-server now builds VSCodium's **reh-web** target. That is
  the remote host plus the web client, so one package serves both the
  browser and VSCodium desktop clients over ssh. product.json already has
  Open VSX.
- **vscodium-web** (/usr/bin) starts the user's own server on
  127.0.0.1:8800 (VSCODIUM_WEB_PORT), or reuses a running one, with a
  random connection token in ~/.vscodium-server/web-token (0600). It then
  opens `${BROWSER:-firefox}` on it; `vscodium-web <folder>` opens a
  folder. A menu entry **"VS Code (OI)"** (vscodium-web.desktop) runs it,
  with VSCodium's icon.
- **Tests, 2026-11-14 15:40, all passing:**
  - Headless Firefox through a tunnel: the workbench loads; an extension
    search ("python") lists Open VSX results; after "Trust" the AMIX
    extension, installed with `codium-server --install-extension
    vscode-amix-0.3.1.vsix`, activates on OI (status bar "AMIX gcc 2.7.2.3").
    A .m68k file opens in "AMIX m68k Assembly" mode with its highlighting
    (the DOM check missed it; the screenshot shows it).
  - VSCodium 1.143.17232 desktop over ssh against the reh-web server: 5/5
    again.
  - A new folder opens in Restricted Mode, where no extensions run, until
    the user clicks "Trust" once.
- **Publishing:** published 20261114T143731Z without a rebuild. The
  description's double quotes broke the shell in sample-manifest, so after
  removing them `gmake -o Makefile` reused the build. Older publishes were
  removed.
- **For the Mac Pro:** p5p on the VM, ~/src/dist/vscodium-server-1.143.17232.p5p
  (55.8 MB, sha256 1ecf534a…cedf), publisher oi-gnome.
  - Dependencies: runtime/nodejs-24, text/ripgrep, shell/bash,
    service/security/kerberos-5, system/library/security/gss,
    gcc-14-runtime, g++-14-runtime, system/library(/math), SUNWcs,
    shell/ksh93 (osnet at least 0.5.11-2026.0.0.23395).
  - Firefox is not a package dependency, since the server also serves
    remote clients without one.

## Track B, Chromium Phase 0 progress (2026-11-15)

Work dir on the OI VM: ~/src/chromium-work (chromium-150.0.7871.186 unpacked,
24.6 GB, without third_party/blink/web_tests for disk space; stub BUILD.gn
there with the 4 referenced groups; tarball deleted after the unpack).

- GN 3357c4f (~/src/chromium-work/gn): `python3 build/gen.py` (sunos ->
  solaris is known), built with clang-23 + lld as PIE, 809/809 gn_unittests.
  Trap: lld rejects non-PIE executables that take the address of a libc
  function ("cannot preempt symbol: pthread_once"): illumos libc exports
  protected symbols; GNU ld and the Solaris ld accept it. PIE avoids it
  (Chromium is PIE anyway).
- FreeBSD electron43 patches: 1,597 of 1,614 apply to Chromium 150.0.7871.186
  (list ~/src/chromium-work/fbsd-applied.txt); the 17 failures are Electron's
  node/rollup parts and 7 files Electron itself patches (fbsd-fail.txt).
- illumos as a GN platform: ports/chromium/illumos-gn.py (current_os
  "solaris", is_linux + is_solaris as FreeBSD does with is_bsd, toolchain
  //build/toolchain/solaris:clang_x64, OI paths for the FreeBSD ${LOCALBASE}
  placeholders, Rust triple x86_64-unknown-illumos, Rust std libs, modules,
  WebUI NTP). C++ side: build_config.h already has IS_SOLARIS for __sun.
- args (out/p0): FreeBSD-like (use_lld, use_custom_libcxx, no sysroot, no
  partition-alloc malloc / allocator shim / BRP, enable_rust with
  rust_sysroot_absolute=/usr and RUSTC_BOOTSTRAP=1, clang_base_path
  /usr/clang/23, enable_remoting=false; glib, gio and dbus on).
  `gn gen`: 30,711 targets, 6.4 min.
- bindgen: new component components/rust/bindgen-cli (bindgen-cli 0.72.1 =
  the release Chromium pins, d874de8d), FMRI developer/rust/bindgen in
  oi-gnome; depends on runtime/clang-23 for libclang.so (loaded at run time;
  a p5m depend line, with pkg.linted manifest1001.1 because lint resolves it
  against this image's oi-gnome clang). Installed on the VM (user's yes).
- Missing inputs met one by one (ninja will not start with any missing):
  bindgen; clang_rt.builtins (OI clang has no compiler-rt: skipped as on the
  BSDs, libgcc via the driver); `ar` as a ninja input (toolchain now names
  /usr/clang/23/bin/llvm-ar etc.); third_party/test_fonts (DEPS gcs object
  9c07d19d…, sha256 f0e9628f…, from storage.googleapis.com/chromium-fonts,
  archive paths are ./ so extract into test_fonts/test_fonts).
- GN regeneration trap: GN on illumos took its own path from getexecname()
  (relative), so every ninja-started regeneration recorded a longer, wrong
  path. Fix: ports/chromium/gn-0001-exe-path-illumos.patch
  (/proc/self/path/a.out first). Could go upstream (gn.googlesource.com).
- The big one: Chromium passed --target=x86_64-unknown-linux-gnu, so clang
  defined __linux__ against illumos headers (2,386 of 3,280 steps failed).
  Now -m64 as on the BSDs (clang's native x86_64-pc-solaris2.11).
- libc++ on illumos (ports/chromium/libcxx-illumos.py; upstream dropped
  Solaris support at LLVM 17): <sys/ccompile.h> __sentinel(n) macro vs
  libc++ classes (added to _LIBCPP_PUSH_MACROS/__undef_macros); ctype masks
  from <iso/ctype_iso.h> (__regex_word 0x10000, since _ISPRINT is 0x8000) and
  classic_table() = __ctype_mask; illumos <iso/stdlib_iso.h> and
  <iso/math_iso.h> already define std::div(long,long), the floating abs()
  (skipped via _CXX_ABS_FLOAT_DEFINED) and float/long double overloads of
  the 22 C90 math functions (libc++'s copies left out on __sun__, illumos'
  hoisted into the global namespace in libc++'s math.h).
- 2026-11-15 19:14: **base_unittests links** (54 MB, first complete Chromium
  executable on illumos); StringUtilTest 52/52 pass. Rounds after libc++:
  perfetto as LINUX+BSD with __sun exclusions; -D_XOPEN_SOURCE=700
  -D__EXTENSIONS__ (not _XPG4_2: breaks libc++ <wchar.h>); gcc-14 runpath
  for host tools; rust-linker.sh (-z ignore/record -> --as-needed; real fix:
  lld patch at the next clang rebuild); pkg-config.py knows sunos; python3.13
  first in PATH (Chromium scripts need >= 3.10); use_vaapi=false,
  enable_nocompile_tests=false; base: process/sys_info/thread files
  *_solaris.cc (ports/chromium/files), FreeBSD's IS_BSD branches extended to
  illumos file by file (bsd_like() in chromium-illumos-src.py), kqueue kept
  off. Stubs to replace later: file watcher (event ports), thread priorities
  (scheduling classes), process creation time, /proc/self/maps symbolization.
  The three scripts in ports/chromium apply in order: illumos-gn.py,
  libcxx-illumos.py, chromium-illumos-src.py.
- 2026-11-15 19:59: **Phase 0 result: GO.** base_unittests, 12 jobs,
  44.6 min: 7,854 run, **7,410 passed (94.3%)**, 0 failed, 19 crashed,
  38 timed out, 387 skipped (log ~/src/chromium-work/p0-tests.log; the JSON
  summary was not written because I stopped the launcher at the very end).
  Crashes/timeouts are mostly PartitionAlloc (AlternateTestParams*,
  ThreadCache, AddressPoolManager.TooLargePool: huge address-space
  reservations; illumos reserves swap for them), then thread pool/task
  environment timing, SysInfo, DriveInfo, GLib pump, hardening death tests.
  Trap: illumos pgrep -f sees only the first 80 chars of args (PRARGSZ).
  Disk: VM free space fell to 4.6 GB during the run, from builds in
  /export/home and 23 GB of backup-BE snapshots on /var (the graphics session
  removed backup-1..-4 with the user's yes); the test run itself writes only
  to /tmp (swap) and a small log.
  Next: the browser (chrome target, ~50k steps, several GB more output) needs
  disk the VM does not have while staying above 20 GB free.

## Track B started 2026-11-14 afternoon: goal Chromium browser with WebRTC

The user: "you do the shit!", then "i want the chromium browser with webrtc
for OI!". The goal is now a Chromium browser (WebRTC for Teams/Meet) on OI
first; Electron and desktop VSCodium come after it, on the same Chromium
work. These are Phase 0 and Phase 1 of Track B below.

**Versions (checked 2026-11-14):**
- Electron 43.8.6 = Chromium 150.0.7871.250 (Node v24.22.1). Google
  publishes no tarball for .250. The newest official one on that branch is
  **150.0.7871.186** (5.83 GB, chromium-browser-official). It has the same
  CLANG_REVISION (llvmorg-23-init-10931-g20b6ec66, sub 11) and
  RUST_REVISION (4c4205163abc…, sub 5) as .250, so the browser work carries
  over to Electron 43.
- GN git_revision 3357c4f51b1a9e676378c695dd9c7e9911c35ee6; ninja 1.12.1
  (OI has 1.13.2). libc++ 5abc7f8, libc++abi 8f11bb1, libunwind d6c7a21:
  all in the tarball (use_custom_libcxx).
- hipster has **developer/clang-23 23.1.5** (clang, llvm-ar/nm/objcopy).
  It ships **no lld, no compiler-rt, no libc++**. Python: runtime/python-313
  and -314 exist (the VM has 3.9 installed). Rust: rustc 1.99.0 stable is
  installed; Chromium pins a nightly, so RUSTC_BOOTSTRAP=1 as FreeBSD does.

**Disk:** the X7-2 host's / has 36 GB free (86 %), and the VM's VDI is at
183 of 204.8 GB. On the user's word, the VM was cleaned up (Blender, fs-uae,
ioquake3 and RTCW worktrees and packages), so rpool now has 62.4 GB free.
Budget: tarball 5.8 GB (deleted once unpacked), source about 28 GB, lld
build about 3 GB, out/ about 20–25 GB with symbol_level=0. That fits, but
only one Chromium tree at a time. The host's FS-UAE HDFs (AMIGA_UNIX.hdf
etc., 3 GB) are left alone and are the user's decision.

**Phase 0 order (each step finalized before its long build):**
1. Install developer/clang-23 and runtime/python-313 from hipster (logged
   below).
2. lld 23.1.5 from llvm-project-23.1.5.src (standalone against clang-23's
   LLVM cmake, as in the 21.1.8 spike). Fix the illumos TLS local-exec
   offset (the illumos ld.so.1 rounds the TLS block to its alignment;
   lld 21 gave %fs:-4 where illumos ld gives -0x10). Test hello, C++
   exceptions with --eh-frame-hdr, thread_local, and a shared library,
   linked by lld and run on OI. Package later as developer/lld-23 (or add
   it to clang-23's component).
3. GN at 3357c4f, from source (gn's gen.py knows the solaris host).
4. Chromium 150.0.7871.186: unpack and delete the tarball. Patch base:
   FreeBSD devel/electron43's Chromium patches (same Chromium 150, BSD
   layout) plus illumos arms. Build `//build/config` with `target_os`
   linux plus `is_illumos` (the FreeBSD is_bsd approach: illumos takes the
   Linux/POSIX paths, with exclusions), use_custom_libcxx (Chromium's own
   libc++ with illumos fixes), use_lld, use_sysroot=false, clang_base_path
   /usr/clang/23, symbol_level=0, is_official_build=false.
5. Milestone: `base_unittests` builds and runs on OI. Measure time, peak
   RAM and disk, then extrapolate to `chrome`. The user decides go/no-go on
   Phase 1 with those numbers.

**Progress 2026-11-14 afternoon:**
- Installed from hipster on the user's yes: developer/clang-23 23.1.5,
  runtime/python-313 3.13.16. Downloaded on the VM to ~/src/chromium-work/dl:
  chromium-150.0.7871.186.tar.xz (sha256 aea4fe88… matches Google's
  .hashes) and llvm-project-23.1.5.src.tar.xz.
- **lld on illumos, solved:** three problems, fixed in two patches for the
  oi-userland clang-23 component (worktree ~/src/oi-userland-chromium,
  branch chromium-toolchain):
  1. clang's Solaris driver refused `-fuse-ld=lld` (patch 01). lld now gets
     the GNU-ld command line, the same one as with -fuse-ld=gld:
     `-m elf_x86_64_sol2 --eh-frame-hdr`. ld.lld is looked up next to clang.
  2. lld did not know the `*_sol2` emulations, and set no interpreter
     (patch 02). The executable had no PT_INTERP, so the kernel ran it
     without ld.so.1 and killed it. Now the emulation sets
     ELFOSABI_SOLARIS and defaults to /usr/lib/amd64/ld.so.1.
  3. TLS local-exec (patch 02): illumos ld.so.1 rounds the static TLS block
     to M_TLSSTATALIGN (16 on amd64), whatever p_align is (rtld tls.c:172).
     For Solaris, lld now uses TP - roundup(p_memsz, 16).
- **Test** (standalone patched lld, linked with clang's exact GNU-mode
  command line): thread_local of 1/4/8 bytes, a 64-byte-aligned one, a
  thread_local std::string, a second thread, `__thread` in a shared
  library, and C++ exceptions all pass, as PIE (ET_DYN) and as ET_EXEC.
- clang-23 component: LLVM_ENABLE_PROJECTS="clang;lld", COMPONENT_REVISION=1
  (supersedes hipster's 23.1.5), patches/01 and 02. `gmake prep` applies
  them. The full build runs alone.

WebRTC needs, for Phase 1: PulseAudio (OI has it) or ALSA (none on OI), so
`use_pulseaudio=true`, `use_alsa=false`. Camera: V4L2 has no illumos
equivalent, so WebRTC runs without a camera at first (mic, speakers, screen
share through X11). OpenH264/ffmpeg are bundled
(`proprietary_codecs`/`ffmpeg_branding="Chrome"` for H.264 in Teams).

## Status 2026-11-14 (day): A1 packaged, A2 works

**A2 reached (14:15).** VSCodium 1.143.17232 (Linux, on the P52, in a private
Xvfb :77) with ports/open-remote-ssh connects over ssh to the OI VM and runs
the packaged editor/vscodium-server. The test drove the workbench over
Electron's DevTools port (script and screenshots in the shared notes folder,
vscodium-a2-*):

| Check | Result |
|---|---|
| Connects (status bar "SSH: oi-vm"), explorer lists the folder | PASS |
| Terminal: bash in a pty on OI | PASS: `pty=/dev/pts/1 os=SunOS illumos-586678ac1b cols=85` |
| File created on OI shows up (watcher, FEN) | PASS |
| File deleted on OI disappears | PASS |
| Search (system rg on OI) | PASS |

Server side for a user: `pkg install editor/vscodium-server`, then
`mkdir -p ~/.vscodium-server/bin && ln -s /usr/lib/vscodium-server
~/.vscodium-server/bin/$(jq -r .commit /usr/lib/vscodium-server/product.json)`.
open-remote-ssh finds it there and starts it. VSCodium's commit is
sha1("<release>\n"), so it is c072cf64… for 1.143.17232. This is not the VS
Code commit; the first publish had that wrong.

Published in oi-gnome (VM ~/oi-repo; the faulty first builds removed):
developer/pnpm 12.16.0 (20261114T101039Z), editor/code-oss-server 1.146.0
(20261114T112531Z), editor/vscodium-server 1.143.17232 (20261114T120136Z).
Installed on the VM: runtime/nodejs-24, developer/lang/rustc, text/ripgrep,
developer/pnpm, editor/vscodium-server.

Cleaned up: ~/src/vscode-work (only spike/ kept, for Track B), the test
server, ~/.vscodium-server, the build directories (`gmake clean`), logs. VM
/export/home has 52.7 GB free. The P52 client (~/opt/vscodium-1.143.17232,
~/opt/xvfb) was set up by the Amiga 3000 session and is still there.

Not committed: everything in this section (packages/developer/pnpm,
packages/editor/{code-oss-server,vscodium-server}, ports/open-remote-ssh, this
file).

### Version table (keep current: one row per version we built)

| Product / tag | VS Code tag, commit | Node | Package manager | Component | Status | Patch set |
|---|---|---|---|---|---|---|
| Code - OSS reh-web 1.146.0 | 1.146.0, 69047191fc42 | 24.22.1 (OI 24.22.2) | pnpm 12.16.0 | editor/code-oss-server | A1 passes (headless e2e, 5/5); published | git d1a19e9, `packages/editor/code-oss-server/patches/01..06` + `build/npm/patches/*-illumos.patch` (pnpm patchedDependencies) |
| VSCodium 1.143.17232 (reh) | 1.143.1, e646868227c3; product commit c072cf64 (sha1 of the release) | 24.18.0 (OI 24.22.2) | npm (package-lock) | editor/vscodium-server | published, installed; A2 5/5 with VSCodium 1.143.17232 | `packages/editor/vscodium-server/patches/` (01, 02 on VSCodium; 11, 12, 14, 15 `.patch_1` on VS Code) + `npm-patches/` |
| open-remote-ssh 0.6.1 (client extension) | — | — | npm | ports/open-remote-ssh | .vsix builds on the P52; platform tests 30/30; used in the A2 test | `ports/open-remote-ssh/patches/0001-sunos.patch` |
| pnpm 12.16.0 | — | — | cargo | developer/pnpm | published to oi-gnome, installed on the VM | `packages/developer/pnpm/patches/01, 02` |

Module patch sets are kept per module version, not per VS Code version, so a
VS Code change that keeps node-pty etc. at the same version reuses them as
they are:

| Module | 1.146.0 uses | 1.143.1 uses |
|---|---|---|
| node-pty | 1.2.0-beta.18 | 1.2.0-beta.15 |
| @parcel/watcher | 2.5.6 | 2.5.6 |
| kerberos | 2.1.1 | 2.1.1 |
| @vscode/deviceid | 0.1.5 | 0.1.5 (per remote lockfile; to check) |

### How versions are laid out (so moving up or down is a variable + a rebase)

- **One place per component for the version.** In
  `editor/vscodium-server/Makefile`: `COMPONENT_VERSION` (the VSCodium tag,
  1.143.17232), `VSCODE_VERSION` (1.143.1) and `VSCODE_COMMIT`
  (e646868227c3e3a9e3f24277c8c7220be42c0be7). The archive names, the
  product.json commit (`BUILD_SOURCEVERSION`) and the install path all come
  from those three. The same holds for code-oss-server (`COMPONENT_VERSION`
  + `VSCODE_COMMIT`) and ports/open-remote-ssh (`VERSION`).
- **Patch sets per version that worked: in git, recorded in the table.**
  oi-userland keeps one `patches/` directory per component (refresh-patches
  rewrites it on update), so old sets are not kept as directories side by
  side. Each row of the table above names the commit that holds the working
  set. A rebase starts from the nearest row (`git show <commit>:<path>`).
  The 1.146 set also stays live in editor/code-oss-server until
  vscodium-server reaches 1.146.
- **Module patches named by module version** (e.g.
  `node-pty+1.2.0-beta.15.patch`), in a separate directory
  (`npm-patches/`), because they apply to node_modules after `npm ci`, not to
  the VS Code tree.

### A2 plan (VSCodium + open-remote-ssh to OI)

Facts checked 2026-11-14:
- VSCodium's newest release is **1.143.17232** (upstream/stable.json:
  VS Code 1.143.1, commit e646868). The client and server must come from the
  same commit, so the 1.146 build cannot pair with it. The user chose
  1.143 (the 1.146 work stays for the next update).
- VS Code 1.143.1 still uses **npm** (package-lock.json, no
  pnpm-workspace), Node 24.18.0 in .nvmrc. Our pnpm patchedDependencies
  route does not apply; module patches go to node_modules after `npm ci`,
  then `npm rebuild <module>` (the FreeBSD editors/vscode way).
- VSCodium's build: `prepare_vscode.sh` (product.json via jq:
  serverApplicationName codium-server, serverDataFolderName
  .vscodium-server, Open VSX gallery; then patches/*.patch and
  patches/linux/*.patch with `git apply`; `undo_telemetry.sh`; `npm ci`),
  then `npm run gulp vscode-reh-<os>-<arch>-min` (build/linux/package_reh.sh
  also applies patches/linux/reh/*). The OI component runs the same steps
  from the pristine VSCodium tarball, with OS_NAME=linux for the shared
  patches, then our sunos patches on top. jq, git, gpatch and gtar are on the
  VM.
- **open-remote-ssh 0.6.1** (Open VSX, jeanp413) fails on OI in three places:
  `parseKernelName` knows Darwin/Linux/FreeBSD/DragonFly only (SunOS
  throws); `parseMachineArch` gets `i86pc` from `uname -m` (throws; use
  `isainfo -k` = amd64 on SunOS); `server-setup.sh` allows downloads only for
  alpine|darwin|freebsd|linux. The rest of the script works on OI: bash,
  base64, wget/curl, `ps -o pid,args -A`. flock is missing, but the script
  falls back. `tar --strip-components` (illumos tar lacks it) matters only
  for a download; pre-installing the server avoids it. Its own patch, upstream
  target github.com/jeanp413/open-remote-ssh.
- Server install for the test: pre-installed in
  `~/.vscodium-server/bin/<commit>` from the package
  (/usr/lib/vscodium-server), or through `remote.SSH.serverDownloadUrlTemplate`
  pointing at a tarball of it.

Layering checked on the VM (`try-layer.sh`, 2026-11-14 08:00). Pristine
1.143.1, then our 01/04/05, then VSCodium's patches/*.json, *.patch and
linux/*.patch with `git apply` (as prepare_vscode.sh does). Everything
applies except VSCodium's 53-ext-copilot-remove-it, which conflicts with our
Copilot gating in 01. VSCodium removes Copilot itself, so the
vscodium-server 01 drops those hunks (sunos target, no bundled node, bin
scripts and .moduleignore.sunos only). 04 and 05 apply unchanged. 02 must
guard the two `git config` calls in 1.143's postinstall.ts (the tarball has
no .git), without touching the lines 53 rewrites. 03 becomes
`allowScripts` in build/package.json (npm 1.143 has no pnpm-workspace).
VSCodium swaps in its own @vscodium/vsce-sign (00-vsce-use-custom-lib),
which needs the same treatment. Order in the component: our patches/ by the
standard oi-userland prep (so refresh-patches works), then VSCodium's
series in COMPONENT_PREP_ACTION.

open-remote-ssh port done: `ports/open-remote-ssh` (VERSION 0.6.1, pristine
tag tarball sha256 3066caa8…, patches/0001-sunos.patch with the tests
updated). The .vsix builds on the P52 (`gmake`); detect-platform tests pass
30/30. The other 6 test files need Docker fixture images and fail without
them, with or without the patch. It does not build on OI: @vscode/vsce-sign's
postinstall rejects sunos, and vitest needs a native rolldown.

Note (pnpm package): `cargo install --path pnpm/crates/cli` rebuilds the
whole fat-LTO binary that `cargo build -p pnpm-cli` had just built (another
35 min). The two resolve features differently. Fix later: install the built
binary from target/release instead.

Steps:
1. Finish A1 packaging: developer/pnpm, then editor/code-oss-server
   (sample-manifest, REQUIRED_PACKAGES), publish to oi-gnome.
2. editor/vscodium-server 1.143.17232: Makefile with the version variables,
   VSCodium prepare steps, rebased sunos patches (gulpfile.reh sunos target,
   platform.ts, ps.ts, userDataPath, postinstall, MSAL, copilot gating as
   needed in 1.143), npm-patches for node-pty beta.15 / watcher / kerberos /
   deviceid. Build `vscode-reh-sunos-x64-min` and `vscode-reh-web-sunos-x64-min`.
3. ports/open-remote-ssh 0.6.1: pristine tag + patch, vsix built on the VM
   (node 24), copied to the P52.
4. Test from the P52: VSCodium-linux-x64-1.143.17232.tar.gz (204 MB) user-local
   under ~, inside Xvfb only, ssh to the OI VM only (address: notes/hosts.local.md); checks: connect,
   terminal, search, file watch, an Open VSX extension installs on the remote.
5. Version table + notes updated; scratch removed.

### What the 1.143 build needed (2026-11-14 morning)

- **Component layout:** source 0 is the VSCodium tag (`*.patch`), source 1 is
  VS Code (`*.patch_1`, applied by oi-userland's standard prep). The build
  copies VS Code to `build/amd64/vscode` and runs VSCodium's own
  `prepare_vscode.sh` (product.json, its patch series, npm ci) with
  `npm_config_ignore_scripts=true`. Then come postinstall.ts (the other npm
  roots, also without scripts), `npm-patches/`, `npm rebuild` in `.`,
  `build` and `remote`, and finally `gulp vscode-reh-sunos-x64-min`.
- **xpg_echo:** OI's bash has `xpg_echo` on, so VSCodium's
  `echo "${jsonTmp}" > product.json` turned `\\.` into `\.` and wrote invalid
  JSON. Patch 01 writes it with printf; worth sending to VSCodium.
- **ripgrep:** undo_telemetry.sh ran @vscode/ripgrep's rg, which has no
  binary on illumos. Patch 02 falls back to the system's rg.
- **git apply inside the worktree:** the oi-userland build tree lies inside
  the worktree's git repository. There `git apply` takes the patch paths as
  relative to that repository and silently skips them all (exit 0), so none
  of VSCodium's series was applied. `GIT_CEILING_DIRECTORIES=$(BUILD_DIR)`
  stops the search. This is a trap for any oi-userland component that runs
  `git apply`.
- **tree-sitter:** 0.22.4 (in build/) needed `|| defined(__sun)` in its
  portable/endian.h (illumos has <endian.h> with le16toh), as npm-patch
  `tree-sitter+0.22.4.patch`.
- **npm-patches naming:** `<scope>+<name>+<version>.patch` (as patch-package
  names them). The Makefile patches every copy of that module whose
  package.json version matches.
- **npm timeouts:** postinstall's 8 parallel npm installs hit ETIMEDOUT on
  the VM. Fixed with npm_config_maxsockets=4, fetch_retries=6 and
  fetch_retry_maxtimeout=120000.
- **File modes:** sample-manifest writes no modes, so executables come out
  0444 (as with OI's corepack). pnpm 12.16.0 was first published that way
  and was not executable. The p5m files now set mode=0555 on the binary and
  the runtime scripts. Dev scripts (katex, jschardet) stay 0444, so
  pkgdepend does not pull in python/perl for them.
- **Rebuilds:** every Makefile edit makes oi-userland rebuild from scratch
  (pnpm: 35–45 min of fat LTO each time). Run `gmake REQUIRED_PACKAGES`
  before the long build, not after.
- **pkglint reference:** ips.mk passes the lint cache (`-c $(WS_LINT_CACHE)`)
  only when `CANONICAL_REPO` is set, and nothing sets it. Without it pkglint
  has no reference repository: links to other packages (`node`, `rg`)
  become "unresolvable", and the obsolete-dependency checks are skipped
  (pnpm's warnings). Publish with
  `CANONICAL_REPO=https://pkg.openindiana.org/hipster/
  WS_LINT_CACHE=$HOME/src/lint-cache-hipster`. The 64-bit `.node` addons
  under usr/lib get the standard `pkg.linted.userland.action001.2`
  transform in the p5m.
- **Publishing:** editor/vscodium-server 1.143.17232 is in oi-gnome
  (20261114T110318Z), without lint errors or warnings.
- **Copilot:** VSCodium's 53-ext-copilot-remove-it removes Copilot, so the
  1.143 patch 11 has no Copilot gating.

### Installs on the VM (2026-11-14, user's yes in this session)

- `sudo -n pkg install runtime/nodejs-24 developer/lang/rustc text/ripgrep`
  from openindiana.org: nodejs-24 24.22.2, rustc 1.99.0, ripgrep 15.2.0
  (580 MB download). Done 07:00.
- `sudo -n pkg install developer/pnpm` from oi-gnome (12.16.0, 10:25),
  then `pkg update` to the build with mode=0555 (publish 20261114T101039Z;
  the first publish, 20261114T092055Z, is still in ~/oi-repo).

## Status 2026-11-14 (overnight run, Track A1)

The go-ahead to start came on 2026-11-13 at 22:50, relayed by the "Amiga
3000 microkernel" session: Track A1 tonight, the Phase 0 spike if there is
room, downloads allowed. Work is only on the OI VM (address in notes/hosts.local.md; 36
vCPUs and 80 GB), in `~/src/vscode-work`.

### Morning summary (02:15)

**Milestone A1 reached: VS Code 1.146.0 (Code - OSS) server runs natively
on OpenIndiana, and the editor works in a browser.** End-to-end test
(headless Firefox on the P52, WebDriver BiDi, over an ssh tunnel; the
server listened on 127.0.0.1 of the VM only). All 5 checks pass:

| Check | Result |
|---|---|
| Workbench loads, explorer lists the folder | PASS |
| Integrated terminal (node-pty) | PASS: `pty=/dev/pts/1 os=SunOS illumos-586678ac1b cols=85`, bash with shell integration |
| File created outside VS Code shows up (@parcel/watcher, FEN backend) | PASS |
| File deleted outside VS Code disappears | PASS |
| Workspace search (ripgrep 15.2) | PASS: finds `illumos-needle` in `notes.txt` |

The screenshots and the test script are in the shared notes folder
(`~/.config/Claude/side-session-notes/local_dfb1f187-…/vscode-server-oi-0[1-4]-*.png`,
`vscode-server-e2e-bidi.mjs`).

What it took (details in Progress below):
- **pnpm 12.16.0 built from source.** It is Rust, and there is no illumos
  binary. 2 patches: `___errno`, and illumos reported as `sunos`, without
  which pnpm skips every sunos-only package (tsgo, esbuild).
- **node-pty ported:** openpty/forkpty from posix_openpt, a socketpair
  relay for the pty master (libuv can't open it as a tty), and TIOCGPGRP +
  psinfo for the process name.
- **@parcel/watcher: a new FEN backend** (event ports). Worth sending
  upstream.
- **kerberos ported** to illumos libgss/libkrb5; **@vscode/deviceid**
  accepts sunos.
- **VS Code tree: 6 patches** (sunos server target without a bundled node;
  no Copilot on sunos; tarball/postinstall; vsce-sign; platform.ts, ps.ts,
  userDataPath.ts; microsoft-authentication build). The module patches go
  in through pnpm `patchedDependencies`, with the lockfile hashes updated.
- Build times on the 36-vCPU VM: install about 3 min; full `gulp
  vscode-reh-web-sunos-x64-min` 6m45s (much of it sys time, 35 min of CPU,
  worth a look). Server bundle 241 MB.

**Packaging status (not built as packages yet):**
- The components are in this repo and in the VM worktree
  `~/src/oi-userland-vscode` (branch `vscode-server`):
  `packages/developer/pnpm` (Makefile + 2 patches) and
  `packages/editor/code-oss-server` (Makefile + 6 patches).
- `gmake download` and `gmake prep` pass for code-oss-server; all patches
  apply to the pristine tarball. The pnpm component's prep stops at
  `pkg install` of rustc (needs root).
- **To finish them, you need to approve installing system packages:**
  `runtime/nodejs-24`, `developer/lang/rustc` and `text/ripgrep` (for
  building), then the locally built `developer/pnpm` into the oi-gnome
  repository. Tonight's root install was refused (a relayed go-ahead does
  not count), so all of it ran from a private IPS image
  `~/src/vscode-work/img` (4.3 GB, see the log below).
- After that: `gmake publish` for both; manifests via `gmake
  sample-manifest`, `REQUIRED_PACKAGES` via `gmake REQUIRED_PACKAGES` (not
  hand-written, per the house rules).
- Not verified: that pnpm honours `pnpm_config_store_dir`. Tonight its store
  went to `~/.local/share/pnpm` (1.9 GB) and `~/.cache/pnpm` (0.8 GB),
  which can be removed.

**Open items for A1/A2:**
- **No extension gallery.** Code - OSS has no `extensionsGallery`; add the
  Open VSX settings to `product.json` (VSCodium style) as patch 07.
- Package the server with an SMF service or user instructions:
  `code-server-oss --host 127.0.0.1 --port … --connection-token-file …`.
  Don't listen on the LAN without a token, and preferably reach it over ssh
  `-L`.
- A2: VSCodium + open-remote-ssh from the P52, with the reh (not reh-web)
  target built the same way.
- Upstream: node-pty (illumos), @parcel/watcher (FEN), pnpm (2 fixes),
  @vscode/deviceid, VS Code platform patches; plus the OI nodejs-24 package
  bug (corepack `*.js` installed mode 0444).

**Phase 0 spike (LLVM on illumos), first facts:**
- lld 21 builds and links working C/C++ programs. But clang's Solaris
  driver doesn't accept `-fuse-ld=lld`, exceptions need `--eh-frame-hdr`,
  and **lld computes local-exec TLS offsets wrong for illumos** (a
  `thread_local int` reads 0). That is a real lld bug to fix.
- libc++ 21 doesn't build: no threading API is selected for `__sun`, the
  `std::` using-declarations in illumos `stdlib.h` clash, and illumos libc
  has no `strtoll_l`.
- So the toolchain gate for Track B is confirmed, and specific now.

**Left on the VM** (all mine, in `~/src/vscode-work`, 18 GB):
- the private image `img`;
- the VS Code tree and built server `src`;
- `spike/llvm-project-21.1.8.src` and the lld build;
- cargo home, the pnpm build;
- the pnpm store in `~/.local/share/pnpm` and `~/.cache/pnpm`.
- Nothing runs: the test server and the ssh tunnel are stopped. Free on
  `/export/home`: 39 GB.
- Remove all of it with `rm -rf ~/src/vscode-work ~/.local/share/pnpm
  ~/.cache/pnpm` once the packages are built.

### Installs and system changes (log)

- `sudo pkg install runtime/nodejs-24`: **refused** by the session's
  permission check, because a relayed go-ahead does not count for a system
  package install. Not retried. **Nothing was installed system-wide.**
- Instead there is a private, user-owned IPS image at
  `~/src/vscode-work/img` (`pkg image-create -U`, publisher
  openindiana.org/hipster):
  - It holds `runtime/nodejs-24` 24.22.2, plus its dependency closure (2.6 GB
    of disk).
  - It changes nothing in the system, and `rm -rf ~/src/vscode-work/img`
    removes it.
  - It is used only to build and test tonight. The component itself has
    `runtime/nodejs-24` as a build and runtime dependency, so publishing the
    package needs a real `pkg install runtime/nodejs-24` (and
    `text/ripgrep`). That is for the user to approve.

### Analysis before the build (VS Code 1.146.0, commit 69047191fc42)

Source and toolchain:
- **Source:** github.com/microsoft/vscode tag 1.146.0, tarball sha256
  `7a2fadb7ba458eaac03da1be1d70aa70903fa9377f7f3a367facef3e237c1bb0`.
  Product: Code - OSS. Server name `code-server-oss`, data folder
  `.vscode-server-oss`.
- **Node:** `.nvmrc` 24.22.1, and `remote/package.json` `nativeBuild`
  targets node 24.22.1 (`buildFromSource: true`). OI's nodejs-24 is 24.22.2:
  same major, newer patch, so preinstall's version check passes.
- **Package manager:** pnpm 12.16.0 (`packageManager`), taken through
  corepack (shipped with OI's node 24). `nodeLinker: hoisted`.
- **Install roots:** the workspace root, plus four separate roots that
  postinstall installs with `pnpm install`:
  - `build/` (gulp, esbuild…);
  - `remote/` (the server's runtime deps; natives built for node);
  - `extensions/` (built-in extensions);
  - `extensions/copilot`.

Prebuilt binaries in the lockfiles (only the `os:`-tagged optional packages):
- **Available for sunos-x64:** `@esbuild/sunos-x64` (the build bundler) and
  `@typescript/typescript-sunos-x64` (tsgo). So the build tools run on OI.
- **Missing for sunos, with what that means:**
  - rollup/rolldown/lightningcss/rspack: only in `build/vite` and
    `build/rspack` (dev servers), not used for the server build.
  - `@github/copilot-sdk-*`, `koffi`, `@anthropic-ai/claude-agent-sdk-*`,
    `@openai/codex`: agent and Copilot runtimes. Copilot ships no sunos
    runtime, so the built-in Copilot extension and its packaging steps are
    left out on sunos.
  - `@vscode/os-proxy-resolver-*`: Rust, desktop root only.
  - `@vscode/vsce-sign-*`: extension signing, build tool only.

The server's native modules (`remote/`, all built from source with node-gyp):

| Module | Version | illumos finding (from the sources) | Action |
|---|---|---|---|
| node-pty | 1.2.0-beta.18 | `pty.cc` has branches for linux, apple, freebsd and openbsd only, and calls `forkpty`/`openpty`. illumos libc has **no** openpty/forkpty/login_tty/cfmakeraw (checked with nm), but it does have `posix_openpt`, `closefrom`, `execvpe` and `asprintf`. `binding.gyp` already drops `-lutil` for solaris. `pty_getproc` reads `/proc/<pid>/cmdline` | patch: `__sun` openpty/forkpty (posix_openpt → grantpt → unlockpt → ptsname → open slave → push ptem/ldterm/ttcompat if not autopushed → setsid → controlling tty), `closefrom`, `pty_getproc` from `/proc/<pgrp>/psinfo` `pr_fname` |
| @parcel/watcher | 2.5.6 | `binding.gyp` has backends for mac, linux, win and freebsd only. On solaris it would build no backend, and `BruteForceBackend::subscribe` throws ("doesn't support subscriptions"), so the brute-force backend alone does **not** give live watching. Installs build only with `npm_config_build_from_source=true` (which VS Code sets) | patch: new **FEN backend** (`port_associate`, `PORT_SOURCE_FILE`) + `OS=="solaris"` sources (FEN + BruteForce + watchman + `unix/legacy.cc`, since illumos has no fts) |
| kerberos | 2.1.1 | sources and libs only for mac/linux/win: an empty addon on solaris. OI has `libgss`, `libkrb5`, `krb5-config` and `gssapi/gssapi.h` | patch: `OS=="solaris"` with `-lgss -lkrb5` (only used for proxy Negotiate auth; a failure is caught) |
| @vscode/spdlog | 0.15.8 | gyp only special-cases win; spdlog has `__sun` code | build as is |
| @vscode/sqlite3 | 5.1.12-vscode | bundled sqlite, POSIX | build as is |
| @vscode/native-watchdog | 1.4.6 | POSIX | build as is |
| @vscode/deviceid | 0.1.5 | native part Windows-only | build as is |
| @vscode/fs-copyfile | 2.0.0 | macOS-only (`type: none` elsewhere) | nothing |
| @vscode/ripgrep-universal | 1.18.0 | `rgPath` = `bin/<process.platform>-<arch>/rg`, so `bin/sunos-x64/rg`; ships linux/darwin/win binaries only | package: a `link` to `/usr/bin/rg` (text/ripgrep 15.2) in the manifest, and drop the foreign binaries |
| @vscode/sandbox-runtime | 0.0.1 | ships a Linux seccomp helper (`vendor/seccomp/x64/apply-seccomp`, ELF) | don't ship it on sunos (it is Linux-only) |
| cpu-features (ssh2) | 0.0.10 | `allowBuilds: false` upstream | nothing |

VS Code's own code (TypeScript) has no `sunos` reference anywhere:
- `src/vs/base/common/platform.ts`: `isLinux` only for `'linux'`, so on OI
  the server would report `Platform.Web`. Patch: treat `sunos` like linux
  (FreeBSD does the same for freebsd).
- `src/vs/base/node/ps.ts`: runs `ps -ax -o pid=,ppid=,pcpu=,pmem=,command=`
  (BSD syntax). Patch: on sunos use `ps -e -o pid=,ppid=,pcpu=,pmem=,args=`.
- `build/gulpfile.reh.ts`:
  - `BUILD_TARGETS` has no sunos.
  - `nodejs()` downloads node from nodejs.org (no sunos build since v13).
  - The bin scripts exist only for linux/darwin/win.
  - Copilot tasks run unconditionally.
  - Patch: a `sunos-x64` target that bundles **no** node (it uses OI's
    `/usr/node/24/bin/node`), a `code-server-sunos.sh`, and no Copilot steps
    on sunos. Also add `build/.moduleignore.sunos`.
- `build/npm/postinstall.ts`: runs `git config …`, which fails in a release
  tarball that is not a git repo. Patch: skip it without `.git`. The commit
  id comes from `BUILD_SOURCEVERSION` (a variable the build already honours).

Build steps (by hand tonight; the component's Makefile does the same):
1. Environment:
   `ELECTRON_SKIP_BINARY_DOWNLOAD=1 PLAYWRIGHT_SKIP_BROWSER_DOWNLOAD=1 VSCODE_SKIP_PRELAUNCH=1 BUILD_SOURCEVERSION=69047191fc427f2f92828279aae1d90d8eeda7ab npm_config_build_from_source=true`,
   plus gcc 14, gmake and python3 for node-gyp. Node headers come from the
   node 24 install (`npm_config_nodedir`), so nothing is downloaded from
   nodejs.org.
2. `pnpm install --frozen-lockfile` (root + postinstall roots).
3. Apply the node-module patches. Rebuild node-pty, @parcel/watcher and
   kerberos in `remote/node_modules`.
4. `pnpm run gulp vscode-reh-web-sunos-x64-min`, giving
   `../vscode-reh-web-sunos-x64`.
5. Test: `bin/code-server-oss --host 0.0.0.0 --port 8xxx`, then from the P52
   curl and headless Firefox (no windows on the user's display), and
   node-level tests for pty, rg and watcher.

### Progress

(entries below, newest last)

- **00:05, OI's nodejs-24 package bug:** `usr/node/24/lib/node_modules/corepack/dist/*.js`
  are installed mode 0444, so `corepack` and the pnpm shim fail with
  "Permission denied". Worth fixing in oi-userland's nodejs-24 manifest.
  It doesn't matter much here: corepack can't help anyway (next entry).
- **00:10, new prerequisite: pnpm 12 is Rust.** pnpm 12.16.0, which VS Code
  pins in `packageManager` and checks in preinstall, is a Rust program
  ("pacquet"). Its npm package only downloads a prebuilt binary, and there
  is none for sunos. So **pnpm needs its own component**, built with cargo
  (rustc 1.99 from the OI repository, also in the private image):
  - source: github.com/pnpm/pnpm tag v12.16.0, sha256
    `65508adc7022933ecc52af8c33d49ca019fc8f30e757feb8beaf61a4813e8cb9`;
  - crate `pnpm-cli`, binary `pnpm`;
  - the binary finds its bundled node-gyp in `dist/node-gyp-bin` beside
    itself, so the package installs the binary together with the `dist/`
    of the pristine npm tarball `pnpm-12.16.0.tgz`;
  - one illumos patch so far: `pnpm/crates/fs/src/open_dir/unix.rs` lacks
    `errno_location()` for illumos, so add `libc::___errno()`.
- **00:20, @parcel/watcher FEN backend: written and working.** It adds
  `src/fen/FenBackend.{hh,cc}` (event ports, `PORT_SOURCE_FILE`, one
  association per file and directory, renewed after each event, sorted maps
  for subtree removal), an `OS=="solaris"` block in `binding.gyp`, the FEN
  case in `Backend.cc`, and a `legacy.cc` fix (illumos `struct dirent` has
  no `d_type`, so use `S_ISDIR`).
  - Standalone test on OI, all correct: create; modify; create in a subdir;
    `mkdir -p p/q/r` plus a file (all 4 creates); modify a deep file;
    rename (create + delete); a directory moved in from outside (dir +
    contents); ignored path (no events); delete; `rm -rf` of a tree (4
    deletes).
- **00:25, node-pty: working.** Patch: `__sun` `pty_openpty`/`pty_forkpty`
  (posix_openpt, grantpt, unlockpt, ptsname; push ptem, ldterm and ttcompat,
  which are *not* autopushed: checked with `I_FIND`; setsid, then reopen the
  slave to get the controlling tty), and `closefrom(3)` in the child.
  - **illumos trap:** libuv's `uv_tty_init` rejects the pty master with
    EINVAL, because the master side has no terminal modules, so `isatty` is
    false and `tty.ReadStream(master)` throws. The patch gives JavaScript
    one end of a `socketpair` and runs a relay thread (poll, with a buffer
    per direction) to the master. `lib/unixTerminal.js` uses `net.Socket`
    on sunos. `resize()` and `process()` map the fd back to the master.
  - **illumos trap 2:** `tcgetpgrp()` fails with ENOTTY on the master, and
    on a slave that isn't our controlling tty, but `ioctl(slave,
    TIOCGPGRP)` works. The process name then comes from
    `/proc/<pgrp>/psinfo` `pr_fname`.
  - Test: bash in a pty reports `/dev/pts/1` and `24 80`; it is the session
    leader (SID = PID); `process` = `sleep` while sleep runs; resize gives
    `40 100`; exit code 0.
- **00:30, VS Code tree patches written** (gulpfile.reh.ts sunos target with
  no bundled node, no Copilot on sunos; `.moduleignore.sunos`; postinstall
  git check; platform.ts; ps.ts). The server's `node` will be a manifest
  `link` to `/usr/node/24/bin/node`: the bin scripts all run `$ROOT/node`.
- **00:40, kerberos: ported.** On anything but linux, mac and win,
  `kerberos_common.h` falls through to the Windows SSPI headers, so the
  install would fail.
  - Patch: `__sun` takes the unix path, using illumos `gssapi/gssapi.h`,
    `gssapi_ext.h`, `kerberosv5/krb5.h` and `com_err.h` (OI has no MIT
    `gssapi_krb5.h` or `gssapi_generic.h`), with
    `gss_nt_service_name` → `GSS_C_NT_HOSTBASED_SERVICE`.
  - `binding.gyp` `OS=="solaris"` links `-lgss -lkrb5` directly, because
    the dlopen path only knows the MIT names `libgssapi_krb5.so.2`.
  - Test: it builds, loads, links to `/usr/lib/64/libgss.so.1` and
    `mech_krb5.so.1`, and `initializeClient("HTTP@example.org")` returns a
    client.
- **00:45, how the module patches get in:** through pnpm's own
  `patchedDependencies` (VS Code already uses it for foundry-local-sdk). The
  three patches go to `build/npm/patches/*-illumos.patch` and are listed in
  `pnpm-workspace.yaml` and `remote/pnpm-workspace.yaml`. The lockfiles
  record a hash per patch, so the oi-userland patch also updates those
  `patchedDependencies` entries.
- **00:45, packaging precedent for the npm downloads:** oi-userland's
  `make-rules/cargo-vendor.mk` already fetches crates at build time, pinned
  by `Cargo.lock`, and patches vendored crates with `PATCHES_cargo`.
  `pnpm install --frozen-lockfile` (pinned by sha512 integrity in
  `pnpm-lock.yaml`) is the same pattern, so no hand-made vendor tarball is
  needed.
- **00:50, Phase 0 spike started on spare cores:** standalone lld 21.1.8
  (llvm-project monorepo tarball, sha256 `4633a236…a142`) against the
  installed clang-21/LLVM-21 cmake package, -j12, in
  `~/src/vscode-work/spike`.
- **00:53, pnpm 12.16.0 built natively** with cargo 1.99. It took about
  40 min, most of it upstream's `lto = "fat"`, `codegen-units = 1` final
  link on one core. `pnpm --version` reports 12.16.0.
- **00:55, lockfiles:** `pnpm install --lockfile-only` in `remote/` and in
  the root changes only the three `patchedDependencies` hashes (and the
  `(patch_hash=…)` suffixes); nothing is re-resolved.
- **01:00, two install fixes needed beyond the plan:**
  - `extensions/copilot` (its own install root) depends on
    `@vscode/vsce-sign`, whose postinstall throws "platform not
    supported". The root is skipped on sunos in `postinstall.ts`, as
    Copilot is left out anyway.
  - `build/` has `allowBuilds: '@vscode/vsce-sign@2.1.0': true`, with the
    same failure. The build never calls vsce-sign (only
    `gulpfile.vscode.ts` drops its binaries from the desktop package), so
    it is set to `false`.
  - The old `@vscode/ripgrep` in the root logs "Unknown platform: sunos",
    which is not fatal.
- **01:05, Phase 0 spike: lld 21 on illumos, first results:**
  - lld builds and **links working C and C++ programs** (crt objects
    passed by hand).
  - Problem 1: clang's Solaris driver rejects `-fuse-ld=lld` ("invalid
    linker name"), and `--ld-path` is ignored there (upstream PR 163000
    closed unmerged). A driver patch is needed.
  - Problem 2: exceptions **abort** unless `--eh-frame-hdr` is given.
    illumos ld always writes the PT_SUNW_EH_FRAME (= PT_GNU_EH_FRAME)
    header; lld only on request, so the driver must pass it.
  - **Problem 3, a real lld bug:** local-exec TLS offsets are wrong.
    illumos ld.so.1 rounds the executable's static TLS block to 16 bytes;
    lld rounds it to `p_align`. For a 4-byte `thread_local int tl = 5`,
    illumos ld uses `%fs:-0x10` and lld `%fs:-4`, so lld's binary reads 0.
    C `__thread` with a 16-byte-aligned block (0x34 bytes) happened to work.
    This needs an lld fix (TLS block alignment at least 16 on
    Solaris/illumos), and it is the kind of silent miscompile that would
    break Chromium.
  - Not tried yet: compiler-rt.
- **01:12, Phase 0 spike: libc++ 21 does not build on illumos as is**
  (runtimes build of libunwind, libc++abi and libc++ with clang 21). The
  error groups:
  - "No threading API was selected" (`__thread/support.h`): libc++'s
    `__config` doesn't select pthreads for `__sun`. Try
    `-DLIBCXX_HAS_PTHREAD_API=ON` first.
  - `stdlib.h:126` "declaration conflicts with target of using
    declaration": illumos libc headers already put the C functions into
    `std::` (`iso/stdlib_iso.h`), and libc++'s wrapper headers clash with
    that. Same for the `abs` ambiguity.
  - `strtoll_l` and `strtoull_l` are undeclared: illumos libc has no
    `*_l` strtol variants, so libc++'s `locale_base_api` needs an illumos
    shim (there are Solaris bits in libc++'s `__locale_dir`; check why
    they aren't picked).
  - These match the open upstream LLVM illumos work (Joshua Carp's PRs).
    libc++ on illumos is a real porting task, not a configuration switch.
- **01:15, pnpm bug no. 2: illumos is not "sunos".** pnpm's `host_platform()`
  (crate detect-libc) maps Rust's `solaris` to Node's `sunos`, but passes
  `illumos` through unchanged. So pnpm skipped every optional dependency
  declared `os: [sunos]`: `@typescript/typescript-sunos-x64` (the tsgo
  binary the build type-checks with) and `@esbuild/sunos-x64`. The gulp
  build then failed with "tsgo exited with code 1". It is now patch 02 of
  the pnpm component (`"illumos" => "sunos"`). After that, `node_modules`
  must be removed: pnpm doesn't revisit skipped optionals when the
  lockfile is unchanged.
- **01:36, one-off `std::bad_alloc`** in the server bundle step
  (`build/next/index.ts bundle`). Run alone, the step finished in 3m45s
  (node about 4 GB, esbuild about 3 GB RSS), and the full gulp task passed
  on a later run (02:08). Not reproduced.
- **01:42, microsoft-authentication's esbuild script** threw "Unsupported
  platform: sunos", and counted every non-Windows, non-macOS system as
  Linux, which would copy Linux MSAL `.so` files. Patched (patch 05).
- **01:45, server start:** `@vscode/deviceid` refused sunos (not fatal),
  and the pty host died at start with "Platform not supported" from
  `userDataPath.ts` (FreeBSD patches the same file). Both fixed
  (`deviceid-illumos.patch`; sunos uses the XDG path).
- **01:50–02:00, browser test:** the terminal works. The first failures
  were the test's fault: keystrokes went to the Copilot chat input, then
  the workspace-trust dialog blocked terminal creation. The test server
  then ran with `--disable-workspace-trust` (test folder only). Starting the
  server on all interfaces (`--host 0.0.0.0`) was refused by the session's
  permission check, so it listened on 127.0.0.1 behind an ssh tunnel.
- **02:08, full `gulp vscode-reh-web-sunos-x64-min` passes** (6m45s), so
  the component Makefile can use the single upstream task.

## Original status

Plan only (2026-11-11). On hold, by the user's decision of 2026-11-11, until
the amdgpu support for OI and the Mac booting fixes are done (lifted on
2026-11-13, see above). Start then with Track A. Research came from web and
public source trees on 2026-11-11, plus read-only checks on the OI VM and the
X7-2 host. Anything marked *unverified* still has to be checked in Phase 0.

## 0. Summary

- **Nobody has done it.** Nobody has published a native Chromium, CEF,
  QtWebEngine or Electron build for illumos or Oracle Solaris. The 2010
  Solaris patch set for Chromium never built. Chrome died in LX zones in 2017
  (sandbox needs Linux namespaces). The oi-dev thread of 2025-08 ended with
  "massive porting effort, no one has time".
- **The FreeBSD/OpenBSD/NetBSD trees show it can be done**, and they are the
  template. They share one body of about 1,700 one-file patches. On top of
  that, Electron adds about 115 patches and VS Code about 50. FreeBSD ships
  `editors/vscode` 1.145.1 on `devel/electron43` today.
- **The layers underneath already work on illumos**: V8 has a maintained
  `platform-solaris.cc`, Node is built for OI (20/22/24), libuv uses event
  ports, and Rust is tier 2 with host tools. Upstream Chromium still defines
  `BUILDFLAG(IS_SOLARIS)` for `__sun` in `build/build_config.h`.
- **The first real blocker is the toolchain**, before any Chromium code.
  Chromium expects clang + lld + its bundled libc++/libc++abi/libunwind +
  compiler-rt + a Rust toolchain built to its liking. OI ships clang/llvm
  only: no lld, no libc++, no compiler-rt (checked on the VM). libc++ on
  illumos needs patches that are still open upstream (Joshua Carp's PRs for
  the ClickHouse port).
- **The cost after the first port is upkeep.** Chromium ships a major every
  4 weeks, Electron every 8 (3 supported at a time), and VS Code moves to a
  new Electron every 2–3 months. FreeBSD has a team for this. Expect each
  Electron bump to mean rebasing on the order of 100+ patches that changed
  upstream.
- **A usable VS Code on OI comes much sooner through the server route**
  (Track A below): VS Code's server (reh-web / openvscode-server /
  code-server) runs on OI's Node 24 with a handful of native-module patches,
  used from a browser or from VSCodium + open-remote-ssh on another machine.
  It takes weeks, not months, and nearly all of it is reused by the full
  port (the same native modules and platform patches).

Recommendation: do Track A first (weeks), then Phase 0 of Track B (toolchain,
a GN/Chromium feasibility spike) before committing to the full Electron port.

## 1. Targets (versions as of 2026-11-11)

| Item | Version | Notes |
|---|---|---|
| VS Code stable | 1.146.0 (tagged 2026-11-11) | `package.json` `nativeBuild`: electron 43.8.6; pnpm 12.16; `.nvmrc` 24.22.1 |
| Electron for it | 43.8.6 | Chromium 150.0.7871.250, Node 24.22.1 |
| Latest Electron | 45.3.0 | Chromium 156.0.8078.96 |
| FreeBSD www/chromium | 156.0.8078.79 | 1,696 `patch-*` files |
| FreeBSD devel/electron41–44 | 44.10.2 = Chromium 152 / Node 24.22.2 | electron44: 1,736 patches (113 in `electron/`, ~15 node) |
| FreeBSD editors/vscode | 1.145.1 on electron43 | 49 patches |
| FreeBSD www/code-server | 4.145.2 | node24, amd64 |
| OpenBSD www/chromium | 157.0.8103.50 | 1,676 patches; no electron or vscode port |
| NetBSD pkgsrc www/chromium | 157.0.8103.50 | 1,710 patches; electron43/44 and vscode 1.145.1 only in pkgsrc-wip |

The port follows VS Code's Electron, not the newest Chromium: **Chromium 150
inside Electron 43**. FreeBSD's `devel/electron43` is the closest patch set to
start from.

## 2. How the BSDs do it

### Chromium (FreeBSD www/chromium, shared with OpenBSD; NetBSD derives from it)

- **Patch layout:** one patch per source file, named after its path
  (`patch-base_process_process__metrics__freebsd.cc`). The files also carry
  OpenBSD and NetBSD arms (`#if BUILDFLAG(IS_FREEBSD)` / `IS_OPENBSD`), which
  is why the three trees stay in step. Files per area: chrome 443,
  third_party 235, components 219, ui 148, base 114, content 104, remoting 67,
  media 64, services 62, net 44, gpu 33, build 32, v8 29, sandbox 18.
- **Build-system trick:** `build/config/BUILDCONFIG.gn` adds
  `//build/toolchain/{freebsd,openbsd}`, defines `is_freebsd`, `is_openbsd`
  and `is_bsd`, and **sets `is_linux = true` on the BSDs**. All Linux code is
  reused and only the parts that differ are cut out with `!is_bsd` /
  `!BUILDFLAG(IS_BSD)`. Upstream already has `OS_BSD`, `IS_BSD`,
  `IS_FREEBSD` and the others in `build_config.h`. The GN side and all code
  are downstream; Google declined to upstream the BSD ports in 2019.
- **GN args (FreeBSD):**
  - `is_clang=true use_lld=true use_sysroot=false clang_use_chrome_plugins=false treat_warnings_as_errors=false`
  - `use_custom_libcxx=true use_custom_libunwind=true` (Chromium's bundled
    libc++ is kept)
  - `use_partition_alloc_as_malloc=false use_allocator_shim=false enable_backup_ref_ptr_support=false`
  - `use_udev=false use_qt5=true icu_use_data_file=false enable_remoting=false`
  - `use_alsa / use_pulseaudio / use_sndio` (an options group)
  - `enable_rust=true rust_sysroot_absolute=$LOCALBASE`, with
    `RUSTC_BOOTSTRAP=1` and bindgen-cli
- **Toolchain:** LLVM 22 from ports, not base clang; cc, c++, ar, nm and ld
  are aliased to clang22, llvm-ar22 and ld.lld22. Node, esbuild, gperf and
  tsc come from ports and are symlinked into `third_party`.
- **System libraries** (`build/linux/unbundle/replace_gn_files.py`): dav1d
  flac fontconfig harfbuzz libdrm libpng libusb libwebp libxml libxslt
  openh264 opus. FFmpeg stays bundled (`build_ffmpeg.py freebsd x64
  --config-only`).
- **Sandbox:**
  - FreeBSD: no seccomp, no Capsicum. `sandbox_freebsd.cc` only runs the
    pre-sandbox hook and `setrlimit`, so it is effectively unsandboxed.
  - OpenBSD: pledge(2) + unveil(2) per process type, configured in
    `/etc/chromium/*`.
- **Linux-only interfaces:**
  - epoll: kept, through `libepoll-shim` on kqueue.
  - inotify: a kqueue `file_path_watcher_bsd.cc`.
  - `/proc` readers: sysctl/kvm versions of `process_handle`,
    `process_iterator`, `process_metrics`, `memory_linux` and `proc_maps`.
  - memfd: only perfetto is patched; shared memory uses the POSIX path.
  - partition_alloc: about 12 patches (page allocator, ASLR ranges, stack
    trace, rand, platform_thread).
  - V8: 29 patches.
  - crashpad/breakpad: off.
- **Build resources** (FreeBSD WANTMEM/WANTSPACE):
  - release: 8 GB RAM, 35 GB disk;
  - LTO: 16 GB RAM, 40 GB disk;
  - debug: 32 GB RAM, 60 GB disk;
  - plus 1.5 M inodes.
  - Electron adds 14 GB of disk.

### Electron (FreeBSD devel/electron<N>, tagattie@; NetBSD pkgsrc-wip, kikadf@)

- **Source:** the Chromium release tarball (re-hosted, split in 3 parts, on
  github.com/tagattie/FreeBSD-Electron), plus the electron tag and node. The
  Chromium part of the patches mirrors www/chromium. On top come 113 patches
  for `electron/shell` (its `IS_LINUX` paths) and about 15 for
  `third_party/electron_node`. Electron's own `patches/` are applied with
  `git apply` by `files/apply-electron-patches.sh`.
- **Offline npm/yarn:** the ports framework pre-fetches a yarn cache as a
  distfile (`USES=npm:yarn4`). `files/packagejsons/` holds every
  package.json and `.yarnrc.yml`.
- **Outputs:** targets `electron electron:node_headers`, which produce dist,
  chromedriver and mksnapshot zips (`*-freebsd-x64.zip`) and
  `SHASUMS256.txt`. GN args are as for chromium, plus
  `override_electron_version`.

### VS Code (FreeBSD editors/vscode, 49 patches; pkgsrc-wip vscode)

- **node_modules:** a pre-built `vscode-node-modules-<ver>-<arch>.tar.gz`
  distfile (from tagattie/FreeBSD-VSCode releases). An npm wrapper stops all
  network access during the build.
- **Native modules:** `pre-build` finds every `binding.gyp` and runs
  `node-gyp rebuild` against the electron port's `node_headers`
  (`npm_config_runtime=electron`). The `build/` and `remote/` modules are
  rebuilt against the system node.
  - Patched: node-pty, kerberos (MIT gssapi), node-addon-api `napi.h`, nan,
    ssh2.
  - Built unpatched: spdlog, @parcel/watcher, native-keymap, sqlite3 and
    native-watchdog.
- **Other dependencies:**
  - ripgrep: the system `rg` is copied into
    `@vscode/ripgrep-universal/bin/freebsd-x64`.
  - os-proxy-resolver (Rust) is built with cargo.
  - Copilot's Linux tarballs are unpacked only so the build passes.
- **Platform patches:**
  - `src/vs/base/common/platform.ts` (`_isLinux` also for freebsd)
  - `base/node/ps.ts`, `userDataPath.ts`, `bootstrap-node.ts`
  - `resources/linux/bin/code.sh`
  - `build/gulpfile.reh.ts` (its own `serverDownloadUrlTemplate`)
- **product.json:** jq sets `extensionsGallery` to open-vsx.org.

## 3. Earlier illumos/Solaris attempts, and what stopped them

| When | What | Why it stopped |
|---|---|---|
| 2010-02 | James Choi's Solaris patches to Chromium (chromium-dev "BysoRKL2m8M") | Never built; "much farther from working" than the BSDs (Evan Martin); no maintainer |
| 2013-08 | Blink removed `OS(SOLARIS)` (codereview 23566006) | Chromium kept the define but has no Solaris code |
| 2017-01 | Linux Chrome in an OmniOS LX zone | Crashed at once: the sandbox needs namespaces and cgroups |
| 2019-08 | oi-userland PR 5199, WebRTC (Firefox) on Solaris | Oracle/illumos ld truncated libxul's debug info |
| 2025-05 | Dan McDonald's V8 illumos patches (madvise, VA48 address space) | V8: illumos "officially unsupported", no CI; small patches welcome |
| 2025-08 | oi-dev thread (Atiq Rahman: V8/Node/Electron for Signal and Telegram) | Till Wegmüller: massive porting effort, many Electron versions; Joshua Clulow: Node/V8 work, Chromium harder. No work followed |
| 2026 | Joshua Carp's LLVM PRs for illumos: libunwind `PT_SUNW_EH_FRAME` (176988), libc++abi `__cxa_thread_atexit_impl` (197253), `sys/regset.h` clash (177380) | Still open: libc++ on illumos is not upstream-clean |

Other projects:
- SmartOS pkgsrc ships clang, lld, compiler-rt and libunwind 22, but no
  libcxx, no qtwebengine and no Chromium.
- Oracle Solaris ships Firefox and no Chromium.
- Tribblix, OmniOS, DilOS and Unleashed: nothing found.
- QtWebEngine has no SunOS patches anywhere.

What stopped them (lessons): size, and no maintainer for the upkeep; toolchain
(the linker on huge binaries); the Linux sandbox; V8 address-space
assumptions; no upstream CI or review.

## 4. illumos specifics (what differs from the BSD patches)

Chromium port design:
- **GN target:** add `target_os="solaris"` with `is_solaris` and
  `is_illumos`, and `is_linux=true` as on the BSDs.
- **Mechanical patch work:** where a BSD patch says `!BUILDFLAG(IS_BSD)`,
  most patches become `!BUILDFLAG(IS_BSD) && !BUILDFLAG(IS_SOLARIS)`. A local
  helper flag (`IS_BSD_OR_SOLARIS`) keeps that mechanical.
- **New code:** the arms where the BSD code is kqueue- or sysctl-specific.
- **Oracle Solaris:** keep `is_illumos` separate, so the sister Solaris 11
  project can reuse the work (Oracle Solaris has no epoll, for example).

| Area | Linux | BSD port | illumos |
|---|---|---|---|
| Event loop | epoll | libepoll-shim (kqueue) | illumos has an epoll compatibility layer (since 2015; native code should use event ports). Try the Linux `message_pump_epoll` first; fallback: a libevent or event-ports pump |
| eventfd, timerfd, signalfd | native | shims | present in illumos since 2015 |
| File watching | inotify | kqueue watcher | **no inotify** in illumos-gate (SmartOS only): write a FEN (`port_associate`, `PORT_SOURCE_FILE`) `file_path_watcher_illumos.cc` |
| `/proc` | text files | sysctl/kvm | `/proc` exists, but with binary `psinfo`/`status`/`usage`/`map` structs: new `process_handle`, `process_iterator`, `process_metrics` and `proc_maps` readers |
| memfd_create | yes | POSIX shm | **absent**: use the POSIX `shm_open` path (as the BSDs do); patch perfetto |
| Sandbox | seccomp-bpf, namespaces | none (FreeBSD), pledge/unveil (OpenBSD) | none at first (`--no-sandbox`, like FreeBSD). Later: **privileges(5)** per process type (drop `proc_fork`, `proc_exec`, `file_*`, `net_access` in renderers): the illumos analogue of pledge |
| Linker / libc++ | lld, bundled libc++ | lld from ports LLVM, bundled libc++ | see §5: the first blocker |
| V8 | — | 29 patches | `platform-solaris.cc` is maintained. VA48 address space (McDonald). Electron turns off pointer compression and the V8 sandbox (*unverified for 43*), which lowers the risk |
| partition_alloc | — | ~12 patches | madvise `caddr_t`, ASLR ranges for the illumos amd64 user VA layout, stack bounds (`pthread_attr_get_np` / `thr_stksegment`; *unverified*) |
| Crash reporting | crashpad | off | off |
| udev | yes | off / shim | off (`use_udev=false`) |
| Audio | ALSA/Pulse | sndio/Pulse | PulseAudio 17 is on OI (`use_pulseaudio=true use_alsa=false`) |
| Display | X11 + Wayland via Ozone | X11 (+Wayland) | Ozone **X11 only** (OI has no Wayland desktop) |
| GPU | Mesa EGL/GBM | Mesa | OI Mesa is 21.3.9 (old). Start with `--disable-gpu` or SwiftShader software GL; ANGLE on Mesa GL later |
| prctl, sched_*affinity, getrandom, pthread_getattr_np | yes | patched | getrandom: yes. The others need checking (*unverified*); expect small shims |

Libraries Chromium needs that OI already ships (checked 2026-11-11): GTK
3.24.52, NSS 3.98 / NSPR 4.40, CUPS libs 2.4.20, libxkbcommon 1.13, dbus
1.16, at-spi2 2.62, libdrm 2.4.134, PulseAudio 17, harfbuzz 15, freetype
2.15, fontconfig 2.17, libxml2 2.15, libxslt 1.1.45, libwebp 1.6, opus 1.6,
flac 1.5, brotli, zstd, libjpeg-turbo 3.2, libusb-1, libsecret 0.21 (for
Electron `safeStorage`), dav1d 1.5 (encumbered), re2, libvpx.
Unbundling list to start with: as FreeBSD's (dav1d flac fontconfig harfbuzz
libdrm libpng libusb libwebp libxml libxslt opus). Keep ICU and FFmpeg
bundled.

## 5. Toolchain and build host

### On the OI VM (Hipster 2026.10, checked read-only 2026-11-11)

| Tool | OI status | Chromium 150 / Electron 43 needs |
|---|---|---|
| clang | 21.1.8 installed; **clang-23 (23.1.4) in the repo** | a recent clang (FreeBSD/OpenBSD use LLVM 22). Use clang-23 |
| lld | **not packaged** | `use_lld=true` is the tested path. illumos ld with `use_lld=false` is possible but untested at this size (debug-info trouble in 2019): `symbol_level=0/1` |
| libc++ / libc++abi / libunwind | **not packaged**; no `include/c++` in /usr/clang/21 | built in-tree by Chromium (`use_custom_libcxx=true`) from `third_party/libc++`. Needs the illumos fixes from Joshua Carp's open LLVM PRs, carried as patches |
| compiler-rt | **not packaged** (no `lib/clang/21/lib`) | builtins, maybe sanitizers off. Chromium can build some itself; *check* |
| Rust | rustc 1.99.0 in the repo (not installed); cbindgen 0.29 | Chromium wants a matching nightly-ish toolchain: `RUSTC_BOOTSTRAP=1`, `rust_sysroot_absolute`, rust-src for its std build, bindgen-cli (libclang: present in clang-21/23) |
| GN | **not packaged** | build from gn.googlesource.com at the revision in Chromium's `DEPS` (small C++, ninja) |
| ninja | 1.13.2 installed | ok |
| Python | 3.9 default; 3.14 installed; 3.12, 3.13, 3.15 in the repo | Chromium's scripts need a modern 3.x: use 3.12+ |
| Node | **20, 22, 24 in the repo, none installed** | Node 24 (24.22.x) for the build tools, Electron's scripts and VS Code |
| pnpm/yarn | not packaged | VS Code 1.146 uses pnpm 12; Electron uses yarn 4 (both are JS: vendor them per component, as FreeBSD does with `yarn-*.cjs`) |
| gperf, esbuild | gperf *check*; esbuild is Go | FreeBSD takes them from ports; Chromium has fallbacks for some (*check*) |
| gcc | 14.3 (also 7/10/13) | only for the gcc-based OI parts; Chromium is clang-only |

New toolchain components this needs (oi-userland style, see §8):
- `developer/build/gn`
- the LLVM runtimes (lld, compiler-rt, libunwind, libc++/libc++abi) for
  clang-23 with illumos patches, either as subpackages of oi-userland's
  `developer/clang-23` (coordinate with OI's LLVM maintainer) or as a sibling
  `developer/llvm-23-runtimes`
- `developer/rust/bindgen`
- maybe `developer/gperf` and esbuild

### Build host numbers (be realistic)

- **OI VM:** 14 vCPUs (7 cores + HT of a Xeon Gold 6132 @ 2.6 GHz,
  Skylake-SP, 2017) and 32 GB RAM. `rpool` has 92.9 GB free; swap reports
  35.9 GB available.
- **The X7-2 host:** 2 × 14 cores, 56 threads, 94 GB RAM (about 57 GB free
  with both VMs), but **only 18 GB free on `/` (93 % full)**. It is shared
  with the Solaris VM and with the amdgpu builds in the OI VM.
- **Build size:** a Chromium/Electron release build is roughly 50–60 k ninja
  steps; content_shell alone is roughly 60 % of that.
  - Compile time *(estimate, not measured)*: modern 32-core build machines do
    Chromium in about 1–1.5 h. 14 Skylake threads at 2.6 GHz in a VM are
    about 4–6× slower: **6–10 h for a clean Electron build.**
  - First porting builds stop on errors many times. Expect **weeks of wall
    time** spent compiling in Phases 1–2.
  - Incremental rebuilds after a patch are minutes to an hour.
  - Use ccache. Chromium plugins are off, which keeps ccache usable.
- **Memory:** about 1–2.5 GB per clang job on Chromium's big files. At -j14
  that is up to 20–30 GB, so 32 GB is *just* enough for -j12…14 with no
  other big jobs running.
  - The final link of `electron` or `content_shell`: lld needs about 6–10 GB
    at `symbol_level=0`; illumos ld is likely more and much slower.
  - No (Thin)LTO and no debug build at 32 GB: FreeBSD itself says LTO needs
    16 GB and debug 32 GB on top of the system.
  - The vCPU count stays at 14 and the VM does not grow without the user's
    yes.
- **Disk:**
  - one Chromium/Electron source tree + build dir: 35–50 GB;
  - a ccache of 20–30 GB;
  - the oi-userland proto/package area for it: another 5–10 GB.
  - That fits in the 93 GB on `rpool`, but there is no room for two
    Electron versions at once. Use a dedicated ZFS dataset with
    `compression=lz4` (ask first: ZFS change), and clean up after each
    milestone.
- **Shared machine:** one heavy build at a time across both VMs. A Chromium
  build takes the whole X7-2 for many hours: plan builds with the user, and
  not alongside the amdgpu builds.
- **A bigger build VM while the Solaris VM is off** (as of 2026-11-11):
  - Host state, checked: only "OpenIndiana" runs (14 vCPUs, 32 GB, large
    pages). The host uses 36 GB of 94 GB, with 57 GB available.
  - Proposal for the build phases: **28 vCPUs, 64 GB RAM.** That leaves the
    host about 25 GB. 28 vCPUs is exactly one NUMA node's threads, though
    VirtualBox does not pin vCPUs to a node.
  - Expected effect *(estimate)*:
    - about 1.8× compile speed, so a clean Electron build drops to roughly
      3.5–6 h;
    - -j28 at about 2 GB per job fits in 64 GB, with room for the link and
      ccache in the ARC;
    - ThinLTO becomes possible, but stays off.
  - Trade-off: 14 vCPUs was chosen on 2026-11-09 because 24 vCPUs spanned
    both NUMA nodes. For a throughput-bound compile the cross-node cost is
    small; for interactive or benchmark work go back to 14/32.
  - Changing it means powering the VM off, and it is the user's call each
    time:
    `VBoxManage modifyvm OpenIndiana --cpus 28 --memory 65536`.
  - The Solaris VM must stay off while the build VM is at this size.
- **Option: cross-building from Linux** (Chromium supports sysroot cross
  builds, and Rust ships std for `x86_64-unknown-illumos`).
  - This would use the host's 56 threads and Chromium's own prebuilt
    clang/lld, which would greatly shorten the porting loop.
  - Blockers: 18 GB of free host disk (needs about 60 GB), lld's illumos
    support is unproven, and the final packages must be built on OI anyway
    (oi-userland).
  - Evaluate it in Phase 0, but don't rely on it.

## 6. VS Code itself: native modules and their illumos status

Versions are from VS Code 1.146.0 `package.json` and `remote/package.json`.

| Module | Desktop/remote | illumos status | Work |
|---|---|---|---|
| node-pty ^1.2.0-beta.18 | both | **patch needed**: `src/unix/pty.cc` has no `__sun` path; illumos libc has **no openpty/forkpty** | forkpty shim (`posix_openpt`/`grantpt`/`unlockpt`/`ptsname`, then `I_PUSH ptem`, `ldterm`, `ttcompat`, `setsid`, `TIOCSCTTY`), `closefrom()` instead of `close_range`, `pty_getproc` from `/proc/<pid>/psinfo` `pr_fname` |
| @parcel/watcher ^2.5.6 | both | **no backend**: linux (inotify), mac, win and freebsd (kqueue) only; compiles but recursive watching fails | first: `OS=="solaris"` → brute-force (+watchman) backend. Proper: a FEN (`port_associate`) backend, worth upstreaming |
| @vscode/spdlog ^0.15.8 | both | spdlog has `__sun` paths | probably builds; check |
| native-keymap ^3.3.5 | desktop | `binding.gyp` X11 sources only for linux/freebsd/aix | add `OS=="solaris"` (`-lX11 -lxkbfile`) |
| @vscode/policy-watcher ^1.7.0 | desktop | mac/linux/win only | solaris → `src/linux/` sources, or an empty build |
| @vscode/native-watchdog ^1.4.6, native-is-elevated 0.9.0 | both / desktop | plain POSIX | probably builds |
| @vscode/sqlite3 5.1.12-vscode | desktop | bundled sqlite | probably builds |
| kerberos 2.1.1 | both | needs GSSAPI headers | `binding.gyp` patch for OI's `libgss` / MIT krb5 (FreeBSD patches for MIT). Or leave it out (only for proxy auth) |
| @vscode/deviceid ^0.1.1 | both | Windows-only native code | none |
| @vscode/ripgrep-universal ^1.18.0 | both | prebuilt per OS | put OI's `text/ripgrep` 15.2 `rg` in `bin/sunos-x64/` (directory naming *unverified*) |
| os-proxy-resolver (Rust, per the FreeBSD port) | — | cargo on illumos: fine | build with cargo |
| @vscode/windows-* | — | Windows only | skip |
| keytar | gone | replaced by Electron `safeStorage` + libsecret | none (libsecret is on OI) |
| vsda | — | closed, Microsoft-only | absent in Code - OSS/VSCodium (fine) |

VS Code's JS/TS side:
- `platform.ts` must treat `'sunos'` like Linux, and the same for the user
  agent.
- `build/gulpfile.reh.ts` only knows win32/darwin/linux/alpine: add a
  `sunos` target and a default case.
- Copy FreeBSD's `ps.ts`, `userDataPath.ts`, `bootstrap-node.ts` and
  `code.sh` patches.
- product.json: VSCodium-style, with Open VSX as the gallery (Microsoft's
  marketplace is licensed for Microsoft builds only). Closed extensions such
  as Remote-SSH, Pylance and C# Dev Kit will not be available; that is the
  same on FreeBSD.
- Name: **Code - OSS** (or VSCodium, if VSCodium's scripts are used). Never
  "Visual Studio Code", which is a Microsoft trademark.

## 7. The plan

### Track A — usable sooner, without Electron (do this first)

**A1. VS Code server (reh-web) natively on OI.** Effort: **2–4 weeks**.
- Build `vscode-reh-web-sunos-x64` from VS Code (or VSCodium) 1.146 source
  on OI with `runtime/nodejs-24`.
- Patches: `platform.ts` and `gulpfile.reh.ts` (sunos target); the
  native-module patches from §6 (node-pty, @parcel/watcher, kerberos or drop
  it, the rg location); the rest are rebuilds.
- Run it with `bin/code-server` (that is `node out/server-main.js`) and use
  it from any browser.
- Microsoft's Rust `code serve-web` / tunnel CLI is no use: it downloads
  Microsoft's prebuilt servers and only knows Linux/Alpine/macOS/Windows.
- Alternatives:
  - code-server (coder, Node 24, adds `argon2`). FreeBSD `www/code-server`
    4.145.2 is the packaging template.
  - openvscode-server (Gitpod). Linux tarball only; maintenance status
    *unverified*.
  - Recommendation: build the upstream reh-web from the same source tree
    Track B will use. That shares every patch. Optionally add code-server
    later for its login page.
- **Milestone:** the editor opens in Firefox on OI or on the P52. It
  edits files, the integrated terminal works (node-pty), search works (rg),
  and file watching works (at least brute-force).
- **Package:** `developer/vscode-server` (name to choose: `code-oss-server`).
- **Risks:**
  - node-pty's forkpty shim (low–medium).
  - @parcel/watcher without FEN is CPU-hungry on big trees (medium; the FEN
    backend is about a week).
  - Extensions with their own prebuilt native binaries (language servers
    and debuggers, such as clangd, C# or Java) bring Linux binaries that
    won't run on OI. Many extensions are pure JS/TS or use system tools
    (gopls, rust-analyzer, clangd from OI packages).

**A2. Remote use from another machine.** Effort: **1 week** on top of A1.
- Microsoft's Remote-SSH can't work: it downloads a Linux/macOS/Windows
  server, and FreeBSD's trick (Linuxulator) has no OI equivalent. OI has no
  lx brand: only ipkg, nlipkg, bhyve, kvm, s10 and sn1 zone brands are
  packaged (checked on the VM).
- What works: **VSCodium + open-remote-ssh** on the P52 or Mac, with
  `serverDownloadUrlTemplate` pointing at our reh build (FreeBSD's
  `tagattie/FreeBSD-VSCode` releases are the model). Or pre-install the
  server in `~/.vscodium-server/bin/<commit>`.
- The server commit must match the client's: build the reh from the same
  VSCodium tag the P52 uses. open-remote-ssh may need a `SunOS` case in its
  `uname` check (*unverified*).
- Last resort without A1: a Linux bhyve zone on OI running Microsoft's
  server, with the OI files over NFS. It works, but it is not "VS Code on
  OI".
- **Milestone:** the desktop VSCodium on the P52 opens a folder on the OI VM
  through SSH, with terminal and search.

### Track B — the real thing: Electron + Code - OSS

**Phase 0 — toolchain and feasibility spike.** Effort: **4–8 weeks**.
- clang-23 runtimes on illumos: build lld, compiler-rt (builtins) and
  libunwind/libc++abi/libc++ for `x86_64-pc-solaris2.11` (illumos), carrying
  the open upstream PRs as patches.
  - Test: a C++20 hello-world plus a threads/exceptions/`thread_local` test,
    linked with lld *and* with illumos ld.
  - Decide the linker: lld if its illumos output runs (PT_SUNW_EH_FRAME,
    `.SUNW_*` sections, `-z` options), else illumos ld with
    `symbol_level=0`.
- Package GN; install Node 24 and Python 3.12+ (ask before installing).
  Check Rust 1.99 against Chromium 150's `tools/rust` revision, with
  RUSTC_BOOTSTRAP and std built from source.
- Spike: from the Chromium 150 tarball plus FreeBSD electron43's Chromium
  patches, add `target_os="solaris"` / `is_illumos` to `BUILDCONFIG.gn` and
  `//build/toolchain/solaris`, then build **`base_unittests`**. Measure the
  build time, peak RAM and disk of that, and extrapolate to the full build.
- Evaluate the Linux cross-build option (needs host disk).
- **Milestone:** `base_unittests` builds and mostly passes on OI. There are
  hard numbers for the full build. The go/no-go for Phases 1–3 is the
  user's.
- **Risks:**
  - libc++ on illumos (medium–high: the upstream PRs are not merged).
  - lld on illumos (high; fallback illumos ld).
  - Rust toolchain mismatch (medium; Chromium pins nightly features).

**Phase 1 — Chromium 150 on illumos: content_shell.** Effort: **2–4 months**.
- Work order:
  1. `base` (process, /proc psinfo, FEN watcher, memory, threads,
     partition_alloc), `ipc`/`mojo`, `net`, then `v8` (with Electron's GN
     flags: no pointer compression or V8 sandbox, *verify*).
  2. `headless_shell` with Ozone headless.
  3. Then content_shell with **Ozone X11**, software GL (SwiftShader or
     `--disable-gpu`), PulseAudio, and `--no-sandbox`.
- Patch approach: fork the FreeBSD/OpenBSD set (same one-file-per-patch
  layout). Add a `IS_SOLARIS` arm next to each `IS_BSD` one, and write new
  `*_illumos.cc` files where BSD code is kqueue- or sysctl-specific.
  Generate the patches with a script from a git working tree, so the
  rebasing in Phase 5 is mechanical.
- **Milestones:**
  - (a) `headless_shell --dump-dom https://example.org` works.
  - (b) content_shell renders pages under Xvfb on the VM (not on the user's
    display; see the memory notes), and then on the VirtualBox console with
    the user.
- **Risks:**
  - The sheer volume (§2: about 1,700 files to review; perhaps 60–70 %
    mechanical, *estimate*).
  - V8/partition_alloc and the illumos VA layout (medium).
  - Build turnaround on the VM (high: it dominates the schedule).
  - The X7-2 being busy with other builds.

**Phase 2 — Electron 43.8.6.** Effort: **1–2 months**.
- Electron's source (tag v43.8.6), its `patches/` on Chromium and Node, and
  FreeBSD electron43's 113 `electron/` and about 15 node patches, plus
  illumos arms.
- Electron builds Node in-tree with GN (`third_party/electron_node`). Node
  supports SmartOS/illumos in its gyp build, so its GN files need `sunos`
  conditions (libuv `sunos.c` and event ports).
- Targets: `electron`, `electron:node_headers`, `electron_dist_zip`.
  `safeStorage` uses libsecret; notifications use libnotify (both on OI).
- Offline yarn-4 cache for Electron's JS build scripts, as a pinned
  distfile.
- **Milestone:** `electron` runs Electron's own `default_app` and a
  hello-world `BrowserWindow`. `node_headers` are installed, so node-gyp
  can build against them.
- **Risks:** Electron's Linux-only shell code (low–medium, FreeBSD shows the
  way); Node-in-GN on illumos (medium).

**Phase 3 — Code - OSS 1.146 on Electron 43.** Effort: **3–6 weeks**
(most of the native-module work is already done in Track A).
- Reuse the Track A patches. Add the desktop-only modules (native-keymap,
  policy-watcher, sqlite3, native-is-elevated) and rebuild every
  `binding.gyp` against the Electron `node_headers` (FreeBSD's `pre-build`
  loop). Add a VSCodium-style product.json with Open VSX, a launcher
  script, a `.desktop` file and icons.
- **Milestone:** `code-oss` opens on OI. It edits, its terminal, search and
  file watching work, git works, it installs an Open VSX extension, and it
  stays up for a day of normal use.
- **Risks:** pnpm-12 offline install (medium: pnpm's store as a distfile;
  FreeBSD has done it with npm/yarn); GPU on old Mesa (it can stay on
  software rendering).

**Phase 4 — packages** (oi-userland style; done alongside, finished here).
Effort: **2–4 weeks**.
- Components in §8. Publish them to the local IPS repository, with clean
  installs on a fresh BE or zone. Check with `pkglint` (using the cache
  described in the memory notes).

**Phase 5 — upkeep (ongoing).**
- What to follow:
  - VS Code moves to a new Electron major every 2–3 months; follow VS Code's
    pin, not every Electron.
  - Each new Chromium in it means rebasing the patch set. The BSD trees help
    here: diff FreeBSD's `devel/electronNN` between versions and port the
    same changes to the illumos arms.
- Effort per Electron major *(estimate)*: 1–3 weeks of patch work plus
  several full builds (each 6–10 h on the VM).
- Electron 43 leaves support when Electron 46 ships (Electron supports the
  last 3 majors). Security fixes arrive only through updates.
- **Upstreaming** keeps the upkeep down:
  - the FEN backend to @parcel/watcher;
  - the illumos path to node-pty;
  - the illumos fixes to LLVM (help land Joshua Carp's PRs);
  - small V8 fixes (V8 accepts small illumos patches);
  - perhaps the BSD-style `IS_SOLARIS` arms to the BSD maintainers (shared
    files help everyone).
  - Chromium itself will not take it.

### Total effort (rough, for one person working with Claude)

| Part | Effort | Wall time (builds on the 14-vCPU VM) |
|---|---|---|
| Track A1 + A2 | 3–5 weeks | short (no Chromium) |
| Phase 0 | 4–8 weeks | 1–2 months |
| Phase 1 | 2–4 months | most of it is builds |
| Phase 2 | 1–2 months | |
| Phase 3 | 3–6 weeks | |
| Phase 4 | 2–4 weeks | |
| **Track B total** | **about 6–10 months** to a first package | then 1–3 weeks per Electron major, every 2–3 months |

### Side benefit: a Chromium browser with WebRTC (Teams, Meet, Jitsi, Zoom web)

The same patch set gives a full browser (`chrome` target). That would be the
first WebRTC-capable browser on OI. As far as I know OI's Firefox is built
without WebRTC (oi-userland PR 5199, 2019, tried and stopped; *verify* with
`about:support` / `about:webrtc`).

What a video call needs, on illumos:
- **WebRTC itself** (`third_party/webrtc`): POSIX code; the BSD patches cover
  it. VP8/VP9/AV1 and Opus are built in. H.264 needs `openh264` or
  `proprietary_codecs`, so the package goes to **hipster-encumbered**.
- **Microphone and speakers:** PulseAudio 17, already on OI.
- **Camera:** Chromium uses V4L2 on Linux. illumos `usbvc(4D)` offers a
  V4L2-like ioctl set (`sys/usb/clients/video/usbvc/usbvc.h`, *unverified
  how complete*). That means a small `video_capture_device_illumos` port, or
  the Linux one with fixes; FreeBSD uses webcamd for the same job. A camera
  in the VirtualBox VM needs USB passthrough; on the iMacs it is real
  hardware.
- **Screen sharing:** X11 capture (XComposite/XDamage/XShm). It works on X11
  without PipeWire.
- **Encoding:** software only (no VA-API on OI). That is fine at 720p on
  these CPUs.
- **Not available:** Widevine DRM (Netflix and the like), which Teams does
  not need. The user agent stays "X11; Linux x86_64" (Chromium's reduced
  UA), so sites don't refuse it.

Cost and caveats:
- **Effort:** one extra phase after Phase 1, about 1–2 months. `chrome/`
  is the biggest group of BSD patches (443 files); the camera port and
  browser packaging come on top.
- **Upkeep is very different from Electron.** A browser on the open web
  must follow Chromium stable every 4 weeks, plus security releases in
  between. Electron for an editor can follow VS Code's pace. Expect about
  a full rebase and build every month, and 2–3 Chromium versions per
  Electron version.
- **Sandbox:** an unsandboxed editor on trusted files is acceptable. An
  unsandboxed browser on arbitrary sites is not. The privileges(5) sandbox
  (§4) becomes a requirement before calling it a browser, not a later
  nice-to-have.
- **Recommendation:** keep Electron/VS Code as the goal. Once content_shell
  works (Phase 1), try a WebRTC test in it (webrtc.github.io samples, Jitsi
  Meet): this needs no `chrome/` patches. Decide about a full browser
  package only then, with the monthly upkeep in view.

**Status 2026-11-16 (chrome 150.0.7871.186, build runs 4–5):**
- Patch size so far: the FreeBSD set is 1,614 patches (one per file;
  1,597 apply, 17 left out or replaced), ~12,900 changed lines. Our
  illumos layer on top touches 1,472 files with ~5,900 changed lines
  (1,358 C/C++ files, 5,464 lines; 103 GN files, 364 lines; 11 others).
  Most of it is the mechanical `IS_BSD` → `IS_BSD || IS_SOLARIS` pass. The
  hand-written part is 76 edits in ports/chromium/*.py, 2 replacement
  files and one GN patch. (Counted as diff lines, so a 1-line change is 2.)
- DevTools bundles: rollup 4 has no sunos build, so the port uses the
  WASM build of the same version (@rollup/wasm-node). The prebuilt
  `third_party/esbuild/esbuild` is a Linux binary; `build-esbuild.sh`
  builds esbuild 0.25.1 (the node module's version) from the Go module
  with developer/golang-127 (installed on the OI VM 2026-11-16), and
  chromium-illumos-src.py puts it in place.
- Static scan for gaps before building: `ports/chromium/scan-illumos.py`
  (runs on the P52 over sources copied from the VM). It found the missing
  file path watcher (no inotify/kqueue): the stub watcher is built for
  illumos.

**Status 2026-11-17 (runs 5–7):** run 5 734 min, 24 failures; run 6 17;
run 7 (5,925 steps) building without failures at 10:40. Fixes of note:
- PartitionAlloc: illumos reserves swap even for PROT_NONE private
  mappings, so the 16/32 GiB pool reservations failed (EAGAIN); they use
  MAP_NORESERVE now, as V8 does. Found by truss on v8_context_snapshot_generator.
- FreeBSD patches that failed as a whole (made for Electron's tree): the
  zygote-less launch (child_process_launcher_helper_linux.cc) is applied
  minus its 2 Electron hunks (FBSD_PARTIAL); the File System Access
  blocklist (/dev, /proc, /etc, ~/.config) and early fontconfig init are
  redone by hand. Not needed: DNS (OpenBSD pledge), gtk_compat (OI has the
  Linux sonames), select_file_dialog (Electron), os_crypt (gone).
- base/process: allow_new_privs and EnsureProcessGetsReaped for illumos;
  no RLIMIT_NPROC; 32-bit thread ids.
- Runpaths: NSS (/usr/lib/mps), libdrm (/usr/lib/xorg) and Mesa
  (/usr/lib/mesa) via the toolchain's -R (pkg-config gives only -L).
  Trap: any change to the toolchain's link flags relinks protoc, and then
  every generated .pb/.gen.h is "older than protoc", so ~13,000 steps
  (perfetto, base, net...) rebuild although the outputs are identical (the
  proto actions have no restat). Get link flags right before a long build.
- The scripts write a file only when its content changes (they rewrote
  everything before, so each rerun made ninja rebuild 278 files'
  dependents).
- Traps: a crashing generator wrote a ~30 GB core into out/p0 (the VM home
  has lz4 since, and chrome-build.sh runs with ulimit -c 0); the 40 GB ZFS
  ARC plus 24 clang jobs swapped sshd out for an hour.
- Next: link, then ports/chromium/smoke-chrome.sh (headless, no window,
  no network).
- **WebRTC needs camera and microphone (user, 2026-11-17).** Microphone and
  speakers: use_pulseaudio = true (Linux audio manager, PulseAudio 17 over
  audiohd/usb_ac). Camera: Chromium's V4L2 capture (media/capture/video/linux)
  on illumos usbvc(4D), which today does QUERYCAP, ENUM_FMT, G/S_FMT,
  REQBUFS/QUERYBUF/QBUF/DQBUF (mmap), STREAMON/OFF, inputs, controls and
  G/S_PARM, but only YUYV and NV12 (no MJPEG, which most USB 2 webcams need
  for 720p30) and no VIDIOC_ENUM_FRAMESIZES/ENUM_FRAMEINTERVALS (Chromium
  enumerates sizes and rates with them); sys/videodev2.h is an old V4L2
  subset without those structs. Work: usbvc gets MJPEG and the two
  enumeration ioctls (the UVC frame descriptors are already parsed), plus
  the newer videodev2.h definitions; Chromium's linux capture code builds
  for illumos against sys/videodev2.h. Built-in cameras: Mac Pro 2013 has
  none (USB UVC webcam); the late-2013 iMacs' FaceTime HD is PCIe
  (Broadcom 1570, only a reverse-engineered GPL Linux driver), so a USB UVC
  webcam is the dependable path there too. The user's choice: a USB
  audio/video webcam (UVC camera on usbvc, UAC microphone on usb_ac).
  Driver: illumos-gate branch usbvc-v4l2 (b676f0ef; enumeration ioctls,
  poll(2) which Chromium needs before every DQBUF, frame-based formats;
  notes/usbvc-v4l2-webcam.md). Chromium side (2026-11-17, applied after
  run 8): the camera stubs are gone, illumos takes FreeBSD's V4L2 branches;
  illumos-gn.py puts a <linux/videodev2.h> shim (includes <sys/videodev2.h>)
  and the branch's sys/videodev2.h (ports/chromium/files/include/sys, until
  OI ships it) into the toolchain's -isystem dir. On the VM tree, first
  restore create_video_capture_device_factory.cc,
  video_capture_buffer_tracker_factory_impl.cc and media/capture/BUILD.gn
  from .illumos-orig.
- Source pin for the component: the FreeBSD set is freebsd-ports
  9d136dd8c7f497580f5db8dc54f3b90e0c4b937b (2026-11-14, "devel/electron43:
  Update to 43.8.10 and use inotify-based file watcher"),
  devel/electron43/files/patch-* without patch-electron_* (1,614 of 1,729
  files; all 1,614 identical by git blob hash to what the VM build used).

## 8. Packages (oi-userland components)

Each package is a component with a Makefile, pristine upstream download(s),
`patches/`, a `.p5m` manifest (from `sample-manifest`), `REQUIRED_PACKAGES`
and a licence. It is built with the oi-userland tools; nothing is copied in
by hand (see the memory note on handcrafted files).

| Component | Source | Notes |
|---|---|---|
| `developer/build/gn` | gn.googlesource.com at the Chromium `DEPS` revision (git snapshot tarball) | small |
| `developer/clang-23` runtimes: lld, compiler-rt, libunwind, libc++abi, libc++ | llvm-project 23.1.x tarball + illumos patches | coordinate with OI's LLVM packaging (subpackages, or a sibling `developer/llvm-23-runtimes`) |
| `developer/rust/bindgen` | crates.io bindgen-cli + vendored crates | Rust vendoring as in other oi-userland Rust components |
| `runtime/nodejs-24` | exists | install only |
| `runtime/electron-43` | Chromium 150.0.7871.250 release tarball + electron v43.8.6 + Node 24.22.1 (pristine, several `COMPONENT_ARCHIVE_n`) + the yarn cache distfile + `patches/` | installs to `/usr/lib/electron43` with `node_headers` for node-gyp. FFmpeg with `proprietary_codecs`: the package goes to **hipster-encumbered** (as with fs-uae), or build with `proprietary_codecs=false` for the main repository. Decide in Phase 2 |
| `web/browser/chromium` (optional) | same Chromium tarball | only if a browser is wanted too; doubles the upkeep. Not planned |
| `developer/vscode-server` (Track A) | VS Code (or VSCodium) 1.146 tag + pnpm store distfile + `patches/` | depends on nodejs-24 and ripgrep |
| `developer/code-oss` (Track B) | same source + the same patches + the desktop parts | depends on electron-43, ripgrep and libsecret |
| `library/nodejs/*` native modules | — | **not** split per npm module. They are built from the pinned VS Code lockfile inside the vscode component, as FreeBSD and Debian-style Electron apps do. Splitting them would break VS Code's exact pins |

Open packaging question for the user: the node_modules cache.
- VS Code has about 1,000+ npm packages. FreeBSD and NetBSD ship them as one
  pre-built tarball of pristine registry tarballs (a distfile they produce
  themselves).
- The oi-userland equivalent is a generated "vendor" archive with its sha256
  in the Makefile, produced by a script from `pnpm-lock.yaml`, as Rust
  components vendor crates.
- It is pristine upstream content, but packed by us. That needs the user's
  OK under the "pristine upstream" rule.

## 9. Risks (overall)

| Risk | Likelihood | Effect | Mitigation |
|---|---|---|---|
| libc++/lld/compiler-rt on illumos don't work well enough | medium | blocks Track B | Phase 0 first; carry upstream PRs; illumos ld fallback |
| Build time on the 14-vCPU VM makes iteration too slow | high | months of wall time | ccache, component targets (base, content), cross-build if host disk is freed, builds scheduled with the user |
| Upkeep: Electron/Chromium moves faster than one person | high | the port goes stale and insecure | follow only VS Code's Electron; diff-driven rebases from FreeBSD; upstream small pieces; Track A stays useful regardless |
| No sandbox | certain at first | renderer compromise = user compromise | it's an editor on trusted content; later privileges(5) sandbox; document it |
| V8 / partition_alloc on illumos VA layout | medium | crashes | Node's V8 already runs on OI; Electron V8 flags |
| GPU on Mesa 21.3 | medium | slow UI | software rendering is fine for an editor |
| Extensions with Linux-only native binaries | certain for some | those extensions fail | use OI's own tools (clangd, gopls, rust-analyzer); document |
| Shared X7-2 | ongoing | builds collide with amdgpu or Solaris work | one heavy build at a time; check the load first |

## 10. Next steps (each needs the user's go-ahead)

1. Install `runtime/nodejs-24` (and python-312 if 3.14 is too new for the
   build scripts) on the OI VM from the OpenIndiana hipster repository. That
   is a system package install: ask first.
2. Track A1: fetch VS Code 1.146.0 (or VSCodium's matching tag) into
   `~/src` on the VM, write the node-pty and @parcel/watcher patches, and
   build reh-web.
3. Phase 0 spike: llvm-project 23.1.4 runtimes on OI. This is a medium build
   (about 1–2 h at -j12); schedule it with the other VM work.

Sources: the FreeBSD ports tree (www/chromium, devel/electron41–44,
editors/vscode, www/code-server), OpenBSD ports www/chromium, NetBSD pkgsrc
and pkgsrc-wip, microsoft/vscode 1.146.0, releases.electronjs.org,
chromium-dev "BysoRKL2m8M" and "b57hDs8yE4g", codereview 23566006,
omnios-discuss 2017-01, oi-dev 2025-08 (033845, 033849), v8-dev
"8E5G-EPfKgM", llvm-project PRs 176988, 197253 and 177380, rust-lang/libc
PR 4329, node-pty, @parcel/watcher, native-keymap, open-remote-ssh. Research
summaries are in the side-session notes (vscode-bsd-ports-findings.md).
