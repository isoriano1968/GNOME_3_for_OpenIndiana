#!/bin/sh
# Stage 0 of the Navi 14 bring-up (notes/illumos-drm-amdgpu/navi14-stage-plan.md)
# and step 2 of the 16,1 first-day list (notes/macbookpro16-1-prep.md):
# read-only reference from a t2linux live system on the MacBook Pro 16,1.
# Run as root. Nothing is installed and nothing on the internal disk is
# touched. UP (upload URL prefix) is set by the server that hands this out;
# without it the tarball stays in /tmp.
set -u
[ "$(id -u)" = 0 ] || { echo "run as root (sudo sh)"; exit 1; }
T=$(date +%Y%m%d-%H%M%S)
D=/tmp/mbp161-stage0-$T
mkdir -p "$D" && cd "$D" || exit 1
run() { _o=$1; shift; { echo "# $*"; "$@"; } > "$_o.txt" 2>&1; }
have() { command -v "$1" >/dev/null 2>&1; }
echo "collecting into $D"

mountpoint -q /sys/kernel/debug || mount -t debugfs none /sys/kernel/debug

# whole machine
run uname uname -a
run cmdline cat /proc/cmdline
run dmesg dmesg
run lspci-nnvv lspci -nnvv
run lspci-tv lspci -tv
run lspci-xxxx lspci -xxxx
have lsusb && run lsusb-tv lsusb -tv
have lsusb && run lsusb-v lsusb -v
run interrupts cat /proc/interrupts
run cpuinfo cat /proc/cpuinfo
run iomem cat /proc/iomem
run modules lsmod
have dmidecode && run dmidecode dmidecode
have sensors && run sensors sensors
have nvme && run nvme-id-ctrl nvme id-ctrl /dev/nvme0
have nvme && run nvme-id-ns nvme id-ns /dev/nvme0n1
[ -r /sys/kernel/debug/usb/devices ] && run usb-devices cat /sys/kernel/debug/usb/devices
run lsblk lsblk -o NAME,SIZE,TYPE,FSTYPE,PARTTYPE,MODEL
mkdir -p acpi && cp -r /sys/firmware/acpi/tables/. acpi/ 2>/dev/null
have acpidump && run acpidump acpidump
run applesmc sh -c 'grep -ri . /sys/devices/platform/applesmc*/ 2>/dev/null | head -400; dmesg | grep -i -E "smc|apple"'
run efivars ls /sys/firmware/efi/efivars

# GPUs and gmux
[ -d /sys/kernel/debug/vgaswitcheroo ] && run vgaswitcheroo cat /sys/kernel/debug/vgaswitcheroo/switch
run gmux sh -c 'ls -l /sys/class/backlight; for b in /sys/class/backlight/*; do echo "== $b"; grep -H . $b/* 2>/dev/null; done; dmesg | grep -i gmux'
for c in /sys/class/drm/card[0-9]; do
	n=$(basename $c); dev=$(readlink -f $c/device)
	run drm-$n sh -c "echo $dev; grep -H . $dev/vendor $dev/device $dev/subsystem_vendor $dev/subsystem_device $dev/current_link_* $dev/max_link_* 2>/dev/null; ls $c/.."
	if [ -d $dev/ip_discovery ]; then
		run ipdisc-$n sh -c "cd $dev/ip_discovery && find . -type f | sort | while read f; do printf '%s: ' \$f; cat \$f 2>/dev/null | tr '\n' ' '; echo; done"
	fi
	for f in pp_dpm_sclk pp_dpm_mclk pp_dpm_socclk pp_dpm_fclk pp_dpm_dcefclk pp_dpm_pcie pp_power_profile_mode pp_od_clk_voltage power_dpm_force_performance_level vbios_version mem_info_vram_total gpu_busy_percent; do
		[ -r $dev/$f ] && { echo "== $f"; cat $dev/$f; } >> pm-$n.txt 2>&1
	done
	[ -r $dev/gpu_metrics ] && cat $dev/gpu_metrics > gpu_metrics-$n.bin 2>/dev/null
	[ -d $dev/hwmon ] && run hwmon-$n sh -c "grep -H . $dev/hwmon/hwmon*/* 2>/dev/null"
done
for c in /sys/class/drm/card*-*; do
	[ -d "$c" ] || continue
	n=$(basename $c)
	run conn-$n sh -c "grep -H . $c/status $c/enabled $c/dpms $c/modes 2>/dev/null"
	[ -r $c/edid ] && cat $c/edid > edid-$n.bin
done
for d in /sys/kernel/debug/dri/[0-9]*; do
	[ -d "$d" ] || continue
	n=dri$(basename $d)
	mkdir -p $n
	for f in name clients gem_names amdgpu_firmware_info amdgpu_pm_info amdgpu_dm_dtn_log amdgpu_dm_visual_confirm amdgpu_discovery amdgpu_sensors amdgpu_gfxoff_status amdgpu_fence_info state; do
		[ -r $d/$f ] && timeout 10 cat $d/$f > $n/$f 2>&1
	done
	[ -r $d/amdgpu_vbios ] && cat $d/amdgpu_vbios > $n/amdgpu_vbios.bin 2>/dev/null
	for e in $d/eDP-* $d/DP-* $d/HDMI-*; do
		[ -d "$e" ] || continue
		m=$n/$(basename $e); mkdir -p $m
		for f in $e/*; do [ -f "$f" ] && timeout 5 cat $f > $m/$(basename $f) 2>&1; done
	done
done
have drm_info && run drm_info drm_info
have modetest && run modetest modetest -M amdgpu
have umr && run umr-blocks umr --list-blocks
have glxinfo && [ -n "${DISPLAY:-}" ] && run glxinfo glxinfo -B
run modinfo-amdgpu modinfo amdgpu
run amdgpu-params sh -c 'grep -H . /sys/module/amdgpu/parameters/* 2>/dev/null'
run firmware-loaded sh -c 'dmesg | grep -i -E "firmware|amdgpu|drm"'

cd /tmp || exit 1
tar czf "$D.tar.gz" "$(basename "$D")" && rm -rf "$D"
ls -l "$D.tar.gz"
if [ -n "${UP:-}" ] && curl -sf -T "$D.tar.gz" "$UP/$(basename "$D").tar.gz"; then
	echo "STAGE 0 DONE: uploaded $(basename "$D").tar.gz"
	rm -f "$D.tar.gz"
else
	echo "upload failed: the logs are in $D.tar.gz (lost at shutdown)"
fi
