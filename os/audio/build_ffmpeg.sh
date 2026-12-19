#!/bin/bash
# ByOS U1: audio-only, LGPL-2.1+, static FFmpeg libs (libavformat/avcodec/avutil/swresample).
#   build_ffmpeg.sh            -> target (mipsel, musl, hard-float) into $OUT   (default $W/out/mipsel)
#   HOST=1 build_ffmpeg.sh     -> same component set natively into $W/out/host (reference for bit-exact tests)
#   TOOLS=1 build_ffmpeg.sh    -> throw-away host build of the `ffmpeg` program WITH encoders (test-file generation only;
#                                 never shipped) into $W/out/hosttools
#   SMALL=0|1  (default 0)     -> --enable-small or not (use OUT=... to keep both variants side by side)
# Work dir (never under /mnt/c): $W (default ~/hiby/os-work/ffmpeg).
set -euo pipefail

FFMPEG_VER=9.1
FFMPEG_SHA256=1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433
FFMPEG_URL=https://ffmpeg.org/releases/ffmpeg-$FFMPEG_VER.tar.xz

W=${W:-$HOME/hiby/os-work/ffmpeg}
SMALL=${SMALL:-0}
JOBS=${JOBS:-$(nproc)}
PY=${PY:-$HOME/hiby/venv/bin/python}
mkdir -p "$W/src" "$W/bin"

# ---- fetch + verify + unpack (pinned) ----
TAR=$W/src/ffmpeg-$FFMPEG_VER.tar.xz
[ -f "$TAR" ] || curl -fL -o "$TAR" "$FFMPEG_URL"
echo "$FFMPEG_SHA256  $TAR" | sha256sum -c - >&2 || { echo "sha256 mismatch for $TAR" >&2; exit 1; }
SRC=$W/src/ffmpeg-$FFMPEG_VER
[ -f "$SRC/configure" ] || tar -xf "$TAR" -C "$W/src"

# ---- component list (audio only) ----
DEMUXERS="aac ac3 eac3 aiff apac ape asf caf dsf dts dtshd flac hls iff loas matroska mov mp3 mpc mpc8 mpegts mpegtsraw ogg tak tta w64 wav wv
 pcm_alaw pcm_mulaw pcm_f32be pcm_f32le pcm_f64be pcm_f64le pcm_s16be pcm_s16le pcm_s24be pcm_s24le pcm_s32be pcm_s32le pcm_s8 pcm_u8 mlp truehd"
PARSERS="aac aac_latm ac3 dca flac mpegaudio opus vorbis tak mlp"
DECODERS="mp1 mp1float mp2 mp2float mp3 mp3float aac aac_latm ac3 eac3 alac flac ape apac wavpack vorbis opus wmav1 wmav2 wmapro wmalossless
 dsd_lsbf dsd_msbf dsd_lsbf_planar dsd_msbf_planar dst tta tak mpc7 mpc8 dca truehd mlp
 pcm_alaw pcm_mulaw pcm_f32be pcm_f32le pcm_f64be pcm_f64le pcm_s16be pcm_s16le pcm_s16le_planar pcm_s16be_plana
 pcm_s24be pcm_s24le pcm_s24le_planar pcm_s32be pcm_s32le pcm_s32le_planar pcm_s8 pcm_s8_planar pcm_u8 pcm_u16be pcm_u16le pcm_u24be pcm_u24le pcm_u32be pcm_u32le
 pcm_lxf pcm_dvd pcm_bluray pcm_vidc pcm_s24daud pcm_s64be pcm_s64le
 adpcm_ima_wav adpcm_ima_qt adpcm_ms adpcm_ima_oki adpcm_ima_ws adpcm_swf adpcm_yamaha adpcm_ima_dk3 adpcm_ima_dk4 adpcm_ima_apm"
PROTOCOLS="file pipe crypto subfile"
BSFS="aac_adtstoasc null"

LIBS_ALL="--disable-programs --disable-doc --disable-avdevice --disable-swscale --disable-avfilter --disable-network
 --disable-autodetect --disable-debug --disable-pthreads --disable-iconv --disable-zlib --disable-bzlib --disable-lzma"
COMPONENTS="--disable-everything"
for x in $DEMUXERS;  do COMPONENTS="$COMPONENTS --enable-demuxer=$x"; done
for x in $PARSERS;   do COMPONENTS="$COMPONENTS --enable-parser=$x"; done
for x in $DECODERS;  do COMPONENTS="$COMPONENTS --enable-decoder=$x"; done
for x in $PROTOCOLS; do COMPONENTS="$COMPONENTS --enable-protocol=$x"; done
for x in $BSFS;      do COMPONENTS="$COMPONENTS --enable-bsf=$x"; done

# LGPL only: never --enable-gpl / --enable-nonfree / --enable-version3
COMMON="--disable-shared --enable-static --disable-gpl --disable-nonfree --disable-version3 --disable-runtime-cpudetect
 --pkg-config=/bin/false --enable-swresample"
[ "$SMALL" = 1 ] && COMMON="$COMMON --enable-small"

mkwrap() { # name, command...
  local n=$1; shift
  printf '#!/bin/sh\nexec %s "$@"\n' "$*" > "$W/bin/$n"; chmod +x "$W/bin/$n"
}

if [ "${TOOLS:-0}" = 1 ]; then
  TAG=hosttools; OUT=${OUT:-$W/out/hosttools}
  # everything default except external libs and x86 asm: gives the native encoders (flac/alac/wavpack/tta/aac/ac3/vorbis/wmav2/mp2/pcm...)
  CFG="--disable-autodetect --disable-doc --disable-x86asm --disable-ffplay --disable-ffprobe --enable-ffmpeg --disable-debug"
elif [ "${HOST:-0}" = 1 ]; then
  TAG=host-s$SMALL; OUT=${OUT:-$W/out/host}
  # --disable-asm: the reference runs the same C code paths as the MIPS target (no SIMD float differences)
  CFG="$LIBS_ALL $COMMON $COMPONENTS --disable-asm --disable-inline-asm --disable-x86asm"
else
  TAG=mipsel-s$SMALL; OUT=${OUT:-$W/out/mipsel}
  ZCC="$PY -m ziglang cc -target mipsel-linux-musleabihf -mcpu=mips32r2"
  mkwrap mips-cc  "$ZCC"
  mkwrap mips-ar  "$PY -m ziglang ar"
  mkwrap mips-ranlib "$PY -m ziglang ranlib"
  mkwrap mips-strip "$PY -m ziglang objcopy --strip-all"
  # host binutils nm reads generic elf32-little objects well enough for configure's symbol probes
  mkwrap mips-nm "nm"
  MIPS_ASM=${MIPS_ASM:-}      # set MIPS_ASM="--disable-asm --disable-inline-asm" if zig's assembler rejects the MIPS inline asm
  CFG="$LIBS_ALL $COMMON $COMPONENTS --enable-cross-compile --arch=mips --cpu=mips32r2 --target-os=linux
   --cc=$W/bin/mips-cc --ar=$W/bin/mips-ar --ranlib=$W/bin/mips-ranlib --nm=$W/bin/mips-nm --strip=$W/bin/mips-strip
   --disable-mipsdsp --disable-mipsdspr2 --disable-msa --disable-mmi --disable-mips32r6 --disable-mips64r2 --disable-mips64r6 --disable-mips32r5
   --extra-cflags=-O2 --extra-ldflags=-static $MIPS_ASM"
fi

BUILD=${BUILD:-$W/build/$TAG}
mkdir -p "$BUILD" "$OUT"
cd "$BUILD"
echo "$SRC/configure --prefix=$OUT $CFG" | tr -s ' \n' ' ' > "$BUILD/configure.cmdline"
# shellcheck disable=SC2086
"$SRC/configure" --prefix="$OUT" $CFG > "$BUILD/configure.out" 2>&1 || { tail -40 "$BUILD/ffbuild/config.log" >&2; exit 1; }
make -j"$JOBS" > "$BUILD/make.log" 2>&1 || { tail -40 "$BUILD/make.log" >&2; exit 1; }
make install > "$BUILD/install.log" 2>&1
echo "built $TAG -> $OUT"
