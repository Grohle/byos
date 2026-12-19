#!/usr/bin/env python3
"""Summarise K4 pressure runs from their serial logs (S99k4probe output).

  summarize.py RUN_DIR [RUN_DIR...]
"""
import os, re, sys

for d in sys.argv[1:]:
    log = open(os.path.join(d, "serial.log"), "rb").read().decode("utf-8", "replace")
    ver = re.search(r"K4\|version\| Linux version (\S+) \((\S+)\)", log)
    start = re.search(r"K4: pressure start: hog (\d+)MB.*?MemAvailable: +(\d+) kB.*?SwapTotal: +(\d+) kB", log)
    peak = max([int(x) for x in re.findall(r'memhog: (?:holding )?(\d+) MB', log)] or [0])
    came_back = len(re.findall(r"oom: memory came back before killing", log))
    swap_used = 0
    for tot, free in re.findall(r"SwapTotal: +(\d+) kB SwapFree: +(\d+) kB", log):
        swap_used = max(swap_used, int(tot) - int(free))
    zr = [tuple(int(v) for v in m) for m in re.findall(r"ZRAM +(\d+) +(\d+) +(\d+) +\d+ +(\d+)", log)]
    zmax = max(zr, key=lambda t: t[0]) if zr else None
    kills = re.findall(r"\[ *([\d.]+)\] Killed process \d+ \((\S+)\)", log)
    kills = list(dict.fromkeys(kills))
    after = re.search(r"K4: player after pressure: (\S+)", log)
    p15 = re.search(r"K4: player \+15s: (\S+)", log)
    p40 = re.search(r"K4: player \+40s: (\S+)", log)
    print(f"{os.path.basename(d.rstrip('/'))}: kernel={ver.group(2) if ver else '?'} "
          f"hog={start.group(1) if start else '-'}MB avail_before={start.group(2) if start else '-'}kB "
          f"swap={start.group(3) if start else '-'}kB peak_touched={peak}MB max_swap_used={swap_used}kB "
          + (f"zram@max_orig orig={zmax[0]//1024}kB compr={zmax[1]//1024}kB ratio={zmax[0]/max(zmax[1],1):.2f} "
             f"zram_mem_used_max={max(t[3] for t in zr)//1024}kB " if zmax else "")
          + f"oom_kills={[f'{t}s {n}' for t, n in kills]} spared_by_0002={came_back} player_after={after.group(1) if after else '-'} "
          f"+15s={p15.group(1) if p15 else '-'} +40s={p40.group(1) if p40 else '-'}")
