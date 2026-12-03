#!/bin/sh
# Reproducer for the T2 audio crash of 2026-12-03 (stop, then start again
# within about a second, as when the browser switches videos).
# Run as the logged-in user, with t2-watch.sh running on another machine.
#   sh t2-aud-restart-test.sh [rounds]
# Part 1: short audioplay runs on the device itself, gaps 1 s .. 0 s.
# Part 2: the same through PulseAudio (paplay).
n=${1:-20}
w=/tmp/t2-aud-test.$$.wav
trap 'rm -f $w' 0 1 2 15
python3 - "$w" <<'PY'
import math, struct, sys, wave
f = wave.open(sys.argv[1], "wb")
f.setnchannels(2); f.setsampwidth(2); f.setframerate(48000)
f.writeframes(b"".join(struct.pack("<hh", v, v) for v in
    (int(3000 * math.sin(2 * math.pi * 440 * i / 48000))
     for i in range(24000))))
f.close()
PY
dev=/dev/sound/appleaudio:0dsp
for gap in 1 0.5 0.2 0; do
	i=0
	while [ $i -lt $n ]; do
		echo "$(date +%T) audioplay gap $gap round $i"
		if [ -n "$(pgrep -x pulseaudio)" ]; then
			echo "pulseaudio holds $dev: part 1 skipped"; break 2
		fi
		audioplay -d $dev $w || exit 1
		sleep $gap; i=$((i + 1))
	done
done
for gap in 1 0.5 0.2 0; do
	i=0
	while [ $i -lt $n ]; do
		echo "$(date +%T) paplay gap $gap round $i"
		paplay $w || exit 1
		sleep $gap; i=$((i + 1))
	done
done
echo "$(date +%T) done, the T2 is alive"
