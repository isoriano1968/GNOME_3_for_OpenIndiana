#!/bin/sh
# run.sh GATE_SRC [CC]: extract the xhci helpers verbatim from GATE_SRC (usr/src
# of an illumos tree) and run the byte-order test against them.
S=${1:?usage: run.sh GATE_SRC [CC]}/uts/common
CC=${2:-gcc}
D=$(cd "$(dirname "$0")" && pwd)
O=${TMPDIR:-/tmp}/xhci_bo_test.$$
mkdir -p $O/sys/usb/hcd/xhci || exit 1
# only the register/TRB definitions; the host's own headers for the rest
cp $S/sys/usb/hcd/xhci/xhcireg.h $O/sys/usb/hcd/xhci/ || exit 1
# fn FILE NAME: the definition of NAME (return type line through closing brace)
fn() {
	awk -v n="$2" '
	    { prev = cur; cur = $0 }
	    $0 ~ "^" n "\\(" { print prev; p = 1 }
	    p { print }
	    p && /^}/ { exit }' "$1"
}
{
	echo '/* extracted from the gate sources by run.sh */'
	fn $S/io/usb/hcd/xhci/xhci_usba.c xhci_hcdi_ctrl_req_to_trb
	fn $S/io/usb/hcd/xhci/xhci_ring.c xhci_ring_trb_fill
	fn $S/io/usb/hcd/xhci/xhci_ring.c xhci_ring_trb_produce
	fn $S/io/usb/hcd/xhci/xhci_dma.c xhci_transfer_calculate_isoc
} > $O/xhci_extracted.c
$CC -m64 -Wall -I$O -o $O/t $D/xhci_bo_test.c && $O/t; rc=$?
rm -rf $O
exit $rc
