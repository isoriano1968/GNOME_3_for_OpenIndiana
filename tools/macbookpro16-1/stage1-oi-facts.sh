#!/bin/sh
# Stage 1 of the Navi 14 bring-up (notes/illumos-drm-amdgpu/navi14-stage-plan.md)
# and step 3 of the 16,1 first-day list (notes/macbookpro16-1-prep.md):
# read-only facts from the OI-Mac live system on the MacBook Pro 16,1, with
# amdgpu not bound. Loads no driver and changes nothing on the machine.
# Run as root. BASE (the serving P52) is set by the server that hands
# this out; it also gives the Polaris stage 1 scripts this reuses.
set -u
[ "$(id -u)" = 0 ] || { echo "run as root (sudo sh)"; exit 1; }
T=$(date +%Y%m%d-%H%M%S)
D=/tmp/mbp161-stage1-$T
mkdir -p "$D" && cd "$D" || exit 1
run() { _o=$1; shift; { echo "# $*"; "$@"; } > "$_o.txt" 2>&1; }
echo "collecting into $D"

# The Polaris stage 1 facts (model, display nodes, BARs, boot framebuffer
# and which GPU's BAR holds it, VFCT/ATRM/gmux, IOMMU, interrupts).
if [ -n "${BASE:-}" ] && curl -sf -o polaris-stage1-check.sh "$BASE/f/polaris-stage1-check.sh" &&
    curl -sf -o polaris-stage1-offline.sh "$BASE/f/polaris-stage1-offline.sh"; then
	sh ./polaris-stage1-offline.sh > polaris-summary.txt 2>&1
	cp /tmp/polaris-stage1-*.txt . 2>/dev/null && rm -f /tmp/polaris-stage1-*.txt
fi

# The whole machine, for the other 16,1 drivers too.
run release cat /etc/release
run uname uname -a
run bootargs sh -c 'prtconf -v 2>/dev/null | grep -A1 -E "boot-?args|bootargs|console"; eeprom'
run psrinfo psrinfo -vp
run ncpus sh -c 'echo "ncpus/D" | mdb -k; echo "max_ncpus/D" | mdb -k'
run apix sh -c 'modinfo | grep -i -E " (apix|pcplusmp|uppc) "; echo "apix_enable/D" | mdb -k'
run prtconf-v prtconf -v
run prtconf-pv prtconf -pv
run prtconf-D prtconf -D
run prtdiag prtdiag -v
run smbios smbios
run messages cat /var/adm/messages
run dmesg dmesg
run modinfo modinfo
run cfgadm cfgadm -alv
run usb sh -c 'prtconf -D | grep -i -E "usb|xhci|ehci|hub|storage|keyboard|mouse|hid"; echo; ls -l /dev/usb 2>/dev/null'
run disks sh -c 'diskinfo 2>/dev/null; echo; rmformat -l 2>/dev/null; echo; echo | format 2>/dev/null'
run nvme sh -c 'nvmeadm list 2>&1; grep -i nvme /var/adm/messages'
run net sh -c 'dladm show-phys; dladm show-link; ipadm show-addr'
run interrupts sh -c 'echo "::interrupts -d" | mdb -k'
run pci-tree sh -c 'echo "::prtconf" | mdb -k 2>/dev/null | head -300'
run fb sh -c 'echo "fb_info::print" | mdb -k'
run sensors sh -c 'modinfo | grep -i -E "applesmc|gmux|smc"; ls -l /dev/sensors 2>/dev/null; fmtopo 2>/dev/null | head -50'
run acpidump acpidump
run svcs-x svcs -xv
run fmdump sh -c 'fmdump; fmdump -eV | tail -200'

cd /tmp || exit 1
tar cf - "$(basename "$D")" | gzip > "$D.tar.gz" && rm -rf "$D"
ls -l "$D.tar.gz"
if [ -n "${BASE:-}" ] && curl -sf -T "$D.tar.gz" "$BASE/up/$(basename "$D").tar.gz"; then
	echo "STAGE 1 DONE: uploaded $(basename "$D").tar.gz"
	rm -f "$D.tar.gz"
else
	echo "upload failed: the logs are in $D.tar.gz (lost at shutdown)"
fi
