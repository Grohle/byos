#!/bin/bash
# librespot (MIT, github.com/librespot-org/librespot) for the HiBy: static, musl, MIPS32r2 HARD-float,
# no audio backend (pipe / passthrough only), rustls with built-in roots, pure-Rust mDNS (Connect).
# Also builds tools/wsl/spotify/vbench (Ogg Vorbis decode benchmark, same decoder).
#   bash tools/wsl/spotify/build_librespot.sh [version]      (default v0.8.0)
# Out: ~/spot/out/librespot, ~/spot/out/vbench. Needs network once (rustup nightly + crates).
# See docs/research_spotify_client.md. Spotify Premium only: nothing here touches ads or DRM beyond
# what librespot itself does for Premium accounts.
set -e
V=${1:-v0.8.0}
HERE=$(cd "$(dirname "$0")" && pwd)
W=$HOME/spot; mkdir -p $W/out $W/cfg
cp "$HERE/mipsel-hf-linux-musl.json" "$HERE/zcc" "$HERE/zar" $W/cfg/; chmod +x $W/cfg/zcc $W/cfg/zar
[ -x "$HOME/.cargo/bin/rustup" ] || { curl -sSf https://sh.rustup.rs -o /tmp/rustup.sh; sh /tmp/rustup.sh -y --default-toolchain nightly --profile minimal; }
. "$HOME/.cargo/env"
rustup toolchain install nightly --profile minimal -c rust-src >/dev/null
if [ ! -d $W/librespot-$V ]; then
  curl -sL https://api.github.com/repos/librespot-org/librespot/tarball/$V -o $W/ls-$V.tgz
  mkdir -p $W/librespot-$V && tar xzf $W/ls-$V.tgz -C $W/librespot-$V --strip-components=1
fi
python3 "$HERE/patch_librespot.py" $W/librespot-$V
T=$W/cfg/mipsel-hf-linux-musl.json
export CARGO_TARGET_MIPSEL_HF_LINUX_MUSL_LINKER=$W/cfg/zcc CC_mipsel_hf_linux_musl=$W/cfg/zcc AR_mipsel_hf_linux_musl=$W/cfg/zar
export RUSTFLAGS="-C target-feature=+crt-static -C panic=abort"
export CARGO_PROFILE_RELEASE_LTO=fat CARGO_PROFILE_RELEASE_CODEGEN_UNITS=1 CARGO_PROFILE_RELEASE_OPT_LEVEL=z CARGO_PROFILE_RELEASE_STRIP=true
B="cargo +nightly build --release -Z build-std=std,panic_abort -Z json-target-spec --target $T"
( cd $W/librespot-$V && $B -Z build-std-features=optimize_for_size --no-default-features \
    --features rustls-tls-webpki-roots,with-libmdns,passthrough-decoder )
cp $W/librespot-$V/target/mipsel-hf-linux-musl/release/librespot $W/out/librespot
CARGO_PROFILE_RELEASE_OPT_LEVEL=3 CARGO_PROFILE_RELEASE_LTO=thin bash -c "cd '$HERE/vbench' && $B --target-dir $W/vbench-target"
cp $W/vbench-target/mipsel-hf-linux-musl/release/vbench $W/out/vbench
$W/cfg/zcc -O2 -static -s "$HERE/fpcheck.c" -o $W/out/fpcheck
ls -la $W/out; file $W/out/librespot | cut -d, -f1-5
