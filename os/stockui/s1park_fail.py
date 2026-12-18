#!/usr/bin/env python3
"""Failure cases of the experimental parking (hm_shared.h v9), S1 testbed.

  s1park_fail.py LABEL kill|release|liveness

Needs parking active (Settings > Developer > Pause Idle Services on, launcher in front) and
/tmp/s1hm, /tmp/s1thr in the guest. Each case polls the shared state every 0.5 s in the guest
and prints how long until no thread is held, with the shim's own log lines.
  kill      kill -9 the shell (its supervisor restarts it in 3 s; the new shell's 'R' or the lease)
  stop      SIGSTOP the shell (stuck shell, no 'R'): only the lease running out can resume (<= ~6 s)
  release   'R' into the shim FIFO (what the shell sends for a stock page): resume at once
  liveness  freeze lg_music_player (a thread that must run) for 8 s with s1thr: the shim must
            resume everything and switch parking off until the player restarts
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vmsh  # noqa: E402

label, case = sys.argv[1], sys.argv[2]
out = os.path.expanduser(f"~/hiby/os-work/s1/meas/{label}")
os.makedirs(out, exist_ok=True)
poll = ("t0=$(cut -d' ' -f1 /proc/uptime); i=0; while [ $i -lt 40 ]; do "
        "h=$(/tmp/s1hm); n=$(echo \"$h\" | sed 's/.*park_n=\\([0-9]*\\).*/\\1/'); "
        "[ \"$n\" = 0 ] && break; sleep 0.5; i=$((i+1)); done; "
        "t1=$(cut -d' ' -f1 /proc/uptime); echo \"resumed after $(awk \"BEGIN{print $t1-$t0}\") s: $h\"")
pre = "echo \"before: $(/tmp/s1hm)\"; "
if case == "kill":
    cmd = pre + "kill -9 $(pidof hibyshell); " + poll
elif case == "stop":
    cmd = pre + "S=$(pidof hibyshell); kill -STOP $S; " + poll + "; kill -CONT $S"
elif case == "release":
    cmd = pre + "echo R > /tmp/hibymod_disp; " + poll
elif case == "liveness":
    cmd = pre + ("T=$(for t in /proc/$(pidof hiby_player)/task/*; do [ \"$(cat $t/comm)\" = lg_music_player ] && "
                 "basename $t; done); (/tmp/s1thr freeze 8 $T > /tmp/s1lv.log 2>&1 &); " + poll +
                 "; sleep 9; cat /tmp/s1lv.log | tail -1")
else:
    raise SystemExit("case: kill|stop|release|liveness")
cmd += "; echo; grep park /usr/data/hibymod/disp.log | tail -4; /tmp/hibyplay pos | tail -1"
with vmsh.VmShell(timeout=120) as sh:
    o, rc = sh.run(cmd)
txt = o.decode(errors="replace")
open(f"{out}/{case}.txt", "w").write(txt)
print(txt)
