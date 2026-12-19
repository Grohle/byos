#!/bin/bash
# Host side: boots a PRIVATE copy of the QEMU harness (~/hiby/vm_spot, never ~/hiby/vm_store) with
# an FPU (--cpu 24Kf) and --icount (1 instruction = 1 ns: an optimistic bound for the XBurst, see
# docs/research_apps_vm.md), runs vm_bench.sh as autorun and prints the results.
#   bash tools/wsl/spotify/vm_run.sh [icount|tcg]
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
V=$HOME/hiby/vm_spot
[ -f $V/rootfs.ext4 ] || { mkdir -p $V; cp $HOME/hiby/vm_store/rootfs.ext4 $V/; ln -sfn $HOME/hiby/vm_store/qemu $V/qemu; ln -sfn $HOME/hiby/vm/out $V/out; cp $HOME/hiby/vm_store/run_vm.sh $V/; }
mkdir -p $V/share $V/logs
cp $HOME/spot/out/librespot $HOME/spot/out/vbench $HOME/spot/out/fpcheck $HOME/spot/xiph/vdec_mips $HOME/spot/xiph/t320.ogg $V/share/
cp $HERE/vm_bench.sh $V/share/autorun.sh; chmod +x $V/share/autorun.sh; rm -f $V/share/res.txt $V/share/connect_up
M=--icount; [ "$1" = tcg ] && M=""; P=${2:-coexist}   # coexist: the free RAM the HiBy has with hiby_player running
# the Connect (zeroconf) HTTP endpoint is forwarded to the host: ask it what a phone would ask
sed 's#hostfwd=tcp:127.0.0.1:$PORT-:5555#hostfwd=tcp:127.0.0.1:$PORT-:5555,hostfwd=tcp:127.0.0.1:5593-:5593#' $HOME/hiby/vm_store/run_vm.sh > $V/run_vm.sh
( for i in $(seq 1 600); do sleep 1; [ -f $V/share/connect_up ] && break; done
  sleep 1; curl -sS -m 20 "http://127.0.0.1:5593/?action=getInfo" > $V/share/getinfo.json 2> $V/share/getinfo.err || true; echo "host: getInfo -> $(wc -c < $V/share/getinfo.json) bytes" ) &
timeout 900 $V/run_vm.sh --cpu 24Kf $M --port 5591 --profile $P || true
wait
echo "== getInfo (what the phone's Spotify app sees)"; head -c 600 $V/share/getinfo.json; echo
cat $V/share/res.txt
