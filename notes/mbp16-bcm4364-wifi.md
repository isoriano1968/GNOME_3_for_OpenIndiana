# MacBook Pro 16,1: internal Wi-Fi (Broadcom BCM4364) on OpenIndiana

Status 2026-12-03: step 1 done (analysis + stage-1 probe driver
`ports/bwfm`, built on oi-x7, not loaded anywhere). Until the driver works
the Mac uses the urtwn USB stick (urtwn1, svc:/network/wifi-join).

## 1. The device (read on oi-mbpro16, prtconf -v, 2026-12-03)

| | |
|---|---|
| PCI | **14e4:4464** rev **4**, subsystem **106b:07bf** (Apple), class 0x028000 |
| Location | bus 5 dev 0 fn 0, behind Cannon Lake root port #1 (8086:a338), ACPI `\_SB_.PCI0.RP01.ARPT` |
| Link | PCIe Gen1 (2.5 GT/s) x1 |
| BAR0 (0x10) | 64-bit memory, **32 KB** at 0x81400000: registers; 4 KB backplane window selected by config reg 0x80 |
| BAR2 (0x18) | 64-bit memory, **4 MB** at 0x81000000: the dongle's TCM (RAM the firmware runs in, shared rings) |
| Interrupt | INTx pin 1; MSI count not visible without a driver (the probe reports it as `bwfm-msi-count`). bwfm/brcmfmac use one MSI. |
| Driver | none attached |

PCI rev 4 = chip revision 4 = **BCM4364 B3** (brcmfmac: rev <= 3 is B2,
rev >= 4 is B3), so the firmware family is `brcmfmac4364b3-pcie`. The
probe confirms the chip id/rev from ChipCommon.

Bluetooth of the same module is **not** on PCIe here: it is the UART at
`\_SB_.PCI0.URT0` (8086:a328 Cannon Lake Serial IO UART, no driver
attached) -- Linux hci_bcm over serdev, not hci_bcm4377. Relevant for the
BT plan (macbookpro16-1-plan).

## 2. Route: port OpenBSD bwfm(4) onto illumos GLDv3 + net80211

Options looked at:

| | Code | Fit for illumos | Effort |
|---|---|---|---|
| **A. OpenBSD bwfm(4)** (sys/dev/ic/bwfm.c 1.118, sys/dev/pci/if_bwfm_pci.c 1.79, ISC, ~6.5k lines core+pci) | already knows chip 0x4364 (b2/b3 names), the 4364 OTP location (0x8c0, 0x1a0 words), OTP sys-vendor tuples, Apple `apple-bwfm/` board-type firmware naming, `.clm_blob` and `.txcap_blob` download, msgbuf rings, net80211 front end | same pattern as our urtwn port (OpenBSD net80211 -> illumos net80211/mac_wifi, pristine files + patches). Missing for x86 Macs: the PCI id 4464 in its table, OTP read only `#ifdef __HAVE_FDT`, board type only from the device tree | **4-8 weeks** to association + data; then hardening |
| B. Linux brcmfmac via a LinuxKPI | the reference that works on the 16,1 (t2linux) | brcmfmac is a cfg80211 driver (cfg80211.c alone ~8k lines of cfg80211/nl80211 API), needs netdev, skb, workqueue, firmware-loader, cfg80211 KPI and an nl80211-speaking wpa_supplicant/iwd. Our illumos-drm linuxkpi is DRM-only. FreeBSD has brcmfmac in sys/contrib/dev/broadcom/brcm80211 but it is not working there yet. | many months, and a second Wi-Fi stack next to net80211 |
| C. own driver from scratch | -- | -- | longest, no reason |

**Chosen: A.** Reasons: ISC licence (fits a CDDL tree, as urtwn); FullMAC
means the firmware does scan/assoc/rates/11ac, so illumos' old net80211
(no VHT) is only the control front end and `dladm`/NWAM/wpad keep
working; bwfm is the smallest complete msgbuf PCIe implementation; the
same approach already works in our urtwn port. The Apple x86 specifics
come from Linux brcmfmac, whose relevant files are also ISC
(pcie.c, acpi.c, firmware.c, chip.c): ACPI module-instance + RWCV
antenna SKU, the board-type candidate order, t2linux 9007 (SKU optional
on 4364 rev 3), 9006 (no ARP/ND offload on 4355/4364 while awake), 9003
(D3 substate timeout). Linux's drivers/acpi/x86/apple.c is GPL-2 only:
only the protocol (UUID, rev 1, fn 0 version byte 3, fn 1 key/value
package) is used, no code.

Architecture (stage 2 onwards), one recipe `ports/bwfm` (later
`driver/network/bwfm` in oi-userland style):
- pristine OpenBSD files at a pinned openbsd/src commit (sha256 each),
  patches/ for: illumos net80211 names, no ifnet/mbuf (mblk), DDI DMA,
  firmload, 4464 id, OTP on ACPI platforms, Linux's OTP parser semantics
  (OpenBSD's loop differs), ndoe off on 4364.
- `bwfm_illumos.c` (CDDL, this recipe): DDI attach, BARs, MSI, DMA
  handles, ACPI, firmware lookup, GLDv3 mac_wifi registration.
- endian- and LP64-clean: all dongle structures are little-endian
  (letoh*/htole* -> LE_*), so the same code is right on SPARC/ARM; DMA via
  DDI only. x86 is the only machine with this chip, but nothing x86-only
  in the code (ACPI part under `#ifdef __x86`, device-tree path kept for
  ARM).
- WPA: bwfm sets `sup_wpa 0`: the 4-way handshake stays with illumos
  wpad (EAPOL passes as data frames), keys go to the firmware with
  `wsec_key` from net80211's key callbacks.

Notes / risks:
- illumos ACPICA does not answer `_OSI("Darwin")` (notes
  macbookpro-2017-drivers.md). If Apple's ARPT `_DSM` only gives
  module-instance under Darwin, the probe will show "no ACPI
  module-instance"; then the fix is in osnet (Darwin _OSI on Apple
  hardware, as Linux does), not a DMI table in the driver.
- Linux reads the OTP after chip attach + reset + set_passive; the stage-1
  probe reads it without resetting the chip (read-mostly first test). An
  invalid OTP in the probe is therefore not yet a fault; stage 2 follows
  Linux's order.
- Firmware is Apple's and old Broadcom code; not redistributable.

## 3. Firmware

Needed (Linux/asahi naming, looked up by the driver in this order for each
of `.bin`, `.txt`, `.clm_blob`, `.txcap_blob`):

    brcmfmac4364b3-pcie.apple,<inst>-<M>-<V>-<m>-<sku>.<ext>
    brcmfmac4364b3-pcie.apple,<inst>-<M>-<V>-<m>.<ext>
    brcmfmac4364b3-pcie.apple,<inst>-<M>-<V>.<ext>
    brcmfmac4364b3-pcie.apple,<inst>-<M>.<ext>
    brcmfmac4364b3-pcie.apple,<inst>-<sku>.<ext>
    brcmfmac4364b3-pcie.apple,<inst>.<ext>
    brcmfmac4364b3-pcie.<ext>

`<inst>` = ACPI module-instance of ARPT, `<sku>` = first 2 bytes of ARPT
`RWCV`, M/V/m = module/vendor/version from the chip's OTP. The exact
16,1 values are **not yet known**: the probe prints them
(`bwfm-board-type`, `bwfm-otp-*`, `bwfm-antenna-sku`); Ubuntu's
`dmesg | grep brcmfmac` and `ls /lib/firmware/brcm/*4364b3*` show the same.

Source (legal: the files of the user's own Mac, used on that Mac, not
redistributed):
1. **macOS** on p2 (APFS): `/usr/share/firmware/wifi/C-4364__s-B3/`
   (`*.trx` -> .bin, `*.clmb` -> .clm_blob, `*.txcb` -> .txcap_blob,
   `P-<inst>-<sku>_M-<M>_V-<V>__m-<m>.txt` -> nvram). The asahi/t2linux
   `firmware.sh` (wiki docs/tools/firmware.sh) does the renaming; its
   Python part is MIT-style asahi code and can be redone as a small OI
   tool `bwfm-apple-firmware` that reads macOS via our illumos apfs-fuse
   (built on oi-x7, branches apfs/*) and installs into
   `/kernel/firmware/bwfm/` (firmload path `firmware/bwfm/<name>`).
2. **Ubuntu** p4 (ext4): t2linux already installed the renamed files in
   `/lib/firmware/brcm/brcmfmac4364b3-pcie.apple,*`. OI cannot mount ext4
   (no ext2/4 fuse on the Mac), so: copy them when the Mac next runs
   Ubuntu (`ssh mbp16`, read-only `tar` of those files + `dmesg | grep
   brcmfmac` + `/sys/firmware/acpi/tables/DSDT`) into a private dir on
   the P52, never into git. That is also the reference for the expected
   names.
3. Method 5 of firmware.sh (download a macOS Recovery image from Apple)
   works without macOS; not needed here.

Not packaged: `driver/network/bwfm` ships the empty
`/kernel/firmware/bwfm` directory only.

## 4. Stage 1: the probe (`ports/bwfm`, built 2026-12-03 on oi-x7)

`src/bwfm_illumos.c` (CDDL): attach reads PCI ids, sets D0 and memory
decoding (no bus master), maps BAR0/BAR2 by their "reg" entries, reads
the chip id through the window, reads the 4364 OTP (OTPSEL set and put
back), reads Apple's `_DSM` (and `_DSD`) module-instance and `RWCV`,
counts MSI/MSI-X, and looks up the firmware candidates with
firmware_open(). Results go to the console (verbose boot / `dmesg`, `?`
messages) and to node properties (`prtconf -v`). No firmware download,
no DMA, no interrupts, nothing written to the TCM; quiesce not needed.
- `gmake check`: userland test of the OTP parser and board-type list
  (`files/bwfm_otp_test.c`, all passed); all 63 undefined symbols in
  unix/genunix/misc/acpica; `cstyle -p` clean; no build paths in the
  module.
- Built against osnet 23512 (gate 478432bc6f) = the Mac's kernel.

### Test that needs the user (one short step, no reboot)

On the Mac, at a quiet moment, with the module copied over:

    sudo cp bwfm /kernel/drv/amd64/bwfm      # or a test BE
    sudo add_drv -i '"pciex14e4,4464"' bwfm
    dmesg | grep bwfm ; prtconf -v -d | grep -A1 bwfm-
    # if firmware is in /kernel/firmware/bwfm, the found names show up
    sudo rem_drv bwfm ; sudo rm /kernel/drv/amd64/bwfm

Expected: chip 4364 rev 4 (4364b3), OTP M/V/m, board `apple,<inst>`,
antenna SKU, MSI count. Risk: low (config + register reads, one
SROM-control bit set and restored); worst case a hung PCIe read ->
power-cycle, so not while the user has unsaved work.

## 5. Next steps

1. Probe test on the Mac (above) + collect Ubuntu's brcmfmac dmesg,
   firmware names and DSDT; fix the probe if module-instance needs Darwin.
2. Firmware tool `bwfm-apple-firmware` (macOS via apfs-fuse, or a
   directory of t2linux files) -> /kernel/firmware/bwfm.
3. Stage 2: import OpenBSD bwfm pristine + patches; Linux-order chip
   attach (EROM scan, reset, passive), OTP, firmware + NVRAM + CLM + TX
   cap download, ARM CR4 start, shared-area handshake, console read-out.
   Test: firmware boots and reports its version (no network yet).
4. Stage 3: msgbuf rings with DDI DMA, MSI, control path (iovars), scan
   -> `dladm scan-wifi`.
5. Stage 4: GLDv3 data path, association open/WPA2 via wpad, DHCP, NWAM;
   ndoe off (t2linux 9006), D3 timeout handling (9003), suspend later.
6. Package `driver/network/bwfm`, then upstream as an illumos driver
   (bwfm(4D)); BT over URT0 UART follows in the Bluetooth plan.
