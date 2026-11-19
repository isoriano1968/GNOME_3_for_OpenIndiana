# Drafts: oi-userland pull requests for GStreamer (for the user's ok)

Nothing is forked, pushed or opened without the user's yes at that moment.
The "tested" sentences describe the planned MacBook tests; fill in what
actually passed before the texts are used.
Changes as in packages/ here (notes/gstreamer-errno.md), against
OpenIndiana/oi-userland master.

## PR 1: gstreamer, gst-plugins-good/bad/ugly, gst-libav: build with -D_REENTRANT

Branch: `gstreamer-reentrant`.  One commit per component:

    gstreamer: build with -D_REENTRANT (per-thread errno)
    gst-plugins-good: build with -D_REENTRANT (per-thread errno)
    gst-plugins-bad: build with -D_REENTRANT (per-thread errno)
    gst-plugins-ugly: build with -D_REENTRANT (per-thread errno)
    gst-libav: build with -D_REENTRANT (per-thread errno)

Each: `CPPFLAGS += -D_REENTRANT` after `include $(WS_MAKE_RULES)/common.mk`,
`COMPONENT_REVISION = 1`.  Manifests unchanged.

Text:

> **gstreamer and plugins: build with -D_REENTRANT so that errno is per thread**
>
> On illumos `<errno.h>` defines `errno` as `(*(___errno()))` only if
> `_REENTRANT`, `_TS_ERRNO` or `_POSIX_C_SOURCE >= 199506L` is defined;
> otherwise it is the global `errno` of libc.  Meson does not add
> `-D_REENTRANT`, so GStreamer 1.28.9 and its plugins read the global errno.
> GStreamer does its I/O on streaming threads, so after a failed call it sees
> the main thread's last error instead of its own.
>
> `nm -u` on the current packages shows `errno` (and no `___errno`) in
> libgstreamer-1.0, libgstnet-1.0, libgstcheck-1.0 and libgstcoreelements,
> in good's adaptivedemux2, isomp4, multifile, oss4, ossaudio, soup and
> video4linux2, in bad's hls, ipcpipeline, resindvd, shm, sndfile,
> closedcaption, curl and festival, in ugly's cdio and dvdread, and in
> gst-libav.  gst-plugins-base is not affected: it is built with
> `$(XPG6MODE)`.
>
> Seen with v4l2src on a USB webcam: the capture loop stopped at an EAGAIN
> it could not see.
>
> With `CPPFLAGS += -D_REENTRANT` every object references `___errno` and no
> longer `errno`.  Built and published locally, tested with v4l2src
> (Logitech C920 on usbvc) and playback.

## PR 2: gst-plugins-bad: VA-API plugin on illumos

Branch: `gst-plugins-bad-va`.  Patch `04-va-illumos.patch` (meson: sunos
takes the Linux DRM path), `-Dva=enabled -Ddrm=enabled -Dudev=disabled`,
manifest lines for libgstva-1.0, the va plugin, its headers, .pc and
GstVa-1.0 typelib/gir; REQUIRED_PACKAGES library/graphics/libva and
x11/library/libdrm.  This depends on libva in oi-userland (not there yet:
packages/library/libva here), so it waits for a libva PR.

Text:

> **gst-plugins-bad: build the VA-API (va) plugin**
>
> gst-plugins-bad builds libgstva and the va plugin only on Linux and
> Windows.  The code needs nothing Linux-specific beyond libva-drm, libdrm
> and the `/dev/dri/renderD*` nodes, which illumos' DRM drivers provide;
> without gudev the plugin scans renderD128 and up.  The patch adds sunos
> to the meson host checks.  Tested with Mesa's radeonsi VA driver
> (Polaris 11): vah264dec and vah265dec decode to glimagesink and
> gtk4paintablesink.
>
> Upstream: (GStreamer merge request, link once opened)

A GStreamer merge request with the same meson change (`host_system in
['linux', 'sunos']` in gst-libs/gst/va and sys/va) can go upstream as well;
only on the user's word.
