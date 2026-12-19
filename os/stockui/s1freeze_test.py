#!/usr/bin/env python3
"""Run guest/s1freeze.sh for one thread set and keep the report + CPU/wakeup deltas.

  s1freeze_test.py LABEL MODE "COMM COMM ..." [SECS]

MODE freeze (ptrace stop of only those threads) | idle (SCHED_IDLE) | none (control).
Output: ~/hiby/os-work/s1/meas/LABEL/{freeze.txt,report.txt}.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s1measure  # noqa: E402
import vmsh  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
label, mode, tset = sys.argv[1:4]
secs = int(sys.argv[4]) if len(sys.argv) > 4 else 60
out = os.path.expanduser(f"~/hiby/os-work/s1/meas/{label}")
os.makedirs(out, exist_ok=True)
with vmsh.VmShell(timeout=secs + 300) as sh:
    sh.push(os.path.join(HERE, "guest", "s1freeze.sh"), "/tmp/s1freeze.sh", "755")
    o, rc = sh.run(f"sh /tmp/s1freeze.sh {mode} '{tset}' {secs}")
    txt = o.decode(errors="replace")
    open(f"{out}/freeze.txt", "w").write(txt)
    sh.pull("/tmp/s1fa.txt", f"{out}/a.txt")
    sh.pull("/tmp/s1fb.txt", f"{out}/b.txt")
rep = s1measure.report(open(f"{out}/a.txt").read(), open(f"{out}/b.txt").read(), label)
open(f"{out}/report.txt", "w").write(rep)
print(txt)
for ln in rep.splitlines():
    if "hiby_player" in ln and ln.split()[1:2] == ["hiby_player"] or "cpu split" in ln or "ctxt/s" in ln:
        print(ln)
