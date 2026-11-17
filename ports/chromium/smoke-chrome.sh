#!/usr/bin/bash
# First runs of the freshly built chrome on OpenIndiana, no window, no network:
#   smoke-chrome.sh OUTDIR      (OUTDIR: the build dir with ./chrome)
# 1. --version   2. headless DOM dump of a data: URL   3. headless screenshot
# Core dumps off; profile and outputs in a private temp dir, removed at the end.
set -u
O=${1:?usage: smoke-chrome.sh OUTDIR}
ulimit -c 0
T=$(mktemp -d /var/tmp/chrome-smoke.XXXXXX) || exit 1
trap 'rm -rf "$T"' EXIT
C="$O/chrome --no-sandbox --disable-gpu --no-first-run --user-data-dir=$T/profile"
URL='data:text/html,<title>t</title><p id=x>illumos</p><script>document.getElementById("x").textContent+=" "+navigator.userAgent</script>'

echo "== ldd (missing libraries)"
ldd "$O/chrome" | grep -i "not found" || echo "none"
echo "== --version"
timeout 60 $C --version; echo "rc=$?"
echo "== headless --dump-dom"
timeout 120 $C --headless --dump-dom "$URL" 2>"$T/dom.err"; echo "rc=$?"
grep -v "^$" "$T/dom.err" | head -20
echo "== headless --screenshot"
timeout 120 $C --headless --window-size=800,600 --screenshot="$T/shot.png" "$URL" 2>"$T/shot.err"
echo "rc=$?"; ls -la "$T/shot.png" 2>&1; grep -v "^$" "$T/shot.err" | head -20
[ -f "$T/shot.png" ] && cp "$T/shot.png" /var/tmp/chrome-smoke-shot.png
