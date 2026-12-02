# MacBook Pro 16,1: preparation without the hardware (2026-11-20)

Companion to macbookpro16-1-plan.md. These are the driver designs and the stick
additions, worked out from Linux mainline (torvalds/linux master, 2026-11-20)
and t2linux (apple-bce-drv c7448ca, linux-t2-patches HEAD). The reference copies
are on the P52 in ~/src/mbp16-ref (not in git). The amdgpu Navi 14 work belongs
to the Radeon session.

Nothing here is tested on a 16,1 yet; everything marked "verify" needs the
machine.

## Status (2026-11-20 evening)

Drafts in notes/macbookpro16-1/. They are not in osnet-apple or
ports/applesmc yet, so local_d1cf371d's r1 rebuilds are untouched.

- **0014-nvme-apple-ans2-t2-quirks.patch:** against illumos-gate 586678ac,
  142+/14-. It applies cleanly; gcc on the P52 against the gate headers is
  clean for the stock and the patched nvme.c.
  - nvme_ans2_test.c: the CID ring and the 128-byte stride, extracted from
    the patched source. It passes, and fails on a mutated nvme_next_cid().
- **0004-applesmc-t2-memory-window.patch:** on top of ports/applesmc 0001-0003.
  gcc is clean in the same way.
  - applesmc_mmio_test.c: a fake SMC in the window (read, key info, key by
    index, write, unknown key, timeout, length). It passes, and fails on
    two mutations.
- **Not done yet:**
  - the real illumos build (cw, smatch, ctf) on the VM;
  - the regression run on a standard NVMe;
  - folding both into osnet-apple / ports/applesmc (and their gmake check);
  - the smcfan service skipping smc-transport=mmio.

## 1. ANS2 NVMe (PCI 106b:2005): quirks for illumos nvme(4D)

### What Linux does for 106b:2005

From drivers/nvme/host/pci.c (id table) and core.c:

| Linux quirk | What it means | illumos nvme.c at 586678ac today | Change |
|---|---|---|---|
| SINGLE_VECTOR | all queues use interrupt vector 0 | one vector per queue (cq_iv = qid % n_intr_cnt) | allocate one vector, so `n_intr_cnt` = 1 and cq_iv = 0 |
| SHARED_TAGS | command IDs must be unique across the admin queue and the (single) I/O queue; only 1 I/O queue; I/O queue depth >= admin depth + 2 | CID = slot index, per queue: admin and I/O CIDs both start at 0 and collide | 1 SQ + 1 CQ; I/O queue CIDs offset by `n_admin_queue_len` (new `nq_cid_base`, add on submit in nvme_submit_cmd, subtract in the completion lookup); io-squeue-len >= admin len + 2 |
| 128_BYTES_SQES | I/O SQ entries are 128 bytes (2^7); the controller ignores CC.IOSQES; the admin SQ stays 64 | `nq_sq[]` is an `nvme_sqe_t` array (64 B); cc_iosqes = 6 | new per-qpair `nq_sqes` (shift): the SQ DMA allocation is nentry << sqes; the copy goes to `(char *)nq_sq + (tail << sqes)`, zeroing the upper 64 bytes; the sync offset and size use the same stride; admin = 6, I/O = 7; CC.IOSQES stays 6 (Linux does the same) |
| IDENTIFY_CNS | the controller claims NVMe 1.1 but knows only CNS 0 and 1 | nvme.c:4144/4244 send CNS 2 (active NSID list) when version >= 1.1 | treat the version as 1.0 for identify: probe namespaces 1..NN without the NSID list; the nvmeadm identify paths also check the CNS against this (common/nvme/nvme_identify.c validity uses the version) |
| SKIP_CID_GEN | do not put a generation counter in the CID | illumos never does | nothing to do |

The id_sqes check (nvme.c:4765) is unaffected: it compares against
sizeof(nvme_sqe_t) = 64. Verify that the ANS2's qes_min/qes_max let it pass.
Linux needs no such check, so if the ANS2 reports 7/7, the quirk must skip it.

### Shape of the change

- nvme_var.h: add `NVME_QUIRK_APPLE_SINGLE_VEC`, `_SHARED_TAGS`,
  `_SQES_128`, `_CNS_1V0` to `nvme_quirk_t`, and `nq_sqes`, `nq_cid_base`
  to `nvme_qpair_t`.
- nvme.c: add `{ 0x106b, 0x2005, all four }` to `nvme_quirks[]` (0x2001
  would be SINGLE_VEC + QDEPTH_ONE, but that is the MacBook 8,1, out of
  scope). Then the changes above at:
  - nvme_alloc_qpair: DMA size and stride;
  - nvme_submit_cmd: copy, sync and CID;
  - the CQE-to-cmd lookup: `cid - nq_cid_base`, with ASSERT/range checks;
  - nvme_init: before nvme_setup_interrupts, force 1 queue pair and 1
    vector;
  - the NSID-list gates.
- A tunable `nvme.conf: ignore-quirks=1` turns the quirks off, for a
  bad result on the first day.
- Size: about 150-200 lines. In osnet-apple this is patch 0014 (0012 and 0013 are the
  build path fixes), and driver/storage/nvme joins its PACKAGES list: osnet-apple
  does not build it yet. The fix replaces nvme instead of adding a second
  driver, so a newer driver/storage/nvme from osnet-apple is the clean way.
  The ISO then carries it in the boot archive.
- Unit test (gmake check, as appletb_hid_test.c): the SQ slot offset and
  the CID map, in userland. A regression run on the OI VM's own NVMe disk,
  if the VM has one (**verify**), shows that the quirks off path is
  unchanged.
- Risks:
  - the ANS2 needs the T2 up. It is up from power-on, because macOS
    Recovery uses it too. Linux needs no BCE driver for the SSD.
  - 4K LBA format only: nothing to do.
  - APST/power states: Linux does nothing special.
  - T2 encryption is transparent.

## 2. applesmc over MMIO (T2 Macs)

Mainline applesmc has no MMIO. The t2linux 3002 patch (macsmc-acpi.c, GPL)
describes the protocol:

- ACPI device APP0001 has, besides the I/O ports, a Memory32Fixed range of
  at least 0x4006 bytes. MMIO is used when that range exists (and the
  firmware says it is T2). **Verify** the resource and its length in the
  16,1's DSDT.
- Registers, as byte offsets from the base:

  | Offset | Register |
  |---|---|
  | 0x00 | data (up to 32 bytes) |
  | 0x05 | info size |
  | 0x06 | info flags |
  | 0x78 | key name (32-bit big-endian) |
  | 0x7D | data length |
  | 0x7E | SMC id (0) |
  | 0x7F | command; it holds the status after the command |
  | 0x4000 | interrupt status (bit 5 = pending) |
  | 0x4005 | status (bit 5 = done; written 0 to clear before each command) |

- Read: clear the status, write the key, id 0 and the command. Poll status
  bit 5 (Linux waits for an IRQ first and falls back to polling); a
  non-zero byte at 0x7F is an error; then read len bytes from 0x00.
- Write: put the data at 0x00, the length at 0x7D, then the command.
- Get key info: the type is 4 bytes at 0x00, the size at 0x05, the flags at
  0x06.
- Commands: the same message codes as the port interface (read, write,
  get key by index, get key info).

Our driver (ports/applesmc, CDDL) gets a second transport behind the same
smc_read_key/smc_write_key: the ACPI resource walk also takes the memory
range, mapped with `psm_map_phys` / `ddi_regs_map_setup` on a devinfo
(**verify** which one fits our pseudo-driver; acpi_drv-style AcpiOsMapMemory
is the simplest). Polling only, no IRQ, as now.

New code written from this register list. No GPL code is copied, as with
appletb.

- Size: about 120 lines, as patch 0004.
- Unit test: a fake register file in userland that answers like the SMC.
- Fans: stay automatic. smcfan/applesmc-fancurve stay disabled on the
  16,1, and the package does not enable the service on a T2 (keyed on the
  MMIO transport).
- t2linux also has 9004-t2fanrd (a userland fan daemon). We do not need it
  while the SMC is in auto.

## 3. apple-bce port: design

### Hardware and Linux structure

- **PCI 106b:1801**, the BCE (Buffer Copy Engine): a 64-bit mailbox
  (type << 58 | value) plus DMA queue pairs, set up by mailbox messages
  (REGISTER_COMMAND_SQ/CQ, SET_FW_PROTOCOL_VERSION, sleep and restore
  messages).
- **PCI 106b:1803**: the newer t2bce stack binds it (AVE, the video
  encoder). It is not needed.
- **Layers in apple-bce-drv** (about 5,700 lines in all):
  - BCE core: mailbox, queues, queue DMA; about 1,300 lines.
  - VHCI: a virtual USB host controller with T2 firmware events, per-device
    endpoint queues, and control, bulk and interrupt transfers; about 2,100
    lines.
  - Audio: about 2,000 lines.
- The newer t2linux t2bce staging stack (patch 1001) is the same design
  split into t2bce_core/dma/vhci/audio/ave, about 13,000 lines with AVE.
- **Behind the VHCI:**
  - internal keyboard, trackpad, Touch Bar (05ac:8302 display, 05ac:8102
    backlight; **verify**);
  - ambient light sensor;
  - FaceTime HD camera (UVC).
- Audio is not USB: it is a BCE protocol of its own.

### Mapping onto illumos

| Linux piece | illumos |
|---|---|
| apple_bce PCI driver, mailbox, queues | new nexus-less leaf driver `t2bce` (106b:1801): DDI DMA, one MSI, mailbox handshake, queue registry; exports a small kernel API (misc module `t2bce`) |
| VHCI (struct hc_driver: urb_enqueue, hub_control, address_device) | a **USBA HCD**: `usba_hcdi_ops_t` like xhci(4D): <ul><li>usba_hcdi_pipe_open/close, *_xfer for ctrl, bulk and intr (isoc for the camera later)</li><li>root hub through usba_hubdi</li></ul> Its parent is t2bce; it is a child devinfo (like usb_mid), so hubd, hid(4D), usbkbm, usbms, usbvc, appletb attach as on any HCD |
| hid-magicmouse T2 trackpad | the trackpad in its boot (mouse) mode first, through hid + usbms; multitouch later through mac-input's evdev path |
| hid-appletb-kbd / appletbdrm | our appletb: new IDs and the T2 mode-set (a HID feature report instead of the T1's control requests; **verify**); the Touch Bar picture (appletbdrm) much later |
| T2 audio (aaudio) | an audio(4D) engine driver `t2audio` over t2bce queues (output first, as in Linux) |
| camera | usbvc on the VHCI. Needs isochronous or bulk transfers (**verify** which the T2 camera uses); our usbvc-v4l2 then gives V4L2 to Chromium |

### Licence

- apple-bce-drv is `MODULE_LICENSE("GPL")`, with no SPDX and no LICENSE
  file, so it is GPLv2. t2linux t2bce is GPL-2.0-only.
- A GPLv2 module linked against the CDDL illumos kernel and USBA is the
  ZFS-on-Linux problem in reverse:
  - shipping such a binary is at best disputed;
  - OI or illumos would never take it;
  - our public ISO should not carry it.
- "As a separate module" does not solve this: it still links the CDDL
  kernel's and USBA's interfaces in one running image.
- **Recommendation:** new CDDL code, the way appletb was done. The Linux
  drivers are used as a description of the protocol only:
  - a written protocol note first (message types, queue layout, VHCI
    command and event codes, audio stream descriptors), as facts;
  - then an illumos implementation in our own structure;
  - no translated functions and no copied tables or comments.
- Credit the Linux authors as the protocol reference in the README and
  license file. A GPL build for private use only stays possible, but it is
  not planned.

### Effort (estimates)

| Part | Effort |
|---|---|
| Protocol note | 2-3 days |
| t2bce core | 1-1.5 weeks |
| VHCI as a USBA HCD, ctrl, intr and bulk; keyboard and trackpad (mouse mode) working | 2-3 weeks |
| appletb for T2 (Esc and F-keys) | 2-4 days |
| t2audio output | 2-3 weeks |
| Camera (isoc in the HCD, usbvc) | 1-2 weeks |
| Suspend and resume | not planned |

Until it works, use an external USB keyboard and mouse. The internal SSD
does not depend on it.

## 4. The OI-Apple stick for the 16,1

- **Base:** the r1 ISO that local_d1cf371d is building now: the MacBook's
  exact package set from the release repos ~/oi-mac-r1/{oi-local,amix}.
- **16,1 additions:**
  - driver/storage/nvme with the ANS2 quirks (osnet-apple 0014);
  - applesmc with MMIO;
  - later t2bce, t2bce-vhci, appletb, t2audio.
- **Delivery:** as an "r1 + 16,1" variant on the same release repos, only
  after r1 itself is finished and tested. Do not disturb r1's clean
  rebuilds: build on the VM at nice -n 19 and coordinate with
  local_d1cf371d.
- **First-day essentials:**
  - all ports on the 16,1 are Thunderbolt 3 USB-C (Titan Ridge). On the
    14,3, the Alpine Ridge xHCIs attached but enumerated nothing; the stick
    worked only on the PCH xHCI. If illumos xhci on Titan Ridge enumerates
    nothing, no stick, keyboard or urtwn will work. **This is the first
    thing to check**, by booting the OI live stick through a USB-C hub;
  - a USB-C hub with the stick, keyboard, mouse and urtwn dongle on it;
  - Startup Security "No Security" plus external boot.

## First-day test list

1. **macOS (before anything else):**
   - System Information report saved;
   - `ioreg -l -w0`;
   - `system_profiler -xml`;
   - `pmset -g`;
   - `diskutil list` and `diskutil apfs list`;
   - the ACPI tables (ioreg AppleACPIPlatformExpert, or acpidump from the
     t2linux stick);
   - the Touch Bar and camera USB ids;
   - `nvram -p`.
   - Then Time Machine, and shrink the APFS container (~300 GB macOS).
2. **t2linux live stick:**
   - `lspci -nnvv`, `lspci -tv`, `lsusb -tv` with apple-bce loaded;
   - `dmesg`;
   - `acpidump`;
   - `cat /proc/interrupts`;
   - `nvme id-ctrl /dev/nvme0` (qes, version, mdts, NN);
   - `/sys/kernel/debug/usb/devices`;
   - the applesmc/macsmc probe lines;
   - `sensors`.
   - This is the reference for every device.
3. **OI live stick (r1), external keyboard:**
   - **which xHCI enumerates?** `prtconf -v`, `cfgadm -al`, `/var/adm/messages`;
   - APIX on and off (the 14,3 needed apix_enable=0);
   - the boot CPU count;
   - the console framebuffer (gmux: iGPU or 5500M; ports/applegmux);
   - `pcitool` on 106b:2005, 106b:1801 and the 5500M.
4. **OI with the ANS2 module:**
   - `nvmeadm list` and `nvmeadm identify`, `format`;
   - a read test on the raw disk (read only; macOS is there).
   - Then the install into the free space and the loader into the ESP,
     with a dual-boot check from Option and from Startup Disk.
5. **applesmc MMIO:** `smcstat`, temperatures as ksensors; fans stay
   automatic.
6. **Then the BCE work begins,** with the step 2 reference logs.

## Notes for the Radeon session

linux-t2-patches has:
- 7002-SMU-Add-Lower-power-limits-to-NAVI14-Apple-macs;
- 7003 (5K);
- 2001-2012, the gmux MMIO and amdgpu runtime-PM patches. The 16,1 has a
  gmux, and it matters which GPU drives the panel.

## VM build (2026-11-21)

Out-of-tree build on the OI VM (gcc 10, the kernel flags of the applesmc
port, -Wall -Wextra -Werror, ctfconvert), stock gate 586678ac against the
patched tree:

- nvme (0014): all 13 objects compile cleanly in both trees; ld -r with
  -N drv/blkdev -N misc/sata, CTF present (nq_sqes, nq_first_cid).  The
  undefined symbols of stock and patched are the same, and the same as the
  installed /kernel/drv/amd64/nvme (two SDT probes, resolved by krtld).
  cstyle clean (one long comment line fixed).  The nvme patch was renumbered
  from 0013 to 0014: osnet-apple's 0013 is now the build path fix.
- applesmc (0004 on 0001-0003): gmake check passes (fan policy 50/0, svccfg,
  all 40 undefined symbols in unix/genunix/acpica, mandoc).  cstyle reports
  one line over 80 columns at line 126, which comes from the port's 0003, not 0004.
- Not done: smatch (not in the installed onbld), loading the modules (the VM
  has no NVMe controller, and there is no SMC), the hardware test.

## Phase 1 for the install from Ubuntu (2026-12-02)

- The ANS2's class code is 0x018002, not NVMe's 0x010802 (stage 1
  prtconf), so nvme never bound by class: patch 0015 (the old 0014)
  now also adds the alias pciex106b,2005.
- osnet-apple: driver/storage/nvme joined PACKAGES.  Published to the
  build host's oi-local: 23464.3 (no alias, superseded), 23464.4, and
  the new OSNET_LINE=23395 build 23395.4 (the r1 set of the 14,3 needs
  osnet 23395; it does not solve on 23464).  applesmc 0.5.11-2026.0.0.6
  with 0004.  gmake check: nvme_ans2_test passes (a mutant fails);
  applesmc_mmio_test passes.  compare: same paths and dependencies as
  stock in all seven packages, both lines.
- Root: mk-mbp16-be.sh -> openindiana-mbp16.zstream (6.1 GB) in the build
  host's mbp16-oi/ with README.phase2, loader, icns, GRUB entry.
  Release repository for it: oi-mac-mbp16/oi-local (r1 + the new nine).
- QEMU (OVMF, the disk on an emulated NVMe, pool made the phase-2 way
  with the 27 features): loader finds the pool, unix loads with Spleen
  32x64, nvme (quirks off) attaches, ZFS imports the root by the
  alternate-path scan.  See the final report for the first-boot result.
