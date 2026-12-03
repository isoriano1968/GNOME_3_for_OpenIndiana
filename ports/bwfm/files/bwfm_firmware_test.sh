#!/bin/sh
#
# This file and its contents are supplied under the terms of the
# Common Development and Distribution License ("CDDL"), version 1.0.
# You may only use this file in accordance with the terms of version
# 1.0 of the CDDL.
#
# A full copy of the text of the CDDL should have accompanied this
# source.  A copy of the CDDL is also available via the Internet at
# http://www.illumos.org/license/CDDL.
#

#
# Copyright 2026 isoriano1968
#

#
# Test of bwfm-firmware on made-up macOS and Linux firmware trees (file
# names in Apple's and t2linux's schemes, contents are placeholders):
# the names it installs must be the ones bwfm_loadfirmware tries.
#
# usage: bwfm_firmware_test.sh path/to/bwfm-firmware
#

tool=$1
w=$(mktemp -d "${TMPDIR:-/tmp}/bwfm-fw-test.XXXXXX") || exit 1
trap 'rm -rf "$w"' EXIT
fail=0
checks=0

ok()
{
	checks=$((checks + 1))
	if [ ! -f "$w/out/$1" ]; then
		echo "FAIL missing $1"
		fail=$((fail + 1))
	elif [ -n "$2" ] && [ "$(cat "$w/out/$1")" != "$2" ]; then
		echo "FAIL $1: '$(cat "$w/out/$1")', want '$2'"
		fail=$((fail + 1))
	fi
}

absent()
{
	checks=$((checks + 1))
	if [ -f "$w/out/$1" ]; then
		echo "FAIL unexpected $1"
		fail=$((fail + 1))
	fi
}

# macOS: two antenna SKUs with different NVRAM, one firmware, one CLM,
# TX cap per SKU, and another chip that is not asked for
m=$w/wifi/C-4364__s-B3
mkdir -p "$m" "$m/perf" "$w/wifi/C-4377__s-B3"
echo fw > "$m/kauai.trx"
echo clm > "$m/kauai.clmb"
echo txcap-x0 > "$m/kauai-X0.txcb"
echo txcap-x3 > "$m/kauai-X3.txcb"
printf ' boardrev=0x1\r\nmacaddr = 00:90:4c:0d:f4:3e\n\nxtalfreq=40000\n' \
    > "$m/P-kauai-X0_M-HRPN_V-u__m-7.5.txt"
printf 'boardrev=0x3\n' > "$m/P-kauai-X3_M-HRPN_V-u__m-7.5.txt"
echo perf > "$m/perf/kauai.trx"
echo other > "$w/wifi/C-4377__s-B3/x.trx"

"$tool" -c 4364b3 -d "$w/out" "$w/wifi" > /dev/null || {
	echo "FAIL tool exit"; exit 1; }
ok brcmfmac4364b3-pcie.apple,kauai.bin fw
ok brcmfmac4364b3-pcie.apple,kauai.clm_blob clm
ok brcmfmac4364b3-pcie.apple,kauai-X0.txcap_blob txcap-x0
ok brcmfmac4364b3-pcie.apple,kauai-X3.txcap_blob txcap-x3
# the TX cap differs per SKU: no plain board name for it
absent brcmfmac4364b3-pcie.apple,kauai.txcap_blob
ok brcmfmac4364b3-pcie.apple,kauai-HRPN-u-7.5-X0.txt
ok brcmfmac4364b3-pcie.apple,kauai-HRPN-u-7.5-X3.txt "boardrev=0x3"
absent brcmfmac4364b3-pcie.apple,kauai-HRPN-u-7.5.txt
absent brcmfmac4364b3-pcie.apple,kauai.txt
absent brcmfmac4377b3-pcie.apple,x.bin
# NVRAM cleaned: keys trimmed, CR and empty lines gone
ok brcmfmac4364b3-pcie.apple,kauai-HRPN-u-7.5-X0.txt \
    "$(printf 'boardrev=0x1\nmacaddr= 00:90:4c:0d:f4:3e\nxtalfreq=40000')"

# the same NVRAM for both SKUs: also under the shorter names
printf 'boardrev=0x1\n' > "$m/P-kauai-X3_M-HRPN_V-u__m-7.5.txt"
cp "$m/P-kauai-X3_M-HRPN_V-u__m-7.5.txt" "$m/P-kauai-X0_M-HRPN_V-u__m-7.5.txt"
rm -rf "$w/out"
"$tool" -d "$w/out" "$m" > /dev/null || { echo "FAIL tool exit 2"; exit 1; }
ok brcmfmac4364b3-pcie.apple,kauai-HRPN-u-7.5.txt "boardrev=0x1"
ok brcmfmac4364b3-pcie.apple,kauai-HRPN-u.txt
ok brcmfmac4364b3-pcie.apple,kauai-HRPN.txt
ok brcmfmac4364b3-pcie.apple,kauai.txt

# a second run changes nothing; -n changes nothing
out=$("$tool" -d "$w/out" "$m")
checks=$((checks + 1))
case $out in
*" 0 file(s) installed"*)	;;
*)	echo "FAIL second run: $out"; fail=$((fail + 1)) ;;
esac
rm -rf "$w/out2"
"$tool" -n -d "$w/out2" "$m" > /dev/null
checks=$((checks + 1))
[ ! -d "$w/out2" ] || { echo "FAIL -n created files"; fail=$((fail + 1)); }

# Linux: t2linux names, one compressed if xz is there
l=$w/brcm
mkdir -p "$l"
echo lfw > "$l/brcmfmac4364b3-pcie.apple,kauai.bin"
echo lnv > "$l/brcmfmac4364b3-pcie.apple,kauai-HRPN-u-7.5-X0.txt"
echo other > "$l/brcmfmac43602-pcie.bin"
echo notfw > "$l/brcmfmac4364b3-pcie.apple,kauai.readme"
if command -v xz > /dev/null 2>&1; then
	echo lclm | xz > "$l/brcmfmac4364b3-pcie.apple,kauai.clm_blob.xz"
fi
rm -rf "$w/out"
"$tool" -d "$w/out" "$l" > /dev/null || { echo "FAIL tool exit 3"; exit 1; }
ok brcmfmac4364b3-pcie.apple,kauai.bin lfw
ok brcmfmac4364b3-pcie.apple,kauai-HRPN-u-7.5-X0.txt lnv
absent brcmfmac43602-pcie.bin
absent brcmfmac4364b3-pcie.apple,kauai.readme
if command -v xz > /dev/null 2>&1; then
	ok brcmfmac4364b3-pcie.apple,kauai.clm_blob lclm
fi

# not a firmware tree
mkdir -p "$w/empty"
checks=$((checks + 1))
if "$tool" -d "$w/out" "$w/empty" > /dev/null 2>&1; then
	echo "FAIL empty source accepted"
	fail=$((fail + 1))
fi

echo "bwfm_firmware_test: $checks checks, $fail failed"
[ $fail -eq 0 ]
