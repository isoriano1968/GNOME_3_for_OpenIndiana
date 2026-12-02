# MacBook Pro 16,1 on OpenIndiana: plan

Status: planning, 2026-11-19. Next Mac target after the Chromium/VSCodium/
WebRTC work on the MacBook Pro 14,3 is finished. Nothing started; no
hardware in hand yet. Effort figures are estimates, not measurements.

## Target machine

| Part | Model | Notes |
|---|---|---|
| CPU | Intel i9-9880H (8C/16T) or i9-9980HK | Coffee Lake; check APIX like on the 14,3 (apix_enable=0 was needed there) |
| GPU | AMD Radeon Pro 5500M, 8 GB GDDR6 | Navi 14 (RDNA1, gfx10), VCN 2.0, DCN 2.0, SMU 11, PSP 11 |
| RAM | 64 GB DDR4-2666 | |
| SSD | 1 TB, Apple ANS2 behind the T2 | PCI 106b:2005, not standard NVMe |
| T2 | Apple T2 (BCE) | keyboard, trackpad, audio, Touch Bar, camera, SMC behind it |
| Wi-Fi | Broadcom BCM4364 | no illumos driver: urtwn USB stick meanwhile |

Gain over the 14,3 (i7-7700HQ, Pro 560): CPU about 2-2.5x, GPU about
2.5-3x, VP9 + 8K hardware decode (VCN 2), 4x RAM.

## Goal: dual boot on the internal SSD

Like the 14,3 (OI on the internal NVMe; the stick only for installing).

1. macOS Recovery (Cmd+R) > Startup Security Utility: "No Security",
   "Allow booting from external media".
2. Time Machine backup of macOS.
3. Disk Utility: shrink the APFS container; about 300 GB macOS, about
   700 GB left free (unformatted) for OI.
4. Boot the OI installer from USB (Option at power-on), install into the
   free space as its own GPT partition (rpool). Needs step "ANS2" below.
5. OI's loader into the shared ESP next to Apple's files; choose with
   Option at power-on or macOS Startup Disk; optional rEFInd.
6. T2 hardware encryption of the internal SSD is transparent to OI.

## Driver work, in order

Blueprints: Linux mainline + the t2linux project (t2linux.org,
github.com/t2linux). Port as illumos modules in our oi-local packages,
tested in a BE; no full illumos build as the system.

### 1. Apple ANS2 NVMe quirks (small-medium) — key for the dual boot
illumos nvme(4D) for 106b:2005, after Linux drivers/nvme/host/pci.c:
single interrupt vector, 128-byte submission queue entries, shared tags
between admin and I/O queues, own command-ID generation, IDENTIFY CNS
quirk. Without it the installer does not see the internal SSD.
Test path: OI live stick on the 16,1, then install.

### 2. applesmc over MMIO (small)
T2 Macs expose the SMC through ACPI MMIO, not the 0x300 I/O port. Our
applesmc (driver/sensor/applesmc) gets the MMIO path (Linux applesmc T2
MMIO support). Important here: i9 + 5500M run hot. Fan control: let the
SMC run auto; our applesmc-fancurve stays off (see 14,3 lesson
2026-11-19: it started at 70 °C and kept the fans up).

### 3. T2 BCE driver (large)
Port of t2linux apple-bce: the T2's PCIe mailbox + virtual USB host
controller (VHCI). Gives the internal keyboard, trackpad (Magic-Trackpad-
style HID), audio (T2 audio over BCE, no HDA codec; our audiohd work does
not apply), camera (UVC over BCE: usbvc then works), Touch Bar (after
BCE; Linux appletbdrm / hid-appletb-kbd, tiny-dfr). Until then: USB
keyboard and mouse. Without the Touch Bar there is no Esc or F-keys on the
internal keyboard.

### 4. amdgpu Navi 14 (large) — extension of our amdgpu port
Our port does Polaris (gfx8/VI). Navi 14 needs the gfx10 path: GFX 10.1,
SDMA 5.0, DCN 2.0 display (DC), VCN 2.0, SMU 11 (navi10_ppt), PSP 11
firmware loading (Polaris did not need PSP), GFXOFF/power gating, plus
the navi14_* firmware from linux-firmware into our firmware package.
Userland is ready: Mesa 26.2.7 radeonsi supports gfx10 and VA-API on
VCN 2; libdrm amdgpu.ids knows the 5500M; Xorg modesetting + glamor
unchanged. Overlaps with the iMac 2019/20 Navi plan (amd-gpu-driver-plan).

### Not planned yet
Wi-Fi BCM4364 (brcmfmac port, firmware from macOS), Thunderbolt 3
hot-plug, suspend/resume on T2.

## First steps when the machine is there
1. macOS: hardware inventory (System Information, ioreg), save ACPI tables.
2. Linux t2linux live stick: lspci -nnvv, dmesg, acpidump. Reference for
   every device.
3. OI live stick (our MacBook stick image, external keyboard): prtconf -v,
   pcitool, what attaches, APIX on/off.
4. Then driver 1 (ANS2), install, dual boot; then 2, 3, 4.
