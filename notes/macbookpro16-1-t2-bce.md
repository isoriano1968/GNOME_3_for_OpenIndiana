# T2 bridge (BCE) driver for illumos: internal keyboard and trackpad of T2 Macs

Started 2026-11-26 for the MacBookPro16,1. The same driver serves every T2
Mac (2018-2020 MacBook Pro/Air, iMac Pro, Mac mini 2018, Mac Pro 2019).

## Cause: why the internal keyboard is dead on OI

- On T2 Macs, the keyboard, trackpad, Touch Bar, FaceTime camera, ambient
  light sensor and the iBridge network are **not** on the PCH xHCI. They sit
  behind the T2, which offers them to the host through a virtual USB host
  controller (VHCI). That runs over the T2's "Buffer Copy Engine" (BCE),
  PCI 106b:1801, function 1 of the T2 (bus 4 on the 16,1).
- illumos has no driver for 106b:1801. Stage 1 prtconf: `pci106b,1801
  (driver not attached)`. So nothing below it exists: no hub, no keyboard.
- The firmware drives the keyboard itself before the OS (boot picker, loader
  menu), which is why the loader menu works and the OS does not.
- Linux: t2linux `apple-bce` (github.com/t2linux/apple-bce-drv, GPL-2), now
  the staging stack `t2bce_core` + `t2bce_dma` + `t2bce_vhci` (+ audio, ave)
  in linux-t2-patches 1001-Add-t2bce-driver-stack.patch. Stage 0 ran that
  stack (7.3.4-2-t2): bus 7, "BCE VHCI Host Controller", 13 ports.

## What sits behind the VHCI on the 16,1 (stage 0 lsusb, bus 7)

| port | id        | what                          | interfaces |
|------|-----------|-------------------------------|------------|
| 1    | 05ac:8233 | iBridge (CDC NCM network to the T2) | CDC |
| 2    | 05ac:8514 | FaceTime HD camera            | UVC |
| 3    | 05ac:8262 | ambient light sensor          | HID |
| 4    | 05ac:8103 | ?                             | HID |
| 5    | 05ac:0340 | **Apple Internal Keyboard / Trackpad** | if0 HID (vendor), **if1 HID boot keyboard** (ep 0x82, 10 B), **if2 HID boot mouse** (ep 0x83, 64 B), if3/if4 HID (vendor, the multitouch trackpad) |
| 6    | 05ac:8302 | Touch Bar Display             | if0 HID keyboard (fn row), if1 HID, if2 bulk (display) |
| 7    | 05ac:8102 | Touch Bar Backlight           | HID |
| 8    | 05ac:8104 | ?                             | HID |

All high speed, interrupt endpoints with bInterval 1. Interface 1 is a
standard boot keyboard and interface 2 a boot mouse, so illumos's existing
`hid` + `usbkbm`/`usbms` should give a working keyboard and a basic pointer
with no new HID code, once the VHCI works. The multitouch trackpad (if3/4,
Linux hid-magicmouse with the T2 patch 4004) and the Touch Bar (our
ports/appletb) come later.

## The protocol (summary, in our words)

Register windows: BAR 4 = mailbox, BAR 2 = DMA doorbells. MSI, at least 5
vectors: vector 0 = mailbox, vector 4 = DMA completions. DMA mask 37 bits.

1. **Function 0 must be a bus master.** The T2 accepts DMA on function 1
   only while function 0 (106b:2005, "ANS2 NVMe Controller", the internal
   SSD) has bus mastering on. Linux enables fn0's memory space and bus
   master from the BCE driver.
2. **Timestamp.** Mailbox BAR + 0xC000. Start: write -4 to +8, then -1 to
   +0 (cold), -3 on resume. Every ~125-150 ms write the host's raw monotonic
   ns: low 32 bits to +8, high to +0 (staging uses a raw clock that never
   slews, as macOS's mach_absolute_time). Stop: -2 to +8, -1 to +0.
3. **Mailbox.** 64-bit message = type << 58 | value (58 bits). Send: write
   lo, hi, 0, 0 to +0x820..+0x82c. Reply: interrupt on vector 0; count =
   (read +0x108 >> 20) & 0xf; read 4 words from +0x810 per reply. One
   message at a time.
4. **Handshake.** SET_FW_PROTOCOL_VERSION (0xC) with 0x20001; the reply
   must echo type and value.
5. **Command queues.** CQ 0 (32 entries of 0x18-byte completions) and SQ 1
   (32 entries of 0x40-byte commands). Each is registered by mailbox
   REGISTER_COMMAND_CQ (0x8) / _SQ (0x7) whose value is the DMA address of
   a 0x18-byte memcfg {qid u16, el_count u16, vector_or_cq u16, pad,
   addr u64, length u64}; reply type 0xB.
6. **Queues.** Further queues (qid 2..255) are registered through the
   command SQ: REGISTER_MEMORY_QUEUE (0x20) with flags (bit 1 = named,
   bit 0 = host-to-device), qid, el_count, cq, name (≤ 0x20 bytes), addr,
   length. UNREGISTER 0x30, FLUSH 0x40. A data SQ element is 0x20 bytes
   {length, addr, segl_addr, segl_length}; scatter lists are chained pages
   of {count, data_size, next_addr, next_len} + {addr, len} pairs.
   Doorbell: write the new tail (SQ) or head (CQ) index to DMA BAR +
   0x44000 + 4 * qid. Completions {result u64, data_size u64, qid,
   index, status, flags}; flag 0x8000 = pending, cleared by the host.
7. **VHCI.** Message = {cmd u16, status u16, param1 u32, param2 u64}.
   Host message queues (SQ + own CQ each): VHC1HostCommands,
   VHC1HostSystemEvents, VHC1HostIsochronousEvents,
   VHC1HostInterruptEvents, VHC1HostAsynchronousEvents. Firmware event
   queues (device-to-host SQs on one shared CQ, 32 buffers posted):
   VHC1FirmwareCommands, ...SystemEvents, ...IsochronousEvents,
   ...InterruptEvents, ...AsynchronousEvents. Replies carry cmd | 0x8000,
   a cancel is cmd | 0x4000.
   Commands: controller enable (1, param1 0x7100|bus, reply param2 = port
   mask), start (3), disable (2), pause (4); port power on/off (0x10/0x11),
   resume/suspend (0x12/0x13), reset (0x14), disable (0x15), status (0x16:
   bits 2 connect, 4 enable/high speed, 8 reset, 0x60 suspend, 2
   overcurrent, 0x40000 connect change); device create (0x30, by port,
   returns the device id) / destroy (0x31); endpoint create (0x40, type,
   max-active pow2, maxp, burst, interval-1) / destroy (0x41) / set state
   (0x42) / reset (0x44). From the firmware: endpoint request state (0x43),
   transfer request (0x1000), control transfer status (0x1005), port status
   change (0x18).
   Per endpoint: one CQ plus an IN and/or OUT SQ named "VHC1-<dev>-<ep>"
   (ep0 has both). IN: post a TRANSFER_REQUEST on the asynchronous host
   queue plus the buffer on the IN SQ; the completion gives the length.
   OUT: the firmware asks with TRANSFER_REQUEST (param2 = bytes wanted),
   the host posts that much on the OUT SQ. Control: wait for the
   firmware's TRANSFER_REQUEST, send the 8-byte setup on ep0 OUT, then the
   data phase as above; CONTROL_TRANSFER_STATUS ends it.

## illumos design

One new driver, **applebce** (ports/applebce, our own CDDL code, as
applegmux: the register map and the protocol are those the Linux driver
documents; no Linux code is copied):

- Binds `pciex106b,1801`. A USBA host controller driver: a nexus with
  `usba_hubdi_busops`, registered through `usba_hcdi_register()` with
  HCDI_OPS_VERSION 2, like xhci.
- **bce layer** (applebce_bce.c): MSI vectors 0 and 4 (ddi_intr_alloc,
  DDI_INTR_TYPE_MSI, 8; pcplusmp gives multiple MSI), mailbox, timestamp
  (a cyclic on a raw clock, gethrtime-based), command queues, queue
  registry, DMA through ddi_dma (37-bit attr, one cookie per small
  buffer, segment lists for the rest).
- **fn0 bus master**: from attach, find the sibling node at unit address
  `<dev>,0` (pci106b,1800), `pci_config_setup()` on it, set
  PCI_COMM_MAE | PCI_COMM_ME. When an ANS2 storage driver exists it owns
  this; until then applebce does it. *To check on the machine: that
  pci_config_setup works on an unattached sibling node.*
- **vhci layer** (applebce_vhci.c): the message queues, the command
  executor (one outstanding command, timeouts, cancel), the firmware event
  handlers.
- **root hub** (applebce_hub.c): fake hub descriptor with the port count
  from CONTROLLER_ENABLE; GetPortStatus → PORT_STATUS; port power, reset,
  suspend, clear connect change; port change events from the firmware
  feed the root hub interrupt pipe (as xhci_root_hub_psc_callback).
- **devices and endpoints** (applebce_usba.c): `device_init` creates the
  T2 device on the port (DEVICE_CREATE gives the id, as xHCI's address
  device); pipe_open creates the endpoint queues and ENDPOINT_CREATE;
  ctrl/bulk/intr transfers run the state machine above; interrupt IN
  polling re-posts after each completion; isochronous is "not supported"
  for now (only the camera uses it). Pipe reset → ENDPOINT_RESET; pipe
  close → flush, ENDPOINT_DESTROY, unregister.
- **quiesce(9E)**: controller disable, timestamp stop sentinel, as the
  staging driver's shutdown, so fast reboot leaves the T2 quiet.
- No suspend/resume for now (OI on Macs has none).

## Plan

1. Driver: bce layer + handshake + command queues; log the handshake and
   the port mask. (First boot test: "handshake done, N ports".)
2. VHCI + root hub: ports seen by hubd, devices enumerate (prtconf shows
   05ac:0340 and the rest).
3. Control, interrupt and bulk transfers: `hid` binds if1/if2; keyboard
   and pointer work in the console and in X.
4. Package driver/usb/applebce (oi-local), add to the OI-Mac media's
   driver set (the installer's medium too).
5. Later: multitouch trackpad (if3/4), Touch Bar (appletb on the 8302/8102
   devices), camera (isochronous), ambient light, iBridge NCM.

Test: a boot archive with applebce on the OI-Mac stick (as the navi14
stage 2 medium), with the boot logger on OIDATA. The proof is typing on
the internal keyboard.

## Also found in linux-t2-patches (for the Navi 14 work)

- 7004 amd/pm: use the VBIOS-trained UCLK levels on the MacBookPro16,1
  (SMU hang + CATERR reset on our 5500M): ported as our own code before
  stage 2, see navi14-stage-plan.md.
- 7002 (power cap lower bound): already judged not needed (11-20).
- 9001 ACPI: T2 systems need early CPU offlining, only for suspend/resume
  (not used on OI).

## Status

- 2026-11-26: stage 1 driver written (src/applebce.c, applebce_bce.c,
  applebce_vhci.c, Makefile): engine bring-up, the VHCI queues, controller
  enable and start, port power and status, and the T2's events, all
  logged. It builds without warnings in the P52's OI guest (gcc 14), and
  every undefined symbol is in unix or genunix. Not run on hardware yet.
- Test path without sticks: the 16,1 boots the stick's amdgpu entry with
  attach=no. OIDATA/navi14/tests/run.sh (notes/illumos-drm-amdgpu/
  navi14-net-run.sh) joins Wi-Fi with the urtwn dongle (the user writes
  wifi.conf with mk-wifi-conf.sh) and installs the P52's key for jack.
  Then files/applebce-try.sh loads and binds the module over ssh.
- 2026-11-26 evening, first run on the 16,1 (over ssh, Wi-Fi via the
  stick's net script; the Mac at 192.168.0.220 for jack):
  - pcplusmp gives a device at most 2 MSI vectors (apic_multi_msi_max),
    and the T2 folds its message numbers onto them. So every vector runs
    both handlers (mailbox and DMA); no tunable is needed.
  - Handshake, protocol 0x20001; command CQ/SQ registered by mailbox; all
    10 VHCI queues registered through the command queue.
  - The CONTROLLER_ENABLE reply came on VHC1FirmwareSystemEvents, not
    ...FirmwareCommands, so replies are matched on any firmware queue.
    Port mask 0x1ffe: bit n = port n, ports 1-12.
  - After START and PORT_POWER_ON: PORT_STATUS_CHANGE (0x18) events
    (p1 = port, p2 = status). Ports 1-8 report 0x40285 or 0x402f5 (0x4
    connect, 0x40000 connect change; ports 5 = keyboard/trackpad and 8 are
    0x402f5), ports 9-12 report 0xa1 (empty). That is the 8 devices Linux's
    lsusb showed.
- Next: the USBA host controller (root hub, DEVICE_CREATE, ep0 control
  transfers, interrupt IN) so hubd enumerates 05ac:0340 and hid/usbkbm
  bind.
- 2026-12-02: step 2+3 (USBA host controller) reviewed against the
  reference drivers' behaviour and fixed before the first hardware run
  (src/applebce_usba.c, applebce_vhci.c):
  - firmware requests on VHC1FirmwareCommands (ENDPOINT_REQUEST_STATE,
    ENDPOINT_SET_STATE) are answered on VHC1HostSystemEvents with param2
    0; PORT_STATUS_CHANGE and the transfer messages get no answer (the
    first driver answered every T2 message on the host queue of its kind);
  - ENDPOINT_CREATE: the burst field is maxp x (transactions per
    microframe), not the raw mult bits; no SET_STATE after create (a new
    endpoint is active);
  - root hub port power comes from what we switched (the T2's status has
    no power bit); PORT_RESET carries the feature number in param2 as the
    reference does;
  - transfers: IN = TRANSFER_REQUEST on the host async queue, then the
    buffer; OUT in as many parts as the T2 asks for; a control status
    that comes before the setup completion of a no-data request ends it;
  - abort = pause the endpoint, flush its queues, make it active again
    (aborted completions are otherwise ignored); a T2 pause/resume request
    pauses/flushes and later re-posts the IN buffer; endpoint 0 is reset
    (flush, ENDPOINT_RESET, active) after a failed control transfer;
  - applebce_debug (default 1 in this test build): every control transfer,
    every new root port status and the first interrupt IN data go to the
    system log.
  Builds without warnings on oi-x7 (gcc 14, gate 586678ac1b headers);
  every undefined symbol is in the 16,1's own unix/genunix/usba.
- Test on the 16,1 (OI on the internal SSD): files/applebce-test.sh with
  the module in ~/applebce-test/ (sha256 checked). Before loading it writes
  /etc/system.d/applebce-test (exclude: drv/applebce) and updates the boot
  archive, so a hang + reset boots without the driver. The internal SSD
  is the T2's function 0 (nvme on pci106b,1800): a hung T2 takes the root
  disk too, so only the user starts the test. Report in
  ~/applebce-test.log; `sudo sh ~/applebce-test.sh unload` removes it.
  Known gap: a port reset while a device exists on the port (only
  usb_reset_device does that) is logged, not handled as the reference
  does (destroy and recreate the device and its endpoints).
- 2026-12-02 22:08, first hardware run (user): internal keyboard works,
  trackpad gives a basic pointer in X (/dev/mouse); the user made applebce
  permanent. All 8 T2 devices enumerate (prtusb: 8233 iBridge, 8514
  camera -> usbvc, 8262 ALS, 8103, 0340 keyboard/trackpad, 8302/8102
  Touch Bar, 8104).
- Problem: the FaceTime camera's green LED stays on once the camera is
  enumerated; cfgadm disconnect (hubd only deletes the child: DEVICE_
  DESTROY, no port command) leaves it on. Linux gets it off through USB
  autosuspend: uvcvideo's idle device -> port suspend -> the VHCI's
  PORT_SUSPEND, and the T2 powers the camera down.
  illumos's USBA has no autosuspend (usb_set_device_pwrlvl3() is a stub;
  hubd suspends a port only when PM powers a child off, and autopm is
  off on this desktop), so applebce does it itself (applebce_usba.c,
  "Selective suspend"): a device with no pipe open but ep 0 and no
  request for applebce_autosuspend_ms (2000) gets PORT_SUSPEND; the next
  transfer (queued, resumed from the task queue) or pipe open resumes it
  with PORT_RESUME + 20 ms recovery. hubd never sees that suspend (PSS
  only for hubd's own SET_FEATURE(SUSPEND); the T2's suspend bits are
  hidden). A port whose device was removed is suspended too and resumed
  before hubd resets it. Controller/port PM commands get the reference's
  30 s timeout. Tunables applebce_autosuspend (1), _ms (2000).
  Devices with an open interrupt pipe (keyboard, trackpad, Touch Bar fn
  keys) never suspend; the camera (usbvc opens only isoc pipes, for
  streaming), the ALS and other unopened devices do.
- The internal keyboard's LED SET_REPORT (21 09 0201, if 1) stalls, and
  the T2 refuses ENDPOINT_RESET on ep 0 (status 2): a protocol stall now
  only ends the request (the next setup clears it); ep 0 is reset only
  after a timeout.
- Test of a new build while applebce holds the console keyboard: no live
  swap; files/applebce-be-update.sh makes a BE with the new module,
  `beadm activate -t` (next boot only), so a hang + power cycle comes
  back on the old BE; `... keep` after a good boot.
- 2026-12-02, multitouch trackpad (user: only a basic mouse, no tap,
  no two-finger right click or scroll): new driver ports/appletp.
  - Reference (study only): t2linux 4004 hid-magicmouse T2 support. The
    driver takes the boot-mouse interface (if 2, ep 0x83) of 05ac:0340
    (J152F), sends SET_REPORT feature 2 = 02 01 (multitouch), and reads
    input report 2: the 8-byte HID mouse part, a 38-byte header (click at
    byte 31, finger count at 30), 30-byte finger records from byte 46
    (abs X +4, abs Y +6 with Y up, touch_major +18). That is the same
    record layout as the 14,3's SPI trackpad (bcm5974 type 4), so
    appletp takes over atopcase_tpad.c's gesture code (tap, two-finger
    tap/click = right, three-finger tap = middle, two-finger scroll with
    horizontal wheels, thumb strip, jump filter). 16,1 pad: X -7456..7976,
    Y -163..9283, about 96 units/mm both axes, so one divisor
    (appletp_tp_per 40) for X and Y (atopcase scales Y apart).
  - Binding: alias usbif5ac,340.config1.2 (more specific than hid's
    class alias); /dev/appletp/mouse (devfsadm link module), VUID events,
    0666 (Xorg runs as the user under gdm here); Xorg snippet
    60-appletp-trackpad.conf linked by svc:/system/input/appletp-xorg
    only while the device exists (as atopcase-settings). Polled only
    while open, with 1024-byte interrupt transfers.
  - applebce: interrupt IN transfers now take the client's intr_len (the
    T2 ends a transfer at a short packet); before, they were capped at
    wMaxPacketSize (64), which would cut every multitouch frame. hid asks
    for one packet, so the keyboard is unchanged.
  - Test: files/applebce-be-update.sh installs appletp into the test BE
    too when applebce-test/ holds it (add_drv -b, link module, snippet,
    SMF). Not run yet (the camera-LED BE test first).
- 2026-12-02 22:34 BE openindiana-mbp16-bce-e3265861 (user + coordinator):
  multitouch trackpad works (report 2, 76 bytes, one finger). Camera LED
  still on although port 2 is suspended: PORT_SUSPEND does not cut the
  camera's power on this T2. The "all ports resume together" waves were
  driver attaches at boot (22:34:59, 22:35:03: usbvc and hid attaching
  again: string/report descriptors, SET_IDLE, SET_PROTOCOL), not periodic
  and not applebce's.
  Cause: usbvc's attach (usbvc_set_default_stream_fmt) probes AND
  COMMITs the default format (log: 21 01 0100 / a1 81 0100 / 21 01 0200 on
  interface 1). A VS commit makes a UVC camera ready to stream; Linux
  uvcvideo only probes at probe time and commits at stream start, and
  there the LED is off until a program streams. New ports/usbvc-v4l2 patch
  0012: probe only at attach (usbvc commits at every stream start since
  0007 and at S_FMT). Not yet verified on hardware. Also tried live: one
  open/close of /dev/video0 (22:41:20) sends SET_INTERFACE alt 0 to the
  streaming interface; ask the user whether the LED went off then.
- applebce_debug defaults to 0 now; applebce-be-update.sh [base [debug]]
  writes /etc/system.d/applebce-debug for a test boot, and installs a
  patched usbvc from applebce-test/ too.
- 2026-12-02 night, T2 audio: new driver ports/appleaudio (audio(4I)).
  - The T2's audio is PCI function 3, pciex106b,1803 (prtconf names it
    pci106b,1887 = subsystem; ACPI ADIO): BAR 0 4 MB (buffer struct and
    the output rings), BAR 2 512 KB, BAR 4 64 KB (registers at 0xC000:
    version, signature 0x19870423, buffer struct offset in BAR 0).
  - Protocol (from t2linux aaudio, studied only): BCE queues
    "com.apple.BridgeAudio.IntelToARM"/"ARMToIntel" (21 entries, 20
    4-KB messages, one CQ of 0x80); message = tag "Snnn", type, device
    id, message number, status, payload. ALIVE both ways, GET_DEVICE_LIST,
    per device GET_PROPERTY uid/latency/'pft ' format, stream lists; the
    buffer struct gives the output rings in BAR 0; the host gives the mic
    a DMA ring (bytes/packet x 16640) + SET_INPUT_STREAM_ADDRESS_RANGES;
    SET_REMOTE_ACCESS on. START_IO/STOP_IO per device; the T2 sends
    UPDATE_TIMESTAMP commands (answered with their tag) while running.
  - illumos: applebce exports applebce_hold()/rele() and its queue API;
    appleaudio links -N drv/audio -N drv/applebce. One play engine
    (stereo, S24 in the framework) to "Speaker", or "Codec Output" while
    the jack is plugged (property listener on 'jack', chosen at engine
    open); one record engine from "Digital Mic". ae_sync converts each
    fragment into the T2's format (float32 by bit arithmetic, or integer;
    L/R alternating over the speaker channels) in BAR 0, and back from
    the mic ring. Position: host clock from START_IO, then whole
    timestamp periods (measured over three, snapped to a fraction of the
    ring). Soft volume (audio_dev_add_soft_volume).
  - applebce.conf ddi-forceattach=1 (applebce before appleaudio; the
    keyboard as console). Kit ~/t2-test3 on the Mac (everything:
    applebce, appletp, usbvc 0012, appleaudio). Not run yet.
  - Open questions for the first run (logged at boot with "?" lines):
    the streams' formats and channel counts, ring sizes, the timestamp
    period; whether the speakers need an amp/volume property set.
- 2026-12-03 00:20, BE openindiana-mbp16-amdgpu-bce-074db717: speakers
  play (audioplay); no hang. PulseAudio had only auto_null: OI's
  PulseAudio 17 has no module-solaris (module-oss and module-detect
  only). module-oss on /dev/sound/appleaudio:0dsp (rate 48000) works:
  sink macbook_speakers s16le 2ch 48 kHz, its volume goes to the
  framework's soft volume (audioctl: volume 59 after pactl 60%). The
  user's ~/.config/pulse/default.pa now uses it (old copy
  default.pa.before-oss); packaged as /etc/pulse/default.pa.d/
  appleaudio.pa in driver/audio/appleaudio (then drop the user's line).
- Touch Bar blank since autosuspend: an idle T2 port is powered down, the
  Touch Bar backlight device 8102 has no open pipe. Autosuspend is now
  only for applebce_autosuspend_ids (camera 8514, ALS 8262), and the
  removed-device port suspend too.
- 2026-12-03, Touch Bar (T2): the bar stays blank with hid bound to
  8302/8102 although nothing suspends them: the host must set the mode
  (8302) and the backlight (8102), as Linux hid-appletb-kbd/-bl do. The
  8302 has one interface in configuration 1 (the keys AND the mode
  output report), so ports/appletb now binds usbif5ac,8302.config1.0
  instead of hid and is that keyboard itself (appletb_kbd.c: kbtrans,
  DDI_NT_KEYBOARD, linked under conskbd by the dacf ddi_keyboard rule, as
  atopcase), and usbif5ac,8102.config1.0 for the backlight. Report
  layouts come from the descriptors (appletb_report_layout(), unit test
  13/13). T2 display states: on 1, dim 3, off 4 (T1: dim 2). Mode 1 Esc
  and F1-F12; mode 2 (media icons) the T2 still sends F-keys: F10/F11/F12
  become the keyboard page's Mute/Vol-/Vol+ (0x7f/0x81/0x80), F1-F9
  nothing (no keyboard-page usage).
  /dev/appletb/ctl (appletb_io.h, transparent or I_STR ioctls), the same
  on T1 and T2: mode and backlight; appletbctl(8) (set/apply, saves
  mode and dim/off timeouts in /etc/appletb/settings as root via the
  "Mac Input Settings" profile); svc appletb-settings applies the mode at
  boot; appletb-idle (XDG autostart, python + libXss) dims after
  dim-timeout (60 s) and turns off off-timeout (15 s) later, any input on.
  Mac Input 1.0-2026.0.0.3: "Touch Bar" section (mode, dim, off).
- appleaudio 23395.1 published to oi-local with
  /etc/pulse/default.pa.d/appleaudio.pa (no trailing .fail, so a user
  default.pa loading the same module still starts).
- Kit ~/t2-test6: applebce d79d9dfc, appleaudio 90f9da0e (= package),
  appletp, usbvc, appletb aec36f0a + tools, mac-input.
- 2026-12-03 BE ...-amdgpu-tb-aec36f0a: Touch Bar shows Esc/F1-F12
  (appletb0: mode on if0 report 2; appletb1: display on if0 report 1).
  GNOME login failed: pulseaudio stuck in the kernel (pstack hung), power
  cycle. appleaudio 90f9da0e (package) and d5f4bf59 have identical code
  (objdump -d diff empty: only build paths differ), so the binary is not
  the cause; appleaudio has no wait without a time limit (2 s per
  message, fail-fast when the T2 is silent; the framework's own waits are
  interruptible), and a hung pstack points at a disk that stopped (the T2
  = the SSD), as the first hang. Intermittent so far, both times when
  PulseAudio starts the speaker + mic at login. Next run with
  files/t2-watch.sh on the P52: it now records every 15 s the kernel
  stacks in appleaudio/applebce/appletb and of pulseaudio.
  appletb: settings from /dev/appletb/ctl are now applied by a task, not
  in the STREAMS service procedure (no USB waits there).
  applebce-be-update.sh: BE name = base without -bce-/-tb- suffixes,
  then -tb-<appletb> (or -bce-<applebce>), never an existing name.
  Kit ~/t2-test7: only appletb 64195e46 (+ tools, agent, mac-input) on
  the d79d9dfc BE; appleaudio stays d5f4bf59.
- 2026-12-03 08:20, BE ...-tb-64195e46: the T2's USB host (VHCI) stopped
  answering during fullscreen VLC (no input): first sign the idle agent's
  dim SET_REPORT to 8102 ep0 ("timeout in state 2" = setup posted, never
  completed), then every command (0x42, 0x44) without reply; keyboard,
  trackpad and Touch Bar dead, system and disk fine. The 01:40 login
  hang began with "VHCI command 0x13 (PORT_SUSPEND): no reply" right after
  appleaudio opened Speaker + Mic. Our request is what Linux
  hid-appletb-bl sends (feature report 0xff12:0x21 with aux 0x20 = 1, on
  1 / dim 3 / off 4, class SET_REPORT to the interface, length from the
  descriptor) and the same request (on) worked at attach: the VHCI was
  most likely wedged already. Both times the host was busy (login, video);
  the T2 counts on the timestamp written every 125 ms, which ran from a
  DDI_IPL_0 periodic (a kernel thread). Changes (applebce 591e2c34):
  - the timestamp tick at DDI_IPL_1 (soft interrupt), lock-free;
    bce_ts_late counts ticks more than 500 ms apart (shown in the wedge
    message, to confirm or drop this theory);
  - 3 commands in a row without reply: the VHCI counts as wedged and
    commands fail at once until the T2 sends anything (no more seconds
    of waiting in hubd, clients, the task queue);
  - autosuspend off by default (no LED gain, and a port command was the
    first failure at 01:40).
  Recovery of a wedged VHCI without a reboot: none known; the reference
  drivers have no reset path but the T2 itself (which takes the SSD).
- 2026-12-03 afternoon: all four T2 failures (01:40, 08:20, 12:40 Mac
  reset by the T2 watchdog, 12:50 Touch Bar keys in media mode) with
  appletb loaded; 6+ h without it. bce_ts_late 0. Review against Linux
  hid-appletb-kbd/-bl + usbhid:
  - Linux keeps both HID devices open, so usbhid polls their interrupt
    IN endpoints all the time; appletb polled 8302 but never 8102 (the
    backlight device): with the bar active, reports the T2 may queue
    there were never read. appletb now polls 8102's interrupt IN too
    (data dropped, first reports logged).
  - usbhid sends OUTPUT reports on the interface's interrupt OUT
    endpoint when there is one (feature reports by SET_REPORT); appletb
    used SET_REPORT for the mode (an output report). Now the same rule
    (the log says which path each interface uses).
  - Interrupt IN sizes: appletb asks wMaxPacketSize on 8302 (as hid);
    the 1024-byte transfers are appletp's on 0340 ep 0x83 only, which ran
    the 6 h without failure.
  - Requests: mode and display at attach, then only on a settings change
    (the idle agent: on change only; appletbctl apply once at boot), now
    also on Fn press/release.
  - The 8102 display request equals Linux's (feature 0xff12:0x21 + aux
    0x20 = 1, on 1/dim 3/off 4).
  Caps Lock LED: hid/usbkbm sends the boot-protocol LED byte alone
  (21 09 0201 wIndex 1, 1 byte), the T2 keyboard runs report protocol
  with report ids and stalls it. appletb now also binds the internal
  keyboard interface (usbif5ac,340.config1.1) as its keyboard: LED output
  report {id, bits} from the descriptor (interrupt OUT if any), Fn
  (byte after the six keys) switches the Touch Bar between F-keys and
  media keys while held (appletb_fntoggle), Fn+Backspace/Return/arrows =
  Delete/Insert/Home/End/PgUp/PgDn (appletb_fn_layer). appletb 1e785a9e.
  Speaker loudness: the framework soft volume made PulseAudio's
  module-oss attenuate twice (its cubic volume mapped onto the soft
  mixer's own curve); appleaudio b1452684 has no soft volume by default
  (appleaudio_softvol), so PulseAudio uses its software volume as on
  Linux; samples are full scale (S24 to float /2^23, L/R over the 6
  speaker channels). Linux aaudio sets no T2-side gain property.
- 2026-12-03, camera LED on Ubuntu (user watching): runtime-suspended:
  off; forced awake with uvcvideo bound, no stream: off; streaming: on.
  So the LED follows streaming only. On OI it is on from enumeration
  on, with 0012 (no commit) and with the port suspended. uvcvideo selects
  alternate setting 0 on the streaming interface at probe, before any
  video request; usbvc never did at attach (only at close). usbvc-v4l2
  patch 0013: SET_INTERFACE alt 0 at attach before the probe (usbvc
  71c5676a with 0001-0013). The BE script's "nousbvc" option excludes
  usbvc in the test BE, to see whether the LED is usbvc's doing at all.
- 2026-12-03, disable while typing (user request): applebce records the
  time of the last key press (applebce_last_keypress) from the interrupt
  IN reports of every HID boot-keyboard endpoint it serves (found in the
  raw configuration descriptor: class 3 protocol 1), whoever owns the
  keyboard (hid+usbkbm or appletb); a report counts when a key other than
  the modifiers 0xe0-0xe7 is down. appletp (now -N drv/applebce) gives no
  motion, scrolling or taps for appletp_tp_dwt_ms (500) after it, and for
  a touch that began in that time until all fingers are up; the pad's
  click always counts. /dev/appletp/ctl + appletpctl(8) with
  atopcasectl's keys (+ dwt), saved in /etc/appletp/settings, applied by
  svc appletp-xorg at boot; Mac Input's trackpad section serves appletp
  (atopcase or appletp) with a "Disable while typing" switch.
  applebce 11faf069, appletp e401e6cb. In both kits (camera kit: no
  appletb needed).
- 2026-12-03 BE ...-bce-11faf069: camera LED stays off (usbvc 0013
  confirmed); 4K video with sound fine, 0 T2 errors, 0 late ticks. Fixes:
  appletpctl/appletbctl read with O_RDONLY (ctl 0644: the user's Mac
  Input could not read it); appletp SET needs sys_devices privilege
  (pfexec through the Mac Input Settings profile). palm: the atopcase
  thresholds are wrong for the 16,1 (palm=1 = width 1 stopped every
  touch); appletp palm stays 0 by default, 1 now means "on with
  appletp_tp_palm_major" (2000, NOT calibrated) and Mac Input offers no
  palm setting for appletp until it is; appletp_palm_log=N logs the next
  N touches (contacts, widest touch_major, start position, duration,
  travel) to calibrate fingers/thumbs/palms. Mac Input 1.0-2026.0.0.4
  published to oi-local (the depot needs a refresh: svcadm refresh
  svc:/application/pkg/server:oi-local, as root). Kit ~/t2-tp2:
  applebce 11faf069, appletp 0a039701 + appletpctl, mac-input.
- 2026-12-03, Caps Lock LED without appletb: the bug is usbkbm's
  (illumos): usbkbm_streams_setled() sends SET_REPORT(output, keyid)
  with the single LED byte also when the keyboard uses report ids; HID
  1.11 7.2.2 (and Linux usbhid) send { id, leds }. The T2 keyboard
  stalls the single byte. New port ports/usbkbm-ledid, patch 0001: with a
  report id, { id, leds } (2 bytes); without, the byte as before (usbkbm
  36cdf4d7 for 23395; replaces /kernel/strmod/amd64/usbkbm of
  driver/usb, so a package needs the same overlay method as usbvc).
  The BE script installs it (name suffix -kbm-<hash>).
- 2026-12-03 afternoon, T2 crashes = appleaudio loaded (13:21: no appletb,
  only appleaudio; 4K video without appleaudio: no failure). Review of
  appleaudio against aaudio (protocol description) and fixes
  (appleaudio d6ed0cc3):
  1. Input rings: aaudio gives EVERY device with an input stream a host
     ring and SET_INPUT_STREAM_ADDRESS_RANGES (Speaker, the codec, the
     loopback, not only the mic); we gave only the Digital Mic one. A
     speaker amp's sense input (or the loopback) without a ring while
     the speakers play is the strongest candidate for a bridgeOS fault
     when audio runs. Now every device with an input stream (any format)
     gets bytes/packet x 16640, as the reference.
  2. Auto-detach: an idle driver (PulseAudio closes the device after 5 s
     idle) can be detached by the module reaper under memory pressure
     (video): appleaudio's detach unregistered its BCE queues and left
     the T2 a pointer to freed host memory (the mic ring); the next open
     attached again. ddi-no-autodetach=1 in appleaudio.conf and
     applebce.conf (appletp.conf too); detach now stops running devices
     and withdraws every input ring (bs entries 0 +
     SET_INPUT_STREAM_ADDRESS_RANGES) before freeing; attach/detach are
     logged.
  3. BAR 0 mapped strictly ordered/uncached (the reference: pci_iomap,
     PCM ring as noncached iomem) instead of write-combining.
  4. Trace: every message to/from the T2 with its time in msgbuf
     ("tx/rx tag type msg dev", each 64th timestamp), for the watcher.
  5. No soft volume (PulseAudio's own, as Linux).
  Checked and equal to aaudio: buffer struct layout (offsets verified),
  output ring writes stay within the ring (frame = bytes/frame, all
  channels), timestamp answers (type 2, msg 34, the T2's tag, device 0)
  for every timestamp also when stopped, START/STOP per device,
  remote access on/off, ALIVE/BOOT, jack listener, queue sizes (20 x 4
  KB, CQ 0x80), BCE command serialisation with the VHCI.
  Kit ~/t2-aud: applebce 11faf069 + applebce.conf (no-autodetach),
  appleaudio d6ed0cc3 + .conf + PulseAudio snippet; the script lifts the
  base's appleaudio exclusion in the test BE (name -aud-<hash>).

## 2026-12-03 audio crash: mic START_IO alone (appleaudio c1cd5a7e)

Captured with aud-d6ed0cc3 at 14:34: STOP_IO Speaker (39) and STOP_IO
Digital Mic (21) both answered, then START_IO for the mic alone at about
14:34:52 got no reply, and the T2 was gone.  Every earlier cycle started the
speaker first and then the mic, and worked.  The user's trigger was a
switch between two browser videos (stop, then start within about 1 s).

Fixes in c1cd5a7e:
- `appleaudio_record=0` (default): no capture engine, so the mic is never
  started.  With 1, the mic is refused unless the speaker runs.
- `appleaudio_restart_ms=500`: at least 500 ms from a device's STOP_IO
  reply to its next START_IO.
- The input rings are now below 4 GB (32-bit DMA attributes, as the
  reference uses the default DMA mask).  This machine has 64 GB.
- The trace stays on (`appleaudio_trace=1`); no soft volume.

Reproducer: files/t2-aud-restart-test.sh (audioplay, then paplay, with gaps
of 1/0.5/0.2/0 s), run with t2-watch.sh, only after the reboot into the kit.

## 2026-12-03 evening: BE openindiana-mbp16-23512-2 (packages only, not activated)

Clone of openindiana-mbp16-23512 (osnet 23512 + userland-incorporation
35693.2, oi-local sticky first), then pkg update + install:
- osnet-apple 23512.3: driver/usb with patch 0017 (usbkbm LED report with its
  report id, was ports/usbkbm-ledid as a hand-copied module), SUNWcs with
  0016 (installboot -n in the BE: 2 ESPs, slice 2 = p3, nearest the pool).
- applebce 23512.2 (= 11faf069 sources, + applebce.conf), appletp 23512.2
  (= 0a039701 sources, appletpctl, + appletp.conf), appleaudio 23512.2
  (= c1cd5a7e sources; .text/.data/.rodata identical, file hash differs by
  include path only; + .conf, default.pa.d/appleaudio.pa), usbvc 23512.2
  (0001-0013).  Built against 23395 headers, applebce/appletp/usbvc give
  exactly the tested hashes 11faf069/0a039701/71c5676a.
- drm/amdgpu 0.0.2.16, amdgpu-kms config, Mac Input .4, showtime .3 with
  gstreamer plugin/bad (oi-local) + plugin/rs (hipster), ioquake3/iortcw
  rev 1, adwaita-icon-theme rev 1 from oi-local (facet
  version-lock.gnome/theme/adwaita-icon-theme=false: the incorporation
  pins OI's 2026.0.0.0).
- appletb stays 23512.2 (aliases 8302/8102 only) and excluded via
  /etc/system.d/appletb-off: today's appletb sources also alias the
  internal keyboard (340.config1.1), which an excluded appletb would take
  away from hid.
- Removed from the clone: hand-added appleaudio (rem_drv -b, module, conf),
  hand applebce.conf, dnd cursor links, applebce-/appleaudio-debug.
  Config: appletb-off, /etc/appletb/settings (mode=media), /etc/appletp/
  settings (speed=8 palm=0 dwt=1), 90-keyboard-layout.conf; resolv.conf,
  wifi-join, dconf, gdm (enabled) already equal.

## 2026-12-03 night: audio latency/crackle, dwt like libinput (23512.3 / osnet-apple 23512.5)

User report on openindiana-mbp16-23512-2: game sounds late (pactl: module-oss
Latency 385 ms, configured 340 ms, buffer_size 65280, fragment_size 1920),
crackles with video + YouTube + game playing together (CPU idle, no
underruns in the engine kstats); trackpad turning in Quake lagged until
dwt=0.

Latency, cause: the audio framework, not the driver.  The OSS stream buffer
is sized only in auimpl_format_setup() (engine or format set up); OSS
open sets 16-bit/48 kHz/stereo first and its hints after, and module-oss
asks for exactly that format, so SNDCTL_DSP_SETFRAGMENT is never applied
and every OSS stream keeps the whole 64 KB = 34 x 10 ms fragments.  PA's
sink latency is that buffer.  Fix: osnet-apple patch 0019 (audio:
auclnt_apply_latency() after SETFRAGMENT/POLICY; SETFRAGMENT's shift by the
whole argument fixed), driver/audio in osnet-apple 23512.5; appleaudio.pa
asks fragments=3 fragment_size=2048 (3 x 10 ms).  The T2 side cannot give
smaller periods: it sends one UPDATE_TIMESTAMP per ring (16640 frames,
347 ms) and aaudio also has only that (period = one packet, pointer =
host clock since the last timestamp modulo the buffer).

Crackle, likely cause (simulated with the driver's own functions): the old
position re-measured the period every 3 timestamps and re-anchored to the
host clock since START_IO, so a host/T2 clock difference accumulated: at
100 ppm and 20 ms message jitter the count fell 72 ms behind the T2 (past
the 40 ms play-ahead: the T2 reads unwritten frames), at -300 ppm 196 ms
ahead.  New (appleaudio 23512.3): aaudio's pointer (ring start of the last
timestamp + host clock, ring start nearest the clock estimate, no stall on
a late timestamp), late timestamps move the anchor by 1/8 only; simulated
error stays within -9 ms (20 ms jitter, +-300 ppm, 10 min).  Play-ahead
30 ms (appleaudio_playahead_ms), trace off (appleaudio_trace).

dwt (appletp 23512.3 + applebce 23512.3): libinput's tp_keyboard_event /
tp_palm_detect_dwt.  applebce turns keyboard reports into press edges
(ring of 16, with modifiers and the oldest key still held;
applebce_keypress_get()).  appletp: typewriter keys only (no Esc, Tab, Caps,
F-keys, arrows, keypad), not with Ctrl/Alt/Cmd at the first key, not while
another key has been held >= 200 ms (W held + Space/D); 200 ms after a
single key, 500 ms (dwt-ms) during typing; only touches that begin while
typing are ignored, a finger already on the pad keeps moving.  Userland
harness of the real functions: 12/12 cases.

## 2026-12-03 late: appletb 23512.3 + applebce 23512.4 (BE openindiana-mbp16-23512-3-tb3, not activated)

Root cause review of the "appletb crashes" (watch logs t2-watch-tb.log,
t2-watch-591.log, /var/adm/messages):
- 12:40 (BE -bce-591e2c34, appletb 64195e46): at 12:40:41 the Touch Bar sent
  F12/F11 (01 00 00 45 / 44: volume keys in media mode); from 12:41:27 on
  the only stuck thread is appleaudio's aa_send <- aa_eng_start <-
  auimpl_output_callback (START_IO without reply, 11 samples), applebce and
  appletb idle, kernel alive (watcher kept running).  The volume key's
  feedback sound started the speaker (+ mic, PulseAudio module-oss opens
  duplex) = the mic START_IO wedge found at 14:34 and fixed in appleaudio
  c1cd5a7e.  appletb was the trigger, not the faulting request.
- 01:40 began with PORT_SUSPEND without reply right after appleaudio opened
  Speaker + Mic; 13:21 failed without appletb at all.  08:20: the watcher's
  msgbuf shows no appletb/applebce error up to 08:19:27 (the dim SET_REPORT
  timeout was seen only later, on a VHCI that no longer answered).
- What appletb did differently from Linux (fixed): it took the internal
  keyboard (0340 if 1) away from hid; every Fn edge sent two control
  transfers (display to 8102 + mode to 8302) to every instance (Linux:
  the mode only); every settings change re-sent both; a stalled SET_REPORT
  was retried 5 times, each stall costing an ENDPOINT_RESET the T2 refuses
  (0x44 status 2); default mode F-keys (Linux: special keys).
Changes:
- appletb 23512.3: aliases 8302 if 0 and 8102 if 0 (+ T1) only; Fn state
  from applebce through applebce_fn_register() (ddi_modopen drv/applebce
  on T2 attach, so T1 Macs need no applebce); per instance the last sent
  mode/display, only differences go out (Fn edge = one mode request);
  SET_REPORT once, no stall retries; appletb_mode default 2 (media).
- applebce 23512.4: Fn = the byte after the six keys of the boot keyboard
  report of a device whose product string holds "Internal Keyboard"
  (Linux appletb-kbd's match); the registered function runs on change.
- The internal keyboard's Caps Lock LED stays with usbkbm (osnet-apple
  0017); the old Fn+arrows layer of appletb 1e785a9e is gone with the
  keyboard binding.
BE openindiana-mbp16-23512-3-tb3 = 23512-3 + these two packages, without
/etc/system.d/appletb-off (23512-3 and -2 keep it).  appletb e4c0480f...,
applebce 9ebb748e... (sha256 of the package files = oi-x7 build).
Test: P52 `sh t2-watch-aud.sh >> t2-watch-tb3.log` after login; Mac
`sudo beadm activate -t openindiana-mbp16-23512-3-tb3`, reboot; bar shows
media keys; hold Fn -> F1-F12, release -> media; volume keys; 60 s dim,
15 s later off, touch -> on; video with sound; `beadm activate` only if
clean.

## 2026-12-03 22:16: tb3 regression -> applebce 23512.6 + appletb 23512.4 (BE ...-23512-3-tb4)

tb3 log (msgbuf): appletb1 (8102) was auto-detached and re-attached once
(with the idle hid instances), then Touch Bar keys (01 00 00 45), then
"device 8 endpoint 0x0: timeout in state 2" on the dim SET_REPORT 0x301
(feature report 1, 11 bytes = Linux hid-appletb-bl exactly: aux 0x20 = 1,
brightness 0x21 = 3), 0x42 x2 and 0x44 without reply, VHCI marked dead.
The internal keyboard's IN endpoint 0x82 has maxp 10 = id + 8 + Fn byte,
as appletb/applebce assume (Fn edges not yet seen in a log).
Linux vs us: usbhid sends the feature report as a control URB with no
time limit (unlinked only when the next request comes 5 s later); apple-bce
answers the T2's own requests (ENDPOINT_REQUEST_STATE) on a separate
ordered work queue and cancels a URB from the caller's context with
pause/flush/active only, no ENDPOINT_RESET.  We timed the control out
after 5 s and ran the abort (2 x 0x42) and then ENDPOINT_RESET (0x44) in
the single event task queue, the same queue that must answer the T2's
requests: while it blocked in a command, a T2 request waiting for our
answer could not be served, so neither side answered and the whole host
was declared dead.
Fixes: applebce 23512.6 (.5 belongs to the appletbfb work): aborts and
resets run on a second task queue (vh_rtq), the event queue never blocks
on a command; a timeout no longer resets endpoint 0.  appletb 23512.4:
SET_REPORT with a 30 s limit, ddi-no-autodetach (no detach/re-attach
traffic).  Open: why the T2 took > 5 s on that display request.

## 2026-12-03 night: custom Touch Bar (appletbfb + appletb-dock)

User design: OI logo left, then the GNOME dock's apps (favourites, then
running apps; tap = switch to / start), media keys right (brightness -/+,
play/pause, mute, volume -/+); Fn held = Esc, F1-F12.

Linux study (linux 7.2 drivers/gpu/drm/tiny/appletbdrm.c,
hid-multitouch MT_CLS_APPLE_TOUCHBAR, hid-appletb-kbd; tiny-dfr a79f2f4):
- The 8302 has 2 configurations (prtconf usb-num-configs 2). Config 1 =
  one HID interface (keys + mode report); config 2 = that interface, a HID
  digitizer and a class 0x10 interface with bulk IN/OUT (the display).
  tiny-dfr's udev rule writes bConfigurationValue 0 then 2; mainline has
  no quirk for it.
- appletbdrm: GINF (first answer may be REDY: read again), REDY, CLRD at
  probe; frames = one bulk OUT (header 48 B, frames {x,y,w,h,size,RGB},
  footer 80 B with the timestamp, padded to 16) + UDCL answer with the
  same timestamp; framebuffer 60x2170, the bar's axes swapped (frame x =
  fb y1, y = 60 - fb x2); XRGB8888 -> 3 bytes R,G,B; CLRD on disable and
  shutdown (the picture persists across boots). Timeout 1 s.
- hid-multitouch: probe requires TRANSDUCER_INDEX in a touchpad
  application; contact id = transducer index, tip = Touch (0x33); sets
  input mode 3, latency 0, surface/button switch 1 (mt_set_modes).
- tiny-dfr: DRM dumb buffer + atomic commit, libinput seat-touchbar,
  uinput keys, sysfs backlight: none of it exists on illumos, and it knows
  no dock, so an OI equivalent instead of a port.

Route: a USBA character driver, not DRM: the T2 devices are USBA clients
behind applebce and illumos-drm's linuxkpi has no USB device model; a KMS
card for a 2170x60 strip would also be one more device for Xorg/mutter to
probe. appletbfb (in driver/input/appletb 23512.5) binds
usbif5ac,8302.config2.2 (display: /dev/appletb/display, INFO/FLUSH/CLEAR
ioctls, one opener, clear on close/detach) and config2.1 (digitizer:
/dev/appletb/touch, raw input reports + Fn as read(2)/poll(2) records,
RDESC ioctl; polled from attach as usbhid; mt_set_modes at attach).
appletb also binds config2.0 (keys/mode, as hid-appletb-kbd). Protocol
encoding in src/appletbfb_proto.c, unit test 37/37; HID lookups shared in
src/appletb_hid.c (19/19). applebce 23512.7 = .6 + applebce_fn_add/remove
(more Fn listeners) + VHU_BULK_MAX 512 KB (a frame is 390752 bytes in one
bulk transfer; it was 64 KB).
Configuration: appletb-display custom|keys|status = cfgadm -x usb_config
-o config=1|0 (saved in /etc/usb/config_map.conf by cfgadm, read by hubd
when the device is enumerated); with the keys linked under conskbd the
reset is refused and it takes effect at the next boot.
Userland: desktop/appletb-dock 1.0-2026.0.0.1 (python 3.9, GTK/GIO,
cairo, Xlib/XTEST by ctypes), XDG autostart (no per-user SMF on OI):
favourites from org.gnome.shell favorite-apps, running apps from EWMH
_NET_CLIENT_LIST matched as shell-window-tracker (GTK app id,
StartupWMClass, WM_CLASS = desktop id), activation by _NET_ACTIVE_WINDOW,
start by GAppInfo launch; keys by XTEST (tiny-dfr: uinput), play/pause
MPRIS and brightness gsd-power when the keymap lacks the keysym; a touch
while appletb has dimmed/turned off the bar only wakes it (X idle reset
for appletb-idle). --self-test (HID parsing, rotation round trip, layout)
and --png (mockup) run on oi-x7.
Open: the real digitizer descriptor and the display's answers are
unverified (first boot logs: "display 2170x60", "digitizer: N byte
descriptor", first touch reports); whether the T2 still sends key reports
on if 0 in config 2 (Linux behaves the same); X orientation of the
digitizer; Mac Input switch for appletb-display; logindevperm instead of
0666 on display/touch.

## 2026-12-04 evening: camera stream stops after a pause/resume storm (applebce 23512.8, usbvc 23512.4)

- Symptom: Cheese shows a picture for a few seconds, then hangs; the log
  floods with "endpoint 0x8103: the T2 asks for state 1 / 0".
- dtrace (fbt applebce/usbvc, gst-launch v4l2src ! fakesink, 12 s): one
  16 KB bulk IN request at a time, ~0.55 ms each (~30 MB/s, the camera
  needs ~41 MB/s for NV12 720p30); 1 s into the stream the T2 asks for
  PAUSED every ~90 ms and ACTIVE ~20 ms later (10 cycles); our handling
  matched the reference (SET_STATE, flush, re-post), but after the last
  ACTIVE the re-posted request never completed: 789 requests, 4 frames,
  then nothing until the pipe closed.
- Cause: applebce declared 4 active bulk requests at ENDPOINT_CREATE
  (BCE_VBULK_ACTIVE_POW2, as the reference) but posted only one at a
  time, so the T2 had no buffer between requests; the reference keeps
  BCE_VHCI_BULK_MAX_ACTIVE_URBS (4) URBs posted (transfer.c
  remaining_active_requests), uvcvideo submits UVC_URBS (5).
- applebce 23512.8: bulk IN endpoints keep up to 4 requests on the T2,
  each with its own buffer (vhu_bin_*); completions belong to the oldest
  posted one; a pause's flush (aborted completions) takes them back and
  ACTIVE drains, then posts them again oldest first
  (bce_vhci_transfer_queue_do_resume / bce_vhci_urb_resume); timeouts and
  aborts per request (pause, flush, active); ENDPOINT_RESET only after a
  stall (bce_vhci_endpoint_reset only resets a stalled queue; the T2
  refused it with status 2 at every stream stop); the endpoint state
  message only with applebce_debug.
- usbvc 23512.4: patch 0015, 5 bulk requests (UVC_URBS).
- BE openindiana-mbp16-23512-5 (clone of -4 + these two), not activated.
  Not yet run on hardware (applebce cannot be reloaded under the
  running keyboard).

## 2026-12-06: camera at 30 fps (usbvc 23512.5)

- Test of applebce 23512.8 + usbvc 23512.4 (BE -23512-7): one dark
  frame, then a trickle; LED never lit. dtrace (fbt applebce/usbvc,
  gst-launch v4l2src ! fpsdisplaysink video-sink=fakesink): 768 16 KB
  requests in ~1 s, 7 good frames 69 ms apart (14.5 fps, ~27 MB/s;
  probe/commit YUYV 1280x720, interval 333333, dwMaxVideoFrameSize
  1843200, dwMaxPayloadTransferSize 1843212, so a payload is a whole
  frame), then the T2 paused/resumed ep 0x81 every ~90 ms, the framing
  was lost (headers 0x7a/0x7b without EOH) and no request completed
  after the last ACTIVE.
- Cause: illumos USBA hands a bulk pipe's requests to the HCD one at a
  time (usb_pipe_bulk_xfer() queues on p_queue while the pipe is ACTIVE;
  hcdi_do_cb() calls usba_start_next_req() after the client callback).
  ve_bin_n was 0 at every vhu_bin_start(): 23512.8's four-deep IN queue
  is never used and usbvc 0015's five requests wait in USBA.  Each 16 KB
  request costs a full round trip (T2 completion, applebce task queue,
  USBA callback thread, usbvc decode, next request, post) of ~0.6 ms, too
  slow for 55 MB/s; the T2 overflows and pauses the endpoint.  Linux
  uvcvideo's 16 KB URBs work there because the HCD keeps four on the T2.
- usbvc 23512.5, patch 0016: a bulk request takes a whole payload, at
  most the HCD's max bulk transfer (applebce 512 KB) and 512 KB; two
  requests submitted.  A 720p YUYV frame = 3 x 512 KB + 264 KB (short).
  Tested by modunload/modload of the built module (camera closed, no
  reboot): 1280x720 YUYV 30.0 fps (average 30.1, 0 dropped), NV12 720p
  30.0, 640x480 YUYV/NV12 30.0, 15/1 15.0; no T2 pause.
- Stop path (dtrace): pipe reset = SET_STATE paused, flush, active;
  CLEAR_FEATURE(ENDPOINT_HALT) on 0x81 accepted (as uvcvideo's
  usb_clear_halt; the reference's endpoint_reset does nothing unless
  stalled); close: EP_DESTROY 0x8103, SET_INTERFACE(1, alt 0).
- 60 s run 13:00:26-13:01:26: 1747 frames, 0 dropped, average 30.04 fps
  (0.5 s samples 29.90-32.48), device free afterwards (fuser empty).

## 2026-12-06: Fn combinations of the internal keyboard (applebce 23512.9)

Fn+Backspace gave Backspace: applebce tracked Fn (the byte after the six
keys of the internal keyboard's report) for appletb/appletbfb, but nothing
translated the combinations, and usbkbm knows no Fn.  applebce now rewrites
the six keys of every internal keyboard report before the client gets it,
with Linux hid-apple's macbookpro_dedicated_esc_fn_keys table minus the
digit row (the Touch Bar shows F1-F12 while Fn is down):

| Fn+       | gives     |
|-----------|-----------|
| Backspace | Delete    |
| Return    | Insert    |
| Up / Down | Page Up / Page Down |
| Left / Right | Home / End |

As hid-apple's pressed_fn, the meaning is chosen when the key goes down and
kept while it is held (release matches press even if Fn goes up first); a
key already down when Fn goes down keeps its own meaning.  Modifiers pass
unchanged (Shift+Fn+Backspace = Shift+Delete).  `set applebce:applebce_fn_keys = 0`
in /etc/system turns the translation off.

## 2026-12-06: Touch Bar display after a detach (applebce 23512.10)

- Symptom (config 2 of 05ac:8302, boot 22:58): appletbfb0 attached and
  drew (GINF/REDY/CLRD), was detached ~40 s later (its detach sends CLRD
  and closes the pipes), and every re-attach (every ~5 s) failed:
  "device 7 endpoint 0x1: timeout in state 4", "bulk OUT of 32 bytes:
  rv -1 cr 12", "no display information (5)".
- Between: "transfer message 0x1000 for unknown endpoint 0x107": the
  T2's TRANSFER_REQUEST for device 7 endpoint 0x01 (ready for the next
  OUT data, sent after CLRD) came after pipe close had sent
  ENDPOINT_DESTROY.  The T2 does not ask again for the endpoint created
  anew with the same address, so its first OUT waits forever.
- Reference: Linux calls drop_endpoint only from usb_hcd_alloc_bandwidth
  (new configuration or alternate setting); a driver unbind only
  disables the endpoint (apple-bce has no endpoint_disable), so the
  transfer queue and a request in its evq survive until the next URB.
- applebce 23512.10: pipe close no longer destroys the endpoint; it
  stays until device fini, or is created anew at the next open after
  SET_INTERFACE/SET_CONFIGURATION on endpoint 0 (that interface's
  endpoints; usbvc's stop) or for another descriptor.  A request that
  comes while the pipe is closed is kept in ve_fw_req.
