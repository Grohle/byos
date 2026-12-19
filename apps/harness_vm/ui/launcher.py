#!/usr/bin/env python3
"""ByOS Bench standalone launcher (Windows .exe) for the WSL emulator harness.

The Windows executable embeds the ByOS Bench web UI, its HTTP controller
(`bench.py`) and `nand_image.py`.  When run from a terminal it starts the Python
backend inside WSL (where the X1600 QEMU binary and the stock firmware dumps
live) and exposes:

  * the local web UI (default http://localhost:8790/), and
  * the JSON HTTP API used by developers and agents.

It also provides small terminal subcommands (`check`, `status`, `start`, `stop`,
`tap`, `key`, `battery`, `serial`, `snapshot`, `frame`, `api`) that talk to the
same HTTP API.  Nothing here touches a physical player.

Requires (in the selected WSL distro):
  * python3
  * the built harness in ~/hiby/vm (x1600/qemu-system-mipsel + qemu-deps)
  * squashfs-tools (unsquashfs/mksquashfs) for --skip-cywdhd
  * user-supplied firmware dumps (~/hiby/orig/*.upt, ~/hiby/bootloader/*)
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import webbrowser

VERSION = "0.2.0"
DEFAULT_PORT = 8790
DEFAULT_HOST = "0.0.0.0"
DEFAULT_VM = "~/hiby/vm"


def _utf8_stdio():
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except Exception:
            pass


def payload_root():
    """Directory that contains apps/harness_vm/... (PyInstaller _MEIPASS or repo)."""
    meipass = getattr(sys, "_MEIPASS", None)
    if meipass:
        return meipass
    # this file lives in apps/harness_vm/ui/
    return os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                        "..", "..", ".."))


def win_to_wsl(path):
    """Convert a Windows path (C:\\...) to its WSL /mnt/c/... equivalent."""
    p = os.path.abspath(path)
    m = re.match(r"^([A-Za-z]):\\(.*)$", p)
    if m:
        return "/mnt/%s/%s" % (m.group(1).lower(), m.group(2).replace("\\", "/"))
    return p.replace("\\", "/")


def find_wsl():
    for cand in ("wsl.exe", "wsl"):
        p = shutil.which(cand)
        if p:
            return p
    raise RuntimeError("No se encuentra wsl.exe en el PATH (instala WSL2 y Ubuntu)")


def wsl_prefix(distro=None):
    cmd = [find_wsl()]
    if distro:
        cmd += ["-d", distro]
    cmd += ["--"]
    return cmd


def run_wsl(args, distro=None, capture=True, timeout=60):
    cmd = wsl_prefix(distro) + list(args)
    if capture:
        return subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              timeout=timeout)
    return subprocess.run(cmd, timeout=timeout)


def decode_output(raw):
    if isinstance(raw, bytes):
        for enc in ("utf-8", "utf-16-le", "cp1252"):
            try:
                return raw.decode(enc)
            except Exception:
                pass
        return raw.decode("utf-8", "replace")
    return raw or ""


def wsl_output(args, distro=None, timeout=60):
    r = run_wsl(args, distro=distro, capture=True, timeout=timeout)
    return r.returncode, decode_output(r.stdout)


def base_url(port):
    return "http://127.0.0.1:%d" % int(port)


def http_request(port, method, path, body=None, timeout=60):
    url = base_url(port) + path
    data = None
    headers = {}
    if body is not None:
        if isinstance(body, (bytes, bytearray)):
            data = bytes(body)
            headers["Content-Type"] = "application/octet-stream"
        else:
            data = json.dumps(body).encode("utf-8")
            headers["Content-Type"] = "application/json; charset=utf-8"
    req = urllib.request.Request(url, data=data, method=method, headers=headers)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return resp.status, resp.headers.get("Content-Type", ""), resp.read()
    except urllib.error.HTTPError as e:
        return e.code, e.headers.get("Content-Type", ""), e.read()


def server_error(port, exc):
    print("No se puede conectar con ByOS Bench en %s: %s" % (base_url(port), exc),
          file=sys.stderr)
    print("Arranca primero el banco:  byos-bench.exe serve --port %d" % int(port),
          file=sys.stderr)


def print_payload(ctype, payload):
    try:
        text = payload.decode("utf-8", "replace")
    except Exception:
        text = str(payload)
    if "json" in (ctype or "").lower():
        try:
            print(json.dumps(json.loads(text), indent=2, ensure_ascii=False))
            return
        except Exception:
            pass
    sys.stdout.write(text)
    if text and not text.endswith("\n"):
        sys.stdout.write("\n")


def api_json(port, method, path, body=None, timeout=60):
    st, ct, payload = http_request(port, method, path, body=body, timeout=timeout)
    try:
        obj = json.loads(payload.decode("utf-8"))
    except Exception:
        obj = None
    return st, obj, payload, ct


def read_input_file(path, distro=None):
    """Read bytes/name of a firmware/uboot path from Windows or WSL."""
    p = os.path.expandvars(os.path.expanduser(path))
    if os.path.isfile(p):
        with open(p, "rb") as f:
            return os.path.basename(p), f.read()
    # WSL path (e.g. ~/hiby/orig/r1.upt or /home/.../mtd0.bin): read via WSL
    name = path.rstrip("/").replace("\\", "/").rsplit("/", 1)[-1]
    code = ("import sys, os; "
            "p = os.path.expanduser(sys.argv[1]); "
            "sys.stdout.buffer.write(open(p, 'rb').read())")
    cmd = wsl_prefix(distro) + ["python3", "-c", code, path]
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=180)
    if r.returncode != 0 or not r.stdout:
        msg = decode_output(r.stderr) or decode_output(r.stdout)
        raise RuntimeError("No se puede leer %s: %s" % (path, msg.strip() or "archivo vacío"))
    return name, r.stdout


def upload_file(port, kind, path, distro=None, timeout=180):
    name, data = read_input_file(path, distro)
    q = urllib.parse.urlencode({"kind": kind, "name": name})
    st, ct, payload = http_request(port, "POST", "/api/upload?" + q,
                                   body=data, timeout=timeout)
    try:
        obj = json.loads(payload.decode("utf-8"))
    except Exception:
        obj = {"ok": False, "error": payload.decode("utf-8", "replace")[-400:]}
    if st >= 400 or not obj.get("ok"):
        raise RuntimeError("Upload %s falló (%d): %s" % (kind, st,
                           obj.get("error", payload.decode("utf-8", "replace")[-300:])))
    return obj


def apply_start_options(port, args):
    """Apply --model / --firmware / --uboot to a running bench server."""
    if getattr(args, "model", None):
        st, obj, raw, _ = api_json(port, "POST", "/api/select",
                                   {"model": args.model})
        if st >= 400 or not obj or not obj.get("ok"):
            raise RuntimeError("Selección de modelo falló: %s" %
                               (obj or raw.decode("utf-8", "replace"))[-400:])
    if getattr(args, "firmware", None):
        upload_file(port, "firmware", args.firmware, getattr(args, "distro", None))
        print("Firmware subido:", os.path.basename(args.firmware.rstrip("/\\")))
    if getattr(args, "uboot", None):
        upload_file(port, "uboot", args.uboot, getattr(args, "distro", None))
        print("U-Boot/mtd0 subido:", os.path.basename(args.uboot.rstrip("/\\")))


def wait_http(port, timeout=15.0, proc=None):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if proc is not None and proc.poll() is not None:
            return False
        try:
            st, ct, payload = http_request(port, "GET", "/api/state", timeout=1.0)
            if st == 200:
                try:
                    obj = json.loads(payload.decode("utf-8"))
                    if isinstance(obj, dict) and "vm" in obj and "models" in obj:
                        return True
                except Exception:
                    pass
        except Exception:
            pass
        time.sleep(0.1)
    return False


def cmd_serve(args):
    root = payload_root()
    bench = os.path.join(root, "apps", "harness_vm", "ui", "bench.py")
    if not os.path.isfile(bench):
        print("ERROR: falta bench.py en el paquete (%s)" % bench, file=sys.stderr)
        return 2
    try:
        wsl_obj = find_wsl()
    except Exception as e:
        print("ERROR:", e, file=sys.stderr)
        return 2
    # If another bench is already listening, say so clearly instead of crashing.
    try:
        st, ct, payload = http_request(args.port, "GET", "/api/state", timeout=0.8)
        obj = json.loads(payload.decode("utf-8"))
        if isinstance(obj, dict) and "vm" in obj:
            print("Ya hay un ByOS Bench escuchando en %s (usa --port para otro)." %
                  base_url(args.port), file=sys.stderr)
            return 1
    except Exception:
        pass

    wsl_bench = win_to_wsl(bench)
    cmd = wsl_prefix(args.distro) + [
        "python3", wsl_bench, "--host", args.host, "--port", str(args.port),
    ]
    if args.vm:
        cmd += ["--vm", args.vm]

    print("ByOS Bench %s (banco de testing para agentes y devs)" % VERSION)
    print("  WSL: %s%s" % (args.distro or "(distribución por defecto)",
                           " · harness " + args.vm if args.vm else ""))
    print("  Web: http://localhost:%d/   ·   API: %s/api/state" %
          (args.port, base_url(args.port)))
    print("  Ctrl+C para detener.  Ayuda: byos-bench.exe --help")
    print()

    proc = subprocess.Popen(cmd)
    try:
        if not wait_http(args.port, timeout=20.0, proc=proc):
            rc = proc.poll()
            if rc is None:
                proc.terminate()
                try:
                    proc.wait(timeout=5)
                except Exception:
                    proc.kill()
            print("ERROR: el servidor ByOS Bench no respondió en el puerto %d%s" %
                  (args.port, "" if rc is None else " (WSL salió con %s)" % rc),
                  file=sys.stderr)
            return 1
        try:
            if args.model or args.firmware or args.uboot:
                apply_start_options(args.port, args)
            if args.autostart:
                st, obj, raw, _ = api_json(args.port, "POST", "/api/start", {},
                                           timeout=300)
                if st >= 400 or not obj or not obj.get("ok"):
                    print("ERROR al arrancar la VM: %s" %
                          (obj or raw.decode("utf-8", "replace"))[-600:], file=sys.stderr)
                else:
                    print("VM arrancada (pid %s, modelo %s)" %
                          (obj.get("pid"), (obj.get("state") or {}).get("model")))
        except Exception as e:
            print("Aviso de configuración inicial: %s" % e, file=sys.stderr)
        print("Listo: abre http://localhost:%d/ o usa 'byos-bench.exe status --port %d'" %
              (args.port, args.port))
        if args.browser:
            try:
                webbrowser.open("http://localhost:%d/" % args.port)
            except Exception:
                pass
        rc = proc.wait()
        return rc if isinstance(rc, int) else 0
    except KeyboardInterrupt:
        print("\nDeteniendo ByOS Bench...")
        try:
            proc.terminate()
            proc.wait(timeout=5)
        except Exception:
            try:
                proc.kill()
            except Exception:
                pass
        return 0


CHECK_CODE = r'''
import os, sys, shutil
vm = os.path.expanduser(sys.argv[1])
home = os.path.expanduser("~")
ok = True
print("WSL python: " + sys.version.split()[0])
print("WSL home:   " + home)
print("VM dir:     %s (%s)" % (vm, "ok" if os.path.isdir(vm) else "FALTA"))
if not os.path.isdir(vm):
    ok = False
q = os.path.join(vm, "x1600", "qemu-system-mipsel")
qok = os.path.isfile(q) and os.access(q, os.X_OK)
print("QEMU x1600: %s %s" % (q, "ok" if qok else "FALTA (ejecuta build_qemu_x1600.sh)"))
if not qok:
    ok = False
deps = os.path.join(vm, "qemu-deps")
print("QEMU deps:  %s (%s)" % (deps, "ok" if os.path.isdir(deps) else "aviso: no existe"))
for tool in ("python3", "unsquashfs", "mksquashfs"):
    p = shutil.which(tool)
    print("%-12s %s" % (tool + ":", p or "FALTA"))
    if tool == "python3" and not p:
        ok = False
for label, d in (("Firmware", os.path.join(home, "hiby", "orig")),
                 ("mtd0/SPL", os.path.join(home, "hiby", "bootloader"))):
    print("%s en %s:" % (label, d))
    try:
        for f in sorted(os.listdir(d)):
            p = os.path.join(d, f)
            if os.path.isfile(p):
                print("  - %s (%d bytes)" % (f, os.path.getsize(p)))
    except OSError:
        print("  (directorio inexistente)")
print("CHECK: " + ("OK" if ok else "INCOMPLETO"))
sys.exit(0 if ok else 1)
'''


def cmd_check(args):
    try:
        wsl_obj = find_wsl()
    except Exception as e:
        print("ERROR:", e, file=sys.stderr)
        return 2
    vm = args.vm or DEFAULT_VM
    cmd = wsl_prefix(args.distro) + ["python3", "-c", CHECK_CODE, vm]
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    text = decode_output(r.stdout)
    sys.stdout.write(text)
    if text and not text.endswith("\n"):
        sys.stdout.write("\n")
    if r.returncode != 0:
        print("\nSugerencia: instala squashfs-tools y compila QEMU con "
              "apps/harness_vm/scripts/build_qemu_x1600.sh dentro de WSL.", file=sys.stderr)
    return r.returncode


def _need_server(port, fn):
    try:
        return fn()
    except (urllib.error.URLError, ConnectionError, TimeoutError) as e:
        server_error(port, e)
        return 1


def cmd_status(args):
    def go():
        st, obj, raw, _ = api_json(args.port, "GET", "/api/state", timeout=10)
        if st >= 400 or not obj:
            print_payload("text/plain", raw)
            return 1
        if args.json:
            print(json.dumps(obj, indent=2, ensure_ascii=False))
            return 0
        vm = obj.get("vm", {})
        state = obj.get("state", {})
        print("ByOS Bench %s  ·  API %s" % (VERSION, base_url(args.port)))
        print("  VM:       %s%s" % ("en marcha" if vm.get("running") else "apagada",
                                    " · lista" if vm.get("ready") else
                                    (" · arrancando" if vm.get("running") else "")))
        if vm.get("pid"):
            print("  PID:      %s" % vm.get("pid"))
        print("  Modelo:   %s (%s)" % (state.get("model"),
                                       (obj.get("model_info") or {}).get("name", "")))
        print("  Máquina:  %s" % state.get("machine"))
        fw = state.get("firmware")
        print("  Firmware: %s" % (fw or "(ninguno)"))
        print("  U-Boot:   %s" % (state.get("uboot") or "(ninguno)"))
        print("  Batería:  %s%% %s" % (state.get("battery_percent"),
                                        "cargando" if state.get("battery_charging")
                                        else "descargando"))
        print("  Pantalla: http://localhost:%d/   API: %s/api/state" %
              (args.port, base_url(args.port)))
        return 0
    return _need_server(args.port, go)


def cmd_models(args):
    def go():
        st, obj, raw, _ = api_json(args.port, "GET", "/api/state", timeout=10)
        if st >= 400 or not obj:
            print_payload("text/plain", raw)
            return 1
        for m in obj.get("models", []):
            sc = m.get("screen") or [0, 0]
            print("%-12s  %-26s  %s  %dx%d  DAC %s" %
                  (m.get("id"), m.get("name"), m.get("soc"), sc[0], sc[1], m.get("dac")))
        print("\nUsa: byos-bench.exe start --model <id> --port %d" % args.port)
        return 0
    return _need_server(args.port, go)


def cmd_start(args):
    def go():
        apply_start_options(args.port, args)
        st, obj, raw, _ = api_json(args.port, "POST", "/api/start", {}, timeout=300)
        if st >= 400 or not obj or not obj.get("ok"):
            print("ERROR al arrancar: %s" % (obj or raw.decode("utf-8", "replace"))[-600:],
                  file=sys.stderr)
            return 1
        print(json.dumps({"ok": True, "pid": obj.get("pid"),
                          "model": (obj.get("state") or {}).get("model")},
                         ensure_ascii=False))
        return 0
    return _need_server(args.port, go)


def cmd_stop(args):
    def go():
        st, obj, raw, _ = api_json(args.port, "POST", "/api/stop", {}, timeout=30)
        if st >= 400 or not obj or not obj.get("ok"):
            print("ERROR al detener: %s" % (obj or raw.decode("utf-8", "replace"))[-400:],
                  file=sys.stderr)
            return 1
        print(json.dumps({"ok": True, "stopped": obj.get("stopped")}, ensure_ascii=False))
        return 0
    return _need_server(args.port, go)


def cmd_frame(args):
    def go():
        st, ct, payload = http_request(args.port, "GET", "/api/frame", timeout=30)
        if st >= 400 or not payload.startswith(b"\x89PNG"):
            print("ERROR obteniendo frame (%d): %s" %
                  (st, payload.decode("utf-8", "replace")[-400:]), file=sys.stderr)
            return 1
        out = os.path.abspath(args.out or "byos-frame.png")
        with open(out, "wb") as f:
            f.write(payload)
        print(out)
        return 0
    return _need_server(args.port, go)


def cmd_snapshot(args):
    def go():
        st, obj, raw, _ = api_json(args.port, "POST", "/api/snapshot", {}, timeout=30)
        if st >= 400 or not obj or not obj.get("ok"):
            print("ERROR snapshot: %s" % (obj or raw.decode("utf-8", "replace"))[-400:],
                  file=sys.stderr)
            return 1
        st, ct, payload = http_request(args.port, "GET", "/api/frame", timeout=30)
        if st >= 400 or not payload.startswith(b"\x89PNG"):
            print("ERROR bajando frame: HTTP %d" % st, file=sys.stderr)
            return 1
        out = os.path.abspath(args.out or obj.get("name") or "byos-snapshot.png")
        with open(out, "wb") as f:
            f.write(payload)
        print(json.dumps({"ok": True, "path": out, "server_path": obj.get("path"),
                          "size": len(payload)}, ensure_ascii=False))
        return 0
    return _need_server(args.port, go)


def cmd_input(args):
    body = {"type": args.type}
    if args.type in ("tap", "down", "move"):
        body["x"] = args.x
        body["y"] = args.y
        if args.type == "tap" and args.ms is not None:
            body["ms"] = args.ms
    elif args.type == "swipe":
        body.update({"x1": args.x1, "y1": args.y1, "x2": args.x2, "y2": args.y2})
        if args.ms is not None:
            body["ms"] = args.ms
    elif args.type == "key":
        body.update({"key": args.key, "mode": args.mode})
    elif args.type == "hold":
        body.update({"key": args.key, "ms": args.ms or 1500})
    elif args.type == "up":
        pass
    else:
        print("Tipo no soportado por esta orden; usa 'byos-bench.exe api POST /api/input JSON'",
              file=sys.stderr)
        return 2

    def go():
        st, obj, raw, _ = api_json(args.port, "POST", "/api/input", body, timeout=60)
        if st >= 400 or not obj or not obj.get("ok"):
            print("ERROR input: %s" % (obj or raw.decode("utf-8", "replace"))[-400:],
                  file=sys.stderr)
            return 1
        print(json.dumps(obj, ensure_ascii=False))
        return 0
    return _need_server(args.port, go)


def cmd_battery(args):
    def go():
        st, obj, raw, _ = api_json(args.port, "POST", "/api/battery",
                                   {"percent": args.percent, "charging": args.charging},
                                   timeout=30)
        if st >= 400 or not obj or not obj.get("ok"):
            print("ERROR batería: %s" % (obj or raw.decode("utf-8", "replace"))[-400:],
                  file=sys.stderr)
            return 1
        state = (obj.get("state") or {}).get("state", {})
        print(json.dumps({"ok": True,
                          "battery_percent": state.get("battery_percent"),
                          "battery_charging": state.get("battery_charging")},
                         ensure_ascii=False))
        return 0
    return _need_server(args.port, go)


def cmd_serial(args):
    def go():
        st, obj, raw, _ = api_json(args.port, "GET",
                                   "/api/serial?tail=%d" % args.tail, timeout=15)
        if st >= 400 or not obj:
            print_payload("text/plain", raw)
            return 1
        sys.stdout.write(obj.get("text", ""))
        if obj.get("text") and not obj["text"].endswith("\n"):
            sys.stdout.write("\n")
        return 0
    return _need_server(args.port, go)


def cmd_api(args):
    body = None
    if args.body is not None:
        try:
            body = json.loads(args.body)
        except Exception as e:
            print("JSON inválido: %s" % e, file=sys.stderr)
            return 2
    def go():
        st, ct, payload = http_request(args.port, args.method.upper(), args.path,
                                       body=body, timeout=args.timeout)
        print_payload(ct, payload)
        return 0 if st < 400 else 1
    return _need_server(args.port, go)


def add_port(p, default=DEFAULT_PORT):
    p.add_argument("--port", type=int, default=default,
                   help="puerto HTTP de ByOS Bench (default %d)" % default)
    return p


def build_parser():
    ap = argparse.ArgumentParser(
        prog="byos-bench",
        description="ByOS Bench %s — banco de testing para apps (X1600 R1/R3 II + Malta) "
                    "para agentes y devs." % VERSION)
    ap.add_argument("--version", action="version", version="byos-bench " + VERSION)
    sub = ap.add_subparsers(dest="cmd")

    p = sub.add_parser("serve", help="arranca el servidor local (web UI + API) en WSL")
    add_port(p)
    p.add_argument("--host", default=DEFAULT_HOST,
                   help="interfaz de escucha dentro de WSL (default 0.0.0.0)")
    p.add_argument("--vm", default=None,
                   help="directorio del harness en WSL (default ~/hiby/vm)")
    p.add_argument("--distro", default=None, help="distribución WSL (default: la activa)")
    p.add_argument("--model", choices=["r3ii_2025", "r1", "malta_l1"], default=None,
                   help="modelo inicial a seleccionar")
    p.add_argument("--firmware", default=None,
                   help="ruta a firmware .upt (Windows o WSL) a subir al banco")
    p.add_argument("--uboot", default=None,
                   help="ruta al volcado mtd0/SPL (Windows o WSL) a subir al banco")
    p.add_argument("--autostart", action="store_true", help="arranca la VM tras levantar el servidor")
    p.add_argument("--browser", action="store_true", help="abre la web UI en el navegador")
    p.set_defaults(func=cmd_serve)

    p = sub.add_parser("check", help="comprueba WSL, Python, QEMU y dumps locales")
    p.add_argument("--vm", default=None, help="directorio del harness en WSL")
    p.add_argument("--distro", default=None, help="distribución WSL")
    p.set_defaults(func=cmd_check)

    p = add_port(sub.add_parser("status", help="estado del servidor y de la VM"))
    p.add_argument("--json", action="store_true", help="salida JSON completa")
    p.set_defaults(func=cmd_status)

    p = add_port(sub.add_parser("models", help="lista modelos disponibles"))
    p.set_defaults(func=cmd_models)

    p = add_port(sub.add_parser("start", help="arranca la VM (opcionalmente sube firmware)"))
    p.add_argument("--model", choices=["r3ii_2025", "r1", "malta_l1"], default=None)
    p.add_argument("--firmware", default=None, help="ruta a .upt (Windows o WSL)")
    p.add_argument("--uboot", default=None, help="ruta a mtd0/SPL (Windows o WSL)")
    p.set_defaults(func=cmd_start)

    p = add_port(sub.add_parser("stop", help="detiene la VM"))
    p.set_defaults(func=cmd_stop)

    p = add_port(sub.add_parser("frame", help="guarda la pantalla actual en PNG"))
    p.add_argument("--out", default=None, help="archivo PNG de salida (default byos-frame.png)")
    p.set_defaults(func=cmd_frame)

    p = add_port(sub.add_parser("snapshot", help="guarda snapshot en el servidor y localmente"))
    p.add_argument("--out", default=None, help="archivo PNG local (default nombre del snapshot)")
    p.set_defaults(func=cmd_snapshot)

    p = add_port(sub.add_parser("input", help="inyecta táctil/teclas (tap, swipe, key, hold...)"))
    p.add_argument("type", choices=["tap", "down", "move", "up", "swipe", "key", "hold"])
    p.add_argument("x", nargs="?", type=int)
    p.add_argument("y", nargs="?", type=int)
    p.add_argument("--x1", type=int, default=0)
    p.add_argument("--y1", type=int, default=0)
    p.add_argument("--x2", type=int, default=0)
    p.add_argument("--y2", type=int, default=0)
    p.add_argument("--key", default="POWER")
    p.add_argument("--mode", default="click", choices=["click", "down", "up"])
    p.add_argument("--ms", type=int, default=None)
    p.set_defaults(func=cmd_input)

    p = add_port(sub.add_parser("battery", help="fija batería simulada 0..100 y carga"))
    p.add_argument("percent", type=int)
    p.add_argument("--charging", action="store_true", help="cargando (por defecto descargando)")
    p.set_defaults(func=cmd_battery)

    p = add_port(sub.add_parser("serial", help="muestra la cola del log serie"))
    p.add_argument("--tail", type=int, default=20000)
    p.set_defaults(func=cmd_serial)

    p = add_port(sub.add_parser("api", help="llamada HTTP genérica a la API"))
    p.add_argument("method")
    p.add_argument("path")
    p.add_argument("body", nargs="?", default=None)
    p.add_argument("--timeout", type=float, default=120.0)
    p.set_defaults(func=cmd_api)

    return ap


def main(argv=None):
    _utf8_stdio()
    argv = list(sys.argv[1:] if argv is None else argv)
    ap = build_parser()
    if not argv:
        args = ap.parse_args(["serve"])
    else:
        args = ap.parse_args(argv)
    if not hasattr(args, "func"):
        ap.print_help()
        return 2
    try:
        return int(args.func(args) or 0)
    except KeyboardInterrupt:
        return 130
    except Exception as e:
        print("ERROR: %s" % e, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
