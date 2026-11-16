# Polaris M1 on the 555 iMac, from a USB stick (plan of 2026-11-16)

The user (2026-11-16): the iMac with the Radeon (Pro) 555 has no OI; the
test runs from a USB stick. The stick is the installer session's OI-Apple
image on osnet 23395 (its notes: `../oi-apple-installer-eval.md`,
`../macbookpro-test-medium.md`), with the Polaris pieces added. Nothing is
installed on the iMac's own disk; macOS stays untouched. Host details go
to `../hosts.local.md` once the iMac has an address.

## On the stick (to be confirmed with the installer session)

| piece | where from | note |
|---|---|---|
| illumos-drm with amdgpu (drm_core, linuxkpi, drm_helpers, drm_kms, amdgpu) | series tree, branch amdgpu/polaris-m1 (Nov 15 series + the no-display-block console guard) | **no PCI aliases**: amdgpu does not attach at boot |
| system/firmware/amdgpu-polaris | packages/system/amdgpu-polaris-firmware (linux-firmware 20261019) | /kernel/firmware/amdgpu/polaris1[0-2]_*.bin |
| polaris-stage1-check.sh | this directory | read-only |
| bge with the 57766 fixes | ports/bge-57766, rebuilt for 23395 by the installer session | network for ssh from the P52 |

Not on this stick: amdtest/gbmtest (amdgpu's own ring and IB tests at
attach are enough for M1). Output goes to a third MBR partition, FAT32
"OIDATA", that the user adds after the dd on the P52; live OI mounts it
with `mount -F pcfs /dev/dsk/<stick>p3 /mnt`. The user runs dd, sfdisk
and mkfs (sudo on the P52 needs his password), to the stick's by-id path,
never /dev/sda.

## Stage 1: facts only (no driver attached)

1. Boot the iMac from the stick (Option key, "EFI Boot").
2. Log in on the console, then `sudo sh /path/to/polaris-stage1-check.sh >
   <stick partition>/polaris-stage1.txt 2>&1`, or over ssh from the P52
   if the network is up.
3. From the output: model (iMac18,2 or 19,2), the GPU's PCI ID and
   subsystem ID, the full `compatible` list (the alias for stage 2),
   VFCT present (VBIOS source), the boot framebuffer (mode, size, address
   inside the GPU's BAR0), gmux absent.

Stop here if there is no VFCT and no ROM: the driver would fail to find a
VBIOS; that needs its own fix first.

## Stage 2: headless attach (only on the user's OK, one try per boot)

- Nothing is saved across a panic on a live stick (no dump device):
  follow the attach from the P52 over ssh (`dmesg` in a loop), and take a
  photo of the screen if it panics.
- `sudo update_drv -a -i '"pci1002,67ef.106b.XXXX"' amdgpu` with the
  exact first `compatible` entry from stage 1 (the live system only; it is
  gone after the reboot).
- Expected: amdgpu attaches, loads the polaris11 firmware, the ring and
  IB tests pass (gfx, compute, sdma0/1, uvd, vce), SMU7 starts; the
  console stays on screen (no display block: amdgpu does not touch the
  display engine; the framebuffer's VRAM range is reserved).
- Then: `ls /dev/dri`, `amdtest` (GEM, CS on gfx and sdma), optionally
  `gbmtest` with Mesa's radeonsi (only if Mesa 26.2.7 is on the stick).
- Fallback if SMU7 trips: `amdgpu.dpm=0` (in /kernel/drv/amdgpu.conf on
  the live root) and retry after a reboot.

## Results

(none yet)
