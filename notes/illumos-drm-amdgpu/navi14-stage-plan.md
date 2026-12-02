# amdgpu Navi 14 (gfx10.1, DCN 2.0): first boot on the MacBook Pro 16,1 (plan of 2026-11-20)

Status: preparation, no hardware yet (the 16,1 arrives early in the week
of 2026-11-23). Machine plan: ../macbookpro16-1-plan.md, section 4. Done in
the same shape as the Polaris bring-up (polaris-plan.md,
polaris-stick-test.md): facts first, then one block more per stage, each
stage on the user's OK at that moment, one try per boot, logs on the
stick's OIDATA partition.

## The GPU

Radeon Pro 5500M, PCI 1002:7340 (Navi 14, CHIP_NAVI14), 8 GB GDDR6. In
Linux v7.2 the IP blocks come from the IP discovery table (in VRAM at the
top of the framebuffer, read through the MMIO window), not from a
per-chip table as on Polaris:

| Block | IP | Linux v7.2 file | In our tus.txt |
|---|---|---|---|
| SoC / common | NV | nv.c | yes |
| GMC | 10.1 | gmc_v10_0.c, gfxhub_v2_0.c, mmhub_v2_0.c | yes |
| IH | OSS 5.0 | navi10_ih.c | yes |
| PSP | 11.0 | psp_v11_0.c | yes |
| SMU | 11.0 (navi10_ppt) | smu_v11_0.c, navi10_ppt.c | yes |
| GFX | 10.1.1 | gfx_v10_0.c | yes |
| SDMA | 5.0 | sdma_v5_0.c | yes |
| VCN | 2.0 (decode + encode) | vcn_v2_0.c | yes |
| DCN | 2.0 | dc/resource/dcn20, hwss/dcn10+dcn20, dpp/hubp/hubbub/mpc/opp/optc/dccg/dsc/dwb dcn10+dcn20, dml/dcn20 | **no**: needs CONFIG_DRM_AMD_DC_FP |

New against Polaris:
- **PSP** loads the other firmware (front-door loading): SOS first, then
  ASD and TA, then SMU, RLC, CP and SDMA through the PSP ring. A PSP
  failure stops everything after it; Polaris had no PSP.
- **SMU 11** (swsmu) instead of powerplay's smu7: firmware handshake via
  message registers, PPTable from the VBIOS.
- **DCN 2.0** instead of DCE 11.2: its bandwidth and watermark code (DML)
  is floating point; Linux builds those files with hardware FP and wraps
  calls in DC_FP_START/END (kernel_fpu_begin/end). linuxkpi has
  kernel_fpu_begin/end (asm/fpu/api.h); our build has no DC_FP yet.
- **GFXOFF** and power gating are on by default on Navi.
- Firmware: system/firmware/amdgpu-navi14 (oi-local, 20261019): the 18
  files v7.2 requests (gfx CE/PFP/ME/MEC/MEC2 plus their _wks variants,
  RLC; SDMA, SDMA1; SOS, ASD, TA; SMC; VCN) and gpu_info.

Apple specifics to check on the machine:
- Hybrid graphics: Intel UHD 630 + 5500M behind apple-gmux. On T2 Macs
  the firmware hides the iGPU unless the OS identifies as macOS
  (apple_set_os), so the internal panel is expected on the 5500M; check
  with Linux's vga_switcheroo state.
- Internal panel: eDP, 3072x1920. External: USB-C/Thunderbolt 3 DP alt
  mode (later).
- VBIOS: from the ACPI VFCT table (our amdgpu_bios.c path), else ATRM;
  check which tables the firmware gives.
- Thermals: i9 + 5500M. Fans stay with the SMC (no applesmc-fancurve).

## Stage 0: Linux reference (t2linux live stick)

Read-only; no installs on macOS.
- lspci -nnvv -s <gpu> (BARs, resizable BAR, link speed), lspci -tv.
- dmesg in full with amdgpu: IP discovery lines (each IP with
  version), the firmware loaded and its versions, PSP, SMU and DC lines,
  the panel's mode.
- /sys/kernel/debug/dri/0/amdgpu_firmware_info (versions of each
  firmware; compare with what we ship),
  /sys/kernel/debug/dri/0/amdgpu_vbios (a VBIOS copy),
  /sys/class/drm/card*/device/ip_discovery/ (the whole tree, as text),
  pp_dpm_sclk/mclk, gpu_metrics.
- /sys/kernel/debug/vgaswitcheroo/switch (which GPU drives the panel).
- acpidump (VFCT, ATRM, gmux); dmidecode.
- umr --list-blocks and a register dump at idle, if umr is on the stick.

### Stage 0 results (2026-11-25)

t2linux Ubuntu 24.04 live, kernel 7.3.4-2-t2-noble, collected by
tools/macbookpro16-1/stage0-linux-ref.sh (read-only). The raw logs (with
serials, VBIOS, ACPI tables) stay on the P52 in ~/mbp161-stage0, not in git.

- **GPU:** 1002:7340 rev 0x40, subsystem 106b:020f, on root port 00:01.0
  through two bridges (01:00.0, 02:00.0). The link to the GPU is 8 GT/s x16,
  but the root port is x8.
- **BARs:** firmware gives BAR 0 (VRAM) 256 MB at 0xb0000000, BAR 2
  (doorbell) 2 MB, BAR 5 (MMIO) 512 KB at 0x81500000. Linux resizes BAR 0 to
  4 GB (resizable BAR, up to 4 GB). Without the resize, illumos sees 256 MB
  visible VRAM, the same as Polaris.
- **VBIOS:** from VFCT, 113-D32206U1-019 (2019/10/10), 62976 bytes. Our
  amdgpu_bios.c VFCT path applies.
- **IP blocks (discovery):** nv_common, gmc_v10_0, navi10_ih, psp (11.0),
  smu (11.0), dm, gfx_v10_0, sdma_v5_0, vcn_v2_0, **jpeg_v2_0**. The table
  above lacks JPEG 2.0 (Navi 14's separate JPEG ring); jpeg_v2_0.c is in
  amdgpu's tus.txt. DM reports "Display Core v3.2.392 initialized on DCN 2.0".
- **VRAM:** 8176 MB GDDR6, 128 bit; GART 512 MB; PSP TMR 9 MB at the top.
- **Firmware Linux loaded:** ME 0x64, PFP 0x9b, CE 0x25, RLC 0x4c,
  MEC/MEC2 0x92, SOS 0x00160952, ASD 0x210000c7, TA HDCP 0x1700003c,
  TA DTM 0x12000016, SMC 53.37.0 (if version 0x38, same as the driver's),
  SDMA0/1 0x29, VCN 0x07115002 (ENC 1.21, DEC 7). No DMCU or DMCUB
  (DCN 2.0 has neither). RAS, RAP and secure-display TAs absent and
  optional. To compare with system/firmware/amdgpu-navi14's files.
- **SMU:** PPTable from the VBIOS, smc_dpm_info 4.5. Idle: 64 C,
  15 W SoC, MCLK 750 MHz, SCLK 0 (GFXOFF); VCN powered down.
- **Display:** the 5500M drives the internal panel (vga_switcheroo: DIS
  active, IGD powered but i915 finds no eDP: "failed to retrieve link info,
  disabling eDP"). eDP-1: 3072x1920 native, 4 lanes at HBR2 (0x14), no
  LTTPR, no DSC or FEC, max 10 bpc. The sink supports PSR but DC does not
  use it on DCN 2.0. DP-4..7 are the Thunderbolt DP outputs (disconnected).
- **Backlight:** apple_gmux 5.0.0 [T2] owns it (gmux_backlight, 0..65535).
  amdgpu "Skipping amdgpu DM backlight registration". The eDP PWM reads
  0x8605. On illumos the panel brightness needs gmux (ports/applegmux),
  not amdgpu.
- **Runtime PM:** "Runtime PM not available" (no ATPX; gmux sequences the
  power). It matches our rule runtime_pm 0.
- **Notable:** "Fence fallback timer expired on ring sdma0", twice during
  init, then fine. SDMA0's interrupt was late or lost at the first IB
  tests in Linux too. When ours shows this, it is not by itself our
  interrupt routing.
- **Unrelated warnings:** brcmfmac (no Wi-Fi firmware, remove path) and
  apfs (the live system mounted the macOS volume read-only: "experimental
  writes disabled").

## Stage 1: OI live stick, facts only (no amdgpu bound)

Our MacBook stick image (external USB keyboard; the internal one needs the
T2 BCE driver). Like polaris-stage1-offline.sh, plus:
- prtconf -v of 1002:7340: BARs (VRAM BAR 256 MB or resized), MSI/MSI-X.
- pcitool reads of the MMIO BAR: the discovery table's signature
  ("IPDS") at the VRAM top through the MM_INDEX window; written to OIDATA.
- VFCT present and its VBIOS image the same as Linux's copy.
- APIX on and off (apix_enable=0 was needed on the 14,3).
- Which device the boot framebuffer (EFI GOP) is on: the panel's console
  must stay up while amdgpu attaches headless.

### Stage 1, first boot (2026-11-25): OI-Mac r1 v10e live ISO

- The stick (Verbatim 18a5:0250, a USB 2 stick, on the USB-C hub) boots:
  the loader menu works (Apple's EFI USB stack), the kernel finds the medium
  and reaches the language selection. In Linux (stage 0 lsusb -tv) that hub
  (214b:7250, with a second hub inside on its port 4) is on bus 1, the
  PCH's 16-port xHCI, at 480M, with the urtwn (0bda:8179) beside the stick.
  The Titan Ridge xHCIs (buses 3-6) had nothing on them. So illumos xhci
  on the PCH reads the stick through that hub.
- At the language selection **no keyboard works**: neither the internal
  one (expected: it is behind the T2, no BCE driver) nor the external
  USB keyboard on the hub. The urtwn dongle on the hub blinks a few times
  and then stays dark.
- So the controller and the hub work; the keyboard fails alone (urtwn's
  driver only comes after the language selection, so its dark LED may
  just be "not reached"). On the 14,3 the same hub worked for the keyboard.
  The facts script could not run (no keyboard, no network).
- Verbose boot (boot -v), photo at the language prompt: **urtwn0 loads
  rtl8188eufw.bin** (the dongle attaches; network can come), audiohd0
  attaches to the 5500M's HDMI audio (pci1002,ab38), and "applesmc0: SMC
  at 0x300 does not answer" twice (expected: the T2 SMC is MMIO, patch
  0004 is not on r1). No keyboard line on the screen.
- Matches the 14,3 (macbookpro-2017-drivers.md, 5c): the Magic Keyboard
  through a USB-A adapter reconnects in a loop and never attaches; with a
  direct USB-C to Lightning cable it works. Next boot: the keyboard on its
  own cable straight into a port, stick and urtwn stay on the hub.
- Second boot: keyboard and mouse straight into USB-C ports: the GNOME
  desktop comes up and both work. The live system's layout is US
  (setxkbmap de needed for a German keyboard); the live user has no
  pfexec rights on v10e (sudo works). Wi-Fi by hand (nwam off,
  physical:default on, scan, connect-wifi WPA): it associated once, but
  no address came, nothing reached the P52, and afterwards no urtwn link
  was left (the dongle on the hub dropped off, as the keyboard did).
  Wi-Fi then came up with `ipadm create-ip urtwn0` and `ifconfig urtwn0
  dhcp start` (ipadm create-addr refused: the keyboard layout mangled the
  `/` of the address object). urtwn0 was removed and re-attached once
  ("a different device was plugged in"); NWAM's wpa service went to
  maintenance ("Failed to open link") before the manual join.
- Lesson: typing on the live console is slow and error-prone for these
  stages. The next medium should collect by itself at boot and write to a
  FAT partition on the stick (as the Polaris stick's OIDATA); it needs the
  OI VM to build.

### Stage 1 results (2026-11-25, stage1-oi-facts.sh, logs in ~/mbp161-stage1 on the P52)

- **Boot framebuffer is on the 5500M**: fb_info paddr 0xb0600000, inside
  BAR 0 (VRAM, 256 MB at 0xb0000000), 6 MB into VRAM, size 0x1ea0000
  (30.6 MB), 32 bpp, pitch 0x3800, **3584x2240** (the EFI GOP mode, not
  the panel's 3072x1920 that Linux's DC sets). /dev/fb is vgatext on
  pci1002,7340. The headless attach (stage 2) must keep VRAM
  0x600000..0x24a0000 reserved, as on Polaris.
- **Alias for stage 2**: compatible starts 'pciex1002,7340.106b.20f.40',
  'pciex1002,7340.106b.20f'. Path:
  /pci@0,0/pci8086,1901@1/pci1002,1478@0/pci1002,1479@0/display@0 (the
  Navi upstream/downstream bridges 1478/1479 attach as pcieb5/6).
- **HDMI audio** pci1002,ab38 (function 1) attaches to audiohd0.
- **gmux**: our applegmux attaches: "T2 (memory), version 5.0.0, at
  0xfe0b0200", /dev/applegmux. So the backlight path Linux uses is there.
- **CPUs**: i9-9880H, 8 cores, 16 threads, all 16 online; apix_enable=0
  (pcplusmp, from r1's setting), all MSI.
- **USB**: the PCH xHCI (8086:7270) carries the hub, stick, urtwn, and the
  directly plugged keyboard (05ac:026c) and mouse. Both Titan Ridge xHCIs
  attach (instances 1 and 2; their nodes read as pci8086,0).
- **SMC**: applesmc at 0x300 does not answer (expected; needs 0004 MMIO).
- **NVMe**: no nvme instance, and no 106b:2005 node in prtconf -D (for the
  ANS2 work, macbookpro16-1-prep.md section 1).
- acpidump is not on the live medium, so the VFCT/ATRM lines read 0; Linux
  (stage 0) showed VBIOS from VFCT.

### Stage 2 medium (2026-11-25, built on the P52 while the X7-2 is off)

- Modules: illumos-drm amdgpu/navi14 at 2ec875b (= the VM's navi14-dc12),
  built in the P52's OI guest (~/vms/oi-build, OI 2026.10, gcc 14.3.0-oi-4,
  nightly-2026-04-16; system/header/header-drm installed there on the
  user's yes). amdgpu 16.2 MB, 290 dcn20 symbols.
- boot_archive-amdgpu (mk-ba-amdgpu.sh in the guest, from v10e's archive):
  the five modules over r1's Polaris amdgpu 0.0.2.12, navi14_*.bin from
  linux-firmware 20261019 (19 files), driver_aliases + `amdgpu
  "pciex1002,7340.106b.20f"` (add_drv -b cannot lock in the live root, so
  the entries are written directly), /etc/system.d/navi14-stage2
  (navi14-stage2-system: ip_block_mask 0xffffffdf = no DM, runtime_pm,
  aspm, audio 0, halt_on_panic 1), the boot logger (navi14-collect.sh,
  navi14-bootlog, navi14-bootlog.xml, imported into the archive's
  repository.db).
- Stick image (mk-navi14-stick.sh on the P52, xorriso 1.5.6 unpacked
  locally): v10e + boot_archive-amdgpu + navi14-boot.4th + menu entry
  "4. Boot with amd[G]pu (Navi 14 test)" (sets livessh=enable for that
  entry: no language/keyboard questions, US English, sshd on) + GPT ESP +
  2 GiB FAT32 OIDATA. ~/navi14-stage2/OI-Mac-r1-navi14-stage2.img,
  sha256 6f7f2d51...cbdf (11-25); rebuilt 2026-11-26 with the UCLK fix (amdgpu 4d3320ac..., boot_archive-amdgpu.gz 39703ba6...): sha256 1f8ab4f8...fdbd9.
- QEMU test (OVMF, stick on xhci): the menu shows the entry; G loads
  boot_archive-amdgpu; the live system boots to the GNOME desktop; with no
  key pressed after G, OIDATA/navi14/<model>-<date>-bootlog/ gets
  msgbuf-live.txt (every second), summary, prtconf, dmesg, msgbuf,
  modinfo, fb_info and the amdgpu files. No AMD GPU in QEMU, so amdgpu
  itself does not attach there: the attach is the Mac's test.

## Stage 2: headless attach, discovery and firmware (user's OK each boot)

A test package binds pciex1002,7340 in a new BE; amdgpu built without DC
for Navi (ip_block_mask leaves DCN out), so the EFI console stays.
In order, each a stop point in the log:
1. IP discovery parsed: our IP list equals Linux's (stage 0).
2. GMC, IH: VRAM size, GART, interrupts.
3. PSP: SOS boots; ASD and TA loaded.
4. SMU 11: firmware version, PPTable read, DPM tables.
5. GFX 10 and SDMA 5: ring and IB tests.
6. VCN 2.0: ring tests.
Logs: msgbuf copied to OIDATA every second (as site/polaris-bootlog),
amdgpu_firmware_info-equivalent lines, kstat.

## Stage 3: DCN 2.0 (DC with DC_FP)

DC on; the console moves from EFI GOP to amdgpu's framebuffer on eDP
(the same console path as Polaris, amdgpu_illumos_con). Check: link
training on eDP, the panel's native mode, backlight (Apple's backlight on
the 16,1 may be gmux's, not the GPU's), DPMS.

## Stage 4: userland

Xorg modesetting + glamor (radeonsi gfx10, Mesa 26.2.7), glxinfo,
eglinfo, our egltri/kmstest/vbltest/fbcube, then VA-API on VCN 2.0
(vainfo: H.264/HEVC/VP9 decode, H.264/HEVC encode; ffmpeg and VLC tests as
on Polaris; VP9 and 8K are new). DPM under load and temperatures.

## t2linux's amdgpu patches (linux-t2-patches, read 2026-11-20)

The patches are GPL-2.0 kernel contributions (Signed-off-by under the
kernel's terms); our amdgpu stays MIT-only (gen-tus.sh already leaves out
GPL-2.0 files). So none is applied as is: what they show about the
hardware is taken as facts, with our own code where needed, and the source
is named in the commit message.

| Patch | What it shows | For the 16,1 |
|---|---|---|
| 7002 SMU: lower power limits on Apple Navi 14 | with no OD lower bound in the PPTable and subsystem vendor Apple, the lowest settable power cap becomes 40 % of the default (od_percent_lower 60, macOS kexts' value; 10 % for the iMac subsystems 0x218/0x219). In v7.2 the code is navi10_get_power_limit(); it changes only the range a user may set through hwmon power1_cap, not the default limit the SMU runs with | not ported: the illumos port has no hwmon power cap interface, so the change would be dead code; revisit if one is added (2026-11-20) |
| 7004 VBIOS-trained UCLK levels on the MacBookPro16,1 (read 2026-11-26; new since 11-20) | boards 1002:7340 with subsystem 106b:020f (5500M, ours) and 106b:0210 (5300M): the VBIOS trains the UMC p-states for umc_info v3.3's 95/496/598/736 MHz, the PPTable lists 95/496/736/750. Entering UCLK level 2 hangs the SMU and resets the Mac (CPU CATERR), at boot or under load | **ported as our own code** (amdgpu/navi14 e578c40, behind `__illumos__` in navi10_setup_pptable()): UCLK levels from umc_info when complete and ascending, DC-mode UCLK max capped. In the stage 2 medium of 2026-11-26 |
| 7003 5K on iMac20,1/20,2 | Apple DPCD 0x4F1 tile mode on the 5K TCON; DM before SMU there | no (iMac 2020 later) |
| 2008 GMUX runtime PM | the dGPU's power is sequenced through gmux (no ATPX); eDP is reported disconnected on the inactive GPU | not now: runtime_pm stays 0 |
| 2009 register access while GMUX keeps the GPU off | any MMIO to a gmux-powered-off GPU gives a CPU CATERR | rule: never power the dGPU off; runtime_pm 0 |
| 2002 PCIe ports of the dGPU | the bridge in front of the GPU dies with the GPU (PWRD); config access then CATERRs | the same rule; watch pcieb/pciehp on the bridge in stage 1 |
| 2010-2012 | AUX, AC/DC notification and panel-power attributes on a suspended GPU | only with runtime PM |

Day-1 risk outside amdgpu (the T2/MacBook sessions'): Thunderbolt 3 Titan
Ridge xHCI enumeration (Alpine Ridge enumerated nothing on the 14,3), so a
USB keyboard may need a USB-A hub on a working port.

## Build work before the machine comes

1. Polaris DC committed as a clean series (it is the base). Done
   2026-11-20 in the VM's own clone polaris-dc-series (branch
   amdgpu/polaris-dc), 12 commits on 1b662f3 (= GitHub's
   series/iggi-amdgpu-20261115), tree identical to series-dc's working
   tree at 0.0.2.10; series-dc itself untouched. Pushed on the user's
   OK (2026-11-20) to GitHub illumos-drm as series/polaris-dc-20261120
   (head b21c986).
2. Done 2026-11-20 (branch amdgpu/navi14, 6 commits on b21c986, P52
   clone and the VM's polaris-dc-series; not pushed to GitHub): the
   amdgpu module builds and links (-z defs) with DC_FP: 917 TUs, 69 of
   them with -msse -msse2 -mhard-float (exactly fp-tus.txt), licence
   gate 0 refused. Only the stage step fails in that clone, for want of
   the Tahiti firmware (not in Git). Untested: needs the 16,1.
   What was planned:
   Branch amdgpu/navi14 in its own clone: import the DCN 1.0/2.0 and
   dml/dcn20 sources at v7.2 (8d3ae592), CONFIG_DRM_AMD_DC_FP in
   gen-tus.mk/config.h, FP compile flags for exactly the files Linux's
   dml Makefiles mark (dml_ccflags, CC_FLAGS_FPU), gen-tus.sh run again,
   link gaps closed in linuxkpi.
3. A test package with alias pciex1002,7340 and the firmware dependency.
4. 2026-11-25: amdgpu/navi14 rebased cleanly on polaris-dc 63468d7 (VM
   branch amdgpu/navi14-dc12, P52 worktree ~/src/drm-navi14/navi14-wt; not
   pushed). dmake setup/install/package on the OI VM: all ok, licence
   gates 0 refused (97, 791, 483 and 2885 files); amdgpu 16.2 MB, 499
   DCN 1.0/2.0/2.1 symbols. Load test on a throwaway QEMU guest of the
   oi-build image: drm_core, linuxkpi, drm_helpers and drm_kms load, then
   add_drv amdgpu without aliases loads the module (krtld resolves all its
   imports), nothing attaches (no AMD GPU), no warning; modunload and
   rem_drv clean, nothing left installed. Next is the 16,1 itself (stage 0
   onwards), each boot on the user's OK.

### Stage 2, run 2 (2026-11-26, deferred attach): no reset, but no attach

- The 16,1 ran the whole bootlog (logs on OIDATA, copy in ~/navi14-stage2/runs/).
  `update_drv` said "driver failed to attach: amdgpu" and amdgpu printed no line.
- Cause: vgatext had bound the GPU node by class at boot, and as the console
  framebuffer it cannot be detached, so the new alias never reached amdgpu.
- Second cause: the live kernel does not read /etc/system.d, so the stage-2
  `set` lines had never applied (the mask read 0xffffffff until the logger set it).
- Fix in boot_archive-amdgpu: the stage-2 lines go into etc/system, with
  `exclude: drv/vgatext`. That entry has no console framebuffer and no desktop.
  Checked in QEMU: the mask is set at boot and vgatext is not loaded.
  Image sha256 e47ed731739028c3a4fc93a29ca30610f28a2261554d7b2b771a3831e43b4fdf
  (archive 87bf21be…dbe3).

### Stage 2, run 3 (2026-11-26): PASSED, headless amdgpu on the 16,1

- With vgatext excluded, the deferred bind attached amdgpu0 (update_drv rc=0). The
  machine ran for 72 minutes, with no reset and no amdgpu error.
- IP discovery found all 10 blocks; dm was masked. VBIOS from VFCT (113-D32206U1-019).
  8176 MB GDDR6 VRAM, 128-bit, BAR 256 MB; GART 512 MB.
- PSP TMR reserved. SMU fw 53.38.0 (if 0x38 = driver).
- Our UCLK fix (e578c40) applied: level 2 736 -> 598 MHz, level 3 750 -> 736 MHz,
  from VBIOS training. "SMU is initialized successfully!" followed.
- These rings came up: gfx, 8 compute rings + kiq, sdma0/1, vcn dec/enc0/enc1, jpeg.
  24 CUs. MSI on cpu 15.
- /dev/dri/card0, renderD128 and /dev/fbs/gfx0 were created. The loader
  framebuffer stays the illumos console.
- Next: stage 3, DC on (dm unmasked) and amdgpu bound at boot, with the eDP
  console. The first stage-2 boot (amdgpu bound at boot) reset, so stage 3
  starts with the same deferred bind with dm on, then moves to bind at boot.

### Stage 3 medium (2026-11-26): the stage 2 stick plus files on OIDATA

- No new image. The stage 3 files go on OIDATA:
  - `navi14/attach.conf`: ip_block_mask 0xffffffff, so dm is on, still with
    the deferred bind;
  - `navi14/tests/`: run.sh (navi14-tests-run.sh), plus amdtest, egltri and
    kmstest, built in the P52 guest.
- Staged in ~/navi14-stage2/stage3/navi14/ on the P52.
- Tests: the DC lines; kmstest list (eDP, modes); amdtest q/s; egltri on
  radeonsi; a 5-second test pattern on the panel, then the console back.

### Stage 3, run 1 (2026-11-26): the 16,1 freezes in the attach with DC on

- With ip_block_mask 0xffffffff on the deferred bind, the whole machine
  stopped within about 1 s. That is a freeze, not a reset: the logger's
  last copy ends at amdgpu's MSI line (irq setup), and update_drv never
  returned. In stage 2 the attach takes about 1 s in all, so the logger's
  0.25 s copies cannot place the step.
- Suspects: dm hw_init (dc_create, the DCN 2.0 constructors, the first DC
  FPU sections on real hardware through linuxkpi's kernel_fpu_begin with
  KFPU_NO_STATE, init_hw, eDP link detect).
- Run 2 (OIDATA only, no new image): attach.conf attach=no. tests/run.sh
  (navi14-trace-run.sh) does the attach under DTrace fbt: init entry and
  return, the DC constructors, link detect, dc_fpu_begin/end with the
  caller. Each probe is followed by chill(2 ms), with a sync loop.
  678 functions; checked in QEMU. Then tests3.sh (navi14-tests-run.sh).

### Stage 3, run 2 (2026-11-26, 16:13): traced attach, freeze in or after smu_hw_init

- Run: runs/MacBookPro16,1-20261126-161348-bootlog. DTrace (2 ms chill per
  probe, sync every 0.1 s) started on 678 functions; update_drv at 16:15:09;
  the machine froze again (no reset).
- trace.txt: every early_init and sw_init passed (dm_sw_init and
  dm_dmub_sw_init = 0), then gmc/ih/psp hw_init (psp_hw_init = 0 after
  148 ms); the last line is the entry of smu_hw_init.
- The kernel log copy lags: it ends at "reserve ... for PSP TMR", without the
  RAS/RAP TA lines psp_hw_init prints before it returns, so the copy is
  older than the trace.
- Stage 2 passed smu_hw_init with the same module and the same SMU firmware,
  and the SMU code has no DC-dependent path on Navi 10/14. So the hang is
  most likely after smu_hw_init (dm_hw_init: amdgpu_dm_init, dc_create,
  DCN 2.0 init_hw), with its last ~0.1 s of trace lines lost.
- Run 3 trace (navi14-trace-run.sh, trace.d on OIDATA): 671 "slow"
  functions (IP init, SMU messages with their number, dm/dc init,
  constructors, init_hw, link detection, dc_fpu_begin) each wait 250 ms
  after their line, so it reaches the stick before the step runs.
  dtrace_chill_max is raised to 10 s for that. About 3600 "fast" SMU/DM/DC
  functions print only; register, fixed-point and log helpers are left out.

### Stage 3, run 3 (2026-11-26, 16:32): freeze inside smu_hw_init, not at a fixed step

- Run: runs/MacBookPro16,1-20261126-163245-bootlog. 690 slow and 3798 fast
  probes; the attach ran for 40 s under the 250 ms waits. 106 SMU messages
  all returned 0 (features enabled, the pptable, the DPM tables, the
  thermal alert); the last line is msg 13 (enabled feature mask) in
  smu_v11_0_init_max_sustainable_clocks. The next slow probe (msg 12) never
  printed, although the code in between is pure CPU work.
- Run 2 stopped near the start of smu_hw_init, run 3 near its end, about
  27 s later. So the hang is not one step of the attach thread. It is
  asynchronous: something on another CPU or in an interrupt.
- Lead: amdgpu_dm_irq_handler calls dc_interrupt_to_irq_source(adev->dm.dc)
  and dc_interrupt_ack() without checking dc. The DM block registers its
  IRQ sources at early_init, the IH is on from navi10_ih_hw_init, and
  dc_create comes only in dm_hw_init. A display interrupt in between (an
  HPD or other source the EFI firmware left enabled) dereferences
  dm.dc == NULL. That is a panic, and with halt_on_panic = 1 it looks like
  a freeze. With the DM block masked (stage 2) these sources have no
  handler and are dropped, which fits stage 2 passing.
- Next: guard the handler (dm.dc NULL: return), log the source ids, and let
  a panic write its message to OIDATA or reboot. That needs a new archive.

## Stage 3 on the installed OI (2026-12-02): test BE with crash dump

OI now runs from the 16,1's internal SSD (BE openindiana-mbp16, ssh
oi-mbpro16, rpool/dump configured, savecore on). It carries the drm stack
0.0.2.10 (Polaris alias only) and no Navi 14 firmware; vgatext drives the
EFI framebuffer (3584x2240) as the console and gdm runs on it.

Correction to the run-3 lead above: DM registers its interrupt sources
(amdgpu_irq_add_id: dcn10_register_irq_handlers) only in dm_hw_init, via
amdgpu_dm_init -> amdgpu_dm_initialize_drm_device, after dc_create; before
that a display interrupt has no source and amdgpu_irq_dispatch drops it.
So amdgpu_dm_irq_handler cannot run with dm.dc == NULL. Nothing else that
DM's early_init/sw_init sets (dc_enabled, mode_info.funcs, cgs device)
is read by PSP/SMU code before dm_hw_init. Static reading finds no
DM-dependent step before smu_hw_init.

What the stick runs could not tell: halt_on_panic = 1, no dump device and
no console driver (vgatext excluded), so a panic and a hang looked the
same. Runs 2 and 3 also ran under DTrace chill (250 ms with interrupts off
per probe on run 3), which is itself intrusive; only run 1 is clean, and
it says only "stopped within about 1 s after the MSI line".

So the next run collects evidence instead of guessing: navi14-t1/ (in this
directory) makes a one-boot test BE navi14-t1 (beadm activate -t) with the
stack 0.0.2.13 (amdgpu/navi14-dc12 + e578c40, built on oi-x7) and the
Navi 14 firmware, vgatext excluded, deadman on (snooping = 1), panic ->
crash dump -> reboot into the default BE. The SMF service site/navi14-test
logs msgbuf to /export/home/isoriano/navi14-logs/<date>/ (outside the BEs)
every 0.25 s with sync, then after 60 s (dump device checked) loads amdgpu
with ip_block_mask 0xffffffff and binds pciex1002,7340.106b.20f (deferred
attach), then kmstest list, amdtest, egltri, a 5 s pattern. gdm is off in
that BE (svccfg on its repository). After the boot:
navi14-t1-fetch.sh (sudo) copies a savecore dump into the log directory.

### Stage 3, installed-system run 1 (2026-12-02 22:20): panic #NM in dml_init_instance

- navi14-t1 (0.0.2.13) ran; modload 22:20:44, panic 22:20:46, dump saved,
  back in the default BE. Everything up to "SMU is initialized
  successfully!" as in stage 2, then in dm_hw_init: BAD TRAP type=7 (#NM,
  CR0.TS set) at dml_init_instance+0x62 <- dcn20_resource_construct <-
  dc_create <- amdgpu_dm_init (thread mt_config_thread).
- So the stick freezes were this panic (halt_on_panic = 1, no console):
  the "asynchronous" stop points were log lag and DTrace slowdown.
- Cause: display_mode_lib.c is an FPU-flagged unit (SSE for its struct
  copies); all 13 DCN resource constructors call dml_init_instance()
  without DC_FP_START. Linux keeps CR0.TS clear in the kernel, so it runs
  there; illumos traps. Fix 328455b (P52 b661617): the call bracketed in
  all constructors. Audit: global functions of the 69 FPU-flagged objects
  referenced from the other objects (nm cross-reference, 134 pairs); on
  the DCN 2.0 path every other entry is under DC_FP_START already or only
  reached from FPU code (dcn20_fast_validate_bw, populate_dml_*,
  rc_calc, dc_state dml2 copies).
- Next: navi14-t1 again with 0.0.2.14 (3e479ba); the kit now clones the
  default BE (the R one) and checks /rpool/boot/menu.lst first.

### Stage 3 passed (2026-12-02 22:55) and the desktop BE

- navi14-t1 with 0.0.2.14: attach, SMU, DC on DCN 2.0, all rings;
  kmstest eDP-1 3072x1920@60 modeset + pattern; amdtest 24 CUs; egltri on
  radeonsi (ACO, GLES 3.2).
- 0.0.2.15 (770b4ea, P52 worktree too): amdgpu.p5m binds pciex1002,7340;
  published to oi-local (with amdgpu-navi14 20261019, already there).
- navi14-t1/navi14-desk-setup.sh made BE openindiana-mbp16-amdgpu from
  oi-local-userland-1202 (T2 drivers + userland updates), packages
  0.0.2.15 + firmware, gdm on, beadm activate -t. Next: boot it, check
  console on the panel, Xorg modesetting + glamor, glxinfo radeonsi.
- Known: the console framebuffer is the GOP's 3584x2240; on the 3072x1920
  panel the restore shows its top-left part (con_set picks the largest
  mode that fits). Proper fix later: scale the console plane to the mode.
