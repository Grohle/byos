#!/usr/bin/env python3
"""Tiny QEMU HMP client (stdlib) for the S1 testbed.

  hmp.py [-s MON_SOCK] 'qom-set /machine/gpio pb 0xffbfffff'
  hmp.py [-s MON_SOCK] shot OUT.png        screendump -> PNG (pure stdlib PPM->PNG)
  hmp.py [-s MON_SOCK] sdin                pull PB22 low: SD card "inserted" (R3 II MSC1 CD,
                                           active low; the QEMU GPIO inputs idle high)

Default monitor socket: $HMP_SOCK or ~/hiby/os-work/s1/vm/byos/mon.sock.
"""
import argparse
import os
import socket
import struct
import sys
import time
import zlib

DEFAULT = os.environ.get("HMP_SOCK", os.path.expanduser("~/hiby/os-work/s1/vm/byos/mon.sock"))


def hmp(sock_path, cmd, wait=0.5):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(sock_path)
    s.settimeout(wait)
    buf = b""
    try:
        while b"(qemu)" not in buf:
            buf += s.recv(65536)
    except socket.timeout:
        pass
    s.sendall(cmd.encode() + b"\n")
    out = b""
    end = time.time() + 30
    s.settimeout(0.3)
    while time.time() < end:
        try:
            d = s.recv(65536)
            if not d:
                break
            out += d
            if out.rstrip().endswith(b"(qemu)"):
                break
        except socket.timeout:
            if out:
                break
    s.close()
    return out.decode("latin1")


def ppm_to_png(ppm_path, png_path):
    data = open(ppm_path, "rb").read()
    parts = data.split(maxsplit=4)
    assert parts[0] == b"P6", "not a P6 PPM"
    w, h, mx = int(parts[1]), int(parts[2]), int(parts[3])
    px = parts[4]
    raw = b"".join(b"\0" + px[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
    open(png_path, "wb").write(png)
    return w, h


def shot(sock_path, png_path):
    ppm = png_path + ".ppm"
    if os.path.exists(ppm):
        os.unlink(ppm)
    hmp(sock_path, f"screendump {ppm}")
    for _ in range(100):   # until the whole image is there (a busy host wrote half files at 0.2 s)
        if os.path.exists(ppm) and os.path.getsize(ppm) > 100:
            head = open(ppm, "rb").read(64).split(maxsplit=4)
            if len(head) >= 4 and os.path.getsize(ppm) >= int(head[1]) * int(head[2]) * 3 + 15:
                parts = open(ppm, "rb").read().split(maxsplit=4)
                if len(parts) == 5 and len(parts[4]) >= int(head[1]) * int(head[2]) * 3:
                    break
        time.sleep(0.1)
    w, h = ppm_to_png(ppm, png_path)
    os.unlink(ppm)
    return w, h


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-s", "--sock", default=DEFAULT)
    ap.add_argument("cmd", nargs="+")
    a = ap.parse_args()
    if a.cmd[0] == "shot":
        print(shot(a.sock, os.path.abspath(a.cmd[1])))
    elif a.cmd[0] == "tap":
        # QEMU patch 0003 (V1a): /machine touch "X,Y,DOWN", reports every 10 ms while down
        x, y = int(a.cmd[1]), int(a.cmd[2])
        hmp(a.sock, f"qom-set /machine touch {x},{y},1")
        time.sleep(0.25)
        hmp(a.sock, f"qom-set /machine touch {x},{y},0")
    elif a.cmd[0] == "swipe":
        # swipe X1 Y1 X2 Y2 [STEPS]: down, moves in STEPS steps (~30 ms each), up
        x1, y1, x2, y2 = (int(v) for v in a.cmd[1:5])
        steps = int(a.cmd[5]) if len(a.cmd) > 5 else 10
        hmp(a.sock, f"qom-set /machine touch {x1},{y1},1")
        for i in range(1, steps + 1):
            time.sleep(0.03)
            hmp(a.sock, f"qom-set /machine touch {x1 + (x2 - x1) * i // steps},{y1 + (y2 - y1) * i // steps},1")
        hmp(a.sock, f"qom-set /machine touch {x2},{y2},0")
    elif a.cmd[0] == "key":
        # key-power / key-prev / key-next ... (QEMU patch 0003): press + release
        hmp(a.sock, f"qom-set /machine key-{a.cmd[1]} 1")
        time.sleep(float(a.cmd[2]) if len(a.cmd) > 2 else 0.2)
        hmp(a.sock, f"qom-set /machine key-{a.cmd[1]} 0")
    elif a.cmd[0] == "sdin":
        print(hmp(a.sock, "qom-set /machine/gpio pb 0xffbfffff"))
    else:
        print(hmp(a.sock, " ".join(a.cmd)))


if __name__ == "__main__":
    main()
