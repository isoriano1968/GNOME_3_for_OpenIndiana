# ioquake3 and iortcw on OpenIndiana (and Solaris 11.4)

Started 2026-11-09. Sister notes: ~/Sources/Solaris/notes/quake3-rtcw.md.

## Goal

Quake III Arena (ioquake3) and Return to Castle Wolfenstein (iortcw, SP and
MP) as proper packages, native full speed on the user's iMac13,2 (OI 2026.10,
BE gnome45, NVIDIA 470, GTX 675MX). Solaris 11.4: the same components,
published and smoke-tested with software GL.

## Sources (pins from amix-userland components/games, without its patches)

- ioquake3 87a99d18206e878a20289f05ac3c16005dcae5c3 (CMake build)
  sha256 8c0c2cdc2326a5f303afe09914b445609780f1ff9337fab5224afc33607bf720
- iortcw 438e7d413b5f7277187c35b032eb0ef9093ae778 (GNU make, SP/ and MP/)
  sha256 e13b6e777f60163b2e0dbfd23be23606f7f3b933dcf0440b67d6457d7dc4d024

amix-userland's patches (AMIX layer, 060 speed, huffman, zzgl, core 1) are
not used.

## Components

| here                         | FMRI               | notes |
|------------------------------|--------------------|-------|
| packages/games/ioquake3      | games/ioquake3     | engine, ded server, renderers, baseq3 + missionpack modules |
| packages/games/iortcw        | games/iortcw       | SP and MP engines, renderers, modules |
| packages/archiver/innoextract| archiver/innoextract | to extract the GOG installers (not in OI) |

System libraries reused (all in OI): SDL2 2.32, OpenAL 1.23, curl, zlib,
libjpeg-turbo, libogg/libvorbis, opus (VoIP). opusfile is not in OI: the
Opus *codec* (.opus music; none in the retail data) is off.

## Layout

- /usr/lib/ioquake3/{ioquake3,ioq3ded,renderer_*.so,baseq3/*.so,missionpack/*.so}
- /usr/lib/iortcw/{iowolfsp,iowolfmp,iowolfded,renderer_*,main/*.so}
- /usr/bin/ioquake3, /usr/bin/iortcw-sp, /usr/bin/iortcw-mp: wrappers that
  find the user's data (~/.q3a/baseq3, ~/.wolf/main by default; an override
  variable) and say what is missing when no pak0.pk3 is there
- /usr/share/applications/*.desktop, /usr/share/icons/hicolor/*/apps/*.png

## Repository

A repository of its own: ~/games-repo on the OI VM, publisher `oi-games`.
Not ~/oi-repo (the GNOME session publishes there at the same time) and not
~/amix-repo (AMIX toolchains). The iMac gets it as a p5p (games.p5p), as
with the other sets.

## Game data

The user's GOG installers (offline backups, on the P52 in ~/Downloads).
Never packaged, committed or copied anywhere but the game directory on the
iMac: the installer goes into that directory, innoextract runs there, the
installer is removed after.

## Steps

1. this plan (both projects)
2. build, publish, install-test on the OI VM
3. pkg install on the iMac (p5p), test
4. with the user: extract, timedemo (Q3 demo four; RtCW demos) at 1920x1080
   and 2560x1440
5. Solaris: build, publish, smoke test with software GL

## Log

### 2026-11-09: OI VM (192.168.0.236)

Published to ~/games-repo (publisher oi-games), pkglint clean, installed on
the VM and `pkg verify` clean:

- games/ioquake3 1.36.20261012 (rev 2: wrapper fix below)
- games/iortcw 1.51.20240526
- archiver/innoextract 1.9.20250206 (upstream master 6e9e34ed, "1.10-dev")

Source fixes (patches/, each with a header; all worth sending upstream):

- ioquake3 0001: SunOS amd64 in q_platform.h (no ARCH_STRING, idx64,
  HAVE_VM_COMPILED for x86_64: vm_x86.c fails on Q_VMftol).
- ioquake3 0002: VoIP needs only libopus; opus.cmake insisted on
  opusfile (not in OI or Solaris) even with USE_CODEC_OPUS=OFF.
- ioquake3 0003: -lsocket -lnsl on SunOS (gai_strerror); the CMake build
  lost what the old Makefile had.
- ioquake3 0004: no LTO on SunOS. CMakeLists.txt enables IPO when
  check_ipo_supported() passes (it does with gcc 14 in oi-userland's
  environment, not with a plain shell PATH); with the illumos ld every
  shared object (renderers, game modules) is linked EMPTY: 8 KB, NEEDED
  libc only. Also respects -DCMAKE_INTERPROCEDURAL_OPTIMIZATION now (a
  normal variable overrode the cache one).
- iortcw 0001: SunOS amd64 (SP+MP): uname -p says i386 on amd64, then
  -m32; isainfo -n; x86_64 in the Makefile's SunOS block and q_platform.h.
- iortcw 0002: VoIP without opusfile (as ioquake3 0002).
- iortcw 0003: splines/util_str.cpp reinterpret_cast<const char *>(NULL):
  illumos defines NULL as nullptr in C++11+; static_cast.
- iortcw 0004: SunOS client libs: no -liconv (iconv is in libc), no
  -lX11 -lXext.

Traps:

- SDL2's CMake config is in /usr/lib/amd64/cmake/SDL2: pass SDL2_DIR.
- Sun tar does not know pax headers of GitHub archives: gtar (prep does).
- illumos grep has no \| in basic regexps: use grep -E (silently matches
  nothing otherwise).
- pkglint userland.action001.2 (64-bit object in a 32-bit path) for
  /usr/lib/<game>/*.so: the engines load modules from their own
  directory; overridden in the manifest as gjs and gdl do.
- library/boost-1920 (Boost's shared runtime) needs osnet >= 23346, the
  VM has 23344: innoextract links Boost statically from developer/boost's
  archives (upstream does that for its releases too). developer/boost was
  installed on the VM for this (sudo, from pkg.openindiana.org).
- ioquake3 shows a "migrate to XDG?" dialog (and waits for a click) when
  ~/.q3a exists and ~/.config/Quake3 does not; the wrapper creates
  ~/.config/Quake3 when the data is in ~/.local/share/Quake3.

### 2026-11-09: iMac (192.168.0.164, BE gnome45)

- p5p ~/xfer/games.p5p as publisher oi-games; installed with
  --no-backup-be (no BE created), pkg verify clean.
- RtCW: GOG offline installer setup_return_to_castle_wolfenstein_2.0.0.2.exe
  (Inno Setup 5.5, GOG id 1441704976) extracted with our innoextract
  (-I app/Main) inside ~/.local/share/iortcw, then removed: main/ holds
  pak0, sp_pak1-4, mp_pak0-5, mp_pakmaps0-6, mp_bin.pk3 (1.6 GB).
- Q3A: the user's download is a game folder (zip), not GOG's installer.
  Retail paks only (user's choice): baseq3/pak0-8, missionpack/pak0-3,
  streamed from the zip into ~/.local/share/Quake3 (no copy on the P52),
  CRC32s checked against the zip. Not copied: baseoa (OpenArena),
  q3wpak0-4, pak8a, q3config.cfg files.
- A ~/.q3a with the whole zip appeared on the iMac at 13:51 (not made by
  this session); left as it is.
- ioquake3 0005 (found on the iMac): Q_EXPORT is empty for gcc when "sun"
  is defined, while CMake builds -fvisibility=hidden: GetRefAPI, vmMain,
  dllEntry were hidden locals ("Can't load symbol GetRefAPI"). Fixed in
  rev 3; iortcw's SunOS block does not hide symbols (fine as it was).
- ioquake3 shows dialogs (zenity) and waits for a click: the XDG
  migration question, "start in safe mode?" after a run that did not exit
  (stale ~/.local/state/Quake3/baseq3/ioq3.pid), and every fatal error.
  On a missing-data error it also runs xdg-open https://buy.ioquake3.org.
  Scripted runs need a watchdog that also kills the dialog.
- The iMac rebooted at 14:06 into BE gnome45-audiohd (the audio session's
  work, not this one); the packages carried over.

### Timedemos on the iMac, 2026-11-09

iMac13,2, GTX 675MX, NVIDIA 470.256.02, OI 2026.10, BE gnome45-audiohd.
Fullscreen, __GL_SYNC_TO_VBLANK=0, r_swapInterval 0, com_maxfps 0,
r_picmip 0, 32-bit colour and textures, 24-bit depth, sound off
(s_initsound 0), the user staying off the machine. Three runs each; the
spread was within 2% except one MP run.

Quake III Arena, demo four (1260 frames), ioquake3 rev 3:

| renderer | 1920x1080 | 2560x1440 |
|----------|-----------|-----------|
| opengl1  | 792 / 794 / 805 fps | 637 / 637 / 638 fps |
| opengl2  | 255 / 261 / 260 fps | 189 / 189 / 189 fps |

RtCW multiplayer, td_mp (our recording: spectator fly-through of
mp_beach, 1098 frames; RtCW ships no demos), iortcw rev 2:

| renderer | 1920x1080 | 2560x1440 |
|----------|-----------|-----------|
| opengl1  | 587 / 558 / 583 fps | 454 / 454 / 451 fps |
| rend2    | 281 / 288 / 287 fps | 202 / 201 / 201 fps |

RtCW single player: SP cannot play demos back (CL_InitCGame, then
"0 frames"). Instead bench_sp.cfg: escape1 after loading, 1400 frames
turning on the spot, mean frame time from com_speeds:

| renderer | 1920x1080 | 2560x1440 |
|----------|-----------|-----------|
| opengl1  | 815 / 808 / 740 fps | 561 / 565 / 566 fps |
| rend2    | 464 / 464 / 466 fps | 351 / 349 / 350 fps |

Left on the iMac for re-runs: ~/.local/share/iortcw/main/demos/td_mp.dm_61
and main/bench_sp.cfg. The configs the runs wrote (s_initsound 0, forced
modes), save/, keys and logs were removed, so the games start with their
defaults. Commands:

    DISPLAY=:0 __GL_SYNC_TO_VBLANK=0 ioquake3 +set r_mode -1 \
      +set r_customwidth 2560 +set r_customheight 1440 +set r_fullscreen 1 \
      +set r_swapInterval 0 +set com_maxfps 0 +set timedemo 1 \
      +set nextdemo quit +demo four
    iortcw-mp ... +set timedemo 1 +set nextdemo quit +demo td_mp
    iortcw-sp ... +spmap escape1 +exec bench_sp.cfg   (com_speeds lines)

### Solaris 11.4 (2026-11-09)

See ~/Sources/Solaris/notes/quake3-rtcw.md: same patches plus a
Solaris-only 0006 (CMake 3.24), VoIP off (no libopus), published to the
Solaris repo, smoke-tested on Xvfb with Mesa llvmpipe.

### Open

- Send the patches upstream (ioquake/ioq3: 0001-0005; iortcw/iortcw:
  0001-0004).
- innoextract on Solaris: not built (needs Boost, which 11.4 lacks; no
  game data goes to the Solaris VM anyway).
