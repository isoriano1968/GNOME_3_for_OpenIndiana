#!/bin/sh
# navi14-trace-run.sh: stage 3 attach under DTrace (navi14-stage-plan.md),
# for the 16,1 freeze with DC on (2026-11-26: the whole machine stopped
# inside amdgpu's ~1 s attach; the logger's last copy ends at the MSI line,
# so the step is unknown). Goes to OIDATA/navi14/tests/run.sh with
# attach.conf "attach=no": navi14-collect.sh then binds nothing and runs
# this after its facts.
#
#   run.sh <run directory>
#
# 1 modload amdgpu, its parameters (ip_block_mask 0xffffffff: DC on);
# 2 dtrace (fbt, trace.d): slow probes (each IP block's init, the SMU
#   messages, amdgpu_dm_init, dc_create, the DC constructors, init_hw,
#   link detection, DC FPU sections) wait 250 ms after their line, so
#   the line is on the stick before the step runs; fast probes (the SMU,
#   DM and DC functions in between) print only. Run 2 (2026-11-26, 2 ms
#   waits) ended at smu_hw_init's entry: lines after it were lost;
# 3 update_drv (the attach);
# 4 if the system lives on: dtrace stopped, then the stage 3 tests
#   (tests3.sh: modes, amdtest, egltri, test pattern on the panel).
#
# Copyright 2026 isoriano1968. CDDL-1.0.

PATH=/usr/sbin:/usr/bin:/sbin
dir=$1
here=$(dirname "$0")
[ -n "$dir" ] && [ -d "$dir" ] || { echo "usage: $0 <run directory>"; exit 1; }
log=$dir/trace-run.txt
say() { echo "$(date '+%H:%M:%S') $*" >> "$log"; sync; }

say "1 modload amdgpu"
modload /kernel/drv/amd64/amdgpu >> "$log" 2>&1
say "modload rc=$?"
for vx in "amdgpu_ip_block_mask 0xffffffff" "amdgpu_runtime_pm 0" \
    "amdgpu_aspm 0" "amdgpu_audio 0"; do
	set -- $vx
	echo "$1/W $2" | mdb -kw >> "$log" 2>&1
done
printf "amdgpu_ip_block_mask/X\namdgpu_dc/D\n" | mdb -k >> "$log" 2>&1

say "2 dtrace"
# Slow probes: each entry waits 250 ms after its line (chill), longer than
# one switch (10 ms) plus one sync round (0.1 s), so the line of the step
# that hangs is on the stick before its body runs. Fast probes: the SMU,
# DM and DC functions in between, printed without a wait (their last lines
# before a hang may be lost; register, fixed-point and log helpers left
# out).
slow='*_early_init *_sw_init *_hw_init *_late_init amdgpu_device_fw_loading
amdgpu_device_ip_hw_init_phase* amdgpu_dm_init dc_create dc_construct*
*create_resource_pool *_construct *hw_sequencer* *_init_hw link_create
*link_detect* dc_init_callbacks dm_dmub_hw_init dc_hardware_init
amdgpu_dm_initialize_drm_device bios_parser_create dc_clk_mgr_create
smu_cmn_send_smc_msg_with_param dc_fpu_begin'
fast='smu_* navi10_* smu_v11_0_* amdgpu_dm_* dm_* dc_* dcn_* dcn10_*
dcn20_* dce_* dce110_* dce112_* link_* bios_parser_* dal_* clk_mgr_*
dccg2_* hubbub2_* hubp2_* dpp2_* mpc2_* opp2_* optc2_* dmub_* dp_* edp_*'
for pr in $slow; do
	dtrace -l -n "fbt:amdgpu:$pr:entry" 2>&1 | nawk '$1 ~ /^[0-9]+$/ { print "slow", $4 }'
done > "$dir/trace-probes.txt"
for pr in $fast; do
	dtrace -l -n "fbt:amdgpu:$pr:entry" 2>&1 | nawk '$1 ~ /^[0-9]+$/ { print "fast", $4 }'
done >> "$dir/trace-probes.txt"
say "probes: $(grep -c '^slow' "$dir/trace-probes.txt") slow, $(grep -c '^fast' "$dir/trace-probes.txt") fast (trace-probes.txt)"
# chill() may use 500 ms per CPU and second by default: 10 s
echo "dtrace_chill_max/Z 0x2540be400" | mdb -kw >> "$log" 2>&1
plist() {	# plist <patterns> <entry|return>: a D probe list
	for pr in $1; do printf 'fbt:amdgpu:%s:%s,\n' "$pr" "$2"; done |
	    sed '$ s/,$//'
}
( while :; do sync; sleep 0.1; done ) > /dev/null 2>&1 &
syncp=$!
cat > "$dir/trace.d" <<EOD
$(plist "$fast $slow" entry)
/strstr(probefunc, "reg") == NULL && strstr(probefunc, "fpu") == NULL &&
 strstr(probefunc, "fixpt") == NULL && strstr(probefunc, "log") == NULL &&
 strstr(probefunc, "elapse") == NULL && strstr(probefunc, "timestamp") == NULL/
{
	printf("%d cpu%d > %s\n", timestamp / 1000000, cpu, probefunc);
}
fbt:amdgpu:smu_cmn_send_smc_msg_with_param:entry
{
	printf("%d cpu%d   smu msg %d param 0x%x\n", timestamp / 1000000, cpu, (int)arg1, (uint32_t)arg2);
}
fbt:amdgpu:dc_fpu_begin:entry
{
	printf("%d cpu%d fpu+ %s:%d\n", timestamp / 1000000, cpu, stringof(arg0), (int)arg1);
}
fbt:amdgpu:dc_fpu_end:entry
{
	printf("%d cpu%d fpu- %s:%d\n", timestamp / 1000000, cpu, stringof(arg0), (int)arg1);
}
$(plist "$slow" entry)
{
	chill(250000000);
}
$(plist "$slow" return)
/probefunc != "dc_fpu_begin"/
{
	printf("%d cpu%d < %s = %d\n", timestamp / 1000000, cpu, probefunc, (int)arg1);
	chill(5000000);
}
EOD
dtrace -q -w -Z -x switchrate=100hz -x bufsize=32m -x strsize=96 \
    -o "$dir/trace.txt" -s "$dir/trace.d" >> "$log" 2>&1 &
dtp=$!
sleep 8
if kill -0 $dtp 2>/dev/null; then
	say "dtrace running (pid $dtp)"
else
	say "dtrace did not start: the attach runs without it"
fi

say "3 update_drv -a -i pciex1002,7340.106b.20f amdgpu (attach)"
update_drv -a -i '"pciex1002,7340.106b.20f"' amdgpu >> "$log" 2>&1
say "update_drv rc=$?"
sleep 15
kill $dtp 2>/dev/null; sleep 2
kill $syncp 2>/dev/null
say "dtrace stopped"
echo "::msgbuf -v" | mdb -k > "$dir/msgbuf-after-attach.txt" 2>&1
sync

say "4 stage 3 tests"
sh "$here/tests3.sh" "$dir"
say "done"
exit 0
