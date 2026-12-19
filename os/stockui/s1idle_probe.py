#!/usr/bin/env python3
"""Which input does the stock Auto-Lock count as activity? (S1 testbed)

  s1idle_probe.py LABEL "NAME:TYPE CODE VALUE ..." ...

For each candidate: panel off then on with POWER (fresh idle timer at t=0), wait 20 s, write the
candidate events into the player's touch device (/dev/input/event5, the shim's uinput clone) with
s1evinj while recording what that device delivers (dd), then time when the panel goes off.
Off at ~30 s = not counted; off ~30 s after the injection (~50 s) = counted.
Report: ~/hiby/os-work/s1/meas/LABEL/idle_probe.txt
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hmp  # noqa: E402
import vmsh  # noqa: E402

M = hmp.DEFAULT
label = sys.argv[1]
out = os.path.expanduser(f"~/hiby/os-work/s1/meas/{label}")
os.makedirs(out, exist_ok=True)


def panel_on():
    return "true" in hmp.hmp(M, "qom-get /machine/dpu panel-on")


def power():
    hmp.hmp(M, "qom-set /machine key-power 1"); time.sleep(0.2); hmp.hmp(M, "qom-set /machine key-power 0")


lines = []
for cand in sys.argv[2:]:
    name, evs = cand.split(":", 1)
    if panel_on():
        power(); time.sleep(3)
    power(); t0 = time.time(); time.sleep(2)
    with vmsh.VmShell(timeout=60) as sh:
        sh.run("rm -f /tmp/ev5.bin; (dd if=/dev/input/event5 of=/tmp/ev5.bin bs=16 >/dev/null 2>&1 &)")
    while time.time() - t0 < 20:
        time.sleep(0.5)
    with vmsh.VmShell(timeout=60) as sh:
        o, rc = sh.run(f"/tmp/s1evinj /dev/input/event5 {evs}; echo rc=$?")
    ti = time.time() - t0
    off = None
    while time.time() - t0 < 75:
        if not panel_on():
            off = time.time() - t0; break
        time.sleep(1)
    with vmsh.VmShell(timeout=60) as sh:
        d, rc = sh.run("killall dd 2>/dev/null; wc -c < /tmp/ev5.bin")
    n = int(d.strip() or b"0") // 16
    verdict = "COUNTED" if off is None or off > ti + 20 else "not counted"
    ln = (f"{name}: events '{evs}' injected at {ti:.0f} s ({o.decode().strip()}), delivered to readers: {n}; "
          f"panel off at {('%.0f s' % off) if off else '>75 s'} -> {verdict}")
    print(ln, flush=True)
    lines.append(ln)
open(f"{out}/idle_probe.txt", "w").write("\n".join(lines) + "\n")
