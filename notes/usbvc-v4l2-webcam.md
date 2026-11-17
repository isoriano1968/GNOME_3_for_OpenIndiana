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
(OI, gcc 14, -m64): of 85 sizes, offsets and values, only the 5 for
`v4l2_buffer` differ; the rest is identical, including `v4l2_ext_control`
(20 bytes, packed) and `v4l2_ext_controls` (32 bytes) since `13f276d3`.
The one difference is old:
**`struct v4l2_buffer` has illumos' own field order** (88 bytes on Linux,
80 on illumos). It stays, because changing it would break programs already
built against usbvc; Chromium is built from source and uses the field
names, so it is unaffected. The ioctl numbers are illumos-encoded
(`<sys/ioccom.h>`, 8-bit size field), as before: binaries are not
interchangeable with Linux, sources are.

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
- Not done: a full nightly, `git pbchk`, and **any run with a camera**.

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

1. Build `usbvc` from the branch with `kbuild-usbvc.sh` on the OI VM.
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
