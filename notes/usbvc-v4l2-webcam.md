# usbvc(4D): USB webcams for WebRTC in Chromium (2026-11-17)

Goal: the OpenIndiana Chromium port does WebRTC video calls (Teams, Meet,
Jitsi) with a USB UVC webcam on the Macs. Chromium's camera code is the
Linux V4L2 code (`media/capture/video/linux`); on illumos it talks to
`usbvc(4D)`. The FaceTime HD cameras of the late-2013 iMacs are PCIe
(Broadcom 1570), not UVC: out of scope here.

## Where it is

- illumos-gate branch **`usbvc-v4l2`** on master `4a582239`, in the
  worktree `~/src/illumos-usbvc` on the OI VM (worktree of
  `~/src/illumos-audiohd`):
  - `b676f0ef` `NNNNN usbvc: frame size/interval enumeration, frame based
    formats, poll(2)` (6 files, +820/-94)
  - `13f276d3` `NNNNN sys/videodev2.h: v4l2_ext_control(s) as in Linux
    V4L2` (asked for by the Chromium compile check: Chromium assigns
    `ctrl.value` and needs the anonymous union)
  - `3cd95048` `NNNNN usbvc: isoc requests over 64k fail on xhci; no
    sequence numbers or timestamps` (from the first camera test, below)
  - `7b95a40f` `NNNNN sys/videodev2.h: struct v4l2_buffer as in Linux
    V4L2` (GStreamer's v4l2 plugin, below)
  - `dba23898` `NNNNN usbvc: VIDIOC_ENUMINPUT index at the Linux offset;
    no empty frames` (second camera test, below)
  - `6a5f405a` `NNNNN usbvc: VIDIOC_TRY_FMT; an empty end of frame drops
    no frame` (third camera test, below)
  - `1202d717` `NNNNN usbvc: VIDIOC_CROPCAP; commit the format at every
    stream start` (fourth camera test, below)
- Both commits as patches in `ports/usbvc-v4l2/patches/`.
- `ports/usbvc-v4l2/v4l2test.c`: V4L2 test program (below).
- `ports/usbvc-v4l2/kbuild-usbvc.sh`: out-of-tree module build with the
  gate's kernel flags (the flag set of `ports/bge-57766/Makefile`), against
  the worktree's own `uts` headers; checks that every undefined symbol is
  in unix, genunix or misc/usba.
- `ports/usbvc-v4l2/abicheck.c`: struct sizes/offsets and constants, to
  diff Linux against illumos.

## What usbvc had, what was missing

Already there (since 2008): QUERYCAP, ENUM_FMT, G/S_FMT, REQBUFS,
QUERYBUF, QBUF, DQBUF (mmap), STREAMON/OFF, inputs, 5 processing-unit
controls (brightness, contrast, saturation, hue, gamma), G/S_PARM, read(2).
**MJPEG was already supported** for the usual `VS_FORMAT_MJPEG` descriptor
(pixel format `MJPG`, compressed flag): most USB 2 webcams use that one.

Missing, and needed by Chromium:

1. `VIDIOC_ENUM_FRAMESIZES` / `VIDIOC_ENUM_FRAMEINTERVALS`: Chromium
   builds its list of capture formats from them.
2. **poll(2)**: the cb_ops had `nochpoll`. Chromium's
   `V4L2CaptureDelegate::DoCapture()` polls the fd (3 s timeout) before
   every DQBUF and gives up after repeated timeouts, so capture could not
   have worked even with the enumeration ioctls.
3. UVC frame-based formats (`VS_FORMAT_FRAME_BASED`, UVC 1.1+: MJPEG or
   H.264 with a GUID) were rejected ("format not supported yet").
4. `sys/videodev2.h` was a 2008 V4L2 subset: no frame size/interval
   structs, no `device_caps`, no colour fields in `v4l2_pix_format`, no
   camera-class controls, no events.

## The change

Driver (`usbvc.c`, `usbvc_v4l2.c`, `usbvc.h`, `usbvc_var.h`):

- ENUM_FRAMESIZES: discrete sizes from the frame descriptors of the format
  group (UVC has no stepwise sizes). ENUM_FRAMEINTERVALS: discrete
  intervals, or one stepwise/continuous entry (min, max, step) for frames
  with continuous intervals. Intervals are UVC 100 ns units, returned as
  reduced fractions (400000 -> 1/25, 333333 -> 333333/10000000).
- chpoll(9E): POLLIN/POLLRDNORM when a filled buffer waits (mmap or read
  I/O), POLLHUP|POLLERR after a disconnect; `pollwakeup()` from the isoc
  callback when a frame completes (after dropping usbvc_mutex, which
  chpoll takes); `pollhead_clean()` at detach.
- Frame-based formats: the frame descriptor keeps
  `dwDefaultFrameInterval` at offset 17 and `bFrameIntervalType` at 21
  (MJPEG/uncompressed: 21 and 25); both are now decoded per frame into
  `usbvc_frames_t` at attach, and every user reads them from there.
  Descriptors after a format that are not frame descriptors are skipped.
- GUID table: YUY2, NV12, I420, YV12, UYVY, M420, Y800/Y8, Y16, MJPG, H264.
- QUERYCAP: `device_caps` and `V4L2_CAP_DEVICE_CAPS` (Chromium reads
  device_caps when that bit is set).
- S_FMT returns EINVAL (was EFAULT) for an unknown format; G/S_FMT fill
  the new v4l2_pix_format fields (DEFAULT values).
- Default format at open: first frame with a valid descriptor (it used
  `frames[0].descr` unconditionally).
- usbvc(4D) man page: frame-based formats, poll(2), the two ioctls.

Header `sys/videodev2.h`: frame size/interval enumeration (ioctls 74, 75),
`device_caps`, `V4L2_CAP_EXT_PIX_FORMAT/DEVICE_CAPS`, `v4l2_pix_format`
flags/ycbcr_enc/quantization/xfer_func, colorspace/xfer/ycbcr/quantization
enums, user-class CIDs up to `COLORFX_RGB` (`V4L2_CID_LASTP1` is now
BASE+44 as in Linux), camera-class CIDs, exposure and power-line enums,
control flags, buffer flags (ERROR, timestamp, LAST), events
(`v4l2_event`, subscription, ioctls 89-91), pixel formats Y10/Y12/Y16/Z16,
YVYU/VYUY/NV16/NV61/M420, H264/AVC1/HEVC/VP8/VP9. It now includes
`<sys/types.h>` itself (it did not compile when included first, e.g.
from C++).

### ABI against Linux

`abicheck.c` built against `<linux/videodev2.h>` of Debian 13's
linux-libc-dev 6.12.117 (x86_64, on the P52) and against the new header
(OI, gcc 14, -m64): since `7b95a40f` all 85 sizes, offsets and values
are identical, including `v4l2_ext_control` (20 bytes, packed),
`v4l2_ext_controls` (32 bytes) and `v4l2_buffer` (88 bytes).

`struct v4l2_buffer` had illumos' own field order (80 bytes in both data
models) until `7b95a40f`. It now has the Linux layout (88 bytes LP64, 68
ILP32, `struct timeval` timestamp); usbvc still accepts the ioctls of the
old layout (`VIDIOC_*_OLD` in usbvc_var.h: the size is part of the ioctl
number, so the three layouts have different numbers), so programs built
against the old header keep working. The ioctl numbers are
illumos-encoded (`<sys/ioccom.h>`, 8-bit size field): binaries are not
interchangeable with Linux, sources are.

GStreamer's v4l2 plugin (`sys/v4l2`, gst-plugins-good 1.28.9) always uses
its bundled Linux header `ext/videodev2.h` with `_IOWR` from
`<sys/ioctl.h>` on non-Linux systems. Compiled on OI against that header
and against `<sys/videodev2.h>`, the VIDIOC numbers (35 ioctls) agree for
-m64 since `7b95a40f` except VIDIOC_ENUMSTD (illumos packs
`v4l2_standard` to 4 bytes; usbvc answers EINVAL to every analog standard
ioctl anyway, and GStreamer takes that). Before, QUERYBUF/QBUF/DQBUF
differed. For -m32, G/S/TRY_FMT, ENUMINPUT, ENUMSTD and G_STD differ too
(64-bit fields packed differently): a 32-bit GStreamer would not work;
OI's packages are 64-bit. OI's own gst-plugins-good package
(library/audio/gstreamer/plugin/good 1.28.9) ships
`/usr/lib/amd64/gstreamer-1.0/libgstvideo4linux2.so`, built against the
bundled header: with `7b95a40f` it needs no rebuild.

## Checks done (OI VM, no camera)

- Module built with gcc 10 (primary) and gcc 14 (shadow), gate kernel
  flags, -Werror, release CERRWARN; also with `-Wunused` on: no warnings.
  `ld -r -dy -N misc/usba`, ctfconvert OK; all 86 undefined symbols are in
  unix, genunix or misc/usba of the running kernel.
- cstyle -cpP: no new complaints (3 old continuation-line ones remain in
  usbvc_v4l2.c); hdrchk and copyrightchk clean; mandoc -T lint: no new
  warnings.
- v4l2test: builds with gcc 10 and 14 at -Wall -Wextra -Werror.
  `<sys/videodev2.h>` compiles alone in C++17 and C11 -pedantic.
- Not done: a full nightly, `git pbchk`.

## First camera test (2026-11-18, MacBook Pro 14,3)

Logitech HD Pro Webcam C920 (usbia46d,8e5) behind two USB 2 hubs on
xhci, module from `13f276d3` in a separate BE, v4l2test:

- List: OK. device_caps 0x05000001, YUYV and MJPG, every size up to
  2560x1472, rates as reduced fractions.
- YUYV 160x120 at 5: 4.99 fps, bytesused 38400. MJPG 640x480 at 30:
  17.6 fps over 30 frames (ramp-up in the first second), all frames with
  SOI, picture fine.
- "sequence gaps 29" in both runs: usbvc never set `v4l2_buffer.sequence`
  (nor the timestamp, nor V4L2_BUF_FLAG_ERROR). Fixed in `3cd95048`.
- MJPG 1280x720: VIDIOC_STREAMON EFAULT, kernel log
  `xhci0: failed to allocate DMA memory: -1`. The 720p alternate setting
  has 3 x 1024 byte packets per microframe; usbvc asked for 40 * 3072 =
  120 KiB in one isoc request, and xhci(4D) allocates an isoc request as
  one DMA cookie (sgllen 1, count_max and seg 64k, xhci_dma.c), so the
  allocation cannot succeed. Fixed in `3cd95048`: requests are at most 64k
  (21 packets of 3072) and at most usb_get_max_pkts_per_isoc_request().
  Confirmed by the second test.
  The stock driver's read(2) EFAULT is most likely the same failure
  (read(2) starts the same isoc polling with the default format).
- GStreamer v4l2src hung in PAUSED: its plugin used the Linux
  v4l2_buffer layout (above). Fixed by `7b95a40f`; not retested yet.

## v4l2test

On OpenIndiana, against the branch's header:

    mkdir -p inc/sys && cp GATE/usr/src/uts/common/sys/videodev2.h inc/sys/
    gcc -m64 -O2 -Wall -Iinc -o v4l2test v4l2test.c

- `v4l2test [-d /dev/video0]`: QUERYCAP (device_caps), every format with
  every size and its rates, G_FMT, G_PARM, the controls, and whether
  QUERYCTRL with NEXT_CTRL works.
- `v4l2test -n 300 -f MJPG -s 1280x720 -r 30 -o /tmp/cam.mjpg`: S_FMT,
  S_PARM, 4 mmap buffers, STREAMON, then poll(2) + DQBUF + QBUF for each
  frame the way Chromium does; prints the frame rate, bytesused range,
  error flags, sequence gaps and (MJPEG) frames without a JPEG SOI marker.
  `ffplay -f mjpeg /tmp/cam.mjpg` shows the result; YUYV:
  `ffplay -f rawvideo -pixel_format yuyv422 -video_size 640x480 FILE`.

## Hardware test plan (needs the user)

Needs a USB UVC webcam (any USB 2 one; ideally one with MJPEG 720p30) on a
Mac (or on the OI VM through VirtualBox USB passthrough, which changes the
VM's USB settings: ask first). Loading a test kernel module only on the
user's yes, one machine at a time:

1. Build `usbvc` from the branch with `kbuild-usbvc.sh` on the OI VM
   (at `7b95a40f`: gcc 10 sha256 `7dc4fb70...`).
2. On the test system, in a new boot environment (beadm create, mount),
   install it as `/kernel/drv/amd64/usbvc` there, update its boot archive,
   boot that BE. (A module swap with modunload/modload also works when no
   camera is open, but the BE keeps the installed system untouched.)
3. Plug the camera: `ls -l /dev/video*`, `v4l2test` (list), then
   `v4l2test -n 300 -f MJPG -s 1280x720 -r 30 -o FILE` and the same for
   YUYV 640x480; look at the file.
4. Unplug during streaming: v4l2test must see POLLHUP, no panic.
5. Then the Chromium port with V4L2 enabled (below), on
   `https://webrtc.github.io/samples/src/content/getusermedia/resolution/`
   and a Jitsi test call.

## Second camera test (2026-11-18, same MacBook, module at `7b95a40f`)

- MJPG 1280x720 at 30: 300 frames in 10.00 s (29.91 fps), first frame
  after 0.03 s, bytesused 85632..397408, no errors, no sequence gaps, all
  with SOI, no xhci message. YUYV 640x480 at 30: 23.04 fps (auto
  exposure in room light), no gaps, no errors.
- read(2) (`dd bs=1843200 count=5`): no error, but 0 bytes, i.e. end of
  file. The decoder completed a buffer on an end-of-frame packet that
  carried no data (a header-only packet with a new FID passes the
  first-packet check). Since `dba23898` such a packet keeps the buffer;
  read(2) blocks until a frame with data is there.
- GStreamer: `VIDIOC_ENUMINPUT` returned 0 for every index, 575,181 calls
  in 15 s. `struct v4l2_input` had name before index (illumos), Linux has
  index first; same size (80), so the ioctl number matched and the
  driver read the index out of the zeroed name. Fixed in `dba23898`
  (Linux layout; ILP32 76 bytes accepted too). A member-by-member
  comparison of every struct the driver's ioctls use (109 members, -m64)
  against GStreamer's bundled header now differs only in the unimplemented
  `v4l2_standard`. Old programs that use ENUMINPUT with the old header
  layout cannot be told apart (same size): none known on OI.

## Third camera test (2026-11-18, module at `dba23898`)

- GStreamer passed ENUMINPUT, then stopped: `Call to TRY_FMT failed for
  MJPG @ 1280x720: Inappropriate ioctl for device`. Of the ioctls
  gst-plugins-good 1.28.9 uses, usbvc lacks TRY_FMT, G/S_SELECTION,
  CROPCAP, G/S_CROP, QUERYMENU, G_TUNER, G_FREQUENCY, S_EXT_CTRLS,
  EXPBUF, CREATE_BUFS, SUBSCRIBE_EVENT/DQEVENT; GStreamer takes ENOTTY
  for all of them except TRY_FMT in its caps negotiation
  (gst_v4l2_object_set_format_full, try_only). TRY_FMT added in
  `6a5f405a`: no camera request, nearest size, sizeimage from the frame
  descriptor.
- read(2) still 0 bytes, without blocking (0.55 s): not explained by
  the source; a DTrace of usbvc_read/strategy/read_buf/buf_complete is
  asked for.
- MJPG 720p: 24.28 fps (evening light; the C920 lengthens exposure with
  auto exposure priority), 4 frames with V4L2_BUF_FLAG_ERROR (the UVC
  header error bit, reported since `dba23898`). An empty end of frame
  with the next frame's FID made the decoder drop that next frame:
  fixed in `6a5f405a`.

## Fourth camera test (2026-11-18, module at `6a5f405a`)

- MJPG 720p at 30: 29.92 fps in the same evening light as the 24 fps run
  (the FID fix of `6a5f405a`), no gaps, 1 frame with the error flag.
- GStreamer: past TRY_FMT, then "Failed to get number 2 in pixelformat
  enumeration (25 - ENOTTY)". usbvc's ENUM_FMT returns EINVAL past the
  last format (GStreamer takes EINVAL as the end), so the ENOTTY comes
  from elsewhere: truss of the ioctl asked for.
- read(2): blocks now, but no buffer ever completes (DTrace: no
  usbvc_buf_complete, strategy or read_buf). Before `dba23898` it
  returned 0 bytes: so in read mode only header-only end-of-frame packets
  completed buffers, every data packet was rejected. A DTrace of the
  decoder's decisions is asked for.
- Results: truss showed ENUM_FMT ending with EINVAL, then CROPCAP
  (ENOTTY), which replaced errno before v4l2src looked at it. DTrace in
  read mode: usbvc_isoc_cb 1666 times in 5 s, usbvc_decode_stream_header
  never: every packet had length 0, the camera streamed no data. read(2)
  had relied on the commit made at attach (no S_FMT), and the camera had
  been idle or suspended since. Both fixed in `1202d717`: VIDIOC_CROPCAP
  (the frame, aspect 1/1), and a commit before the alternate setting at
  every isoc pipe open (as usbvc's resume path and Linux uvcvideo).

## Fifth camera test (2026-11-18, module at `1202d717`)

- MJPG 720p at 30: 29.92 fps, no errors, no gaps.
- GStreamer: the driver now answers as it should (ENUM_FMT ends with
  EINVAL, CROPCAP 0, TRY_FMT 0), and v4l2src still reports ENOTTY. The
  cause is OI's GStreamer build: libgstvideo4linux2.so (plugin/good
  1.28.9) references the global `errno` (nm -u: errno), not
  `___errno()`, so its streaming thread reads another thread's errno.
  `<errno.h>` gives the per-thread errno only with _REENTRANT, _TS_ERRNO
  or _POSIX_C_SOURCE >= 199506. On the OI VM libgstreamer-1.0,
  libgstnet-1.0, libgstcheck-1.0 and libgstcoreelements.so have the same
  global `errno`; the gst-plugins-base libraries and plugins do not.
  Needs gstreamer and gst-plugins-good rebuilt with -D_REENTRANT (oi-local
  and an oi-userland fix); not a usbvc matter.
- read(2): 0 bytes again after 0.55 s. physio (vm_subr.c
  default_physio) always calls strategy, so a done buffer is there and
  the copy is 0 bytes: DTrace of buf_complete/strategy/read_buf asked for.
- Then: read(2) works with `1202d717` (= package .2). Three dd runs of 5
  reads: 586176, 624480, 584544 bytes, about 125 KB per frame, 0.75 s
  each. DTrace: every completed read buffer is USBVC_BUF_DONE (4), and
  the sequence numbers are right (the probe printed the value from the
  buffer's previous use). The one 0-byte run was the first open after a
  live module swap; not seen again. If it comes back after a fresh
  attach, trace it with the same DTrace.

## Package

`ports/usbvc-v4l2`: Makefile as `ports/audiohd-apple` (pristine
illumos-gate snapshot of the OS build, 586678ac for 23395, + patches/0001-0005,
out-of-tree build against the installed headers; `gmake check publish`).
Package `driver/graphics/usbvc` in oi-local (`~/oi-local-repo` on the VM):
`pkg://oi-local/driver/graphics/usbvc@0.5.11,5.11-2026.0.0.23395.1:20261118T162626Z`
(patches 0001-0004, the state the second MacBook test passed with;
published 2026-11-18) and
`pkg://oi-local/driver/graphics/usbvc@0.5.11,5.11-2026.0.0.23395.2:20261118T170207Z`
(0001-0007, published 2026-11-18; read(2) still open). With .2 GStreamer's
v4l2src streams on the MacBook (2026-11-19: MJPEG 720p, YUY2 640x480);
its ENUMINPUT loop there was the .1 module still loaded, not a driver bug.
`pkg://oi-local/driver/graphics/usbvc@0.5.11,5.11-2026.0.0.23395.3:20261119T050520Z`
(+ 0008, published 2026-11-19): frame intervals as Linux's simplest
fractions (1/30, not 333333/10000000, which made caps with 30/1 fail to
negotiate), and DQBUF clears DONE as well as QUEUED (GStreamer's IS_QUEUED
tests both). Tested on the MacBook: 30/1 negotiates, probed rates
30/1 24/1 20/1 15/1 10/1 15/2 5/1, no "pretends queued"; steady state at
05:15 in a dark room 15.1 fps (720p MJPEG) and 17.0 fps (1080p).
`pkg://oi-local/driver/graphics/usbvc@0.5.11,5.11-2026.0.0.23395.4:20261119T052431Z`
(+ 0009, published 2026-11-19): usbvc had only five processing unit
controls, found only by probing IDs, and no camera terminal controls.  The
C920 halves its rate in low light with auto exposure priority on, and Linux
users turn it off.  Now: a table sorted by control ID with Linux's names
(white balance auto/temperature, gain, power line frequency, sharpness,
backlight compensation; auto exposure menu, exposure time absolute,
"Exposure, Dynamic Framerate" = CT_AE_PRIORITY, focus absolute and auto),
V4L2_CTRL_FLAG_NEXT_CTRL (GStreamer finds camera class controls only that
way), VIDIOC_QUERYMENU, 1/2/4 byte values.  The old bit test for
bmControls bits 8-15 shifted by the full bit number.  GStreamer:
`v4l2src extra-controls="c,exposure_dynamic_framerate=0"`.  Tested on the
MacBook (dark room, 720p MJPEG 30/1, 300 frames): NEXT_CTRL enumeration
works, exposure_dynamic_framerate=0 gives 24.0 fps, =1 20.7 fps (.3: 15.1),
power_line_frequency=1 accepted, nothing in dmesg.  Wrong: v4l2ctl
(ports/usbvc-v4l2/v4l2ctl.c, lists and sets controls with read-back) found
no control at all with .4 loaded; DTrace showed usbvc_v4l2_find_entity
failing for all 16.  GStreamer had fallen back to probing IDs and applied
nothing; the fps differences were lighting.  Cause, an illumos bug:
usbvc_parse_ctrl_if() and usbvc_parse_stream_header() passed the cvs array
start to usbvc_chk_descr_len(), so every length check measured the VC
header (13 bytes on the C920): the camera terminal (needs 15) and the
processing unit (header byte 7 = dwClockFrequency low byte 0x80 taken as
bControlSize) were never parsed, and no control ever worked on stock usbvc,
brightness included.
`pkg://oi-local/driver/graphics/usbvc@0.5.11,5.11-2026.0.0.23395.5:20261119T060439Z`
(+ 0010): the checks use the descriptor at hand.  Passed on the MacBook
(2026-11-19, dark room): v4l2ctl lists 15 controls (C920: power line
frequency menu 50/60 Hz, default 60; auto exposure menu manual/aperture
priority only, default aperture priority; exposure time 3-2047, default
250; focus 0-250 step 5); manual 25 ms gives 30.02 fps and aperture
priority with exposure_dynamic_framerate=0 30.01 fps (v4l2test, 720p MJPEG,
300 frames), all read-backs right.  The C920 powers up with dynamic
framerate on, so applications get 15 fps in the dark unless they turn it
off; usbvc keeps the camera's default, as Linux does.  Worth an illumos
issue later (the descriptor bug).  Left: the still image
checks in usbvc_parse_color_still() have the same mistake plus an item
count used as an offset.  v4l2test with the camera's own settings: 15.0 and
17.2 fps in the dark, 1 error-flagged frame in 300, no sequence gaps (the
camera sends 15 fps with AE priority on).  Decided 2026-11-19 (user): usbvc
keeps the camera's own default (AE priority on, as Linux uvcvideo); no
attach-time override, no .6 for it.  Users who want a steady 30 fps set
exposure_dynamic_framerate=0 (v4l2ctl) or via the app's controls.  Noticed, not changed: usbvc_vc_get/set_ctrl put
only the entity ID in wIndex, not the VC interface number (0 on the C920).
`pkg://oi-local/driver/graphics/usbvc@0.5.11,5.11-2026.0.0.23395.6:20261120T095729Z`
(+ 0011, 2026-11-20) for Teams in Chromium, where the remote video came
but the local camera stayed black (MediaStreamRequestTimedout every
~20 s, 41 capture starts, 6 of ~2000 frames with V4L2_BUF_FLAG_ERROR):
usbvc refused a second open (EBUSY) and Chromium opens every
/dev/video* again to enumerate it at each enumerateDevices(), so the
streaming camera dropped out of the device list.  0011 allows several
opens (power busy from the first open to the last close), marks a frame
broken when an isochronous packet came back with an error (before, the
frame went out as good with data missing), and a FID toggle without end
of frame completes the frame and starts the next with that packet, as
uvcvideo (before: the frame and the whole next one were dropped).
v4l2test got `-2` (a second open + QUERYCAP every 100 frames while
streaming) and EOI (FFD9) checks.  On the MacBook (720p MJPEG, 100
frames): .5 gave "second open while streaming: Device busy" (root cause
confirmed) and one frame with SOI but no EOI; .6 gives 29.99 fps, error
flag 0, no SOI/EOI missing, second open ok.  The C920 pads every MJPEG
frame to a 32-byte boundary after the EOI (6-29 bytes): camera
behaviour, bytesused is right (payload minus header, as uvcvideo), and
decoders stop at the EOI.  Teams in Chromium 150 with .6 (2026-11-20):
works, local video, audio and screen sharing; no MediaStreamRequestTimedout,
no Device busy; Chromium dropped 28 frames flagged broken ("Dequeued v4l2
buffer contains corrupted data"), e.g. lost isoc packets.  Open: why
isoc packets come back with errors that often (xhci side?).
The package is OpenIndiana's files and driver action, the
patched module and man page, incorporate dependency on the OS build. Its
machine code is the same as the kbuild module the MacBook tested (dis
output identical; only CTF and ident differ).

`sys/videodev2.h` is not in it: the file belongs to system/header, and
IPS refuses two packages delivering one path with different contents.
Nothing needs it installed (the driver takes both v4l2_buffer layouts;
GStreamer and Chromium bring their own Linux header). When it is wanted,
it goes into a system/header republish as `ports/system-header-int8` does.

## For the Chromium port (follow-ups, not done here)

- `ports/chromium/illumos-gn.py` and `chromium-illumos-src.py` turn V4L2
  off ("no V4L2 on illumos": a factory without devices, no buffer
  tracker). Turning it on needs a `<linux/videodev2.h>` shim that includes
  `<sys/videodev2.h>`; the illumos ioctl numbers must come from the system
  header, never from a copied Linux UAPI header.
- Device discovery: Chromium scans `/dev/video*`; devfsadm gives each
  usbvc device `/dev/usb/videoN` and the secondary link `/dev/videoN`. usbvc allows one open at a time (EBUSY on a second
  open); Chromium opens the device for enumeration and for capture one
  after the other, which fits.
- Not in usbvc, Chromium copes: VIDIOC_G/S_EXT_CTRLS, QUERYCTRL with
  V4L2_CTRL_FLAG_NEXT_CTRL, camera-terminal controls (exposure, focus,
  zoom, pan/tilt), power-line frequency, events (SUBSCRIBE_EVENT fails,
  Chromium logs it). Only the 5 processing-unit controls exist. Power-line
  frequency (PU control 5) and white balance would be the next useful
  ones. `v4l2_ext_control(s)` match Linux since `13f276d3`, ready for an
  EXT_CTRLS implementation.
- The remaining VIDIOC_* names Chromium uses (DV timings, selection,
  CREATE_BUFS, ...) are only in its `fake_v4l2_impl.cc` test code.

## Old bugs seen in passing (not changed)

- `usbvc_v4l2_match_ctrl()`: for control bits 8..15 it tests
  `bmControls[1] & (1 << bit)` instead of `(1 << (bit - 8))`.
- `usbvc_parse_color_still()`: `usbvc_chk_descr_len(..., cvs_data)` checks
  the first descriptor of the interface, not the still-image descriptor
  it is about to read.
