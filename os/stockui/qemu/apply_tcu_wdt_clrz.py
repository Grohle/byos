#!/usr/bin/env python3
"""Apply the S1 "watchdog counter clear" fix to a PRIVATE copy of hw/timer/ingenic-tcu.c.

Why (W5 in docs/research_stock_ui_shutdown.md): the X1600 4.4 kernel's watchdog ping
(ingenic_wdt_ping, stock vmlinux 0x804165d0: TCSR |= 0x400) clears the counter with TCSR
bit 10 (INGENIC_WDT_CLOCK_CLRZ). The QEMU model honours that bit only on XBurst2 parts
(property xburst2), so on the X1600 machine every ping is ignored and an armed watchdog
resets the guest exactly `timeout` seconds after it was armed, however often it is fed
(verified: busybox `watchdog -T 30 -t 1` -> reset after 32 s; writing TCNT=0 instead ->
no reset). ByOS's hibyguard arms it at ~13 s => a reset loop at ~43 s on every boot.

What: new bool property wdt-clrz (default off = unchanged): TCSR bit 10 then zeroes the
watchdog counter as on XBurst2. Enable for the X1600 with -global ingenic-tcu.wdt-clrz=on.

Usage: apply_tcu_wdt_clrz.py QEMU_SRC     (idempotent; never on a shared tree)
"""
import sys

path = sys.argv[1].rstrip("/") + "/hw/timer/ingenic-tcu.c"
s = open(path).read()
if "wdt_clrz" in s:
    print("already applied")
    sys.exit(0)


def rep(old, new):
    global s
    if s.count(old) != 1:
        raise SystemExit(f"pattern found {s.count(old)} times: {old[:60]!r}")
    s = s.replace(old, new)


rep("    bool xburst2;\n", "    bool xburst2;\n    bool wdt_clrz;          /* TCSR bit 10 zeroes the watchdog counter (X1600 4.4 ping) */\n")
rep("        if (s->xburst2 && (val & (1u << 10))) {",
    "        if ((s->xburst2 || s->wdt_clrz) && (val & (1u << 10))) {")
rep('    DEFINE_PROP_BOOL("xburst2", IngenicTcuState, xburst2, false),\n',
    '    DEFINE_PROP_BOOL("xburst2", IngenicTcuState, xburst2, false),\n'
    '    DEFINE_PROP_BOOL("wdt-clrz", IngenicTcuState, wdt_clrz, false),\n')
open(path, "w").write(s)
print("applied")
