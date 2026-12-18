#!/bin/bash
# ByOS U1 proof: decode a generated test set with the TARGET byos-decode (qemu-mipsel, 24Kf) and the HOST
# byos-decode and compare. Lossless codecs must be bit-identical to the original PCM; lossy codecs are
# compared target-vs-host (max difference reported). Exit 1 on any lossless mismatch or crash.
#
# Needs (see ../README.md): out/bin/byos-decode-{mipsel,host} (build_decode.sh) and out/hosttools/bin/ffmpeg
# (TOOLS=1 build_ffmpeg.sh; used only to create test files, never shipped).
#   run_decode_tests.sh [filter-regex]        e.g.  run_decode_tests.sh '^flac'
# Optional: MP3_SAMPLE=/path/to.mp3 (no native MP3 encoder exists in FFmpeg; a real file is needed for MP3).
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
W=${W:-$HOME/hiby/os-work/ffmpeg}
T=$W/tests; mkdir -p "$T/bin" "$T/ref" "$T/enc" "$T/dec"
FFT=$W/out/hosttools/bin/ffmpeg
DT=$W/out/bin/byos-decode-mipsel
DH=$W/out/bin/byos-decode-host
Q="${QEMU:-$HOME/hiby/vm/qemu/usr/bin/qemu-mipsel-static} -cpu 24Kf"
FILTER=${1:-.}
MP3_SAMPLE=${MP3_SAMPLE:-$HOME/hiby/research/letux-7.4/Letux/root/test_cbr.mp3}
for x in "$FFT" "$DT" "$DH"; do [ -x "$x" ] || { echo "missing $x (build first)"; exit 3; }; done

gcc -O2 -o "$T/bin/gen_signal" "$HERE/gen_signal.c" -lm
gcc -O2 -o "$T/bin/gen_dsd"    "$HERE/gen_dsd.c" -lm
gcc -O2 -o "$T/bin/pcmdiff"    "$HERE/pcmdiff.c"
PD=$T/bin/pcmdiff

# ---- reference signals (10 s) ----
declare -A RATE=( [44k16]=44100 [96k24]=96000 [192k24]=192000 )
declare -A BITS=( [44k16]=16 [96k24]=24 [192k24]=24 )
declare -A WID=( [44k16]=2 [96k24]=4 [192k24]=4 )
for s in 44k16 96k24 192k24; do
  [ -f "$T/ref/$s.raw" ] || "$T/bin/gen_signal" "${RATE[$s]}" "${BITS[$s]}" 10 "$T/ref/$s.raw"
  if [ ! -f "$T/ref/$s.wav" ]; then
    if [ "${BITS[$s]}" = 16 ]; then fmt=s16le; c=pcm_s16le; else fmt=s32le; c=pcm_s24le; fi
    "$FFT" -v error -y -f $fmt -ar "${RATE[$s]}" -ac 2 -i "$T/ref/$s.raw" -c:a $c "$T/ref/$s.wav"
  fi
done

jget() { python3 -c 'import json,sys; d=json.loads(sys.stdin.read().strip().splitlines()[-1]); print(d.get(sys.argv[1],""))' "$1"; }
qrun() { $Q "$@"; }

RC=0; NROWS=0
printf '%-16s %-7s %-18s %-22s %-5s %-24s %-24s %s\n' FILE SIG "CONTAINER/CODEC" "RATE/CH/BITS->OUT" CLASS "TARGET vs REFERENCE" "TARGET vs HOST" RESULT
row() { printf '%-16s %-7s %-18s %-22s %-5s %-24s %-24s %s\n' "$@"; NROWS=$((NROWS+1)); }

# t NAME SIG CLASS OUTFILE-EXT FFMPEG-ARGS...   (L = lossless vs reference PCM, Y = lossy: host-vs-target only)
t() {
  local name=$1 sig=$2 cls=$3 ext=$4; shift 4
  [[ "$name.$sig" =~ $FILTER ]] || return 0
  local f="$T/enc/$name.$sig.$ext" ref="$T/ref/$sig.raw" refw=${WID[$sig]}
  rm -f "$f"
  if ! "$FFT" -v error -y -i "$T/ref/$sig.wav" "$@" "$f" 2>"$T/enc/$name.$sig.err" || [ ! -s "$f" ]; then
    row "$name" "$sig" "-" "-" "$cls" "-" "-" "SKIP (no native encoder / unsupported params)"; return 0
  fi
  decode_compare "$name" "$sig" "$cls" "$f" "$ref" "$refw"
}

# decode_compare NAME SIG CLASS FILE [REFRAW REFW]
decode_compare() {
  local name=$1 sig=$2 cls=$3 f=$4 ref=${5:-} refw=${6:-}
  local th="$T/dec/$name.$sig.host.raw" tt="$T/dec/$name.$sig.tgt.raw" jh jt
  jh=$("$DH" "$f" "$th" 2>&1 >/dev/null); local eh=$?
  jt=$(qrun "$DT" "$f" "$tt" 2>&1 >/dev/null); local et=$?
  if [ $eh -ne 0 ] || [ $et -ne 0 ] || [ -z "$jt" ]; then
    row "$name" "$sig" "-" "-" "$cls" "-" "-" "FAIL (decode error host=$eh target=$et: $(echo "$jt" | tail -1 | cut -c1-60))"; RC=1; return; fi
  local cont codec rate ch bits ofmt ow
  cont=$(echo "$jt" | jget container | cut -d, -f1); codec=$(echo "$jt" | jget codec)
  rate=$(echo "$jt" | jget sample_rate); ch=$(echo "$jt" | jget channels); bits=$(echo "$jt" | jget bits); ofmt=$(echo "$jt" | jget out_format)
  ow=4; [ "$ofmt" = s16 ] && ow=2
  local vsh vsr res
  vsh=$("$PD" "$th" $ow "$tt" $ow); local sh=$?
  vsh=$(echo "$vsh" | sed -E 's/max=([0-9]+) n=([0-9]+).*diff16=([0-9.]+)/max=\1 (\3 LSB16) n=\2/')
  [ $sh -eq 0 ] && vsh="identical" || vsh="DIFF $vsh"
  if [ "$cls" = L ]; then
    vsr=$("$PD" "$ref" "$refw" "$tt" $ow); local sr=$?
    if [ $sr -eq 0 ]; then vsr="bit-exact"; res=PASS; else vsr="MISMATCH ${vsr%% n=*}"; res="FAIL (lossless mismatch)"; RC=1; fi
  else
    vsr="n/a (lossy)"; res=PASS
    if [ $sh -ne 0 ]; then
      # different length is a failure, any sample difference is only reported
      if echo "$vsh" | grep -q "n=" && [ "$(echo "$jt" | jget frames)" != "$(echo "$jh" | jget frames)" ]; then res="FAIL (frame count differs)"; RC=1; fi
    fi
  fi
  row "$name" "$sig" "$cont/$codec" "$rate/$ch/$bits->$ofmt" "$cls" "$vsr" "$vsh" "$res"
  rm -f "$th" "$tt"
}

# ---------- 44.1 kHz / 16 bit ----------
S=44k16
t wav_s16     $S L wav  -c:a pcm_s16le
t wav_s24     $S L wav  -c:a pcm_s24le
t wav_s32     $S L wav  -c:a pcm_s32le
t wav_f32     $S L wav  -c:a pcm_f32le
t wav_f64     $S L wav  -c:a pcm_f64le
t wav_u8      $S Y wav  -c:a pcm_u8
t wav_alaw    $S Y wav  -c:a pcm_alaw
t wav_mulaw   $S Y wav  -c:a pcm_mulaw
t wav_adpcm_ms  $S Y wav -c:a adpcm_ms
t wav_adpcm_ima $S Y wav -c:a adpcm_ima_wav
t aiff_s16    $S L aiff -c:a pcm_s16be
t aiff_s24    $S L aiff -c:a pcm_s24be
t w64_s16     $S L w64  -c:a pcm_s16le
t rf64_s16    $S L wav  -c:a pcm_s16le -rf64 always
t caf_s16     $S L caf  -c:a pcm_s16le
t caf_s24     $S L caf  -c:a pcm_s24be
t flac        $S L flac -c:a flac
t flac_c8     $S L flac -c:a flac -compression_level 8
t flac_ogg    $S L oga  -c:a flac -f ogg
t flac_mka    $S L mka  -c:a flac -f matroska
t pcm_mka     $S L mka  -c:a pcm_s16le -f matroska
t alac        $S L m4a  -c:a alac
t wavpack     $S L wv   -c:a wavpack
t tta         $S L tta  -c:a tta
t mlp         $S L mlp  -c:a mlp -strict -2
t truehd      $S L thd  -c:a truehd -strict -2
t mp2         $S Y mp2  -c:a mp2
t mp2fixed    $S Y mp2  -c:a mp2fixed
t ac3         $S Y ac3  -c:a ac3
t eac3        $S Y eac3 -c:a eac3
t aac_adts    $S Y aac  -c:a aac -f adts
t aac_m4a     $S Y m4a  -c:a aac
t aac_mka     $S Y mka  -c:a aac -f matroska
t aac_ts      $S Y ts   -c:a aac -f mpegts
t aac_latm    $S Y latm -c:a aac -f latm
t vorbis_ogg  $S Y ogg  -c:a vorbis -strict -2
t opus_ogg    $S Y opus -c:a opus -strict -2 -ar 48000
t wmav2       $S Y wma  -c:a wmav2
t wmav1       $S Y wma  -c:a wmav1
t dts         $S Y dts  -c:a dca -strict -2

# ---------- 96 kHz / 24 bit ----------
S=96k24
t wav_s24     $S L wav  -c:a pcm_s24le
t wav_s32     $S L wav  -c:a pcm_s32le
t wav_f32     $S L wav  -c:a pcm_f32le
t wav_f64     $S L wav  -c:a pcm_f64le
t aiff_s24    $S L aiff -c:a pcm_s24be
t aiff_s32    $S L aiff -c:a pcm_s32be
t w64_s24     $S L w64  -c:a pcm_s24le
t rf64_s24    $S L wav  -c:a pcm_s24le -rf64 always
t caf_s24     $S L caf  -c:a pcm_s24le
t flac        $S L flac -c:a flac
t flac_mka    $S L mka  -c:a flac -f matroska
t alac        $S L m4a  -c:a alac
t wavpack     $S L wv   -c:a wavpack
t tta         $S L tta  -c:a tta
t mlp         $S L mlp  -c:a mlp -strict -2
t truehd      $S L thd  -c:a truehd -strict -2
t aac_m4a     $S Y m4a  -c:a aac
t vorbis_ogg  $S Y ogg  -c:a vorbis -strict -2

# ---------- 192 kHz / 24 bit ----------
S=192k24
t wav_s24     $S L wav  -c:a pcm_s24le
t aiff_s24    $S L aiff -c:a pcm_s24be
t flac        $S L flac -c:a flac
t alac        $S L m4a  -c:a alac
t wavpack     $S L wv   -c:a wavpack
t tta         $S L tta  -c:a tta
t mlp         $S L mlp  -c:a mlp -strict -2

# ---------- HLS (m3u8 + MPEG-TS segments, local files) ----------
if [[ "hls_aac.44k16" =~ $FILTER ]]; then
  rm -rf "$T/enc/hls"; mkdir -p "$T/enc/hls"
  if "$FFT" -v error -y -i "$T/ref/44k16.wav" -c:a aac -f hls -hls_time 4 -hls_playlist_type vod \
       -hls_segment_filename "$T/enc/hls/seg%d.ts" "$T/enc/hls/index.m3u8" 2>/dev/null; then
    decode_compare hls_aac 44k16 Y "$T/enc/hls/index.m3u8"
  else row hls_aac 44k16 - - Y - - "SKIP (hls muxer failed)"; fi
fi

# ---------- attached picture must be ignorable ----------
if [[ "flac_cover.44k16" =~ $FILTER ]]; then
  "$FFT" -v error -y -f lavfi -i "color=c=red:s=320x320" -frames:v 1 "$T/enc/cover.jpg" 2>/dev/null
  if "$FFT" -v error -y -i "$T/ref/44k16.wav" -i "$T/enc/cover.jpg" -map 0:a -map 1:v -c:a flac -c:v copy \
        -disposition:v attached_pic "$T/enc/flac_cover.44k16.flac" 2>/dev/null; then
    decode_compare flac_cover 44k16 L "$T/enc/flac_cover.44k16.flac" "$T/ref/44k16.raw" 2
  else row flac_cover 44k16 - - L - - "SKIP (could not make cover test file)"; fi
fi

# ---------- real MP3 (no native encoder exists) + fixed vs float ----------
if [ -f "$MP3_SAMPLE" ] && [[ "mp3.sample" =~ $FILTER ]]; then
  decode_compare mp3 sample Y "$MP3_SAMPLE"
  declare -A MW
  for d in mp3 mp3float; do
    "$DH" -c $d "$MP3_SAMPLE" "$T/dec/mp3_$d.host.raw" 2>/dev/null
    MW[$d]=4; [ "$(qrun "$DT" -c $d "$MP3_SAMPLE" "$T/dec/mp3_$d.tgt.raw" 2>&1 | jget out_format)" = s16 ] && MW[$d]=2
  done
  r1=$("$PD" "$T/dec/mp3_mp3.host.raw" ${MW[mp3]} "$T/dec/mp3_mp3.tgt.raw" ${MW[mp3]} | sed -E 's/.*max=([0-9]+).*//')
  r2=$("$PD" "$T/dec/mp3_mp3float.host.raw" ${MW[mp3float]} "$T/dec/mp3_mp3float.tgt.raw" ${MW[mp3float]} | sed -E 's/.*max=([0-9]+).*//')
  fvf=$("$PD" "$T/dec/mp3_mp3.tgt.raw" ${MW[mp3]} "$T/dec/mp3_mp3float.tgt.raw" ${MW[mp3float]} | sed -E 's/^(max=[0-9]+).*diff16=([0-9.]+)/ ( LSB16)/')
  row "mp3(fixed)" sample "-" "fmt=${MW[mp3]}B host-vs-tgt max=$r1" Y "-" "-" "info"
  row "mp3float" sample "-" "fmt=${MW[mp3float]}B host-vs-tgt max=$r2" Y "-" "-" "info"
  row "fixed-vs-float" sample "-" "target outputs: $fvf" Y "-" "-" "info"
fi

# ---------- -ss / -t sample accuracy on a lossless file ----------
if [[ "seek.44k16" =~ $FILTER ]] && [ -f "$T/enc/flac.44k16.flac" ]; then
  qrun "$DT" -ss 2.5 -t 3 "$T/enc/flac.44k16.flac" "$T/dec/seek.raw" 2>/dev/null
  r=$("$PD" "$T/ref/44k16.raw" 2 "$T/dec/seek.raw" 2 $((2*110250)) | head -1)   # ss=2.5s -> 110250 frames -> *2 samples
  # pcmdiff compares until the shorter ends; expect n == 3 s * 44100 * 2
  n=$(echo "$r" | sed -E 's/.*n=([0-9]+).*/\1/'); mx=$(echo "$r" | sed -E 's/max=([0-9]+).*/\1/')
  if [ "$mx" = 0 ] && [ "$n" = 264600 ]; then row seek_ss_t 44k16 flac "-ss 2.5 -t 3" L "bit-exact slice" "-" PASS
  else row seek_ss_t 44k16 flac "-ss 2.5 -t 3" L "$r" "-" "FAIL (seek slice)"; RC=1; fi
fi

# ---------- DSD: dsf (LSB-first, planar) and dff (MSB-first, interleaved) ----------
for k in dsf dff; do
  [[ "$k.dsd64" =~ $FILTER ]] || continue
  f="$T/enc/test.$k"; exp="$T/ref/$k.expected"
  "$T/bin/gen_dsd" $k "$f" "$exp" 10
  th="$T/dec/$k.raw.host"; tt="$T/dec/$k.raw.tgt"
  jh=$("$DH" --dsd-raw "$f" "$th" 2>&1 >/dev/null); jt=$(qrun "$DT" --dsd-raw "$f" "$tt" 2>&1 >/dev/null)
  if cmp -s "$exp" "$tt" && cmp -s "$exp" "$th"; then r="bit-exact"; res=PASS; else r="MISMATCH"; res="FAIL (dsd raw)"; RC=1; fi
  row "$k-raw" dsd64 "$(echo "$jt" | jget container)/$(echo "$jt" | jget codec)" \
      "$(echo "$jt" | jget sample_rate)B/s/$(echo "$jt" | jget channels)/$(echo "$jt" | jget bits)->$(echo "$jt" | jget out_format)" L "$r" "-" "$res"
  decode_compare "$k-pcm" dsd64 Y "$f"
done

echo
echo "rows: $NROWS   exit: $RC (0 = all lossless cases bit-exact, no crashes)"
exit $RC
