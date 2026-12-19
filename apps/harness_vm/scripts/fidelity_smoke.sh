#!/bin/bash
# Boot the base harness and run guest/fidelity_test.sh:
# proves PREEMPT kernel, zram swap, snd-dummy/aloop PCM devices and realistic own-profile memory.
# Requires a harness whose kernel/rootfs were built from this tree (build_kernel.sh + mkrootfs.sh).
#   VMDIR=~/hiby/vm PORT=5598 PROFILE=own ZRAM=32 bash apps/harness_vm/scripts/fidelity_smoke.sh
set -euo pipefail
VM=${VMDIR:-$HOME/hiby/vm}
PORT=${PORT:-5598}
PROFILE=${PROFILE:-own}
ZRAM=${ZRAM:-32}
KERNEL=${KERNEL:-$VM/out/vmlinux-hiby}
cd "$VM"
mkdir -p share logs
had_orig=0
if [ -f share/autorun.sh ]; then
    cp share/autorun.sh share/autorun.sh.orig.fidelity
    had_orig=1
fi
cleanup() {
    [ -n "${pid:-}" ] && kill "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
    if [ "$had_orig" = 1 ]; then mv share/autorun.sh.orig.fidelity share/autorun.sh
    else rm -f share/autorun.sh; fi
}
trap cleanup EXIT

cat > share/autorun.sh <<'EOF'
#!/bin/sh
/hiby/fidelity_test.sh
EOF
chmod +x share/autorun.sh
rm -f logs/serial.log share/fidelity.log

./run_vm.sh --cpu 24Kf --kernel "$KERNEL" --profile "$PROFILE" --zram "$ZRAM" --port "$PORT" > logs/fidelity.vm.out 2>&1 &
pid=$!
ok=0
for i in $(seq 1 120); do
    if grep -q "HIBY-VM READY" logs/serial.log 2>/dev/null; then ok=1; break; fi
    if ! kill -0 "$pid" 2>/dev/null; then break; fi
    sleep 0.5
done
if [ "$ok" != 1 ]; then
    echo "FAIL: VM did not reach READY" >&2
    tail -40 logs/serial.log 2>/dev/null || true
    exit 1
fi
sleep 1
kill "$pid" 2>/dev/null || true
wait "$pid" 2>/dev/null || true
pid=
cat share/fidelity.log
grep -q "PREEMPT" share/fidelity.log || { echo "FAIL: kernel is not PREEMPT" >&2; exit 1; }
grep -q "/dev/zram0" share/fidelity.log || { echo "FAIL: zram not configured" >&2; exit 1; }
grep -q "sndprobe: ok" share/fidelity.log || { echo "FAIL: no ALSA dummy/loopback PCM" >&2; exit 1; }
echo "fidelity_smoke: OK"
