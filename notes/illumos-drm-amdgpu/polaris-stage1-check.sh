#!/bin/sh
# Polaris M0/M1 (polaris-plan.md): read-only facts from a Polaris Mac (the
# 555/560 iMac, later the MacBookPro14,3) before amdgpu is installed.
# Changes nothing. Run as root (prtconf -v, mdb -k and acpidump need it):
#   sudo -n sh polaris-stage1-check.sh > polaris-stage1.txt 2>&1
# Same checks as macpro-stage1-check.sh, plus what Polaris adds: the model,
# where the VBIOS comes from (ACPI VFCT or ATRM), the boot framebuffer that
# the GPU scans out (it must stay reserved in VRAM during a headless
# attach), and whether gmux is there.
echo "== system"; uname -a; head -1 /etc/release; beadm list
echo "== model (smbios)"
smbios -t SMB_TYPE_SYSTEM 2>/dev/null | grep -E "Manufacturer|Product|Version|Family"
smbios -t SMB_TYPE_BIOS 2>/dev/null | grep -E "Vendor|Version String|Release Date"
echo "== display and audio nodes (driver, path)"
prtconf -D | grep -i -E "display|vgatext|audio|hdaudio"
echo "== display nodes with PCI ids, compatible, BARs, interrupts (prtconf -v)"
prtconf -v 2>/dev/null | nawk '
	/^[ \t]*display, instance/ { show = 1; print; next }
	show && /^[ \t]*[a-z].*, instance/ { show = 0 }
	show && /name=.(compatible|vendor-id|device-id|subsystem-id|subsystem-vendor-id|revision-id|reg|assigned-addresses|interrupts|pcie-link-.*)./ { print; getline; print }
'
echo "== PCI functions of AMD (1002), Intel display (8086 class 03) and audio"
prtconf -pv 2>/dev/null | nawk '
	/vendor-id:/ { v = $2 } /device-id:/ { d = $2 }
	/class-code:/ { c = $2 }
	/name:/ && v != "" { if (v ~ /1002$/ || c ~ /0003/ || c ~ /0004/)
		print "vendor " v " device " d " class " c " " $0; v = "" }'
echo "== device paths of the GPUs (/devices)"
ls -d /devices/pci@0,0/display@* /devices/pci@0,0/*/display@* \
    /devices/pci@0,0/*/*/display@* 2>/dev/null | grep -v ":"
echo "== boot framebuffer (kernel console fb_info: address, size, mode)"
echo "fb_info::print" | mdb -k 2>/dev/null | grep -E "paddr|pitch|fb_size|screen|depth|bpp" | head -12
ls -l /dev/fb* 2>/dev/null
echo "== ACPI tables (VFCT = VBIOS images, as on the Mac Pro)"
if command -v acpidump >/dev/null 2>&1; then
	acpidump -s 2>/dev/null
else
	echo "no acpidump"
fi
echo "== ATRM / ATPX / gmux (APP000B) in the ACPI tables (ASCII column; a"
echo "   name split across two dump lines can be missed)"
acpidump 2>/dev/null | grep -E "ATRM|ATPX|APP000B|GMUX" | head
echo "== the same in the device tree (gmux node)"
prtconf -v 2>/dev/null | grep -i -E "APP000B|gmux" | head
echo "== loaded graphics modules (gfx-drm's misc/drm must not be loaded)"
modinfo | grep -i -E " (drm|drm_core|linuxkpi|vgatext|agpgart|agptarget|i915|i915n|radeon|amdgpu|audiohd) "
echo "== driver aliases mentioning 1002 (AMD)"
grep -i "1002" /etc/driver_aliases
echo "== firmware already present"
ls /kernel/firmware/amdgpu 2>/dev/null | head
echo "== crash dumps"; dumpadm; df -h /var/crash 2>/dev/null || df -h /var
echo "== root pool"; zpool list; df -h /
echo "== IOMMU (immu): 1 = on"
echo "immu_enable/D" | mdb -k 2>/dev/null
echo "== interrupts of the GPU and audio (vectors in use)"
echo "::interrupts -d" | mdb -k 2>/dev/null | grep -i -E "vgatext|display|amdgpu|audiohd" | head
echo "== network"; ipadm show-addr 2>/dev/null; dladm show-phys 2>/dev/null
echo "== done"
