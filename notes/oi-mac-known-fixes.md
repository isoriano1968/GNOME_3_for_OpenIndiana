# Known fixes for every new Mac (check before an image or a first install)

Each of these cost a crash or a round of typing on one machine because it
was fixed by hand on an earlier one.  Before building an image or setting
up a boot environment for a new Mac, make sure each fix is in a package or
in the image builder (notes/macbookpro16-1/mk-mbp16-be.sh), not done by
hand.

| Symptom | Fix | Where it lives now |
|---|---|---|
| gnome-shell aborts (Mtk BadCursor) when an icon is dragged from the dock | cursor links dnd-none -> no-drop, dnd-copy -> copy, dnd-link -> alias in /usr/share/icons/Adwaita/cursors | `gnome/theme/adwaita-icon-theme@50.0-2026.0.0.1` (oi-local), oi-userland branch `adwaita-icon-theme-dnd-cursors` of my fork; candidate for an oi-userland PR |
| Xorg: "No devices detected" on an amdgpu machine (it tries ati, r128, mach64, illumosfb) | /etc/X11/xorg.conf.d/10-amdgpu-modesetting.conf: modesetting, kmsdev /dev/dri/card0, AccelMethod glamor | `x11/server/xorg/config/amdgpu-kms@1.0-2026.0.0.0` (packages/x11/amdgpu-kms-config); the Mac Pro 2013 and the Polaris Macs had the same file by hand |
| `beadm create` fails | the pool mounted at /rpool with boot/menu.lst, as the OI installer makes it | notes/macbookpro16-1/README.phase2 |
| no name resolution after the first boot | /etc/resolv.conf and nsswitch dns | OPEN: not yet in a package or mk-mbp16-be.sh (done by hand on the 16,1) |
| Wi-Fi not joined at boot | svc:/network/wifi-join (urtwn stick until the BCM4364 has a driver) | OPEN: by hand on the 16,1 |
| GNOME input source "us" on a German keyboard | input source from the keyboard layout (dconf default) | OPEN: by hand on the 16,1 |
| applesmc fan services fail on the T2 SMC (fan preset write: I/O error) | applesmc-fan and the fan curve off in the site profile | notes/macbookpro16-1/be-config |
| amix-installer too old, publishers without origin | current amix-installer, publishers with reachable origins | OPEN: a check, `pkg publisher` and `pkg list -v` before handing over |
| internal keyboard and trackpad dead on T2 Macs | driver/usb/applebce + driver/input/appletp | ports/applebce, ports/appletp |
| FaceTime camera LED on at boot (T2 Macs) | usbvc patch 0012 (no VS commit at attach) | `driver/graphics/usbvc@0.5.11-2026.0.0.23395.8` |
| Ubuntu's (or macOS's) volume in the boot picker starts OI; p1's EFI/Boot/BOOTX64.EFI replaced by the illumos loader, bootia32.efi added (every beadm create/activate) | installboot writes only the ESP nearest the pool (OI's own "OpenIndiana" ESP), and -n writes nothing; GRUB chainloads OI's ESP, no loader copy on p1 | osnet-apple patch 0016 (`SUNWcs@0.5.11-2026.0.0.23395.5` / `23512.2`), notes/macbookpro16-1/README.phase2 step 4/5, mk-mbp16-be.sh |
