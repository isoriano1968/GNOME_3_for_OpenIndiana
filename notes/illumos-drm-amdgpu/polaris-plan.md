# amdgpu Polaris (VI, GFX8, DCE 11.2): plan of 2026-11-16

User decision (2026-11-16): "we need Polaris for the iMac AND the MacBook
Pro!" Targets: the Radeon Pro 555/560 (Polaris 11 / Polaris 21, PCI
1002:67ef and relatives, CHIP_POLARIS11) in the 555/560 iMac and in the
MacBookPro14,3. Same silicon and the same driver for both; the MacBook adds
gmux (the MacBook session's applegmux) and Kaby Lake i915n next to it.
Plan context: `../mac-unified-stack-plan-2026-11-14.md` section 5 (step D,
with the Linux v7.2 sizing). Host names and addresses: `../hosts.local.md`.

## What Linux v7.2 does for Polaris 11

`vi_set_ip_blocks` (vi.c:2106): vi_common, gmc_v8_1, tonga_ih, gfx_v8_0,
sdma_v3_1, pp_smu (powerplay, SMU7), then **a display block only if**
`enable_virtual_display` (vkms) or `CONFIG_DRM_AMD_DC` with DC support,
then uvd_v6_3 and vce_v3_4. Without DC and without virtual display, the
GPU attaches with **no display block at all**: a headless amdgpu, exactly
what milestone 1 needs, with no code change.

Every IP block of that list is already compiled by today's SI
configuration (tus.txt: vi.c, gmc_v8_0.c, tonga_ih.c, gfx_v8_0.c,
sdma_v3_0.c, uvd_v6_0.c, vce_v3_0.c, smu7_hwmgr, polaris10_smumgr,
smu7_smumgr, polaris_baco). The DRM helpers that DC needs (atomic helper,
DP helper, DP MST, DSC, SCDC, dual mode, HDCP helper, EDID, damage, self
refresh) are already in drm_kms (i915n uses them).

Firmware requested for Polaris 11 (MODULE_FIRMWARE and the UVD/VCE
defines): polaris11_{ce,ce_2,me,me_2,pfp,pfp_2,mec,mec_2,mec2,mec2_2,rlc,
sdma,sdma1,smc,smc_sk,k_smc,k2_smc,mc,k_mc,uvd,vce}.bin; the same set for
polaris10, and for polaris12 (plus polaris12_32_mc, no k2_smc/smc_sk).

## Milestones

Each test is its own package version and boot environment, one test at a
time, each install and reboot on the user's OK.

**M0 Preparation (P52, no illumos needed; starts today)**
- `system/firmware/amdgpu-polaris`: a component from the pristine
  linux-firmware release (20261019), polaris10/11/12 files only, licence
  LICENSE.amdgpu, installed to kernel/firmware/amdgpu (illumos-drm's
  loader path, as the Tahiti files). Its own package, not inside amdgpu.
- A read-only stage-1 check for the Polaris iMac, as
  `macpro-stage1-check.sh`: smbios model, `prtconf -dD` (GPU and audio
  function IDs, subsystem IDs), the ACPI table list (VFCT present? one
  image or more?), the boot framebuffer (address, size, mode; which BAR),
  apple_gmux/APP000B absent. VBIOS source decides M1: VFCT through patch
  0008 as on the Mac Pro, or the PCI ROM / ATRM if there is no VFCT.
- A compile-check setup on the P52: the illumos-drm tree, the VM's
  /usr/include and the LinuxKPI headers copied over, the flags of
  `flags.sh`, gcc -nostdinc; it must reproduce the VM's results on a
  few SI TUs before it is trusted. Used for M3's 228 DC TUs, so the VM
  is only needed for real module builds and links.

**M1 Headless attach on the 555/560 iMac** (one VM build slot)
- PCI ID: no aliases shipped (as for Tahiti); `update_drv -a` with the
  iMac's exact compatible name, in the test BE only.
- Console: `amdgpu_con_*` must leave the firmware console alone on
  non-DCE6 ASICs (the KMS console is DCE6-only today; the panic hook
  already checks `asic_type > CHIP_HAINAN`; attach_early/late must too).
- The firmware framebuffer lives in VRAM of the same GPU: amdgpu must
  keep that range reserved (stolen VGA size from the boot framebuffer,
  not the 9 MB default: a 4K panel at 32 bpp is ~37 MB), or the console
  is overwritten by the first VRAM allocations. Test over ssh in any case.
- Pass: all ring and IB tests (gfx, compute, sdma0/1, uvd, vce), the
  render node, `amdtest`, `gbmtest`/`egltri` with radeonsi offscreen
  (Mesa 26.2.7), powerplay up (SMU7 firmware loaded, sclk/mclk levels).
  Fallback if SMU7 trips: `amdgpu.dpm=0` in amdgpu.conf for the test.

**M2 Powerplay under load**: clocks rise and fall (gpuburn), temperatures
sane, no hang at idle; BACO/runtime PM stays off. The iMac's fans belong to
the SMC (applesmc-fancurve), not to the GPU.

**M3 Display Core for DCE 11.2** (the large port; P52 first)
- gen-tus.mk: `CONFIG_DRM_AMD_DC := y` (DC_FP, DC_SI, HDCP, secure display
  off): 228 more TUs (`polaris-dc-tus-7.2.txt`), all MIT.
- `dc_fpu_begin/end`: a stub that panics if ever reached (DSC/rc_calc is
  DCN-only, never on DCE 11.2), or the real kernel_fpu_begin/end the
  LinuxKPI already maps (would open DC_FP and DCN later, e.g. the
  maintainer's RX 9070).
- Compile all DC TUs on the P52 setup, fix headers in the LinuxKPI, then
  one link on the VM.

**M4 Display on the iMac**: DC modeset of the internal panel (eDP, 4K
class), the KMS console on DC (con_kms with DC's plane/surface instead of
dce_v6_0 registers, takeover from the boot framebuffer, panic path), VTs.

**M5 Desktop**: Xorg 21.1.25 modesetting + glamor on radeonsi, GNOME, DP
audio through DC's audio path and audiohd-apple, then UVD/VCE (VA-API
needs a libva component).

**M6 MacBookPro14,3**: the same driver; the panel is behind gmux (the
MacBook session's applegmux: backlight, mux state); i915n Kaby Lake for
the iGPU side. Test once its USB Ethernet adapter is there, or from a
test stick the MacBook session builds.

## State

- 2026-11-16: plan written. M0 firmware: `packages/system/amdgpu-polaris-
  firmware` (Makefile, licence = the pristine LICENSE.amdgpu, p5m with
  the 62 files of the archive, which are exactly the names Linux v7.2
  requests); archive linux-firmware-20261019.tar.xz on the P52 (sha256
  matches kernel.org's sha256sums.asc). Not built yet: build, sample-
  manifest check and publish on the VM together with the M1 module build
  (one slot). M0 check script: `polaris-stage1-check.sh`, tried
  read-only on the OI VM (runs clean, writes no files). The P52
  compile-check setup is next.

## Open points

- Which 555/560 iMac (iMac18,2 2017 or iMac19,2 2019), and whether it has
  OI installed and reachable with the key: not in hosts.local.md yet.
- The VBIOS source on that iMac (M0 check).
- Polaris 10/20 (iMac19,1's 570X..580X) is the same code with polaris10
  firmware; it comes for free once Polaris 11 works.
