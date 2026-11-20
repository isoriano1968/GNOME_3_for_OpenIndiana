<!--
Draft of the full public README of the OI Mac work (MacBookPro14,1/14,2/14,3).
Not published.  [to confirm] marks facts the sources did not settle, to be
checked against the final r1 build before release.  Public text: first
person, author only as isoriano1968, no machine names, addresses or paths.
Section 1 grows out of README-draft.md in this folder.
-->

# OpenIndiana on the 2017 MacBook Pro

This is my work to run OpenIndiana Hipster (illumos) on the 2017 MacBook
Pro: a live USB stick image, the drivers the Mac needs, a GNOME 45 desktop
with hardware-accelerated graphics on the 15" model, and the packages and
patches behind them. Everything is built as packages (IPS), from pristine
upstream sources plus patches, the way OpenIndiana builds its own.

Author: isoriano1968. Nothing here is an official OpenIndiana or illumos
release.

| Mac | Model | Status |
|---|---|---|
| MacBook Pro 15" 2017, Touch Bar | MacBookPro14,3 | tested by me |
| MacBook Pro 13" 2017, two Thunderbolt ports | MacBookPro14,1 | should work, untested |
| MacBook Pro 13" 2017, four Thunderbolt ports, Touch Bar | MacBookPro14,2 | should work, untested |

Contents:

1. Try it
2. Hardware status
3. Changes to the operating system (illumos-gate) and kernel drivers
4. Userland components
5. Where the sources and patches are
6. How to rebuild
7. Upstream status
8. Known limits, credits and licences

---

## 1. Try it

You can start the Mac from the stick and try OpenIndiana with GNOME
without changing anything on the Mac. If you like it, you can install it
to the internal SSD from the live desktop.

The image detects what your Mac has: Touch Bar or not, Intel graphics
only or Intel plus Radeon. Drivers bind only to hardware that is present.

### What you need

- a USB stick of at least 8 GB (everything on it is erased). The ISO is
  about 5-6 GB [to confirm: final size];
- for the MacBook's USB-C ports, a USB-C stick or a USB-C adapter;
- a network, if you want one (all of these must be plugged in **before
  power-on**: illumos does not hot-plug devices on the Mac's
  Thunderbolt/USB-C controller [to confirm for each adapter]):
  - a USB Ethernet adapter with an ASIX AX88772 or AX88772A chip (for
    example Apple's USB Ethernet Adapter, USB ID 05ac:1402), or one that
    offers CDC-ECM as its first configuration;
  - or a USB Wi-Fi stick with a Realtek RTL8188EU/RTL8188EUS (for example
    TP-Link TL-WN725N v2/v3) or RTL8192EU chip (the RTL8192EU is
    untested);
  - the internal Wi-Fi (Broadcom BCM43602) does not work yet.
- If you use a USB keyboard: connect it with a direct USB-C cable. A
  USB-A to USB-C adapter made my Apple keyboard reconnect in a loop. The
  internal keyboard works without it.

### 1.1 Download

The image is on this repository's [Releases](../../releases) page. GitHub
limits a file to 2 GB, so it comes in parts. Download all
`oi-mac-live-<version>.iso.part-*` files and
`oi-mac-live-<version>.iso.sha256` into one folder.

### 1.2 Join and check

macOS or Linux, in a terminal in that folder:

```bash
cat oi-mac-live-<version>.iso.part-* > oi-mac-live-<version>.iso
```

```bash
shasum -a 256 -c oi-mac-live-<version>.iso.sha256
```

(On Linux `sha256sum -c` works as well.) It must say `OK`. If it does
not, download the parts again.

Windows, in PowerShell in that folder:

```powershell
cmd /c copy /b "oi-mac-live-<version>.iso.part-*" "oi-mac-live-<version>.iso"
Get-FileHash oi-mac-live-<version>.iso -Algorithm SHA256
```

Compare the hash with the one in the `.sha256` file.

### 1.3 Write the stick

This erases the whole stick. Take care to choose the stick, not a disk of
your computer.

**macOS:** plug in the stick, then find its name (for example `disk4`):

```bash
diskutil list external
```

```bash
diskutil unmountDisk /dev/disk4
```

```bash
sudo dd if=oi-mac-live-<version>.iso of=/dev/rdisk4 bs=4m
```

(`rdisk4` with an `r`: much faster.) When it is done:
`diskutil eject /dev/disk4`.

**Linux:** find the stick with `lsblk` (for example `/dev/sdb`), then:

```bash
sudo dd if=oi-mac-live-<version>.iso of=/dev/sdb bs=4M conv=fsync status=progress
```

**Windows:** use [Rufus](https://rufus.ie): choose the stick and the ISO,
and when Rufus asks, choose **DD image mode** (not ISO mode).

### 1.4 Start the Mac from the stick

1. Shut the Mac down and plug in the stick (and the network adapter).
2. Press the power button and hold the **Option (⌥)** key right away.
3. Choose **EFI Boot** (the yellow USB icon).
4. The OpenIndiana boot menu appears; it starts by itself after a few
   seconds.

OpenIndiana asks for your keyboard layout and language on the console;
then GNOME starts and logs you in as the live user `jack`. [to confirm:
keyboard prompt and auto-login on the final build]

The 2017 models have the T1 chip, not the T2, so no Startup Security
setting is needed. If the Mac does not show the stick, try another USB-C
port or another stick.

**Keys:** the Touch Bar models have no physical Esc or F-keys, and the
Touch Bar may stay dark (section 2). The internal keyboard has an Fn layer
for this: **Fn + the key left of 1** is Esc, **Fn+1 ... Fn+=** are F1-F12,
Fn+Backspace is Delete, Fn+Return is Insert, and Fn+arrows are
Home/End/Page Up/Page Down. It works on the console and in X.

### Boot menu

| Entry | What it does |
|---|---|
| Boot OpenIndiana (default) | normal start, all CPUs |
| Safe mode (OI Extras) | two CPUs and the simple firmware framebuffer: use it if the normal start hangs |

OpenIndiana's own entries (boot options, boot environments, the loader
prompt) are there as usual.

### 1.5 Install

Double-click **Install OpenIndiana** on the desktop. It opens
OpenIndiana's installer in a terminal [to confirm: text installer or the
graphical one on the final build]. In the text installer F2 continues and
F3 goes back; on the Mac keyboard that is Fn+2 and Fn+3 (Esc+2 and Esc+3
work too).

1. Choose the disk. The internal SSD is an NVMe disk with 4096-byte
   sectors.
2. **Everything on the disk you choose is erased, macOS included.** Keep
   a backup.
3. Give your time zone, your user name and password, and a root
   password.
4. When it is done, restart without the stick.

**Before you install over the internal SSD, read this.** The T1 chip has
no firmware of its own. At every power-on the Mac loads it from the
folder `EFI/APPLE/EMBEDDEDOS` on the internal disk's EFI partition. A
whole-disk install makes a new EFI partition, so that folder is gone, and
from then on the Touch Bar stays dark (and so do the other T1 functions)
until macOS is installed again, which writes it back. The installer does
not keep it yet [to confirm before release]. If you want to keep the Touch
Bar, copy the `EFI/APPLE` folder from macOS first.

Installing to an external USB SSD (and keeping macOS on the internal one)
needs the USB root-disk fix of section 3 (patches 0001/0002), which is not
in this image yet [to confirm]. Until it is, install to the internal SSD.

### 1.6 First start

The first start from the disk finishes the setup by itself: the live
auto-login of `jack` is handed to the user you created (or turned off),
and the log goes to `/var/log/oi-apple-firstboot.log`. The SSH host keys
of your system are made on your Mac, never on the image. [to confirm:
first-boot steps on the final build]

After the install the Option boot picker lists the internal disk, so no
`bless` from macOS is needed (the 4Kn EFI partition fix of section 3).

The installed system uses OpenIndiana's public repositories (hipster, and
hipster-encumbered for the media codecs) plus the Mac packages from the
package archive on the stick:

```bash
pkg update
```

The video codecs (VLC, ffmpeg with H.264/HEVC, the GStreamer libav, bad
and ugly plugins) are not on the image. They come as a separate release
asset, `oi-mac-r1-codecs.p5p` [to confirm: name]. With the network up:

```bash
pfexec pkg set-publisher -g oi-mac-r1-codecs.p5p oi-local
pfexec pkg install media/vlc
```

### Rollback

Every update makes a new boot environment. If one does not start, hold
**Option** at power-on, start the disk, and choose the older boot
environment in the boot menu (**Boot Environments**), or on a running
system:

```bash
beadm list
```

```bash
pfexec beadm activate <older one>
```

### Security notes

- The live user `jack` has no password on the live system [to confirm]
  and may use sudo without one, on the live stick only. Anything you do
  there is gone after a restart.
- The installed system has only the user you create; `jack` and his sudo
  rule are not on it.
- No remote login (ssh) is started, on the stick or on the installed
  system, until you turn it on yourself.
- I check every image with an automatic privacy scan before release: no
  accounts, keys, network settings, build paths or names of my machines
  are in it.

### Problems

Please open an issue in this repository with your Mac's model (Apple menu
> About This Mac > System Report > Model Identifier) and what you saw.

---

## 2. Hardware status

"Works" means tested by me on the MacBookPro14,3. The 13" models
(14,1, 14,2) are untested.

| Device | Chip | Driver / package | Status | Notes |
|---|---|---|---|---|
| CPU | Intel Core i7-7700HQ (Kaby Lake-H), 4 cores / 8 threads (14,3) | kernel; `system/apple/macbookpro-2017` | works | All 8 threads start with the pcplusmp interrupt module (`apix_enable = 0`, an `/etc/system.d` fragment). With apix the start of the other CPUs hung. |
| Internal SSD | Apple/Samsung NVMe, 4096-byte sectors | `nvme` (stock) | works | Found by the stock driver. Booting from it needed the 4Kn EFI partition fix (patches 0007/0008). |
| Keyboard | Apple topcase on Intel LPSS SPI (ACPI APP000D) | `driver/input/atopcase` | works | Console, VTs and X. Fn layer for Esc and F-keys; ISO key swap. |
| Trackpad | same topcase | `driver/input/atopcase` | works | Multitouch mode: two-finger scrolling, tap to click, two-finger right click, made by the driver. Settings in "Keyboard & Trackpad". No gestures beyond these. |
| Keyboard backlight | same topcase | `driver/input/atopcase`, `mac-input` | works [to confirm] | Set from "Keyboard & Trackpad" (atopcasectl). |
| Touch Bar (14,2, 14,3) | Apple T1 "iBridge", USB 05ac:8600 | `driver/input/appletb` | not yet tested | The driver turns the bar on in F-key mode. On my Mac the T1 lost its firmware with the whole-disk install (section 1.5), so the bar is dark and the driver only reports "T1 in recovery mode". |
| Display, 15" | Radeon Pro 555/560 (Polaris 11, DCE 11.2) | illumos-drm `amdgpu` with Display Core, `amdgpu-polaris` firmware | works | eDP panel at 2880x1800 through DC, radeonsi (OpenGL 4.6 / GLES 3.2) in Mesa 26, power management (DPM) on. |
| Video decode, 15" | Polaris UVD | Mesa VA-API (radeonsi), libva | works | H.264, HEVC Main/Main10, MPEG-2, VC-1, JPEG. 4K60 H.264 plays smoothly in Showtime with zero-copy (DMA-BUF). Chromium and VLC use it. |
| Video encode, 15" | Polaris VCE | Mesa VA-API | partly | libva's 720p H.264/HEVC samples encode. ffmpeg's h264_vaapi encode hung the VCE once, and the GPU could not recover. Off by default in Chromium. |
| Intel graphics, 15" | HD 630 | none | not used | Apple's firmware gives the panel to the Radeon and hides the Intel GPU. |
| Display, 13" | Intel Iris Plus 640/650 | firmware framebuffer (`xorg-video-illumosfb`) | partly [to confirm] | No illumos KMS driver for Kaby Lake displays yet (i915n's display covers older generations), so no 3D acceleration and no brightness control. |
| Panel backlight, 15" | Apple gmux (ACPI APP000B, indexed) | `driver/graphics/applegmux` | works [to confirm] | `gmuxctl` and the brightness slider in "Keyboard & Trackpad". The gmux is read only otherwise: no GPU switching. |
| HiDPI | Retina panel | `system/apple/hidpi`, `system/font/console/spleen` | works | Spleen 16x32 console font, GNOME at scale 2 (GDM too). |
| Speakers | Cirrus CS8409 bridge, 4 x MAX98706 amplifiers | `driver/audio/audiohd` (our build) | works | Speakers at -6 dB by default. |
| Headphones | CS42L83 behind the CS8409 | same | works | Plug detection switches between speakers and headphones. |
| Microphones | internal DMIC, headset mic | same | not yet [to confirm] | Not part of the first CS8409 step. |
| HDMI/DP audio | Radeon HDMI codec | same | [to confirm] | The codec shows up as a second audio device. |
| SMC, fans | Apple SMC (port I/O), fan keys of type `flt ` | `driver/sensor/applesmc`, `system/applesmc-fancurve` | works [to confirm] | Temperatures as ksensors, `smcstat`, `smcfan` presets, and a fan curve service on top. |
| Sensors app | - | `desktop/system-monitor/mac-sensors` | [to confirm] | Left out of the plan for the image because of an open bug with 8 CPUs; the image manifest still lists it. |
| Webcam, USB | UVC cameras | `driver/graphics/usbvc` (our build) | works | Tested with a Logitech C920: 720p30 MJPG, GStreamer v4l2src, Cheese, WebRTC in Chromium. |
| Internal camera | FaceTime HD [to confirm: through the T1] | none | not yet | |
| Wi-Fi, internal | Broadcom BCM43602 (FullMAC, PCIe) | none | not yet | A port of OpenBSD's bwfm would be a project of its own. |
| Wi-Fi, USB | Realtek RTL8188EU/EUS/ETV, RTL8192EU | `driver/network/urtwn`, `system/firmware/urtwn` | works (RTL8188EUS) | 2.4 GHz, 802.11b/g/n, WPA2-PSK through wpad, NWAM. The RTL8192EU is untested. |
| Ethernet, USB | ASIX AX88772/AX88772A; CDC-ECM | `axf`, `usbecm` (stock) | works [to confirm on the MacBook] | Most current gigabit adapters (AX88179, RTL8153 in native mode) have no illumos driver. |
| Ethernet, Thunderbolt | Apple Thunderbolt Gigabit (BCM57762) | `bge` | not usable | illumos has no Thunderbolt driver. |
| Thunderbolt 3 / USB-C | Intel Alpine Ridge | `xhci` (stock) | partly | USB devices plugged in at boot work; hot-plug is not expected to work; no Thunderbolt devices. |
| Battery, AC, lid | ACPI | `acpi_drv` (stock) | [to confirm] | |
| Sleep / suspend | - | - | not yet | |
| Bluetooth | Broadcom, USB | none | not yet | illumos has no Bluetooth stack. |
| Touch ID | T1 | none | not planned | |

---

## 3. Changes to the operating system and kernel drivers

### 3.1 osnet-apple: patches to illumos-gate

`packages/system/osnet-apple` rebuilds OpenIndiana's osnet build 23395
as a whole (illumos-gate 586678ac1b, the commit of that build) with
OpenIndiana's own illumos-gate patches, settings and overlay files from
oi-userland first, and then these patches. It republishes the affected
packages under their own names (driver/usb, system/kernel/platform,
system/boot/loader, SUNWcs, system/extended-system-utilities,
driver/network/bge) at version 23395.1 and later, tied to osnet 23395, so a
newer osnet waits for a rebuild instead of silently putting stock files
back.

| Patch | Package | What and why |
|---|---|---|
| 0001 hubd: USB root disk moves to another port | driver/usb | Before root is mounted, USB ports are only enumerated on demand, so a search for the root pool never finds a USB disk whose device path changed (another port, another machine). The hub now enumerates every connected port first. Needed for a root pool on a USB disk. |
| 0002 hubd: attach-time pass resets the USB root disk | driver/usb | The hub's attach-time pass treated the already-enumerated root disk as re-plugged, posted a removal and reset the port under the mounted root. It now configures such devices in place. |
| 0003 console on the GPU that owns the UEFI framebuffer | system/kernel/platform | With two display devices, illumos could take the wrong one for the console and the screen froze (seen on the Mac Pro 2013). The console is now the device that owns the boot framebuffer. |
| 0004 mp_startup: report a CPU that stops during startup | system/kernel/platform | A CPU that stops after reaching the kernel left the boot hanging without a word. The control CPU now reports, after 5 s, which CPU stopped in which startup step. A diagnostic; it found the MacBook's CPU start hang. |
| 0005 boot_fb: glyph buffer for fonts up to 32x64 | system/kernel/platform | The kernel's early console buffer was sized for 16x32 glyphs; a 32x64 font (for Retina panels) overflowed it and panicked the kernel. |
| 0006 loader: loadfont of a known font size | system/boot/loader | `loadfont` of a font whose size the loader already had (or the same font twice, as from a `loader.conf` exec line) did not make it the manual font, so the loader kept its automatic choice. |
| 0007 installboot: ESP on 4Kn disks | SUNWcs | On a disk with 4096-byte sectors the installer's 256 MB EFI partition has only 65,536 sectors, too few for FAT32. installboot ignored mkfs's failure, wrote no boot loader, and reported nothing. It now checks mkfs, falls back to FAT16, and reports a failed mount. This is why the MacBook's internal SSD did not boot after a stock install. |
| 0008 mkfs_pcfs: FAT32 minimum clusters | system/extended-system-utilities | mkfs refuses a FAT32 with too few clusters (readers would take it for FAT16) and suggests `-o fat=16`. |
| 0009 bge: BCM57766 status block and rings below 2 GB | driver/network/bge | The BCM57766 can raise a spurious DMA address overflow and reset; a 31-bit DMA mask avoids it, as Linux tg3 does. For the iMac 2019; the MacBook has no wired port. |
| 0010 bge: BCM57765-family read DMA mode | driver/network/bge | The read-DMA settings as tg3 sets them for this family. |
| 0011 bge: warn about Broadcom's placeholder MAC address | driver/network/bge | Boards without NVRAM (T2 Macs) report 00:10:18:00:00:00; bge now warns and points at `local-mac-address`. |
| 0012 boot: no build host paths in the loaders | system/boot/loader | The loaders carry `__FILE__` in messages; `-ffile-prefix-map` keeps the build directory out of them (reproducible builds). |

What the r1 image carries: the loader and SUNWcs from osnet-apple (0006,
0007, 0012); the rest of osnet is stock 23395 [to confirm, see the notes
at the end]. So the image uses the 16x32 console font (0005 is not in), and
the CPU start problem is handled by `apix_enable = 0`, not by 0004.

### 3.2 Out-of-tree kernel drivers (ports/)

Each is built out of tree with the kernel flags of illumos-gate's own
makefiles, against the pristine illumos-gate snapshot of the running OS
build, and packaged on its own. `gmake check` verifies that every
undefined symbol is defined by the kernel. Where a driver replaces a stock
file, the package keeps the stock name at a higher revision (e.g.
driver/audio/audiohd 23395.10).

| Port | Package | What and why |
|---|---|---|
| `ports/atopcase` | driver/input/atopcase | New. The 2015-2017 MacBooks' keyboard and trackpad are on an SPI bus, and illumos has no SPI support at all, so the stock installer had no keyboard. A port of FreeBSD's atopcase(4) and intelspi(4): polled LPSS SPI transfers, the topcase packet protocol, ACPI GPE events or polling. The keyboard is a kbtrans console keyboard (USB keymap) linked under conskbd; the trackpad is a VUID mouse on `/dev/atopcase/mouse` for Xorg, in multitouch mode with scrolling and taps made in the driver. `atopcasectl` and an SMF service apply the settings. |
| `ports/appletb` | driver/input/appletb | New. Turns on the T1 Touch Bar (05ac:8600) in F-key mode with two USB control requests; the keys themselves go through hid and usbkbm. Names a T1 in recovery mode (05ac:1281) instead of staying silent. Linux's apple-ib-tb was a protocol reference only. |
| `ports/applegmux` | driver/graphics/applegmux | New. The gmux of the dual-GPU MacBook Pros (and the Mac Pro 2013): panel backlight through `/dev/applegmux` and `gmuxctl`, mux state read only. Classic, indexed and T2 gmux interfaces. Never switches GPUs. |
| `ports/applesmc` | driver/sensor/applesmc | New driver for the Apple SMC: temperatures as ksensors, every key through `/dev/applesmc`, `smcstat`, and fan minimum presets through `smcfan` (SMF service, rights profile). Patch 0003 adds fans whose keys are `flt ` instead of `fpe2`, as on the 2016-2017 MacBook Pros, with integer conversion in the kernel. |
| `ports/audiohd-apple` | driver/audio/audiohd | illumos audiohd with: Apple CS4206/7/8 amplifier GPIOs (0001: iMac, MacBook, Mac mini, Mac Pro); HDMI/DP output fixes (0002-0005, 0008); Haswell display audio (0006); a node-range fix (0007); and **0009/0010 for the MacBook Pro 14,3**: the CS8409 is an HDA-to-I2S bridge with an I2C master, and nobody programmed its serial ports, the four MAX98706 amplifiers or the CS42L83 headphone codec, so audio "played" in silence. 0009 programs them in the order macOS does; 0010 sets the speakers to -6 dB. |
| `ports/usbvc-v4l2` | driver/graphics/usbvc | illumos usbvc(4D) with what V4L2 applications (Chromium's WebRTC, GStreamer) need: frame size/interval enumeration, poll(2), frame-based formats, isochronous requests of at most 64 KB (720p failed on xhci), sequence numbers and timestamps, the Linux layouts of `v4l2_buffer` and `v4l2_input`, TRY_FMT, CROPCAP, camera controls, descriptor length checks, several opens (patches 0001-0011). |
| `ports/bge-57766` | (osnet-apple) | The same three bge patches as 0009-0011, as an out-of-tree module for testing. |
| urtwn (the urtwn-illumos tree) | driver/network/urtwn, system/firmware/urtwn | New. OpenBSD's urtwn(4) for RTL8188EU and RTL8192EU sticks; OpenBSD's chip code is kept, the attachment rewritten for illumos USBA, GLDv3 (mac_wifi) and net80211, modelled on illumos' rum and urtw. 802.11n added (MCS 0-7, A-MPDU receive, WMM). Version 0.2 (beta). |

### 3.3 The illumos-drm stack

illumos-drm is the new illumos DRM: a DRM core in Rust with a C facade,
`linuxkpi` (an illumos Linux compatibility layer), the Linux DRM helpers,
and drivers built from Linux sources (i915n so far). I added **amdgpu**
from Linux v7.2 (with TTM and drm_sched), built the same way:

| Package | What |
|---|---|
| driver/graphics/drm-core, drm-helpers, drm-kms, linuxkpi, drmadm | the illumos-drm core and layers, with my additions (dma-buf size on `lseek(SEEK_END)`/`stat`, LinuxKPI pieces for amdgpu and DC) |
| driver/graphics/amdgpu | Linux amdgpu as an illumos module: Southern Islands (Mac Pro 2013) first, then Polaris for the MacBook with **Display Core** (224 DC translation units; DCN 4.01 left out), the console handover from the firmware framebuffer, a guard against a second reset after a failed GPU recovery, and `amdgpu.system` (DPM on; runtime PM, ASPM and HDMI audio off) |
| system/firmware/amdgpu-polaris | the unmodified Polaris microcode from linux-firmware 20261019 |
| x11/library/libdrm, driver/graphics/drm-devlink | libdrm 2.4.134 from OpenIndiana's gfx-drm build, with amdgpu enabled, 16 upstream fixes after 2.4.134, and three illumos patches: amdgpu buffer import takes the dma-buf size from the kernel, `libsync.h` includes `<sys/ioccom.h>`, `amdgpu.ids` installed for marketing names |

Linux parts are MIT; GPL-only Linux files (the virtual display, the
switcheroo handler, two DRM helpers) are not built and are replaced by
MIT stand-ins. One DC header without a licence line (`mod_power.h`) is
carried as a recorded exception.

Versions on the r1 image: drm 0.0.2.7, amdgpu 0.0.2.8, libdrm
2.4.134-2026.0.0.99 [to confirm: the clean rebuild pins amdgpu 0.0.2.10
and libdrm/drm-devlink .103].

---

## 4. Userland components (publisher oi-local)

These replace or add to OpenIndiana hipster packages. Most GNOME pieces
follow Solaris 11.4's GNOME 45 (Oracle's solaris-userland components and
patches), built on oi-userland's build system against OpenIndiana's
libraries. All are X11 only: no Wayland, no systemd; sessions through
ConsoleKit.

### GNOME 45

| Component | Version | Change versus OpenIndiana, and why |
|---|---|---|
| mutter | 45.7 | new in OI; Solaris patches; X11 compositor only. Patch 14: the X11 frames helper exits when its parent dies, and mutter only takes frames from its own helper (after a gnome-shell crash the old helper framed the new compositor's windows). |
| gnome-shell | 45.9 | new; Solaris' ConsoleKit login manager, no NetworkManager or portal helper; built on OI's gjs 1.90 / mozjs-140; Solaris branding patches left out |
| gnome-session | 45.0 | new; ConsoleKit, session file for lightdm too |
| gnome-settings-daemon | 45.1 | new; X11 only, Solaris patches |
| gdm | 45.0.1 | new; all 29 Solaris patches; libgdm as its own package for gnome-shell's login and unlock dialogs |
| gcr-4 | 4.4.0.1 | OI's package plus patch 02: gcr-4's secret exchange never initialised libgcrypt, which then acted as in FIPS mode and aborted gnome-shell on every keyring or secret-storage prompt |
| gnome-control-center | 41.7 | new; Solaris patches (no Users panel, no udisks/WWAN/online accounts) |
| gnome-shell-extensions | 45.2 | GNOME's own set; Removable Drive Menu on by default (plain GNOME 45 shows USB disks nowhere) |
| dash-to-dock | v90 | system-wide, on by default, always visible (v89 broke 45.9's startup animation) |
| evolution-data-server | 3.50.3 | new; the calendar server gnome-shell needs; no online accounts |
| polkit | 125 | new; duktape as rules engine instead of mozjs; ConsoleKit |
| accountsservice | 0.6.55 | new; admin group `staff` |
| colord, colord-gtk, geoclue, libgweather, geocode-glib-2, gnome-autoar, gsound, libportal, libspelling, tinysparql, duktape | various | new libraries the GNOME 45 stack needs (geocode-glib-2 is the libsoup 3 build next to OI's libsoup 2 one) |
| Apps: Files 47.6, Text Editor 47.4, Calculator 47.3, Disk Usage 47.0, Eye of GNOME 45.4, Evince 48.4, File Roller 44.7, Terminal 3.60.0, System Monitor 42.0, Screenshot 41.0, Tweaks 45.1, Cheese 44.1, Showtime 48.1 | | new; newest releases that build against OI's GTK 4.16 / libadwaita 1.6. Showtime is patched for OI's Python 3.9. |
| gnome-backgrounds 47.0, Cantarell 0.301, Adwaita fonts 50.0 | | new; Adwaita Sans/Mono match OI's gsettings schemas 50.1 |
| desktop-cache | 0.2.2 | OI's plus a patch: rebuild `gschemas.compiled` when schema overrides change |
| gtk4 | 4.16.13 | OI's without its "EGL broken" patch, so GDK uses EGL on X11 with Mesa 26; needed for zero-copy video |

### Graphics: Xorg 21.1, Mesa 26

| Component | Version | Change |
|---|---|---|
| x11/server/xorg, xephyr, xserver-common | 21.1.25 | OI has 1.19.7. With glamor and DRI3, from Solaris 11.4's and OI's patches plus one of mine: without a console on the display (a KMS driver owns it) the server no longer opens `/dev/fb`, which made it DRM master on the wrong file. |
| xorg-input-keyboard 1.9.0, xorg-input-mouse 1.9.5 | | rebuilt for the 21.1 input ABI (the mouse with `_REENTRANT`) |
| xorg-video-illumosfb | 0.5 | firmware framebuffer driver for the live system and the 13" models [to confirm: origin of this package] |
| x11/library/mesa | 26.2.7 | OI has 21.3.9. radeonsi (ACO), VA-API (gallium-va). Patches: VA surfaces report and accept LINEAR for Polaris's linear video buffers, and DRI lists LINEAR for YUV formats without a driver modifier query; together they make zero-copy VA decode work. A later revision adds a VCE feedback-size check (not on the image). |
| spirv-tools, libclc, SPIR-V LLVM translator | | needed by Mesa 26 [to confirm which are on the image] |
| library/libva 2.24.1, media/libva-utils 2.24.0 | | new; the VA-API loader (DRM and X11) and test tools; no source changes |

### Audio and video

| Component | Version | Change |
|---|---|---|
| pulseaudio | 17.0 | OI's plus patches 30-34: every `/dev/dspN` (HDMI next to built-in), codec names, Speakers/Headphones ports on audiohd's controls, a card per device (GNOME lists ports only then), playback-only devices opened write-only, HDMI monitor names |
| gstreamer, gst-plugins-good (and bad, ugly, libav) | 1.28.9 | built with `-D_REENTRANT`: GStreamer read the global `errno` on its streaming threads, so v4l2src stopped at another thread's EAGAIN; VA plugin enabled |
| gst-plugins-rs (gtk4 only) | 0.15.4 | `gtk4paintablesink`, which Showtime draws |
| gnome-video-effects | 0.6.0 | Cheese's effects |
| ffmpeg 9.0.2 / ffmpeg-8 8.1.3, VLC 3.0.23 | | with VA-API; in the separate codec archive, not on the image |

### Removable media (HAL) and NTFS

| Component | Change |
|---|---|
| service/hal (23395.3) | OI's HAL with six fixes (`ports/hal-ntfs`): NTFS partitions on MBR disks seen and mountable, volumes on GPT disks probed, FUSE mounts of whole-slice volumes seen, EFI system partitions and ZFS pool members not offered as volumes |
| system/hal/probe-storage-gpt, system/hal/storage-fuse | the GPT probe fix and the FUSE-mount fix for hal-storage-mount/unmount (the desktop's eject failed on NTFS) |
| system/hal/removable-media-policy | D-Bus policy so desktop users (group staff) can mount, unmount and eject |
| system/file-system/ntfsprogs 2026.9.28, fstyp-ntfs 1.0 | ntfsprogs, and a libfstyp module for NTFS (HAL's prober only loads `fstyp.so.1` modules, so it never identified NTFS) |

### Browser and editor

| Package | Version | What |
|---|---|---|
| web/browser/chromium | 150.0.7871.186 (rev 3 on the image) | Chromium on illumos with H.264/AAC, VA-API decode, WebRTC with the camera through usbvc's V4L2, PulseAudio. No sandbox, no crashpad, WebHID off. |
| editor/vscodium | 1.143.17232 | the desktop VSCodium; it bundles its own Electron |
| editor/vscodium-server | 1.143.17232 | the remote (REH) and web server, and `vscodium-web` |
| developer/electron-43 | 43.8.10 (Chromium 150, Node 24) | Electron 43 with node headers; not on the image |
| developer/clang-23 | 23.1.5 | only to build Chromium and Electron (two lld patches); not on the image |

How they are made:

- **Chromium** downloads the pristine release tarball and FreeBSD ports'
  Chromium/Electron patches. The illumos layer is three Python scripts:
  `illumos-gn.py` (the GN platform), `libcxx-illumos.py` and
  `chromium-illumos-src.py` (source fixes, each with its reason), plus new
  `*_solaris.cc` files. `patches-generated/` holds every change as a diff,
  for upstreaming.
- **Electron** follows FreeBSD's `devel/electron43` and uses Chromium's
  illumos layer.
- **VSCodium** uses VS Code patches (a sunos REH target, platform, local
  webviews) and npm-module patches: node-pty for illumos, @parcel/watcher
  with FEN, kerberos, tree-sitter, deviceid, and for the desktop
  gulp-electron, native-keymap and policy-watcher.

### Mac tools (our own code)

| Package | What |
|---|---|
| desktop/preference/mac-input | "Keyboard & Trackpad", a GTK 4 app: tap to click, right click, natural and horizontal scrolling, speeds, palm width, ISO key swap, keyboard backlight (atopcasectl), screen brightness (gmuxctl), keyboard layout for GNOME, the console and the login screen. Root steps through a rights profile for the console user. |
| desktop/system-monitor/mac-sensors | "Mac Sensors", a GTK 4 app: temperatures and fans on a drawing of the Mac, fan presets Auto/Cool/Cooler/Max through smcfan |
| desktop/gnome/apple-media-keys | GNOME media-key defaults for Apple keyboards: Super + F7-F12 |
| system/applesmc-fancurve | an SMF service that raises the fan floor with the CPU/GPU temperature, on top of smcfan; the SMC keeps its own control and protection |
| system/apple/hidpi | Spleen 16x32 console font and GNOME scale 2 for Retina panels |
| system/apple/macbookpro-2017 | the `apix_enable = 0` fragment for `/etc/system.d` |
| system/font/console/spleen | Spleen 2.2.0 console fonts, converted with a vtfontcvt patched for glyphs up to 32 pixels wide |

### Installer media pieces

| Package / tool | What |
|---|---|
| system/oi-apple-live | X on the console keyboard and mouse (HAL does not list atopcase), the live-only pieces (X on the firmware framebuffer, the "Install OpenIndiana" launcher) on the live system only, and the first-boot fixes on the installed one |
| system/apple/oi-apple-updater | `oi-apple-update`: installs the group packages a Mac model needs (`models.conf`) into a new boot environment, and adds the stick's package archive as origin |
| metapackages/oi-apple, group/apple/* | the package groups per area (base, macbook, smc, audio, storage, desktop, gfx-stack, drm-...) |
| consolidation/userland/userland-incorporation (35449.x) | OI's userland incorporation with the version locks of the packages oi-local replaces moved to oi-local's versions, so the image installs them with the locks on |
| `tools/oi-apple-media` | the distro_const manifests (`oi-mac-gnome.xml`), a finalizer (publishers, `/etc/system.d` for the live boot), `build-media.sh`, `privacy-scan.sh`, `qemu-test.sh` |

The image also carries my AMIX cross-development packages (publisher
`amix`), as on my own Mac [to confirm: whether they stay on the public
image].

---

## 5. Where the sources and patches are

All paths are relative to this project's source tree [to confirm: which
public repository carries it].

| What | Where |
|---|---|
| osnet-apple (illumos-gate patches 0001-0012, recipe) | `packages/system/osnet-apple`, `packages/system/osnet-apple/patches` |
| Kernel driver ports | `ports/atopcase`, `ports/appletb`, `ports/applegmux`, `ports/applesmc`, `ports/audiohd-apple`, `ports/usbvc-v4l2`, `ports/bge-57766` |
| HAL fixes | `ports/hal-ntfs`, `ports/hal-gpt-volumes`, `ports/hal-fuse-mounts`, `packages/sysutils/*` |
| Mac apps | `ports/mac-input`, `ports/mac-sensors` |
| urtwn | the urtwn-illumos tree (its own repository [to confirm: not public yet]) |
| amdgpu, Display Core, drm layers | the illumos-drm series-dc tree (Polaris, DC; not published yet); the Southern Islands series is a public branch of my illumos-drm fork [to confirm: branch name to cite] |
| libdrm | OpenIndiana gfx-drm, branch `libdrm-amdgpu` of my fork (`usr/src/common/libdrm`: pristine tarball plus `patches/`) |
| Xorg 21.1, Mesa 26 | oi-userland components `x11/xorg-server` and `x11/mesa`, branches `xorg-server-21` and `mesa-26` of my oi-userland fork |
| GNOME 45, GStreamer, PulseAudio, libva and the other components | `packages/<category>/<name>` (oi-userland style: Makefile, pristine download, `patches/`, `.p5m`, licence) |
| Chromium, Electron, VSCodium | `packages/web/chromium`, `packages/developer/electron-43`, `packages/editor/vscodium`, `packages/editor/vscodium-server`, `ports/chromium`; public repositories oi-chromium, oi-electron, oi-vscodium [to confirm: names] |
| Image build | `tools/oi-apple-media` |
| Build rules | `tools/oi-userland-neutral-paths.patch`, `tools/oi-manifest-gate.sh`, `tools/oi-publish-gate.sh`, `tools/neutral-gcc.sh` |
| Notes and findings | `notes/` [to confirm: which notes are published] |

---

## 6. How to rebuild

Everything builds on OpenIndiana Hipster (osnet 23395). I build in a
VirtualBox VM; Chromium and Electron need about 32 GB of RAM.

### Rules every build follows

- **Pristine source plus patches.** Each component downloads the upstream
  archive (checked by sha256) and applies `patches/`. Nothing is copied in
  by hand.
- **One new revision per build.** A changed build gets a new
  `COMPONENT_REVISION` (or version). The publish gate refuses a version
  the repository already has.
- **No build paths or host names in any package.** `gcc`, `g++` and
  `gas` get `-ffile-prefix-map`/`--debug-prefix-map` (the workspace maps
  to a neutral name, the rest of the home directory to `/build`); Rust
  gets `--remap-path-prefix`; Python byte code is compiled with the
  installed path. The gate greps every manifest and delivered file for the
  home directory, login and host name.
- ON-style builds (illumos-gate, gfx-drm, illumos-drm) also get a neutral
  `DEV_CM` (bldenv writes the login and date into every object's
  `.comment`), and old objects are removed before a clean rebuild (make
  keeps objects whose sources did not change).

### oi-userland components

1. An oi-userland checkout, with `tools/oi-userland-neutral-paths.patch`
   applied to `make-rules` (it adds the prefix maps and makes `ips.mk` run
   `tools/oi-manifest-gate.sh` before every `pkgsend`).
2. Copy `packages/<category>/<name>` to `components/<category>/<name>`.
3. In the component:

```bash
gmake publish
```

   (with `WS_REPO` pointing at your oi-local repository).

### Kernel driver ports

On OpenIndiana, in `ports/<name>`:

```bash
gmake && gmake check && gmake publish
```

Set `REPO` to your repository. `gmake check` runs the unit tests (where a
port has them) and checks every undefined symbol against the kernel.

### osnet-apple

In `packages/system/osnet-apple` (a full illumos nightly, about 45-70
minutes at -j14; it needs a local oi-userland clone for OpenIndiana's own
illumos-gate patches):

```bash
gmake prep build compare lint publish
```

`compare` checks the file lists against OpenIndiana's own 23395 packages.

### illumos-drm and libdrm

- illumos-drm: the series tree, built with its dmake gate, then packaged;
  `tools/neutral-gcc.sh` as compiler for neutral paths.
- libdrm (gfx-drm): bldenv, `make install` with a neutral `DEV_CM`, then
  `make install PKGVERS_BRANCH=…` in `usr/src/pkg`.

### Chromium, Electron, VSCodium

1. Build and install clang-23 first.
2. In the component: `gmake env-prep`, then `JOBS=24 gmake publish`.
3. Plan for 32 GB RAM, about 70 GB disk and 6-10 hours per build;
   Electron's first ThinLTO link alone takes about 6 hours.
4. VSCodium: build vscodium-server first, then vscodium (needs
   electron-43 installed); under an hour each.

The published Chromium and Electron revisions were built by hand on a
prepared tree; a clean end-to-end `gmake publish` has not been run yet.

### The image

On OpenIndiana (distro_const needs root, about 2-2.5 hours, alone on the
machine):

```bash
tools/oi-apple-media/build-media.sh mac
```

It serves the image's own oi-local and amix repositories read-only on
localhost during the build, and its finalizer leaves no build origin in
the image.

Then the release gates, on Linux:

```bash
tools/oi-apple-media/privacy-scan.sh selftest <old test image>
tools/oi-apple-media/privacy-scan.sh iso oi-mac-live-<version>.iso
tools/oi-apple-media/qemu-test.sh live    oi-mac-live-<version>.iso
tools/oi-apple-media/qemu-test.sh install oi-mac-live-<version>.iso <workdir>
tools/oi-apple-media/qemu-test.sh nvme    <workdir>
```

`privacy-scan.sh` fails on any account, key, stored network, host id,
log, package cache, private package origin, or identifier of the builder
in any file of the image (binaries included); `installed` mode checks an
installed system (no `jack`, no `/.livecd`, no password-less sudo).
`qemu-test.sh` boots the image in QEMU/KVM with OVMF as a USB stick on
xHCI and installs to an emulated 4Kn NVMe disk (and a USB disk).

---

## 7. Upstream status

Nothing below has been merged anywhere unless it says so. "Not yet
proposed" means the change is only here.

| Change | Belongs to | Status |
|---|---|---|
| osnet-apple 0001/0002 (hubd, USB root disk) | illumos-gate | issue texts drafted; not yet proposed |
| osnet-apple 0003 (console GPU) | illumos-gate | drafted; not yet proposed |
| osnet-apple 0004 (CPU start reports) | illumos-gate | not yet proposed |
| osnet-apple 0005/0006 (large console fonts) | illumos-gate | not yet proposed |
| osnet-apple 0007/0008 (ESP on 4Kn disks) | illumos-gate | not yet proposed |
| osnet-apple 0009-0011 (bge) | illumos-gate | not yet proposed |
| osnet-apple 0012 (no build paths in the loaders) | illumos-gate | not yet proposed |
| vtfontcvt: glyphs up to 32 pixels wide | illumos-gate | not yet proposed |
| applesmc driver (and its fan patches) | illumos-gate | illumos issue 18700 [to confirm: review state] |
| audiohd Apple CS4206/7 GPIO fix (0001) | illumos-gate | posted to the illumos discuss list for review and testers (2026-11-10); related OpenIndiana issue #16496 |
| audiohd CS8409 (0009/0010), HDMI/DP (0002-0008) | illumos-gate | not yet proposed |
| usbvc V4L2 (0001-0011) | illumos-gate | not yet proposed |
| HAL NTFS/GPT/FUSE fixes | illumos-gate | not yet proposed |
| atopcase, appletb, applegmux | illumos-gate (new drivers) | not yet proposed |
| urtwn | illumos-gate (new driver) | on hold; not yet proposed |
| amdgpu, Southern Islands | illumos-drm | sent to the illumos-drm maintainer (2026-11-15), branch public on my fork |
| amdgpu Polaris with Display Core | illumos-drm | not yet proposed |
| libdrm amdgpu patches | OpenIndiana gfx-drm | branch public on my fork; pull request not yet opened [to confirm] |
| Xorg 21.1.25, Mesa 26.2.x | oi-userland | branches on my fork; not yet proposed |
| Mesa VA LINEAR surfaces, VCE feedback size | Mesa | not yet proposed |
| GStreamer `-D_REENTRANT`, VA plugin on illumos | oi-userland (and GStreamer) | pull requests drafted; not yet proposed |
| libva, libva-utils, ffmpeg/VLC with VA-API | oi-userland | pull requests drafted; not yet proposed |
| gcr-4 libgcrypt initialisation | gcr (GNOME) | not yet reported |
| mutter frames helper lifetime | mutter (GNOME) | not yet reported |
| GNOME 45 stack | oi-userland | not yet proposed |
| Mac Sensors | oi-userland | pull request #28357 (version 1.2) [to confirm: state]; upstream project public |
| neutral build paths + publish gate | oi-userland | not yet proposed |
| Chromium, Electron, VSCodium illumos layers | oi-userland, upstream projects | not yet proposed |

---

## 8. Known limits, credits and licences

### Known limits

- Internal Wi-Fi (BCM43602): no driver. Use USB Ethernet or a supported
  USB Wi-Fi stick.
- Touch Bar: dark after a whole-disk install over macOS (the T1's
  firmware lives on the EFI partition). Use the Fn layer for Esc and
  F-keys.
- 13" models: untested; firmware framebuffer only, no 3D acceleration
  [to confirm].
- Radeon video encoder (VCE): one hang with ffmpeg; untested beyond
  libva's samples. If the GPU hangs, it does not recover until a restart.
- Brightness of the 15" panel goes through the gmux, not through amdgpu
  (amdgpu's backlight is not connected yet).
- No sleep, no Bluetooth, no Thunderbolt devices, no USB-C hot-plug, no
  internal camera.
- Installing to an external USB SSD needs the hubd fix, which is not on
  this image [to confirm].
- Microphones: not yet [to confirm].
- GNOME runs on X11 only.

### Credits

- FreeBSD's atopcase(4) and intelspi(4) (Val Packett, Vladimir
  Kondratyev): the base of the keyboard and trackpad driver.
- OpenBSD's urtwn(4): the base of the Wi-Fi driver.
- illumos-drm and its maintainer: the DRM core, linuxkpi and i915n that
  amdgpu builds on.
- Linux amdgpu, Display Core and the Linux drivers I used as protocol
  references only (applespi, apple-gmux, apple-ib-tb, the out-of-tree
  snd_hda_macbookpro for the CS8409 sequence).
- Oracle's solaris-userland, for the GNOME 45 components and patches.
- FreeBSD ports, for the Chromium and Electron patch sets.
- The OpenIndiana and illumos projects.

### Licences

| Part | Licence |
|---|---|
| illumos-gate changes (osnet-apple patches), audiohd, usbvc, bge, HAL fixes | CDDL 1.0 |
| atopcase | BSD-2-Clause (the FreeBSD ports: SPI, protocol, ACPI glue) and CDDL 1.0 (keyboard and trackpad streams) |
| appletb, applegmux, applesmc | CDDL 1.0 |
| urtwn | ISC (OpenBSD's code) and CDDL 1.0 (illumos changes); firmware under Realtek's licence |
| illumos-drm | MPL-2.0; the Linux parts (amdgpu, DC, TTM, scheduler) MIT; `mod_power.h` a recorded exception without a licence line |
| AMD Polaris firmware | AMD's redistribution licence (linux-firmware) |
| Mac Input, Mac Sensors, apple-media-keys, applesmc-fancurve, oi-apple-live, oi-apple-updater, apple-hidpi, macbookpro-2017 | CDDL 1.0 |
| Spleen fonts | BSD-2-Clause |
| Adwaita fonts | SIL OFL 1.1 |
| Chromium | BSD-3-Clause and others |
| Electron | MIT, BSD-3-Clause and others |
| VSCodium | MIT |
| GNOME components, GStreamer, PulseAudio, Mesa, Xorg, libdrm | their upstream licences (GPL/LGPL, MIT and others), unchanged; see each package's licence file [to confirm per package] |
| Codec archive (VLC, ffmpeg, GStreamer plugins) | GPL/LGPL/BSD; patent rules depend on your country, which is why they are not on the image |
