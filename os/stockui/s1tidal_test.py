#!/usr/bin/env python3
"""Open a stock-backed app (Tidal) from the ByOS launcher and report whether the shell's
navigation of HiBy's pages worked (shell.log "nav ... ok/FALLO"), with the parking state.

  s1tidal_test.py [WAIT_S]     WAIT_S: seconds on the launcher before the tap (default 12:
                               long enough for the shim to hold the pollers, < Auto-Lock 30 s)
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hmp  # noqa: E402
import vmsh  # noqa: E402

M = hmp.DEFAULT
wait = float(sys.argv[1]) if len(sys.argv) > 1 else 12


def g(cmd):
    with vmsh.VmShell(timeout=60) as sh:
        return sh.run(cmd)[0].decode(errors="replace").strip()


if "true" not in hmp.hmp(M, "qom-get /machine/dpu panel-on"):
    hmp.hmp(M, "qom-set /machine key-power 1"); time.sleep(0.2); hmp.hmp(M, "qom-set /machine key-power 0"); time.sleep(3)
time.sleep(wait)
before = g("/tmp/s1hm | grep -o 'park_n=[0-9]* park_off=[0-9]*'")
mark = g("wc -l < /tmp/hibymod/shell.log")
hmp.hmp(M, "qom-set /machine touch 52,165,1"); time.sleep(0.15); hmp.hmp(M, "qom-set /machine touch 52,165,0")
time.sleep(10)
log = g(f"tail -n +{int(mark) + 1} /tmp/hibymod/shell.log | grep -E 'tidal|nav|dialogo'")
print(f"parking before the tap: {before}")
print(log or "(no tidal/nav line: the tap did not open it)")
# leave: close HiBy's sheet if it is up, back to the launcher
hmp.hmp(M, "qom-set /machine touch 93,288,1"); time.sleep(0.15); hmp.hmp(M, "qom-set /machine touch 93,288,0")
time.sleep(4)
