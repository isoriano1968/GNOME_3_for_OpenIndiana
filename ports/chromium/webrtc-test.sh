#!/usr/bin/bash
# WebRTC loopback in the OI Chromium, headless, no window, no network:
#   webrtc-test.sh OUTDIR [real]
# Default: Chromium's fake camera and microphone (tests the WebRTC stack).
# "real": the real devices (V4L2/usbvc camera, PulseAudio microphone).
set -u
O=${1:?usage: webrtc-test.sh OUTDIR [real]}
H=$(cd "$(dirname "$0")" && pwd)/webrtc-loopback.html
ulimit -c 0
T=$(mktemp -d /var/tmp/chrome-webrtc.XXXXXX) || exit 1
trap 'rm -rf "$T"' EXIT
F="--use-fake-ui-for-media-stream"
[ "${2:-}" = real ] || F="$F --use-fake-device-for-media-stream"
cp "$H" "$T/t.html"
timeout 180 "$O/chrome" --no-sandbox --disable-gpu --no-first-run \
    --user-data-dir="$T/profile" --headless $F \
    --allow-file-access-from-files --timeout=20000 \
    --dump-dom "file://$T/t.html" 2>"$T/err" | sed -n '/<pre id="r">/,/<\/pre>/p'
echo "rc=${PIPESTATUS[0]}"
grep -v "^$" "$T/err" | tail -15
