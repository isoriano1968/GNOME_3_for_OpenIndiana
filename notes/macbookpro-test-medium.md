# MacBook Pro 14,3 test medium (2026-11-16)

A respin of OI-hipster-minimal-20261030 (osnet 23344, illumos-gate
c893fd03ad, the kernel the MacBook already runs) with our MacBook patches
and drivers, to test on the machine from a USB stick before the USB
Ethernet adapter arrives. Built on the OI VM, tested in QEMU/OVMF on the
P52. Nothing was installed on any machine.

File: `oi-macbookpro-test.iso`, 575,537,152 bytes, sha256
`e5b017c2ca2aec45f9a65bda0cbf60f687a94753d912758a90158b3e91236da5`
(kept in the P52 session's scratch area, not in git: no binaries here).
Write it to a USB stick as a whole (dd); the layout is OI's hybrid one.

## Contents

| where | what |
|---|---|
| ISO `/platform/i86pc/kernel/amd64/unix` **and** the copy in boot_archive | unix from c893fd03ad + `illumos-ap-start/0001` + `illumos-console-font-large/0001` (sha256 065c387e…2507) |
| ISO `/boot/loader64.efi`, `efiboot.img` `EFI/BOOT/BOOTX64.EFI`, live root `/boot/loader64.efi` | loader with `illumos-console-font-large/0002` (73a9247b…a76b) |
| ISO and live root `/boot/fonts`, `/boot/conf.d/apple-hidpi` | Spleen 12x24/16x32/32x64 (system/font/console/spleen), `loadfont` + `screen-font="32x64"` |
| ISO `/boot/forth/menu.rc`, `macboot.4th` | menu entry 4 "Boot with 2 [C]PUs (boot-ncpus=2)"; entry 1 (default) starts all CPUs |
| boot_archive (live root) | atopcase, appletb, applesmc (rev 4, flt fans), applegmux: modules, .conf, add_drv -b entries; applesmc-fan and applesmc-fancurve manifests and methods, imported into the live SMF repository (enabled); linkmods also in the archive's small /usr |
| solaris.zlib (live /usr) | installboot and mkfs_pcfs with `illumos-esp-4kn/0001` and `0002` (FAT16 fallback for the 4Kn ESP), smcstat, smcfan, gmuxctl, linkmods, applesmc-fancurve, man pages, the trackpad xorg.conf.d snippet |

The packages went into the live root by applying their own IPS manifests
(file/dir/link/driver actions, add_drv -b), not by `pkg -R`: the live
image keeps its pkg configuration in solarismisc.zlib (`/var/pkg/pkg5.image`
links to /mnt/misc). So an install from this medium has the drivers but its
pkg database does not list them. apple-hidpi is not a published package;
only its font config is on the medium.

## How it was built

1. unix, loader64.efi, installboot, mkfs_pcfs: a worktree of illumos-gate at
   c893fd03ad on the OI VM with the patches above as local commits;
   `bldenv +d`, `uts/intel all.prereq`, `uts/i86pc/unix`, `boot`,
   `cmd/boot/installboot/i386` and `cmd/fs.d/pcfs/mkfs` (the last two with
   `ZASSERTDEFLIB=`, linked against the system libraries; their library
   version needs are the same as the stock binaries').
2. boot_archive: gunzip (UFS), lofi mount on the VM, copy the changed files;
   `boot_archive.hash` is the sha1 of the uncompressed archive.
3. solaris.zlib: hsfs, lzma-compressed by lofi. `lofiadm -U` a copy, mount,
   copy the tree out, add files, `mkisofs -N -l -R -U -allow-multidot
   -no-iso-translate -cache-inodes -d -D -sysid Solaris -V compress`,
   `lofiadm -C lzma`. Same 68,177 entries, setuid bits kept.
4. The ISO: xorriso from the original with the original's system area kept
   as is (`system_area=--interval:imported_iso:0s-15s::<iso>`, El Torito
   entries as `-report_el_torito cmd` prints them). `-boot_image any replay`
   turns OI's hybrid MBR (0xbe isoboot + 0xef EFI) into a protective MBR +
   GPT; keeping the system area needs one fix afterwards: the MBR's 0xef
   entry must point at efiboot.img's new place (2048-byte LBA × 4).

All four modules' undefined symbols resolve against the medium's 23344
kernel (applesmc's port is built against 586678ac, 23395).

## Tested in QEMU (q35, OVMF, KVM, 4 CPUs, VGA 2880x1800, the image as a USB stick on xHCI)

- Firmware boots the stick's EFI partition; loader menu in Spleen 32x64,
  with entry 4.
- Entry 1: banner `macboot-c893-0-g03560a7e`, the live /usr mounts ("Done
  mounting text install image"), installer in 32x64, `psrinfo` 4.
- Entry 4: `psrinfo` 2, `boot-ncpus` = 2 in prtconf.
- Shell: name_to_major has atopcase 282, appletb 283, applesmc 284,
  applegmux 285; installboot and mkfs are our builds (sha256 698e555a…,
  9fa188a7…).
- applesmc-fan goes disabled (exit 101) and applesmc-fancurve to
  maintenance ("no /dev/applesmc"): QEMU has no SMC. Not testable here: the
  drivers attaching, the keyboard, the trackpad, the fans, the AP-start
  reports on the real CPUs, an install to the 4Kn NVMe.

Trap (see illumos-console-font-large/README.md): krtld takes unix's symbols
from the copy in boot_archive, so a respun unix must go into the archive too.

## On the MacBook (the user)

1. Write the image to a USB stick, boot with Option held, pick "EFI Boot".
2. Entry 1 first (all CPUs): if a CPU stops during startup, the console
   now says which CPU and which startup step (after 5 s, repeated). Note
   the message. Entry 4 (2 CPUs) is the fallback.
3. The internal keyboard should work at the keyboard-layout prompt
   (atopcase). In the shell: `modinfo | grep -i -e atopcase -e appletb -e
   applesmc -e applegmux`, `smcstat`, `gmuxctl`, `svcs applesmc-fan
   applesmc-fancurve`.
