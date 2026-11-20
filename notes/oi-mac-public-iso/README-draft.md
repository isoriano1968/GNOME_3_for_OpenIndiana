<!--
Draft of the oi-mac repository's README section for the public live and
install image (plan: OI Mac public ISO, decided 2026-11-19).  Not published.
[to confirm] marks facts to check against the final build before release.
Public text: first person, no private data (the privacy gate checks the
image, this text is checked by hand).
-->

## Try OpenIndiana on a 2017 MacBook Pro

I made a live USB stick image of OpenIndiana Hipster for the 2017 MacBook
Pro. You can start the Mac from the stick and try OpenIndiana with GNOME
without changing anything on the Mac. If you like it, you can install it
to the internal SSD (or to an external USB SSD) from the live desktop.

| Mac | Model | Status |
|---|---|---|
| MacBook Pro 15" 2017 | MacBookPro14,3 | tested by me |
| MacBook Pro 13" 2017, two Thunderbolt ports | MacBookPro14,1 | should work, untested |
| MacBook Pro 13" 2017, four Thunderbolt ports, Touch Bar | MacBookPro14,2 | should work, untested |

The image detects what your Mac has: Touch Bar or not, Intel graphics
only or Intel plus Radeon.

### What you need

- a USB stick of at least 8 GB [to confirm: image size] (everything on it
  is erased);
- for the MacBook's USB-C ports, a USB-C stick or a USB-C adapter;
- for a network: a USB Ethernet adapter, or a USB Wi-Fi adapter with a
  Realtek RTL8188CU/RTL8192CU chip [to confirm: list]. The internal
  Wi-Fi (Broadcom BCM43602) does not work yet.

### 1. Download

The image is on this repository's
[Releases](../../releases) page. GitHub limits a file to 2 GB, so it comes
in parts. Download all `oi-mac-live-<version>.iso.part-*` files and
`oi-mac-live-<version>.iso.sha256` into one folder.

### 2. Join and check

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

### 3. Write the stick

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

### 4. Start the Mac from the stick

1. Shut the Mac down and plug in the stick.
2. Press the power button and hold the **Option (⌥)** key right away.
3. Choose **EFI Boot** (the yellow USB icon).
4. The OpenIndiana boot menu appears; it starts by itself after a few
   seconds.

On the first start I ask for your keyboard layout and language on the
console; then GNOME starts and logs you in as the live user `jack`.
[to confirm: keyboard prompt, auto-login]

If the Mac does not show the stick: Macs with the T2 chip are not in this
list; on these 2017 models no security setting is needed. Try another
USB-C port or another stick.

### Boot menu

| Entry | What it does |
|---|---|
| Boot OpenIndiana (default) | normal start, all CPUs |
| Safe mode (OI Extras) | two CPUs and a simple framebuffer: if the normal start hangs |

### 5. Install

Double-click **Install OpenIndiana** on the desktop. The installer:

1. shows the disks with model, size and sector size: the internal SSD of
   the 15" model is an Apple/Samsung NVMe SSD [to confirm: name shown];
2. asks before erasing the disk you choose: **everything on it is
   erased, macOS included.** Keep a backup;
3. asks for your time zone, your name, user name and password, and a root
   password;
4. installs, then asks you to restart without the stick.

You can also install to an external USB SSD and keep macOS on the
internal one: choose the USB SSD in step 1, and start it later with
Option as in step 4.

### 6. First start

The first start from the disk finishes the setup by itself (it creates the
SSH host keys of your system, turns the live auto-login off and logs in
as you). [to confirm: first-boot steps]

Updates come from OpenIndiana's public repository and, for the Mac
drivers, from the package archive on the stick:

```bash
pkg update
```

### Rollback

Every update makes a new boot environment. If one does not start, hold
**Option** at power-on, start the stick or the disk, and choose the older
boot environment in the boot menu (**Boot Environments**), or on a
running system:

```bash
beadm list
```

```bash
pfexec beadm activate <older one>
```

### Known limits

- internal Wi-Fi (Broadcom BCM43602): no driver yet; use USB Ethernet or a
  supported USB Wi-Fi adapter;
- Radeon Pro 555/560 (15" model): the desktop and video run on the Radeon
  with power management; the video encoder (VCE) is untested;
- 13" models: untested so far; please tell me how they work;
- [to confirm: trackpad gestures, sleep, camera, audio state of the
  final build]

### Security notes

- The live user `jack` has no password on the live system [to confirm];
  anything you do there is gone after a restart.
- No remote login (ssh) is started, on the stick or on the installed
  system, until you turn it on yourself.
- The installed system has only the user you create; its SSH host keys
  are made on your Mac at the first start, never on the image.
- I check every image with an automatic privacy scan before release: no
  accounts, keys, network settings or names of my machines are in it.

### Problems

Please open an issue in this repository with your Mac's model
(Apple menu > About This Mac > System Report > Model Identifier) and what
you saw.
