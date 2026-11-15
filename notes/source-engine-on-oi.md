# Valve game engines (GoldSrc / Source) on OpenIndiana

Research note, 2026-11-14 (web + reading only; nothing built or installed).
Question: can people who bought CS 1.6, DoD, Half-Life, CS:S, TF2... on Steam
play them on OI (illumos x86-64, GNOME, Mesa amdgpu/Intel, gcc 14/clang)
with their own purchased game files?

Short answer: **GoldSrc games yes, via Xash3D FWGS + hlsdk-portable +
cs16-client, built 64-bit native. Day of Defeat 1.3 no. Source games
(CS:S, DoD:S, HL2, TF2) no: no legal open Source engine exists. CS2 no.**

## 1. What is legally usable

| Piece | What it is | Licence | Usable? |
|---|---|---|---|
| Xash3D FWGS | independent GoldSrc-compatible engine (fork of Uncle Mike's Xash3D) | GPL-3.0-or-later (source headers, e.g. engine/common/common.c; Nixpkgs lists GPL-3.0-or-later). No COPYING file at the repo top level (checked the git tree) | yes |
| Valve hlsdk (ValveSoftware/halflife) | HL1 game DLL source (client/server), not the engine | Valve "Half Life 1 SDK LICENSE": use to make "a modified Valve game running on the Half-Life 1 engine", distribution "only for free", keep the LICENSE file | yes, non-free but redistributable for free |
| FWGS hlsdk-portable | portable fork of the hlsdk, 64-bit option, branches for opfor, bshift and other mods | same Valve HL1 SDK licence (its LICENSE file) | yes, same terms |
| cs16-client (Velaron) | "reverse-engineered Counter Strike 1.6 client"; bundles ReGameDLL_CS (server game DLL) and YaPB (bots) as submodules | GPL-2.0-or-later with an exception for linking with Valve's HL engine and mods, plus the HL1 SDK licence for SDK parts | usable; see grey zone below |
| ReGameDLL_CS | server game DLL "reverse-engineered from HLDS build 6153beta using debug info in the Linux cs.so" | MIT since July 2025 (was GPLv3) | grey zone: derived from Valve binaries by reverse engineering; legal status **unverified** |
| Source SDK 2013 (ValveSoftware/source-sdk-2013) | game code for HL2, HL2:DM and (since 2025-02-18) TF2; **not the engine** — building needs "Source SDK 2013 Multiplayer" installed via Steam | Valve "Source 1 SDK License": a modified Valve game "running on Valve's Source 1 engine", distribution free only, Steam terms apply | legal, but useless without the closed engine; no CS:S/DoD:S game code |
| Source engine itself (engine, materialsystem, shaderapi, vphysics...) | closed, shipped by Valve as Windows/Linux/macOS binaries | proprietary | no |
| nillerusr/source-engine and forks | "modified source engine (2017) developed by valve and leaked in 2020" | none (leaked Valve code); Valve has had other copies of the 2017/18 leak taken down (DMCA 2020-04-24) | **not legally usable** for a public port or package |
| Source 2 / CS2 | closed engine; only Workshop Tools for content | proprietary | no |

Notes:
- GPL vs HL SDK: the Valve wiki says the HL SDK licence is incompatible with
  the GPL. Xash3D (GPL) loads game DLLs (HL SDK licence) at run time; distros
  ship both anyway (Gentoo ebuild LICENSE="VALVE GPL-2+ GPL-3+
  Half-Life-1-SDK"; Nixpkgs packages xash3d-fwgs). Whether xash3d-fwgs has an
  explicit linking exception: **unverified** (none found). cs16-client has one.
- Day of Defeat 1.3: no open client or server game code found. Xash3D 0.19
  release notes list DoD with CS 1.6 as VGUI2 games that do not work; the
  Steam DoD client/server DLLs are closed Linux i386 ELF, which cannot load
  into a native illumos process. FWGS's supported-mod list does not mention
  DoD (read twice). Not feasible.
- Opposing Force / Blue Shift: supported through hlsdk-portable branches
  `opfor`, `bshift` ("restored source code for Half-Life expansions");
  how that code was restored is **unverified**.

## 2. Getting the purchased files onto OI

- Steam client: offered for Windows, macOS, SteamOS/Linux (.deb), ChromeOS
  only. Nothing for illumos/Solaris; a WineHQ forum thread found no working
  way either.
- Linux binaries on OI: OI has **no lx brand** (OI list, 2021: "It does not
  seem that OpenIndiana provides LX Zone support"; lx zones exist in SmartOS
  and OmniOS). So the Linux steamcmd does not run on OI. (Current OI status
  rechecked only by that thread: treat as **unverified for 2026**.)
- DepotDownloader (SteamRE, GPL-2.0, .NET 8; can log in with the user's own
  account): .NET has no official illumos runtime; .NET's cross scripts know
  an illumos rootfs, and community illumos builds may exist (**unverified**).
  Not a dependable route.
- Practical route: download on a Linux/Windows/macOS machine the user owns
  (here the X7-2's Debian host), with the Steam client or steamcmd logged in
  as the buyer (forcing the Windows or Linux platform depots; exact steamcmd
  syntax **unverified**, Valve's wiki returned 403), then copy `valve/`,
  `cstrike/` (HL app 70, CS app 10) to `~/.xash3d/` on OI. The FWGS and
  cs16-client READMEs describe exactly this: copy the `valve` (and
  `cstrike`) folders from your Steam install.
- Terms: the Steam Subscriber Agreement grants a "non-exclusive license...
  for your personal, non-commercial use"; it was not checked for a clause on
  third-party engines (**unverified**). FWGS accepts bug reports only from
  users who "run legally acquired product (e.g. Half-Life in Steam)". No
  Valve statement against Xash3D found. The package must never include,
  fetch or unpack game data for the user.

## 3. Porting effort on illumos (Xash3D FWGS + hlsdk-portable + cs16-client)

- Engine build: waf (`./waf configure -8` for 64-bit on x86-64, `build`,
  `install --destdir`); many git submodules (mainui, library_suffix,
  freevgui, opusfile, mbedtls, mpg123, ...). Deps: SDL2, FreeType, Opus,
  opusfile, Ogg/Vorbis, bzip2. OI has SDL2 2.32, curl, zlib, ogg/vorbis,
  opus (our quake3-rtcw note); opusfile is not in OI (bundled submodule or
  our own library/opusfile component).
- illumos is already known to the code: FWGS's library-suffix `build.h`
  defines `XASH_SUNOS` for `__sun__` and the suffix "sunos". No CI or user
  reports for illumos found, so expect small fixes (socket libs, Linux-only
  backends evdev/ALSA/fbdev off, SDL2 audio/video only). Effort estimate:
  small-to-medium, like ioquake3 (**estimate**).
- 64-bit: must be 64-bit (OI's SDL2/Mesa stack is what we have; Steam's
  32-bit Linux DLLs cannot load anyway). README: "you can't load games
  without recompiling them from source code" — that is what hlsdk-portable
  (CMake/waf, `64BIT` option, FreeBSD listed) and cs16-client (CMake,
  builds arm64/x86_64 for Android/macOS) provide. freevgui is only built for
  win32/linux/darwin x86, i.e. not needed here.
- Rendering: ref_gl (OpenGL, fixed function, fits Mesa radeonsi/iris), GLES
  variants, ref_soft software renderer (useful in the VirtualBox VM).
- Other ports to learn from: FreeBSD CI on Cirrus (badge in README), FreeBSD
  forum "Half-Life - In 4 easy steps", Nixpkgs (lists x86_64-solaris as a
  platform, i.e. not tested), Haiku/IRIX platform code in the tree. No
  FreshPorts port found.

## 4. Recommendation

Feasible and legal: **Half-Life, its expansions (opfor/bshift), CS 1.6
(with bots, offline and online against compatible servers) on Xash3D FWGS,
native 64-bit.** Not feasible: DoD 1.3, all Source 1 games (closed engine;
leaked-code engines excluded), CS2.

Packaging in our style (oi-userland components, pristine pinned sources +
patches/, .p5m, licence files, one publisher `oi-local`):
- `games/xash3d-fwgs` — engine, ref_gl/ref_soft, mainui, dedicated server;
  licence GPL-3.0-or-later. Submodule sources as extra pinned archives
  (or separate components where OI lacks the library, e.g. opusfile).
- `games/hlsdk-portable` — HL game DLLs (and opfor/bshift as separate
  packages if wanted); licence "Half-Life 1 SDK" (non-free, free
  redistribution; check oi-userland's policy before any upstream PR).
- `games/cs16-client` — client + ReGameDLL server + YaPB; GPL-2.0+ with
  exception + HL SDK + MIT; note the ReGameDLL reverse-engineering caveat.
- Wrapper `/usr/bin/xash3d` (as for ioquake3/iortcw): looks in
  `~/.xash3d/{valve,cstrike}` (override variable), tells the user what to
  copy from their own Steam install if missing. `.desktop` files + icons.
- Game assets never packaged, committed or downloaded by the packages.

First step if wanted: an "analyze before first build" scan of the three
trees (submodules, waf/CMake platform guards, Linux-only code) on the OI VM.

## Sources

- https://github.com/FWGS/xash3d-fwgs (README: platforms, waf, -8, valve dir,
  "legally acquired product")
- https://raw.githubusercontent.com/FWGS/xash3d-fwgs/master/engine/common/common.c (GPLv3+ header)
- https://github.com/FWGS/library-suffix/blob/master/include/build.h (XASH_SUNOS)
- https://mynixos.com/nixpkgs/package/xash3d-fwgs (GPL-3.0-or-later, platforms)
- https://hacktivis.me/git/overlay/commit/73fbfca95dda125361170e1f49d49d927929a4ca.html (Gentoo-style ebuild LICENSE line)
- https://developer.valvesoftware.com/wiki/Xash3D (HL SDK vs GPL; via search snippet, page itself 403)
- https://www.moddb.com/games/xash3d-android/news/xash3d-fwgs-v019-release (VGUI2: CS 1.6, DoD not working in 0.19)
- https://github.com/FWGS/xash3d-fwgs/blob/master/Documentation/supported-mod-list.md
- https://raw.githubusercontent.com/ValveSoftware/halflife/master/LICENSE
- https://github.com/FWGS/hlsdk-portable and its LICENSE
- https://github.com/Velaron/cs16-client, .../main/LICENSE, .../main/.gitmodules
- https://github.com/rehlds/ReGameDLL_CS
- https://github.com/ValveSoftware/source-sdk-2013 and .../master/LICENSE
- https://developer.valvesoftware.com/wiki/Source_SDK_release_notes_archive (2025-02-18 update, 64-bit)
- https://gamefromscratch.com/team-fortress-2-source-code-released/
- https://awesome.ecosyste.ms/projects/github.com%2Fnillerusr%2Fsource-engine (repo description: leaked)
- https://git.randommeaninglesscharacters.com/github/dmca/src/branch/master/2020/04/2020-04-24-valve.md (Valve DMCA, 2020)
- https://pcgamer.com/team-fortress-2-and-csgo-source-code-leak-raises-security-fears
- https://developer.valvesoftware.com/wiki/Source_2
- https://store.steampowered.com/about/ (client platforms)
- https://forum.winehq.org/viewtopic.php?p=111609 (Steam on illumos)
- https://openindiana.org/pipermail/openindiana-discuss/2021-April/024358.html (no lx on OI)
- https://man.omnios.org/man7/lx, https://smartos.org/man/7/lx
- https://github.com/SteamRE/DepotDownloader
- https://ayakael.net/mirrors/dotnet-installer/src/commit/eeb9ec1382b07e8d65b23415e983aec92919c022/eng/common/cross/build-rootfs.sh (illumos in .NET cross scripts)
- https://store.steampowered.com/subscriber_agreement/ (licence grant, section 2)
- https://lists.freebsd.org/archives/freebsd-games/2021-June/000001.html, https://forums.freebsd.org/goto/post?id=557853
- Local: notes/quake3-rtcw.md (OI library versions, wrapper/packaging model)

## Decision (2026-11-14)

Skipped: not a straightforward approach (licence questions around the
reverse-engineered and Valve-licensed parts, no way to fetch the game files
on OI itself). Not open work.
