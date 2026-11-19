# GStreamer on OpenIndiana: global errno, VA-API, Cheese, Showtime

2026-11-18.  Components in packages/ (oi-userland style, built in the VM's
oi-userland checkout, published to the local repository, then oi-local).

## 1. The errno bug

illumos' `<errno.h>` gives the per-thread errno only when the translation
unit is compiled with `_REENTRANT`, `_TS_ERRNO` or
`_POSIX_C_SOURCE >= 199506L`:

    #if defined(_REENTRANT) || defined(_TS_ERRNO) || _POSIX_C_SOURCE - 0 >= 199506L
    extern int *___errno();
    #define errno (*(___errno()))
    #else
    extern int errno;

Otherwise `errno` is the global variable of libc, which only the main
thread's failures set.  meson does not add `-D_REENTRANT` (on Linux glibc's
errno is always per-thread), and OI's glib-2.0.pc has no `-pthread`.
GStreamer runs its sources and sinks on streaming threads, so a failed
`read`/`ioctl`/`poll` there leaves the thread's real errno unread and the
code acts on a stale global value: v4l2src stopped on the MacBook Pro with
the C920 (usbvc .2) after an EAGAIN, which it treats as "try again" only when
it sees it.

`nm -u` on OI's 1.28.9 packages (hipster 2026-11-07), global `errno`
referenced, `___errno` not:

| package | objects |
|---|---|
| library/audio/gstreamer | libgstreamer-1.0, libgstnet-1.0, libgstcheck-1.0, libgstcoreelements |
| plugin/good | adaptivedemux2, isomp4, multifile, oss4, ossaudio, soup, video4linux2 |
| plugin/bad | hls, ipcpipeline, resindvd, shm, sndfile, closedcaption, curl, festival |
| plugin/ugly | cdio, dvdread |
| plugin/libav | libav |
| plugin/base | none: built with `$(XPG6MODE)` (`_XOPEN_SOURCE=600` implies `_POSIX_C_SOURCE=200112L`) |

Fix: `CPPFLAGS += -D_REENTRANT` (oi-userland's meson.mk passes CPPFLAGS to
meson, which appends them to c_args and cpp_args), COMPONENT_REVISION 1 in
each of the five components:

- packages/multimedia/gstreamer
- packages/multimedia/gst-plugins-good
- packages/encumbered/gst-plugins-bad
- packages/encumbered/gst-plugins-ugly
- packages/encumbered/gst-libav

Check after the build: `nm -u` on every .so of the proto area shows
`___errno` and no `errno`.

## 2. VA-API plugin (gst-plugins-bad "va")

gst-plugins-bad builds libgstva and the va plugin only for
`host_system` linux or windows.  The code itself is portable (only
`G_OS_WIN32` conditionals); the Linux path needs libva-drm and libdrm, both
present (library/graphics/libva 2.24.1 here, libdrm .99), and scans
`/dev/dri/renderD128..` when gudev is absent.  Patch
`04-va-illumos.patch` lets sunos take the Linux path; Makefile:
`-Dva=enabled -Ddrm=enabled -Dudev=disabled`.

Test (MacBook Pro 14,3, Polaris 11, radeonsi_drv_video):
`gst-inspect-1.0 va` lists vah264dec, vah265dec, ...;
`gst-launch-1.0 filesrc location=X.mp4 ! qtdemux ! h264parse ! vah264dec ! fakesink`.
DMA-BUF export (vaExportSurfaceHandle, DRM_PRIME_2 -> amdgpu_bo_export ->
DRM_IOCTL_PRIME_HANDLE_TO_FD in drm-core) is untested on illumos:
`... ! vah264dec ! 'video/x-raw(memory:DMABuf)' ! fakesink`.  If that fails
while `vah264dec ! videoconvert ! fakesink` works, PRIME export is the gap
(drm side); system memory is the fallback.

## 3. gtk4paintablesink (gst-plugins-rs)

Showtime makes `gtk4paintablesink` and fails without it.  It is the gtk4
plugin of gst-plugins-rs 0.15.4 (GStreamer 1.28 series; Rust 1.92+, OI has
1.99; cargo-c from hipster).  packages/multimedia/gst-plugins-rs builds only
that plugin (`-Dauto_features=disabled -Dgtk4=enabled`), crates vendored by
cargo-vendor.mk; FMRI library/audio/gstreamer/plugin/gtk4.

Cargo features (meson picks them): gtk_v4_16, x11egl, x11glx, from GTK
4.16.13 and gstreamer-gl's gl_winsys "egl x11" / gl_platforms "egl glx";
sink caps GLMemory and system memory.  No dmabuf: meson adds it only for
host_system linux with Wayland, every dmabuf path in video/gtk4/src/sink is
`cfg(all(target_os = "linux", feature = "dmabuf"))`, and GTK's dmabuf
textures need linux/dma-buf.h (not on OI).  Zero copy on X11 goes the other
way: va DMABuf -> glupload (gst-plugins-base has GST_GL_HAVE_DMABUF 1, EGL
dma_buf import) -> GLMemory -> gtk4paintablesink; it waits for the va
plugin's DMABuf export (PRIME, the Radeon session).  Until then 4K frames go
VA -> system memory -> texture upload, and Showtime at 4K stutters (MacBook,
2026-11-19).  The download is not the limit: 4K30 H.264, 300 frames,
`vah264dec ! fakesink` 4.97 s (60 fps), system memory 4.92 s, VAMemory
5.01 s; the decode clock (UVD/mclk, DPM) is being tested.  vaexport: PRIME_2
export works, but lseek(SEEK_END) on the dma-buf fd returns 0, the likely
reason gst va offers no DMABuf caps (Radeon session's side).  Later: PRIME
export works (NV12/P010, one object, the fd mmaps), modifier
0x00ffffffffffffff (MOD_INVALID: GFX8 has no modifiers, as on Linux).  gst va
1.28.9 drops such formats: gst_va_create_dma_caps (sys/va/gstvacaps.c)
probes a 64x64 surface without a modifier list and `continue`s on
MOD_INVALID, and nothing retries with LINEAR, so even a `drm-format=NV12:0x0`
filter cannot negotiate.  Possible plugin/bad fix: probe again with
modifiers {LINEAR} and advertise FOURCC:0x0, if radeonsi reports LINEAR in
that export (_modifier_found checks it).  MacBook confirmed: no DMABuf in
vah264dec's src template, both forced pipelines fail to link.  Radeon
session (Mesa 26.2.7 source): on GFX8 radeonsi has no
create_video_buffer_with_modifiers, so the VA frontend creates linear
buffers but exports MOD_INVALID and rejects a {LINEAR} modifier list
(ATTR_NOT_SUPPORTED); a gst-side retry would fail too.  Fix is in Mesa's VA
frontend (frontends/va/surface.c, Mesa 26.2.7 rev 2, Radeon session): export
LINEAR for PIPE_BIND_LINEAR resources, accept {LINEAR} without
with_modifiers.  No gst-plugins-bad change needed; gst then advertises
NV12:0x0 / P010:0x0.  drm-core/amdgpu 0.0.2.7 (oi-local) give dma-buf fds
their size for lseek/stat.  Mesa with that patch: x11/library/mesa@26.2.7-
2026.0.0.2 in oi-local (2026-11-19); gst checks on the MacBook pending.
oi-local's incorporation 35449.2 still locks mesa at .1 (the MacBook uses
version-lock facets instead).

Showtime 4K, GTK side (MacBook, Mesa rev 3): EGL dma-buf import works for
gst (`vah264dec ! glupload ! glimagesink` with GST_GL_PLATFORM=egl, radeonsi,
5.6 s for 300 4K frames against 8.2 s copying), but GTK apps never use EGL:
OI's library/gtk4 carries patches/02-EGL-broken.patch, which makes
gdk_x11_display_init_gl_backend() GLX only on __sun ("EGL does not work on
openindiana").  gtk4paintablesink then wraps GDK's GLX context and
glupload cannot import DMABuf (needs EGL).  The "Realized GLX context[0],
indirect" line is a GTK 4.16 logging bug (gdkglcontext-glx.c:589 prints
before glx_context is set: NULL, glXIsDirect(NULL) false); GLX is direct
(glxinfo: DRI3, radeonsi).  Fix proposed: gtk4 without that patch
(upstream: strict EGL, then GLX, then any EGL; GDK_DISABLE=egl).  Radeon
session agrees: our Xorg 21.1.25 already runs glamor via EGL; client EGL on
X11 uses the same DRI3/Present path as GLX (radeonsi, iris/crocus); VMs and
illumosfb machines get swrast through EGL as through GLX.  Plan if built:
oi-local only, depend on x11/library/mesa >= 26.2.7-2026.0.0.3, not for
upstream before OI's Mesa update (stock Mesa 21.3.9, NVIDIA history).
Test first on the VM (own Xvfb/console, `GDK_DEBUG=opengl gtk4-demo`), then
the MacBook (`GDK_DEBUG=opengl showtime`, 4K prstat).
Built (user's yes, 2026-11-19; build dependency library/python/docutils
installed on the VM): packages/library/gtk4,
`pkg://oi-local/library/desktop/gtk4@4.16.13-2026.0.0.1:20261119T090454Z`,
requires mesa 26.2.7-2026.0.0.3.  VM test (Xvfb, Mesa 21.3.9 llvmpipe,
gtk4-widget-factory from the proto area): by default the strict EGL check
fails there and GDK takes GLX; with GDK_DISABLE=glx "Using OpenGL backend
EGL" (GLES 3.1), where OI's GTK has no GL at all.  MacBook (BE
openindiana-gtk-egl: gtk4 4.16.13-2026.0.0.1, Mesa 26.2.7 rev 3, DPM on,
facet.version-lock.library/desktop/gtk4=false): the user confirms Showtime
plays 4K60 H.264 without stutter (2026-11-19).  Also there:
system/font/truetype/adwaita 50.0 (packages/fonts/adwaita-fonts; fc-match
"Adwaita Mono" -> AdwaitaMono-Regular.ttf).  Possible oi-userland PRs, only
with the user's OK: gtk4 without 02-EGL-broken.patch (needs OI's Mesa 26
first), adwaita-fonts, the gst -D_REENTRANT and va changes.

## 4. Cheese 44.1

packages/desktop/cheese (FMRI media/cheese) and
packages/desktop/gnome-video-effects 0.6.0.  Needs clutter 1.26.4,
clutter-gst 3.0.27, clutter-gtk 1.8.4 (hipster packages, not installed on the
VM), gnome-desktop-3.0 44, libcanberra-gtk3, gst-plugins-bad (camerabin,
pkg-config gstreamer-plugins-bad-1.0), at runtime vp8enc and webmmux
(good).  Camera discovery is GstDeviceMonitor's v4l2 provider, which without
gudev probes /dev/video*.

## 5. Showtime 48.1

Releases: 47.0 and 48.x need GTK >= 4.14/4.15 and libadwaita >= 1.6, which
OI has (4.16.13, 1.6.10); 49.x and 50.0 need GTK 4.18, libadwaita 1.8 and
blueprint-compiler.  48.1 is packaged (packages/desktop/showtime, FMRI
media/showtime).  Python + PyGObject, GstPlay (gst-plugins-bad), the sink
above; it puts gtk4paintablesink into glsinkbin when GTK's paintable has a
GL context.

OI's PyGObject exists only for Python 3.9 (library/python/pygobject-39), and
Showtime 48.1 is written for 3.10: eight `match` statements (messenger.py,
window.py, logging/color_log_formatter.py) and `X | None` annotations.
patches/01-python39.patch turns the matches into if/elif/else (all patterns
are literals, dotted constants or `_`) and adds `from __future__ import
annotations` where annotations use `|`.  Packaging traps: the shebang is
`/usr/bin/python3` (PYTHON_SCRIPTS fixes it, else pkgdepend refuses the
file); meson installs the modules with install_data and never byte-compiles
them (a post-install compileall, as the manifest transforms want a .pyc per
.py); install_subdir('logging') also copies gpatch's `*.~1~` backups (left
out of the p5m).  Smoke test on a private Xvfb (proto area, GSK_RENDERER=
cairo): the window comes up and GstPlay plays a VP8 file without a
traceback; the video area stays black there (no GL), so the picture is
for the MacBook test.

## Status (2026-11-19)

Published to oi-local:

| package | version | notes |
|---|---|---|
| library/audio/gstreamer | 1.28.9-2026.0.0.1 | -D_REENTRANT; nm: ___errno only |
| library/audio/gstreamer/plugin/good | 1.28.9-2026.0.0.1 | -D_REENTRANT, 69 plugins |
| library/audio/gstreamer/plugin/bad | 1.28.9-2026.0.0.1 | -D_REENTRANT, va plugin + libgstva (RUNPATH /usr/lib/xorg/amd64 for libdrm) |
| library/audio/gstreamer/plugin/gtk4 | 0.15.4-2026.0.0.0 | gtk4paintablesink (gst-plugins-rs) |
| library/desktop/gnome-video-effects | 0.6.0-2026.0.0.0 | |
| media/cheese | 44.1-2026.0.0.0 | gcc 14: -Wno-error=incompatible-pointer-types, int-conversion |
| library/audio/gstreamer/plugin/ugly | 1.28.9-2026.0.0.1 | -D_REENTRANT; nm: cdio, dvdread ___errno only |
| library/audio/gstreamer/plugin/libav | 1.28.9-2026.0.0.1 | -D_REENTRANT; built against ffmpeg-9 9.0.2-2026.0.0.1 (libavcodec.so.63) |
| media/showtime | 48.1-2026.0.0.0 | Python 3.9 patch; GstPlay from plugin/bad installed separately |
| userland-incorporation (apple) | 35449.2 | gstreamer, plugin/good and mesa 26.2.7 locks at .1 |

- The publish also republished OI's renamed gstreamer1 packages (1.24.11),
  as their manifests carry them.
- Cheese needs camerabin from plugin/bad at run time.  pkglint forbids a
  dependency on an encumbered package, so plugin/bad is installed separately.
- oi-local's userland-incorporation 35449.1 locks gstreamer and plugin/good
  at 2026.0.0.0, so pkg update keeps OI's.  35449.2 (APPLE_REV 2, published
  on the user's yes) moves those locks to .1, and x11/library/mesa 26.2.7
  too.  The MacBook runs OI's official incorporation (35473), so it does not
  use 35449.x: it unlocks gstreamer and plugin/good with the version-lock
  facets instead.
- Build dependencies installed on the VM (user's yes): ffmpeg-9 9.0.2 .1
  (Radeon/VA-API session's repository), liba52, libcdio,
  blueprint-compiler 0.16.0.
- Rebuild trap: an oi-sync after a build makes gmake re-unpack (Makefile
  newer than .unpacked).  The meson+cargo build of gst-plugins-rs re-runs
  cargo on every gmake.
- [ ] MacBook tests: v4l2src via GStreamer, va decode (system memory and
  DMABuf), Cheese, Showtime
- [ ] oi-userland PR texts (notes/gstreamer-oi-userland-pr.md): fill in the
  test results
