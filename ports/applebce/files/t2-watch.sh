#!/bin/sh
# t2-watch.sh: run ON THE P52 during a T2 test on the Mac.  Every 3 s it
# copies the Mac's newest kernel messages over ssh (the network is the
# USB Wi-Fi stick, not behind the T2), and every 15 s the kernel stacks of
# the threads in appleaudio, applebce and appletb and of pulseaudio, so a
# hang leaves its trace here even when the Mac's disk (the T2's function
# 0) stops.
#   sh t2-watch.sh >> t2-watch.log
ssh -o ServerAliveInterval=5 oi-mbpro16 'sudo -n sh -c "n=0; while :; do
	date
	echo ::msgbuf | /usr/bin/mdb -k | /usr/bin/tail -8
	if [ \$((n % 5)) -eq 0 ]; then
		for m in appleaudio applebce appletb; do
			echo \"== stacks in \$m\"
			echo \"::stacks -m \$m\" | /usr/bin/mdb -k 2>&1 | /usr/bin/head -60
		done
		echo \"== pulseaudio\"
		echo \"::pgrep pulseaudio | ::walk thread | ::findstack -v\" | \
		    /usr/bin/mdb -k 2>&1 | /usr/bin/head -80
	fi
	n=\$((n + 1))
	sleep 3
done"'
