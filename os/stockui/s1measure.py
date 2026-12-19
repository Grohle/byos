#!/usr/bin/env python3
"""s1measure: per-thread CPU / wakeup / memory deltas in the X1600 guest (stdlib).

  s1measure.py [-s CON_SOCK] [-d SECS] [-l LABEL] [-o OUTDIR] [--strace PROC]

1. pushes guest/s1snap.sh to /tmp (once per boot),
2. snapshot A, sleep SECS in the guest, snapshot B (+ smaps summary),
3. pulls both and prints, for every thread with activity:
     cpu ticks (utime+stime, USER_HZ=100) and % of the interval,
     voluntary / involuntary context switches per second (vcsw/s ~ wakeups/s),
     scheduling policy / nice, wchan at the end,
   then per-process totals, interrupt deltas, vmstat deltas and the smaps classes.
4. optional --strace PROC: `strace -f -c -p` that process for SECS (separate run,
   because strace perturbs timing heavily under TCG).

Raw snapshots and the report are written to OUTDIR (default ~/hiby/os-work/s1/meas/LABEL).
QEMU TCG timing is not the real SoC: compare ratios, counts and structure, not ms.
"""
import argparse
import collections
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vmsh  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
POL = {"0": "OTHER", "1": "FIFO", "2": "RR", "3": "BATCH", "5": "IDLE"}


def sections(text):
    out, cur = {}, None
    for ln in text.splitlines():
        if ln.startswith("## "):
            cur = ln[3:].strip()
            out[cur] = []
        elif cur:
            out[cur].append(ln)
    return out


def threads(sec):
    t = {}
    for ln in sec.get("threads", []):
        p = ln.split()
        if len(p) < 12:
            continue
        pid, tid, comm, state, ut, st, prio, nice, pol, v, nv = p[:11]
        wchan = p[11] if len(p) > 11 else ""
        t[tid] = dict(pid=pid, comm=comm, state=state, cpu=int(ut) + int(st), ut=int(ut),
                      st=int(st), prio=prio, nice=nice, pol=POL.get(pol, pol), v=int(v),
                      nv=int(nv), wchan=wchan)
    return t


def procs(sec):
    names = {}
    for ln in sec.get("procs", []):
        m = re.match(r"(\d+) oom=(\S*) (.*?)\| (.*)", ln)
        if m:
            names[m.group(1)] = (m.group(4).strip() or "?", m.group(2), m.group(3).strip())
    return names


def irqs(sec):
    d = {}
    for ln in sec.get("interrupts", [])[1:]:
        p = ln.split()
        if len(p) >= 2 and p[0].endswith(":"):
            try:
                d[p[0][:-1] + " " + " ".join(p[2:])] = int(p[1])
            except ValueError:
                pass
    return d


def kv(sec, name):
    d = {}
    for ln in sec.get(name, []):
        p = ln.replace(":", " ").split()
        if len(p) >= 2:
            try:
                d[p[0]] = int(p[1])
            except ValueError:
                pass
    return d


def report(a_txt, b_txt, label):
    A, B = sections(a_txt), sections(b_txt)
    dt = float(B["time"][0].split()[0]) - float(A["time"][0].split()[0])
    ta, tb = threads(A), threads(B)
    pn = procs(B)
    lines = [f"# s1measure {label}: interval {dt:.1f} s (guest uptime), USER_HZ=100",
             "", "## threads with activity (sorted by cpu)",
             f"{'pid':>5} {'tid':>5} {'comm':16} {'proc':22} {'cpu%':>6} {'ticks':>5} "
             f"{'vcsw/s':>7} {'nvcsw/s':>7} {'pol':5} {'nice':>4} wchan"]
    rows, per_proc = [], collections.defaultdict(lambda: [0, 0, 0, 0])
    tot_cpu = 0
    for tid, b in tb.items():
        a = ta.get(tid)
        if not a:
            a = dict(cpu=0, v=0, nv=0)
        dc, dv, dn = b["cpu"] - a["cpu"], b["v"] - a["v"], b["nv"] - a["nv"]
        tot_cpu += dc
        pname = os.path.basename(pn.get(b["pid"], ("?",))[0].split()[0]) if b["pid"] in pn else "?"
        pp = per_proc[(b["pid"], pname)]
        pp[0] += dc
        pp[1] += dv
        pp[2] += dn
        pp[3] += 1
        if dc or dv or dn:
            rows.append((dc, tid, b, pname, dv, dn))
    rows.sort(key=lambda r: (-r[0], -r[4]))
    for dc, tid, b, pname, dv, dn in rows:
        lines.append(f"{b['pid']:>5} {tid:>5} {b['comm'][:16]:16} {pname[:22]:22} "
                     f"{100.0 * dc / (dt * 100):6.1f} {dc:5d} {dv / dt:7.1f} {dn / dt:7.1f} "
                     f"{b['pol']:5} {b['nice']:>4} {b['wchan']}")
    lines += ["", "## per process", f"{'pid':>5} {'proc':24} {'thr':>3} {'cpu%':>6} "
              f"{'vcsw/s':>8} {'nvcsw/s':>8}  oom  status"]
    for (pid, name), (c, v, n, k) in sorted(per_proc.items(), key=lambda x: -x[1][0]):
        if c or v or n:
            info = pn.get(pid, ("", "", ""))
            lines.append(f"{pid:>5} {name[:24]:24} {k:3d} {100.0 * c / (dt * 100):6.1f} "
                         f"{v / dt:8.1f} {n / dt:8.1f} {info[1]:>4} {info[2]}")
    sa, sb = kv(A, "stat"), kv(B, "stat")
    ca = [int(x) for x in A["stat"][0].split()[1:]]
    cb = [int(x) for x in B["stat"][0].split()[1:]]
    d = [y - x for x, y in zip(ca, cb)]
    tot = sum(d) or 1
    names = ["user", "nice", "system", "idle", "iowait", "irq", "softirq", "steal"]
    lines += ["", "## /proc/stat cpu split: " + ", ".join(
        f"{n} {100.0 * v / tot:.1f}%" for n, v in zip(names, d)),
        f"ctxt/s {(sb.get('ctxt', 0) - sa.get('ctxt', 0)) / dt:.1f}  "
        f"intr/s {(sb.get('intr', 0) - sa.get('intr', 0)) / dt:.1f}"]
    ia, ib = irqs(A), irqs(B)
    lines += ["", "## interrupts/s"]
    for k in sorted(ib, key=lambda k: -(ib[k] - ia.get(k, 0))):
        dv = ib[k] - ia.get(k, 0)
        if dv:
            lines.append(f"  {dv / dt:8.1f}  {k}")
    va, vb = kv(A, "vmstat"), kv(B, "vmstat")
    lines += ["", "## vmstat deltas (counters) / end values (nr_*)"]
    for k in sorted(vb):
        if k.startswith("nr_"):
            lines.append(f"  {k} = {vb[k]}")
        elif vb[k] - va.get(k, 0):
            lines.append(f"  {k} +{vb[k] - va.get(k, 0)}")
    mb = kv(B, "meminfo")
    lines += ["", "## meminfo (kB, end): " + " ".join(
        f"{k}={mb.get(k)}" for k in ("MemTotal", "MemFree", "MemAvailable", "Buffers", "Cached",
                                     "Shmem", "Slab", "AnonPages", "Mlocked", "SwapTotal",
                                     "SwapFree", "CmaFree") if k in mb)]
    for name in B:
        if name.startswith("smaps "):
            lines += ["", f"## {name} (kB)"]
            lines += ["  " + l for l in B[name] if not re.search(r"rss=\d", l)]
            rows = sorted([l for l in B[name] if re.search(r"rss=\d", l)], key=lambda l: -int(re.search(r"rss=(\d+)", l).group(1)))
            tot_rss = sum(int(re.search(r"rss=(\d+)", l).group(1)) for l in rows)
            tot_pss = sum(int(re.search(r"pss=(\d+)", l).group(1)) for l in rows)
            lines.append(f"  TOTAL rss={tot_rss} pss={tot_pss}")
            lines += ["  " + l for l in rows[:25]]
    return "\n".join(lines) + "\n"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-s", "--sock", default=vmsh.DEFAULT_SOCK)
    ap.add_argument("-d", "--secs", type=float, default=20)
    ap.add_argument("-l", "--label", default=time.strftime("m%H%M%S"))
    ap.add_argument("-o", "--outdir")
    ap.add_argument("--strace", metavar="PROC", help="also strace -f -c this process name")
    ap.add_argument("--pre", help="guest shell command run right before snapshot A")
    ap.add_argument("--push", action="store_true", help="re-push s1snap.sh and s1stat")
    ap.add_argument("--gbin", default="~/hiby/os-work/s1/gbin", help="built guest tools (build_tools.sh)")
    a = ap.parse_args()
    out = a.outdir or os.path.expanduser(f"~/hiby/os-work/s1/meas/{a.label}")
    os.makedirs(out, exist_ok=True)
    sh = vmsh.VmShell(a.sock, timeout=a.secs + 240)
    sh.connect()
    o, rc = sh.run("[ -f /tmp/s1snap.sh ] && [ -x /tmp/s1stat ] && echo yes")
    if o.strip() != b"yes" or a.push:
        sh.push(os.path.join(HERE, "guest", "s1snap.sh"), "/tmp/s1snap.sh", "755")
        sh.push(os.path.expanduser(a.gbin + "/s1stat"), "/tmp/s1stat", "755")
    pre = (a.pre + "; ") if a.pre else ""
    o, rc = sh.run(f"{pre}sh /tmp/s1snap.sh /tmp/s1a.txt; sleep {a.secs}; "
                   f"sh /tmp/s1snap.sh /tmp/s1b.txt smaps; echo done")
    sh.pull("/tmp/s1a.txt", f"{out}/a.txt")
    sh.pull("/tmp/s1b.txt", f"{out}/b.txt")
    rep = report(open(f"{out}/a.txt").read(), open(f"{out}/b.txt").read(), a.label)
    if a.strace:
        o, rc = sh.run(f"P=$(pidof {a.strace} | cut -d' ' -f1); strace -f -c -p $P -o /tmp/s1st.txt & "
                       f"S=$!; sleep {a.secs}; kill -INT $S; sleep 2; cat /tmp/s1st.txt",
                       timeout=a.secs + 120)
        rep += f"\n## strace -f -c {a.strace} ({a.secs:.0f} s, perturbed timing)\n" + o.decode(errors="replace")
    sh.close()
    open(f"{out}/report.txt", "w").write(rep)
    print(rep)


if __name__ == "__main__":
    main()
