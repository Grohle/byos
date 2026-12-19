#!/usr/bin/env python3
"""Auto-Lock vs touches inside a built-in ByOS app (S1 testbed; checks commit 30746ca).

  s1autolock_test.py LABEL taps|idle [SECS] [X Y]

Wakes the panel, opens ByOS Settings from the launcher (tap 52,75), then for SECS seconds
(default 90) samples QEMU's /machine/dpu panel-on every second and, in "taps" mode, taps a
neutral spot (default 300,470: below the last Settings row) every 9 s. Prints when the panel
went off, if it did. Report: ~/hiby/os-work/s1/meas/LABEL/autolock.txt
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hmp  # noqa: E402

label, mode = sys.argv[1], sys.argv[2]
secs = int(sys.argv[3]) if len(sys.argv) > 3 else 90
x, y = (int(sys.argv[4]), int(sys.argv[5])) if len(sys.argv) > 5 else (300, 470)
out = os.path.expanduser(f"~/hiby/os-work/s1/meas/{label}")
os.makedirs(out, exist_ok=True)
M = hmp.DEFAULT


def panel_on():
    o = hmp.hmp(M, "qom-get /machine/dpu panel-on")
    return "true" in o


def key_power():
    hmp.hmp(M, "qom-set /machine key-power 1"); time.sleep(0.2); hmp.hmp(M, "qom-set /machine key-power 0")


def tap(px, py):
    hmp.hmp(M, f"qom-set /machine touch {px},{py},1"); time.sleep(0.15)
    hmp.hmp(M, f"qom-set /machine touch {px},{py},0")


if not panel_on():
    key_power(); time.sleep(3)
if os.environ.get('S1_OPEN_SETTINGS', '1') == '1':
    tap(52, 75)                               # Settings on the launcher
    time.sleep(4)
hmp.shot(M, f"{out}/app.png")
t0 = time.time(); next_tap = t0 if mode == "taps" else t0 + 9; off_at = None; log = []   # first tap at once: fresh idle timer
while time.time() - t0 < secs:
    on = panel_on()
    el = time.time() - t0
    log.append(f"{el:5.1f} {'on' if on else 'OFF'}")
    if not on and off_at is None:
        off_at = el
    if mode == "taps" and time.time() >= next_tap:
        tap(x, y); next_tap += 9; log.append(f"{time.time() - t0:5.1f} tap {x},{y}")
    time.sleep(1)
res = f"{label} mode={mode}: " + (f"panel went OFF at {off_at:.0f} s" if off_at is not None else f"panel stayed ON for {secs} s")
open(f"{out}/autolock.txt", "w").write(res + "\n" + "\n".join(log) + "\n")
print(res)
