#!/usr/bin/env python3
"""End-to-end smoke test for the ByOS Bench web UI/controller (apps/harness_vm/ui).

Starts bench.py against a prepared harness (QEMU + rootfs + kernel), then exercises the
same HTTP API the browser uses: state, start, ready wait, framebuffer PNG, touch/key input,
guest shell, snapshot and stop. No device is touched.

    python3 apps/harness_vm/scripts/bench_smoke.py --vm ~/hiby/vm
    python3 apps/harness_vm/scripts/bench_smoke.py --vm ~/hiby/vm_store --keep-running
"""
import argparse
import json
import os
import socket
import struct
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
BENCH = os.path.join(os.path.dirname(HERE), "ui", "bench.py")


def req(base, path, data=None, raw=False, timeout=20):
    if data is None:
        r = urllib.request.Request(base + path, method="GET")
    else:
        body = json.dumps(data).encode("utf-8")
        r = urllib.request.Request(base + path, data=body, method="POST",
                                   headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(r, timeout=timeout) as resp:
        payload = resp.read()
        if raw:
            return resp.status, payload
        try:
            return json.loads(payload.decode("utf-8"))
        except Exception:
            return {"raw": payload}


def free_port(start):
    s = socket.socket()
    s.bind(("127.0.0.1", start))
    s.close()
    return start


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--vm", default=os.environ.get("HIBY_VM", os.path.expanduser("~/hiby/vm")))
    ap.add_argument("--port", type=int, default=8899)
    ap.add_argument("--vm-port", type=int, default=5555)
    ap.add_argument("--keep-running", action="store_true")
    ap.add_argument("--profile", default=None, help="override memory profile (own/real/solo/coexist/none)")
    ap.add_argument("--kernel", default=None, help="kernel id (e.g. b:vmlinux-hiby-7.4)")
    ap.add_argument("--machine", choices=["malta", "x1600"], default="malta")
    ap.add_argument("--firmware", default=None, help="for --machine x1600: .upt firmware to upload")
    ap.add_argument("--uboot", default=None, help="for --machine x1600: mtd0 dump to upload (else local dump)")
    args = ap.parse_args()

    web_port = free_port(args.port)
    base = "http://127.0.0.1:%d" % web_port
    log_path = "/tmp/bench_smoke.log"
    log = open(log_path, "wb")
    srv = subprocess.Popen([sys.executable, BENCH, "--vm", args.vm, "--port", str(web_port),
                            "--vm-port", str(args.vm_port)],
                           stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
    try:
        for _ in range(50):
            try:
                st = req(base, "/api/state")
                break
            except Exception:
                time.sleep(0.1)
        else:
            raise RuntimeError("bench.py did not start (log: %s)" % log_path)
        if st["vm"]["running"]:
            raise RuntimeError("a VM is already running on port %d" % args.vm_port)

        def upload(path, kind):
            name = os.path.basename(path)
            body = open(path, "rb").read()
            r = urllib.request.Request(
                base + "/api/upload?kind=%s&name=%s" % (kind, urllib.parse.quote(name)),
                data=body, method="POST", headers={"Content-Type": "application/octet-stream"})
            with urllib.request.urlopen(r, timeout=120) as resp:
                return json.loads(resp.read().decode("utf-8"))

        change = {"machine": args.machine}
        if args.profile:
            change["profile"] = args.profile
        if args.kernel:
            change["kernel"] = args.kernel
        if args.machine == "x1600":
            if not args.firmware:
                raise RuntimeError("--machine x1600 needs --firmware FILE.upt")
            st = upload(args.firmware, "firmware")["state"]
            if args.uboot:
                st = upload(args.uboot, "uboot")["state"]
            change = {"machine": "x1600"}
        st = req(base, "/api/select", change)["state"]

        started = req(base, "/api/start", {})
        assert started.get("ok"), started
        deadline = time.time() + 60
        st = None
        if args.machine == "x1600":
            while time.time() < deadline:
                st = req(base, "/api/state")
                ser = req(base, "/api/serial?tail=8000")["text"]
                if "Finish display" in ser:
                    break
                if not st["vm"]["running"]:
                    raise RuntimeError("X1600 exited during boot:\n" + ser)
                time.sleep(0.3)
            else:
                raise RuntimeError("X1600 did not reach display init:\n" +
                                   req(base, "/api/serial?tail=8000")["text"])
            time.sleep(0.5)
            print("booted machine: x1600 kernel:", st["vm"]["active_kernel"])
        else:
            while time.time() < deadline:
                st = req(base, "/api/state")
                if st["vm"]["ready"]:
                    break
                if not st["vm"]["running"]:
                    raise RuntimeError("VM exited during boot:\n" + req(base, "/api/serial?tail=4000")["text"])
                time.sleep(0.3)
            else:
                raise RuntimeError("VM did not reach HIBY-VM READY:\n" +
                                   req(base, "/api/serial?tail=4000")["text"])
            print("booted kernel:", st["vm"]["active_kernel"], "profile:", st["state"]["profile"])

        status, png = req(base, "/api/frame", raw=True)
        assert status == 200 and png[:8] == b"\x89PNG\r\n\x1a\n", "bad frame"
        w, h = struct.unpack(">II", png[16:24])
        assert (w, h) == (320, 480), "unexpected frame %dx%d" % (w, h)
        print("frame: %dx%d, %d bytes PNG" % (w, h, len(png)))

        if args.machine == "x1600":
            ser = req(base, "/api/serial?tail=8000")["text"]
            assert "Linux version 4.4.94" in ser, ser[-2000:]
            assert "Starting display" in ser, ser[-2000:]
            # The DPU shows the stock boot logo once display init finishes.
            logo = b""
            for _ in range(20):
                _, logo = req(base, "/api/frame", raw=True)
                if len(logo) > 1500:
                    break
                time.sleep(0.25)
            assert len(logo) > 1500, "DPU frame still blank (%d bytes)" % len(logo)
            snap = req(base, "/api/snapshot", {})
            assert snap.get("ok") and os.path.isfile(snap["path"]), snap
            print("snapshot:", snap["name"], "frame:", len(logo), "bytes PNG")
        else:
            stats = req(base, "/api/stats", timeout=10)
            assert stats.get("ok"), stats
            assert stats.get("mem_total", 0) > 10000, stats
            print("stats: mem_available=%d kB swap_total=%d kB kernel=%s" %
                  (stats.get("mem_available", 0), stats.get("swap_total", 0), stats.get("kernel")))

            for inp in ({"type": "tap", "x": 160, "y": 240},
                        {"type": "key", "key": "PLAYPAUSE", "mode": "click"},
                        {"type": "key", "key": "VOLUMEUP", "mode": "down"},
                        {"type": "key", "key": "VOLUMEUP", "mode": "up"}):
                r = req(base, "/api/input", inp)
                assert r.get("ok"), r
            out = req(base, "/api/sh", {"cmd": "uname -a; cat /proc/swaps"})
            assert out.get("ok") and "Linux" in out.get("out", ""), out
            print("sh ok:", out["out"].splitlines()[0])

            snap = req(base, "/api/snapshot", {})
            assert snap.get("ok") and os.path.isfile(snap["path"]), snap
            print("snapshot:", snap["name"])

            acts = [a["text"] for a in req(base, "/api/activity")["activity"]]
            assert any("tap (160, 240)" == a for a in acts), acts
            assert any(a.startswith("key PLAYPAUSE") for a in acts), acts

        if not args.keep_running:
            stop = req(base, "/api/stop", {})
            assert stop.get("ok") and not stop["state"]["vm"]["running"], stop
            print("stopped")
        else:
            print("VM kept running on port", args.vm_port)
        print("bench_smoke: OK")
    finally:
        if not args.keep_running:
            try:
                req(base, "/api/stop", {})
            except Exception:
                pass
            try:
                srv.terminate()
                srv.wait(timeout=3)
            except Exception:
                try:
                    srv.kill()
                except Exception:
                    pass
        log.close()


if __name__ == "__main__":
    main()
