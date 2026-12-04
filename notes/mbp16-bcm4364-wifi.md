# MacBook Pro 16,1: internal Wi-Fi (Broadcom BCM4364) on OpenIndiana

Status 2026-12-03 (late): stages 2-4 written, built and unit-tested on
oi-x7 (`ports/bwfm` 23512.1, commit "bwfm 23512.1"), firmware tool
`bwfm-firmware` done; **nothing loaded on the Mac yet** -- the next step
is the staged first test in section 6. Until the driver works the Mac
uses the urtwn USB stick (urtwn1, svc:/network/wifi-join).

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
   tool `bwfm-firmware` (done, see section 6) that reads macOS via our illumos apfs-fuse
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

## 5. Stages 2-4 (ports/bwfm 23512.1, 2026-12-03)

Layout (as our urtwn port): pristine OpenBSD files at openbsd/src
8d226cac (bwfm.c 1.118, bwfmvar.h 1.32, bwfmreg.h 1.28, if_bwfm_pci.c
1.79, if_bwfm_pci.h 1.9, bwfm.4; sha256 in the Makefile) + three patches
generated by `devel/mkpatches.sh` from the edit scripts in `devel/`, and
the CDDL attachment `src/bwfm_compat.h` (OpenBSD names on DDI: bus_space,
bus_dma, mbuf = DMA buffer from kmem caches of constructed DDI DMA
buffers, if_rxring, taskq, loadfirmware), `src/bwfm_illumos.c` (PCI,
MSI, ACPI board type, GLDv3 + mac_wifi, dev_ops) and `src/bwfm_util.c`
(byte-level helpers shared with the tests). PCIe only (BCDC/SDIO/USB and
hostap dropped).

- Stage 2: OpenBSD's chip attach (EROM, reset, CR4 passive), OTP on every
  platform with Linux's tuple walk, board types in brcmfmac order (+9007),
  firmware/NVRAM/CLM/TX cap via firmload, seed footer (Linux: WCC_SEED for
  4364 too), little-endian reset vector, shared-RAM handshake, firmware
  console as `fw:` dmesg lines.
- Stage 3: rings/index/scratch in DDI DMA, one MSI (INTx fallback), ring
  mutex + condvar instead of spl/tsleep, events only in the task (net80211
  may sleep), rx/event lengths clamped to the buffer, ioctls (version,
  cur_etheraddr, CLM/TX cap, band list), escan results -> net80211 as
  beacons (curchan set per result), `dladm scan-wifi`.
- Stage 4: mac_wifi, 802.11 <-> 802.3 framing (tx: SNAP searched past
  QoS/IV space mac_wifi may reserve), flowrings, filters via the task,
  newstate: SCAN = one firmware escan, AUTH = firmware join with wpad's
  WPA/RSN IE (ic_opt_ie -> wpa_auth/wsec), E_AUTH/E_ASSOC/E_LINK move
  AUTH->ASSOC->RUN, keys through cs_key_set (Linux's TKIP MIC swap),
  4-way handshake by wpad over EAPOL data; ndoe/arpoe off (9006);
  quiesce + watchdog chip reset before DMA memory is freed (Linux
  brcmf_pcie_remove order).
- OpenBSD bugs fixed on the way: `m_freem(ring->m)` (NULL) after a
  flowring opens; ioctl length read from a request mbuf that IOCTLPTR_REQ_ACK
  may already have freed.

Linux vs ours, init order (call by call, brcmf_pcie_probe/_setup):
buscore prep/reset (ASPM off, CC watchdog 4, 100 ms, ASPM back, PCIe2
rev<=13 config restore) = bwfm_pci_buscore_reset; OTP after chip attach =
same; `brcmf_pcie_attach` 0x4e0 config dance = same; get_raminfo + fw
ramsize adjust = same; download, zero last word, NVRAM at top, seed
footer + 256 random bytes = same; exit_download_state (CR4 set_active)
= same; 5 s handshake (100 x 50 ms) = same; rings, scratch, then IRQ +
hostready = ours enables the mailbox interrupt and hostready after the
packet-id maps exist (OpenBSD does it before). Not done yet: D3/suspend
(9003), console timer, `brcmf_pcie_fwcon`.

Unit tests (`gmake check` on oi-x7, all pass): bwfm_util_test 101 checks
(OTP incl. broken tuples, board types/firmware names incl. no-SKU and B2
cases, WPA/RSN IE, priorities, framing with QoS/IV variants, beacons from
scan results), bwfm_ring_test 72 checks (the *patched* if_bwfm_pci.c
compiled against a simulated dongle: ring setup in TCM, reserve/wrap/
cancel/multi/commit+doorbell, read wrap and 48-batches, index words in TCM
and in host DMA memory, packet ids, ioctl completion, rx/event clamps, a
flowring from create to TX_POST), bwfm_firmware_test 23 checks. All 135
undefined symbols resolve in unix/genunix/mac/net80211/acpica; cstyle
clean; no build paths in the module.

Note: the deletion of the stage-1 files (src/bwfm_illumos.h,
files/bwfm_otp_test.c) went into another session's commit 6b4def3 (it
committed the shared index); harmless.

## 6. First test on the Mac (user, one step at a time, test BE)

Copy from oi-x7 `~/src/ports-23512/bwfm/build/bwfm` (sha256 5914a396...)
and `files/bwfm-firmware` to the Mac. As root, no unsaved work open:

    # 0. firmware (the Mac's own): from Ubuntu /lib/firmware/brcm or a copy
    #    of macOS /usr/share/firmware/wifi
    ./bwfm-firmware -n DIR ; ./bwfm-firmware DIR ; ls /kernel/firmware/bwfm
    cp bwfm /kernel/drv/amd64/bwfm
    # 1. chip + OTP + ACPI + firmware names, firmware not started
    echo 'bwfm-init-stage=1;' > /kernel/drv/bwfm.conf
    add_drv -i '"pciex14e4,4464"' bwfm ; dmesg | grep bwfm ; prtconf -v -d | grep -A1 bwfm-
    rem_drv bwfm
    # 2. + firmware start (expect "firmware up, shared RAM at 0x..." + fw: lines)
    echo 'bwfm-init-stage=2;' > /kernel/drv/bwfm.conf ; add_drv ... ; dmesg ; rem_drv bwfm
    # 3. + rings, MSI, ioctls (expect "address xx:..", bwfm-mac-address prop)
    echo 'bwfm-init-stage=3;' > /kernel/drv/bwfm.conf ; add_drv ... ; dmesg ; rem_drv bwfm
    # 4. full: rm the conf line; add_drv; dladm show-wifi; dladm scan-wifi bwfm0

Risks: stage 1 resets the chip (CC watchdog) -- a hung PCIe read means a
power cycle; from stage 2 the dongle DMAs into host memory (no IOMMU):
a firmware/ring bug can corrupt memory or panic -> test BE, nothing
unsaved. Each stage stops the chip again (watchdog reset) before its
memory is freed. If interrupts do not arrive, each ioctl times out after
5 s and the attach fails cleanly ("ioctl 0x.. timed out" + fw console).
If ACPI gives no module-instance (Darwin _OSI), only the generic names
are tried -> fix in osnet, not by renaming files.

## 7. Next steps

1. The staged test above; fix what each stage logs (one change, one test).
2. Association: open, then WPA2-PSK via wpad (dladm connect-wifi /
   svc:/network/wifi-join), DHCP; verify the TKIP MIC order only if a TKIP
   network is at hand.
3. Then: RSSI/rate from sta_info for dladm show-wifi, scan while connected,
   D3/suspend (9003), bwfm(4D) man page, publish driver/network/bwfm,
   upstream (illumos-gate + the OpenBSD fixes to tech@).

## 2026-12-04: first hardware runs on the MacBook Pro 16,1 (BE openindiana-mbp16-23512-4)
- Stage 1 (23512.1): chip 4364 rev 4 (4364b3), RAM 0x140000, OTP HRPN/m/7.9, SKU X3, board apple,bali.
- Stage 2: firmware brcmfmac4364b3-pcie.apple,bali.bin + bali-HRPN-m.txt + clm/txcap,
  RTE (PCIE-MSG_BUF) 9.30.514.0.32.5.94, shared v7 flags 0x78010007, hostready:Y.
- Stage 3 failed with 23512.1/.2 (ioctl timeout; dongle read nothing from the rings):
  PCIe2 regs via the BAR0+0x2000 copy (OpenBSD, core rev >= 64) and HOST_CAP writes.
  23512.3 (Linux way: PCIe2 core via the BAR0 window, no HOST_CAP for rev < 64): MAC 3c:22:fb:29:51:cd.
- Stage 4: scan 14 networks; WPA2 to FAST_APPLE (2.4 GHz, g) and VERYFAST_APPLE (5 GHz, a),
  DHCP, ping 0 % loss. Installed as package driver/network/bwfm 23512.3.
- wifi-join:default = bwfm0 / VERYFAST_APPLE / secobj wifikey; wifi-join:usb = urtwn1 / FAST_APPLE fallback.
- Open: rate reported as 6Mb (show-wifi), throughput test, suspend, bwfm(4D) man page, upstream.
