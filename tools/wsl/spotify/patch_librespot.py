#!/usr/bin/env python3
"""Small patches to librespot (MIT) for the HiBy, applied by build_librespot.sh. Idempotent.

1. Discovery (Spotify Connect zeroconf) binds a dual-stack [::] socket on Linux. A kernel without
   IPv6 (our QEMU harness, possibly the HiBy's 4.4 kernel) refuses it ("Address family not
   supported", os error 124 on MIPS) and Connect never starts. Fall back to 0.0.0.0.
Nothing here touches authentication, ads, DRM or account checks.
"""
import sys, pathlib

root = pathlib.Path(sys.argv[1])
p = root / "discovery/src/server.rs"
s = p.read_text()
old = """        let listener = match TcpListener::bind(address) {
            Ok(listener) => listener,
            Err(e) => {"""
new = """        let listener = match TcpListener::bind(address)
            // HiBy: no IPv6 in the kernel -> plain IPv4 (patch_librespot.py)
            .or_else(|_| TcpListener::bind(SocketAddr::new(Ipv4Addr::UNSPECIFIED.into(), *port)))
        {
            Ok(listener) => listener,
            Err(e) => {"""
if "HiBy: no IPv6" not in s:
    assert s.count(old) == 1, "librespot discovery/src/server.rs changed: update patch_librespot.py"
    p.write_text(s.replace(old, new))
    print("patched", p)
else:
    print("already patched", p)
