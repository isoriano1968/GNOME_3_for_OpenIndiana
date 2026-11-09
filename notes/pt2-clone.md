# pt2-clone (ProTracker 2 clone) on OpenIndiana and Solaris 11.4

8bitbubsy's pt2-clone 1.92 at commit 18954f23 (2026-09-17), the pin of
amix-userland's audio/pt2-clone, without its AMIX/sdl2-amix patches.

- OI: packages/multimedia/pt2-clone -> audio/pt2-clone@1.92.20260917,
  ~/games-repo on the OI VM (publisher oi-games), pkglint clean.
- Solaris: ~/Sources/Solaris components/multimedia/pt2-clone, same
  version, i386/repo (publisher amix), pkglint clean.

## Build

CMake + SDL2 (OI library/sdl2 2.32.10; Solaris our own library/sdl2
2.32.10, linked to libpulse). One patch: CMakeLists.txt wrote the
executable into the source tree (CMAKE_RUNTIME_OUTPUT_DIRECTORY); dropped.
Upstream's install() hard-codes `bin`, so the post-install moves the
binary to /usr/lib/pt2-clone. No MIDI in pt2-clone (that is ft2-clone).

/usr/bin/pt2-clone is a wrapper: without protracker.ini (cwd,
~/.config/protracker, ~/.protracker) pt2-clone says "CONFIG NOT FOUND!",
so the first start copies /usr/share/pt2-clone/protracker.ini to
~/.config/protracker. Desktop entry + 512x512 icon (upstream's).

## Traps

- pt2-clone ignores SIGTERM in effect: SDL turns it into a quit event and
  pt2 asks "really quit?". Headless tests need kill -9 on your own pid.
- Solaris make-rules/ips.mk passes PKG_MACROS as `-D` per word: a
  COMPONENT_CLASSIFICATION with spaces ("Sound and Video") is split and
  pkglint fails manifest008.6. The Solaris .p5m names its classification
  literally. (oi-userland is fine.)

## Tests (2026-11-09)

- iMac (192.168.0.164, BE gnome45): ~/xfer/pt2.p5p added as an origin of
  oi-games, `pkg install --no-backup-be audio/pt2-clone`, pkg verify
  clean. Started in the GNOME session with ~/xfer/space_debris.mod (the
  user's, from ~/Music on the P52): window up, SDL on PulseAudio, the user
  heard it play fine.
- Solaris VM: from the proto area, SDL_VIDEODRIVER=dummy,
  SDL_AUDIODRIVER=disk, the same module: 6 s of S16 output, 98% non-zero
  samples, peak 14920.
