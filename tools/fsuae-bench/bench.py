#!/usr/bin/env python3
# bench.py DIR RUNS -- time FS-UAE's boot-block loop (100M iterations) with
# JIT on and off, no window (SDL offscreen video, dummy audio).  Seconds
# between serial 'S' and 'E'.  DIR holds A1200.47.115.rom and bench-*.adf.
import os, subprocess, sys, time, shutil
d = os.path.abspath(sys.argv[1]); runs = int(sys.argv[2]) if len(sys.argv) > 2 else 3
fs = shutil.which("fs-uae")
cfg = """[fs-uae]
amiga_model = A1200
kickstart_file = {d}/A1200.47.115.rom
floppy_drive_0 = {d}/bench-{mem}.adf
cpu = 68040
uae_cpu_24bit_addressing = false
uae_cpu_speed = max
jit_compiler = {jit}
fast_memory = 8192
zorro_iii_memory = 65536
accuracy = 0
fullscreen = 0
video_sync = off
warp_mode = 1
serial_port = {d}/serial.out
"""
env = dict(os.environ, SDL_VIDEODRIVER="offscreen", SDL_AUDIODRIVER="dummy")
env.pop("DISPLAY", None); env.pop("WAYLAND_DISPLAY", None)
for mem in ("fast", "chip"):
    for jit in (1, 0):
        for r in range(runs):
            base = os.path.join(d, "base"); shutil.rmtree(base, True); os.makedirs(base)
            ser = os.path.join(d, "serial.out"); open(ser, "w").close()
            cf = os.path.join(d, "t.fs-uae")
            open(cf, "w").write(cfg.format(d=d, mem=mem, jit=jit))
            p = subprocess.Popen([fs, "--base_dir=" + base, cf], env=env,
                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            t0 = t1 = None; end = time.time() + 300
            while time.time() < end and p.poll() is None:
                c = open(ser, "rb").read()
                if t0 is None and b"S" in c: t0 = time.monotonic()
                if b"E" in c: t1 = time.monotonic(); break
                time.sleep(0.02)
            p.kill(); p.wait()
            res = "%.2f" % (t1 - t0) if t0 and t1 else "no result (%r)" % open(ser, "rb").read()
            print("mem=%s jit=%d run=%d loop_seconds=%s" % (mem, jit, r + 1, res), flush=True)
for f in ("serial.out", "t.fs-uae"):
    try: os.remove(os.path.join(d, f))
    except OSError: pass
shutil.rmtree(os.path.join(d, "base"), True)
