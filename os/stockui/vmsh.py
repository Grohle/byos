#!/usr/bin/env python3
"""vmsh: run commands in the X1600 guest over its serial console (stdlib only).

Guest side: nothing to install. The stock /etc/inittab respawns "-/bin/sh" on
/dev/console (UART2, ttyS2); run_vm.sh wires that UART to a QEMU unix-socket
chardev (DIR/con.sock) that also logs to DIR/serial.log. (UART0/ttyS0 is the
Bluetooth HCI UART on this board, so it is not usable as a debug channel.)

The console is shared with kernel messages and with everything hiby_player,
sys_server, bt_init... print, so the protocol is made robust to interleaving:
  - the command goes TO the guest as base64 `echo` lines (input is ours alone),
    is written to a temp file and run with sh, stdout+stderr to a temp file;
  - the result comes BACK as lines tagged "@@D <id> <base64>", one `echo` (one
    write(2), atomic on the tty) per line, between "@@B <id> <rc> <md5> <len>"
    and "@@E <id>"; untagged lines (other writers) are ignored;
  - the host checks length + md5 and re-requests the data if a line was hit by
    a concurrent writer (e.g. a printk).

CLI:
  vmsh.py [-s SOCK] [-t SECS] run 'cmd ...'     print output, exit with its rc
  vmsh.py [-s SOCK] push LOCAL REMOTE [MODE]
  vmsh.py [-s SOCK] pull REMOTE LOCAL
  vmsh.py [-s SOCK] wait [SECS]                  wait until the guest shell answers
Library:
  with VmShell(sock) as sh: out, rc = sh.run("ps"); sh.push(...); sh.pull(...)

Default socket: $VMSH_SOCK or ~/hiby/os-work/s1/vm/byos/con.sock.
"""
import argparse
import base64
import hashlib
import os
import re
import select
import socket
import sys
import threading
import time
import uuid

DEFAULT_SOCK = os.environ.get(
    "VMSH_SOCK", os.path.expanduser("~/hiby/os-work/s1/vm/byos/con.sock"))
CHUNK = 400          # base64 chars per guest `echo` line (the console tty is canonical: < 4 KiB)


class VmShellError(Exception):
    pass


class VmShell:
    def __init__(self, sock_path=DEFAULT_SOCK, timeout=120.0):
        self.path = sock_path
        self.timeout = timeout
        self.s = None
        self.buf = b""

    def __enter__(self):
        self.connect()
        return self

    def __exit__(self, *a):
        self.close()

    # ---------------------------------------------------------------- transport
    # A background thread ALWAYS reads the console socket. If a client stays connected without
    # reading (e.g. a test sleeping between commands), the socket buffer fills, QEMU's paced UART
    # stops transmitting, the guest's console writes block and printk busy-waits on the UART:
    # the guest starves and the hardware watchdog resets it (seen in the S1 tests).
    def connect(self):
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.s.connect(self.path)
        self._rx = bytearray()
        self._lk = threading.Lock()
        self._alive = True
        self._eof = False
        threading.Thread(target=self._reader, daemon=True).start()
        self._drain(0.3)
        # quiet the interactive console shell: no echo of our input, no prompt
        self._send(b"\nstty -echo 2>/dev/null; PS1=''; PS2=''\n")
        self._drain(0.5)

    def _reader(self):
        s = self.s
        while self._alive:
            try:
                r, _, _ = select.select([s], [], [], 0.2)
                if not r:
                    continue
                d = s.recv(65536)
            except (OSError, ValueError):
                break
            if not d:
                break
            with self._lk:
                self._rx += d
                if len(self._rx) > (8 << 20):          # nobody consumes: keep the newest 4 MiB
                    del self._rx[:len(self._rx) - (4 << 20)]
        self._eof = True

    def _take(self):
        with self._lk:
            d = bytes(self._rx)
            self._rx.clear()
        return d

    def close(self):
        if self.s:
            self._alive = False
            try:
                self.s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            self.s.close()
            self.s = None

    def _drain(self, secs):
        time.sleep(secs)
        self._take()
        self.buf = b""

    def _send(self, data):
        self.s.sendall(data)

    def _lines(self, timeout):
        """Yield complete lines (CR stripped) as they arrive, until timeout."""
        end = time.time() + timeout
        while True:
            while b"\n" in self.buf:
                ln, self.buf = self.buf.split(b"\n", 1)
                yield ln.replace(b"\r", b"")
            if time.time() > end:
                raise VmShellError(f"timeout after {timeout:.0f}s waiting for the guest")
            d = self._take()
            if d:
                self.buf += d
            elif self._eof:
                raise VmShellError("socket closed")
            else:
                time.sleep(0.01)

    def _write_file(self, raw, guest_path):
        """Write raw bytes to guest_path via chunked base64 echo lines."""
        b64 = base64.b64encode(raw).decode()
        lines = [f": > {guest_path}.b64\n"]
        for i in range(0, len(b64), CHUNK):
            lines.append(f"echo {b64[i:i + CHUNK]} >> {guest_path}.b64\n")
        lines.append(f"base64 -d {guest_path}.b64 > {guest_path}; rm -f {guest_path}.b64\n")
        batch, size = [], 0
        for ln in lines:
            batch.append(ln)
            size += len(ln)
            if size > 1600:
                self._send("".join(batch).encode())
                batch, size = [], 0
                time.sleep(0.005)
        if batch:
            self._send("".join(batch).encode())

    def _fetch(self, n, guest_file, rc_expr, timeout):
        """Ask the guest to emit guest_file framed; return (data, rc)."""
        for attempt in range(3):
            self._send((f"echo \"@@B {n} {rc_expr} $(md5sum < {guest_file} | cut -c1-32) "
                        f"$(wc -c < {guest_file})\"; base64 {guest_file} | "
                        f"while read l; do echo \"@@D {n} $l\"; done; echo \"@@E {n}\"\n").encode())
            hdr, parts = None, []
            # strict patterns: an echoed copy of our own input line (if the console
            # shell echoes) contains "$(", "$l" or quotes and never matches
            rb_ = re.compile(rb"@@B " + n.encode() + rb" (\d+) ([0-9a-f]{32}) (\d+)\s*$")
            rd_ = re.compile(rb"@@D " + n.encode() + rb" ([A-Za-z0-9+/=]+)\s*$")
            re_ = re.compile(rb"@@E " + n.encode() + rb"\s*$")
            for ln in self._lines(timeout):
                m = rb_.search(ln)
                if m:
                    hdr = list(m.groups())
                    parts = []
                    continue
                m = rd_.search(ln)
                if m and hdr is not None:
                    parts.append(m.group(1))
                    continue
                if hdr is not None and re_.search(ln):
                    break
            try:
                data = base64.b64decode(b"".join(parts))
            except Exception:
                data = None
            if (data is not None and len(hdr) >= 3 and len(data) == int(hdr[2])
                    and hashlib.md5(data).hexdigest() == hdr[1].decode()):
                return data, int(hdr[0])
            rc_expr = hdr[0].decode() if hdr else "255"
        raise VmShellError("output corrupted 3 times (console interleaving?)")

    # ---------------------------------------------------------------- API
    def run(self, cmd, timeout=None):
        """Run a shell script in the guest; return (output_bytes, exit_code)."""
        timeout = timeout or self.timeout
        n = uuid.uuid4().hex[:10]
        c, o = f"/tmp/.s1c{n}", f"/tmp/.s1o{n}"
        # the console shell may have been respawned (guest reboot): re-quiet it
        self._send(b"stty -echo 2>/dev/null; PS1=''; PS2=''\n")
        self._write_file(cmd.encode() if isinstance(cmd, str) else cmd, c)
        self._send(f"sh {c} </dev/null >{o} 2>&1; s1r=$?\n".encode())
        try:
            return self._fetch(n, o, "$s1r", timeout)
        finally:
            self._send(f"rm -f {c} {o}\n".encode())

    def push(self, local, remote, mode=None):
        data = open(local, "rb").read()
        tmp = f"/tmp/.s1p{uuid.uuid4().hex[:8]}"
        self._write_file(data, tmp)
        cmd = f"mv -f {tmp} {remote}"
        if mode:
            cmd += f" && chmod {mode} {remote}"
        cmd += f" && md5sum {remote} | cut -c1-32"
        out, rc = self.run(cmd, timeout=max(self.timeout, len(data) / 3000))
        if rc != 0 or out.strip().decode() != hashlib.md5(data).hexdigest():
            raise VmShellError(f"push {local} -> {remote} failed: rc={rc} {out!r}")
        return len(data)

    def pull(self, remote, local):
        n = uuid.uuid4().hex[:10]
        data, rc = self._fetch(n, remote, "0", max(self.timeout, 600))
        open(local, "wb").write(data)
        return len(data)

    def wait_ready(self, secs=300):
        end = time.time() + secs
        while time.time() < end:
            try:
                if not self.s:
                    self.connect()
                out, rc = self.run("echo ok", timeout=8)
                if out.strip() == b"ok":
                    return True
            except (OSError, VmShellError):
                self.close()
                time.sleep(2)
        return False


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-s", "--sock", default=DEFAULT_SOCK)
    ap.add_argument("-t", "--timeout", type=float, default=120)
    sub = ap.add_subparsers(dest="op", required=True)
    r = sub.add_parser("run")
    r.add_argument("cmd", nargs="+")
    p = sub.add_parser("push")
    p.add_argument("local")
    p.add_argument("remote")
    p.add_argument("mode", nargs="?")
    g = sub.add_parser("pull")
    g.add_argument("remote")
    g.add_argument("local")
    w = sub.add_parser("wait")
    w.add_argument("secs", nargs="?", type=float, default=300)
    a = ap.parse_args()
    sh = VmShell(a.sock, a.timeout)
    if a.op == "wait":
        ok = sh.wait_ready(a.secs)
        print("ready" if ok else "not ready")
        sys.exit(0 if ok else 1)
    sh.connect()
    try:
        if a.op == "run":
            out, rc = sh.run(" ".join(a.cmd))
            sys.stdout.buffer.write(out)
            sys.stdout.flush()
            sys.exit(rc)
        elif a.op == "push":
            print(sh.push(a.local, a.remote, a.mode))
        elif a.op == "pull":
            print(sh.pull(a.remote, a.local))
    finally:
        sh.close()


if __name__ == "__main__":
    main()
