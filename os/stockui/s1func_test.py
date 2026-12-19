#!/usr/bin/env python3
"""Functional checks of playback and screen paths through ByOS's own tools (S1 testbed).

  s1func_test.py LABEL [--shots DIR]

Needs /tmp/hibyplay and /tmp/s1hm in the guest (s1measure/s1freeze helpers push them) and the
two tracks on the SD: Music/t64k.mp3 (38 s) and Music/sine300s.wav. Each check prints PASS/FAIL
with the player's own position (Q command) as the truth. Report: ~/hiby/os-work/s1/meas/LABEL/func.txt
"""
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hmp  # noqa: E402
import vmsh  # noqa: E402

label = sys.argv[1]
out = os.path.expanduser(f"~/hiby/os-work/s1/meas/{label}")
os.makedirs(out, exist_ok=True)
MUS = "/usr/data/mnt/sd_0/Music"
sh = vmsh.VmShell(timeout=120)
sh.connect()
res = []


def g(cmd):
    o, rc = sh.run(cmd)
    return o.decode(errors="replace").strip()


def pos():
    o = g("/tmp/hibyplay pos")
    m = re.search(r"pos=(\d+).*state=(-?\d+) index=(-?\d+)", o)
    return (int(m.group(1)), int(m.group(2)), int(m.group(3))) if m else (-1, -1, -1)


def check(name, ok, detail):
    res.append((name, "PASS" if ok else "FAIL", detail))
    print(f"{'PASS' if ok else 'FAIL'}  {name}: {detail}", flush=True)


def bright():
    return int(g("cat /sys/class/backlight/backlight_pwm0/brightness") or -1)


def wake():
    if bright() == 0:
        hmp.hmp(hmp.DEFAULT, "qom-set /machine key-power 1"); time.sleep(0.2)
        hmp.hmp(hmp.DEFAULT, "qom-set /machine key-power 0"); time.sleep(3)


def shot(path):
    for _ in range(3):
        try:
            return hmp.shot(hmp.DEFAULT, path)
        except OSError:
            time.sleep(1)


def tap(x, y):
    hmp.hmp(hmp.DEFAULT, f"qom-set /machine touch {x},{y},1"); time.sleep(0.25)
    hmp.hmp(hmp.DEFAULT, f"qom-set /machine touch {x},{y},0")


x0 = g("/tmp/s1hm")
g(f"/tmp/hibyplay list -m 3 -u {MUS}/t64k.mp3 {MUS}/sine300s.wav")
time.sleep(8)
a = pos(); time.sleep(4); b = pos()
check("playback", b[0] - a[0] > 2500 and b[1] == 0, f"{a} -> {b} in 4 s")
g("/tmp/hibyplay next"); time.sleep(4); c = pos()
check("next", c[2] == 1 and c[0] < 6000, f"-> {c}")
g("/tmp/hibyplay prev"); time.sleep(4); d = pos()
check("previous", d[2] == 0 and d[0] < 6000, f"-> {d}")
g("/tmp/hibyplay toggle"); time.sleep(2); e1 = pos(); time.sleep(3); e2 = pos()
check("pause", e2[0] - e1[0] < 500, f"{e1} -> {e2} in 3 s")
g("/tmp/hibyplay toggle"); time.sleep(2); f1 = pos(); time.sleep(3); f2 = pos()
check("resume", f2[0] - f1[0] > 2000, f"{f1} -> {f2} in 3 s")
v = g("/tmp/hibyplay vol 25; /tmp/hibyplay vol")
check("volume", "val=25" in v.splitlines()[-1], v.splitlines()[-1][:90])
# track end -> next on its own (t64k.mp3 is 38 s)
t0 = time.time(); last = pos(); ok = False
while time.time() - t0 < 150:
    p = pos()
    if p[2] == 1:
        ok = True; break
    last = p; time.sleep(3)
check("track end -> next by itself", ok, f"last {last}, index 1 after {time.time() - t0:.0f} s")
# screen off / on
wake()
hmp.hmp(hmp.DEFAULT, "qom-set /machine key-power 1"); time.sleep(0.2); hmp.hmp(hmp.DEFAULT, "qom-set /machine key-power 0")
time.sleep(3); off = bright(); s1 = pos(); time.sleep(4); s2 = pos()
check("screen off (audio keeps playing)", off == 0 and s2[0] - s1[0] > 2500, f"brightness {off}, {s1} -> {s2}")
wake(); on = bright()
check("screen on", on > 0, f"brightness {on}")
# a stock page and back: Tidal is HiBy's own page (the shell releases the screen to it)
time.sleep(1); tap(52, 165); time.sleep(6)
shot(f"{out}/stockpage.png")
st1 = g("/tmp/s1hm")
cap = re.search(r"capture=(\d)", st1).group(1)
check("stock page opens (shell released the screen)", cap == "0", st1[:120])
tap(22, 48); time.sleep(6)
shot(f"{out}/back.png")
st2 = g("/tmp/s1hm")
check("back to the ByOS launcher", re.search(r"capture=(\d)", st2).group(1) == "1", st2[:120])
p = pos()
check("still playing after the page", p[1] == 0, f"{p}")
x1 = g("/tmp/s1hm")
open(f"{out}/func.txt", "w").write("\n".join(f"{s}  {n}: {d}" for n, s, d in res) + f"\nhm before: {x0}\nhm after:  {x1}\n")
print("hm before:", x0)
print("hm after: ", x1)
sh.close()
