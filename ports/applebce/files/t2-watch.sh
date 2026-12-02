#!/bin/sh
# t2-watch.sh: run ON THE P52 during a T2 test on the Mac.  Every 2 s it
# copies the Mac's newest kernel messages over ssh (the network is the
# USB Wi-Fi stick, not behind the T2), so the last lines before a hang
# survive even when the Mac's disk (the T2's function 0) does not.
#   sh t2-watch.sh >> t2-watch.log
ssh -o ServerAliveInterval=5 oi-mbpro16 \
    'sudo -n sh -c "while :; do date; echo ::msgbuf | /usr/bin/mdb -k | /usr/bin/tail -12; sleep 2; done"'
