/*
 * byos-decode: decode the first audio stream of a file to interleaved native-endian PCM,
 * without changing sample rate or channel count. Statically linked against the ByOS
 * audio-only FFmpeg libs (LGPL-2.1+), see os/audio/README.md.
 *
 *   byos-decode [-ss sec] [-t sec] [-c decoder] [--dsd-raw] <input> <output.raw|->
 *
 * Output sample format (by what the FFmpeg decoder produces):
 *   u8/s16 (planar or packed)      -> s16   (u8 is scaled <<8, exact)
 *   s32/s64 (planar or packed)     -> s32   (24-bit sources are left-justified, as FFmpeg delivers them;
 *                                            the source bit depth is reported in "bits")
 *   flt/dbl (planar or packed)     -> s32   via swresample, dither OFF, no rate/layout change
 *   DSD (dsd_* decoders -> fltp)   -> s32   (PCM at dsd_rate/8)
 *   --dsd-raw                      -> the demuxer's packets written untouched (no decoding)
 * One JSON line is printed to stderr.
 *
 * Copyright (c) ByOS authors. This file is part of ByOS; the FFmpeg libraries it links are LGPL-2.1-or-later.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <sys/resource.h>

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
#include <libavutil/mem.h>
#include <libavutil/samplefmt.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>

static double now_ms(clockid_t c)
{
    struct timespec ts;
    clock_gettime(c, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static long vmhwm_kb(void)
{
    FILE *f = fopen("/proc/self/status", "r");
    char line[256];
    long v = -1;
    if (!f) return -1;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, "VmHWM:", 6)) { v = atol(line + 6); break; }
    fclose(f);
    return v;
}

static void json_str(const char *s)
{
    putc('"', stderr);
    for (; s && *s; s++) {
        if (*s == '"' || *s == '\\') { putc('\\', stderr); putc(*s, stderr); }
        else if ((unsigned char)*s < 0x20) fprintf(stderr, "\\u%04x", *s);
        else putc(*s, stderr);
    }
    putc('"', stderr);
}

static int die(const char *what, int err)
{
    char b[128] = "";
    if (err) av_strerror(err, b, sizeof b);
    fprintf(stderr, "byos-decode: %s%s%s\n", what, err ? ": " : "", b);
    return 1;
}

/* output sample format selection from the decoder's native format */
static enum AVSampleFormat out_fmt_for(enum AVSampleFormat in)
{
    switch (av_get_packed_sample_fmt(in)) {
    case AV_SAMPLE_FMT_U8:
    case AV_SAMPLE_FMT_S16: return AV_SAMPLE_FMT_S16;
    default:                return AV_SAMPLE_FMT_S32;
    }
}

int main(int argc, char **argv)
{
    double ss = 0, tlen = -1;
    const char *in = NULL, *out = NULL, *decname = NULL;
    int dsd_raw = 0, i, ret;

    if (argc == 2 && !strcmp(argv[1], "--list")) {   /* what this build can do: one name per line, "kind name" */
        const void *opaque = NULL;
        const AVCodec *c;
        const AVInputFormat *f;
        while ((c = av_codec_iterate(&opaque)))
            if (av_codec_is_decoder(c)) printf("decoder %s\n", c->name);
        opaque = NULL;
        while ((f = av_demuxer_iterate(&opaque))) printf("demuxer %s\n", f->name);
        opaque = NULL;
        {
            const char *p;
            while ((p = avio_enum_protocols(&opaque, 0))) printf("protocol %s\n", p);
        }
        return 0;
    }
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-ss") && i + 1 < argc) ss = atof(argv[++i]);
        else if (!strcmp(argv[i], "-t") && i + 1 < argc) tlen = atof(argv[++i]);
        else if (!strcmp(argv[i], "-c") && i + 1 < argc) decname = argv[++i];
        else if (!strcmp(argv[i], "--dsd-raw")) dsd_raw = 1;
        else if (!in) in = argv[i];
        else if (!out) out = argv[i];
        else in = NULL, i = argc;
    }
    if (!in || !out) {
        fprintf(stderr, "usage: %s [-ss seconds] [-t seconds] [-c decoder] [--dsd-raw] <input> <output.raw|->\n", argv[0]);
        return 2;
    }

    av_log_set_level(AV_LOG_ERROR);
    double t0 = now_ms(CLOCK_MONOTONIC), c0 = now_ms(CLOCK_PROCESS_CPUTIME_ID);

    AVFormatContext *ic = NULL;
    if ((ret = avformat_open_input(&ic, in, NULL, NULL)) < 0) return die("open input", ret);
    if ((ret = avformat_find_stream_info(ic, NULL)) < 0) return die("stream info", ret);

    int si = -1;
    for (i = 0; i < (int)ic->nb_streams; i++) {
        AVStream *s = ic->streams[i];
        if (si < 0 && s->codecpar->codec_type == AVMEDIA_TYPE_AUDIO &&
            !(s->disposition & AV_DISPOSITION_ATTACHED_PIC))
            si = i;
        else
            s->discard = AVDISCARD_ALL;   /* cover art, video, extra audio: demuxer skips them */
    }
    if (si < 0) return die("no audio stream", 0);
    AVStream *st = ic->streams[si];
    AVCodecParameters *par = st->codecpar;

    FILE *fo = strcmp(out, "-") ? fopen(out, "wb") : stdout;
    if (!fo) return die("open output", AVERROR(errno));
    static char obuf[1 << 16];
    setvbuf(fo, obuf, _IOFBF, sizeof obuf);

    if (ss > 0) {
        int64_t ts = (int64_t)(ss * AV_TIME_BASE);
        if ((ret = avformat_seek_file(ic, -1, INT64_MIN, ts, ts, 0)) < 0) return die("seek", ret);
    }

    AVPacket *pkt = av_packet_alloc();
    int64_t frames_out = 0, bytes_out = 0;
    int sample_rate = par->sample_rate, channels = par->ch_layout.nb_channels;
    int bits = par->bits_per_raw_sample ? par->bits_per_raw_sample : par->bits_per_coded_sample;
    const AVCodecDescriptor *cd = avcodec_descriptor_get(par->codec_id);
    int lossy = cd && (cd->props & AV_CODEC_PROP_LOSSY) && !(cd->props & AV_CODEC_PROP_LOSSLESS);
    int dsd_in = par->codec_id == AV_CODEC_ID_DSD_LSBF || par->codec_id == AV_CODEC_ID_DSD_MSBF ||
                 par->codec_id == AV_CODEC_ID_DSD_LSBF_PLANAR || par->codec_id == AV_CODEC_ID_DSD_MSBF_PLANAR ||
                 par->codec_id == AV_CODEC_ID_DST;
    if (lossy) bits = 0;      /* lossy codecs have no meaningful source bit depth: reported as 0 */
    const char *codec_name = avcodec_get_name(par->codec_id);
    const char *out_fmt_name = "raw";

    if (dsd_raw) {
        switch (par->codec_id) {
        case AV_CODEC_ID_DSD_LSBF: case AV_CODEC_ID_DSD_MSBF:
        case AV_CODEC_ID_DSD_LSBF_PLANAR: case AV_CODEC_ID_DSD_MSBF_PLANAR:
        case AV_CODEC_ID_DST: break;
        default: return die("--dsd-raw: first audio stream is not DSD", 0);
        }
        bits = 1;
        double t_us = 0;
        while ((ret = av_read_frame(ic, pkt)) >= 0) {
            if (pkt->stream_index == si) {
                double pts = pkt->pts != AV_NOPTS_VALUE ? pkt->pts * av_q2d(st->time_base) : -1;
                if (ss > 0 && pts >= 0 && pts < ss) { av_packet_unref(pkt); continue; }
                fwrite(pkt->data, 1, pkt->size, fo);
                bytes_out += pkt->size;
                /* DSD packet: size bytes = size*8 1-bit samples total over all channels */
                frames_out += (int64_t)pkt->size * 8 / (channels ? channels : 1);
                if (tlen > 0 && (double)frames_out / sample_rate >= tlen) { av_packet_unref(pkt); break; }
            }
            av_packet_unref(pkt);
        }
        (void)t_us;
        out_fmt_name = par->codec_id == AV_CODEC_ID_DST ? "dst-frames" : "dsd-bytes";
    } else {
        const AVCodec *dec = decname ? avcodec_find_decoder_by_name(decname) : avcodec_find_decoder(par->codec_id);
        if (!dec) return die("decoder not available", 0);
        codec_name = dec->name;
        AVCodecContext *dc = avcodec_alloc_context3(dec);
        avcodec_parameters_to_context(dc, par);
        dc->pkt_timebase = st->time_base;
        if ((ret = avcodec_open2(dc, dec, NULL)) < 0) return die("open decoder", ret);
        if (!bits && !lossy) bits = dc->bits_per_raw_sample;

        AVFrame *fr = av_frame_alloc();
        SwrContext *swr = NULL;
        enum AVSampleFormat ofmt = AV_SAMPLE_FMT_NONE;
        uint8_t *obuf2 = NULL;
        int obuf2_cap = 0;
        int64_t skip = -1;          /* samples still to drop for -ss; -1 = not decided */
        int64_t limit = tlen > 0 ? -1 : INT64_MAX; /* set when rate known */
        int draining = 0, eof = 0;

        for (;;) {
            if (!draining) {
                ret = av_read_frame(ic, pkt);
                if (ret < 0) { eof = 1; avcodec_send_packet(dc, NULL); draining = 1; }
                else if (pkt->stream_index != si) { av_packet_unref(pkt); continue; }
                else { ret = avcodec_send_packet(dc, pkt); av_packet_unref(pkt);
                       if (ret < 0 && ret != AVERROR_INVALIDDATA) { die("send packet", ret); break; } }
            }
            while ((ret = avcodec_receive_frame(dc, fr)) >= 0) {
                if (!swr) {
                    sample_rate = fr->sample_rate;
                    channels = fr->ch_layout.nb_channels;
                    ofmt = out_fmt_for(fr->format);
                    if (dc->bits_per_raw_sample && !lossy) bits = dc->bits_per_raw_sample;   /* e.g. wavpack/flac 24 in s32 */
                    if (!bits && !lossy) bits = av_get_bytes_per_sample(fr->format) * 8;
                    if (dsd_in) bits = 1;
                    swr = swr_alloc();
                    av_opt_set_chlayout(swr, "in_chlayout", &fr->ch_layout, 0);
                    av_opt_set_chlayout(swr, "out_chlayout", &fr->ch_layout, 0);
                    av_opt_set_int(swr, "in_sample_rate", fr->sample_rate, 0);
                    av_opt_set_int(swr, "out_sample_rate", fr->sample_rate, 0);
                    av_opt_set_sample_fmt(swr, "in_sample_fmt", fr->format, 0);
                    av_opt_set_sample_fmt(swr, "out_sample_fmt", ofmt, 0);
                    av_opt_set_int(swr, "dither_method", 0, 0);   /* dither OFF */
                    if ((ret = swr_init(swr)) < 0) return die("swr_init", ret);
                    out_fmt_name = ofmt == AV_SAMPLE_FMT_S16 ? "s16" : "s32";
                    if (tlen > 0) limit = (int64_t)(tlen * sample_rate + 0.5);
                    if (ss > 0 && fr->pts != AV_NOPTS_VALUE) {
                        double fs = fr->pts * av_q2d(st->time_base);
                        skip = fs >= ss ? 0 : (int64_t)((ss - fs) * sample_rate + 0.5);
                    } else skip = 0;
                }
                int n = fr->nb_samples, off = 0;
                if (skip > 0) { int d = skip < n ? (int)skip : n; skip -= d; off = d; }
                n -= off;
                if (n > 0 && limit != INT64_MAX && frames_out + n > limit) n = (int)(limit - frames_out);
                if (n > 0) {
                    int bps = av_get_bytes_per_sample(ofmt) * channels;
                    if (n > obuf2_cap) { av_free(obuf2); obuf2_cap = n; obuf2 = av_malloc((size_t)n * bps); }
                    const uint8_t *src[AV_NUM_DATA_POINTERS];
                    int planar = av_sample_fmt_is_planar(fr->format), isz = av_get_bytes_per_sample(fr->format);
                    for (i = 0; i < (planar ? channels : 1) && i < AV_NUM_DATA_POINTERS; i++)
                        src[i] = fr->extended_data[i] + (planar ? (size_t)off * isz : (size_t)off * isz * channels);
                    uint8_t *dst[1] = { obuf2 };
                    int got = swr_convert(swr, dst, n, src, n);
                    if (got < 0) return die("swr_convert", got);
                    fwrite(obuf2, bps, got, fo);
                    frames_out += got; bytes_out += (int64_t)got * bps;
                }
                av_frame_unref(fr);
                if (frames_out >= limit) { eof = 1; break; }
            }
            if (eof) break;
        }
        if (!swr) return die("no audio decoded", 0);
        av_free(obuf2);
        swr_free(&swr);
        av_frame_free(&fr);
        avcodec_free_context(&dc);
    }

    fflush(fo);
    if (fo != stdout) fclose(fo);
    double wall = now_ms(CLOCK_MONOTONIC) - t0, cpu = now_ms(CLOCK_PROCESS_CPUTIME_ID) - c0;
    double dur = st->duration != AV_NOPTS_VALUE ? st->duration * av_q2d(st->time_base)
               : ic->duration != AV_NOPTS_VALUE ? ic->duration / (double)AV_TIME_BASE : -1;

    fprintf(stderr, "{\"container\":"); json_str(ic->iformat->name);
    fprintf(stderr, ",\"codec\":"); json_str(codec_name);
    fprintf(stderr, ",\"out_format\":"); json_str(out_fmt_name);
    fprintf(stderr, ",\"sample_rate\":%d,\"channels\":%d,\"bits\":%d,\"duration\":%.3f,\"frames\":%lld,\"bytes\":%lld,"
            "\"peak_rss_kb\":%ld,\"decode_ms\":%.1f,\"cpu_ms\":%.1f}\n",
            sample_rate, channels, bits, dur, (long long)frames_out, (long long)bytes_out, vmhwm_kb(), wall, cpu);

    avformat_close_input(&ic);
    av_packet_free(&pkt);
    return 0;
}
