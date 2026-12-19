#!/usr/bin/env python3
"""Apply the S1 "I2S sink" pacing to a PRIVATE copy of hw/dma/ingenic-pdma.c.

Why: the X1600 AIC (0x10079000, TX FIFO at +0x34, PDMA request type 0x3E) is not
modelled, so the stock soc_aic cyclic playback DMA never moves, the ALSA hw
pointer never advances, and hiby_player stops after one buffer (~371 ms at
44.1 kHz with its 4 x 4096-frame ring) -- verified with devmem on the PDMA
channel registers and strace (WRITEI_FRAMES stop after the ring is full).

What: channels whose request type is the "sink" request (qdev property
sink-drq, default 62 = 0x3E) are paced by a byte budget refilled from
QEMU_CLOCK_VIRTUAL at sink-bps bytes/s (default 0 = off, behaviour unchanged);
their data is discarded instead of written to the unmodelled FIFO. Enable with
  -global ingenic-pdma.sink-bps=352800      (44.1 kHz x 2 ch x 32-bit)
The DMA source address then advances like real hardware, soc_aic's hrtimer
sees progress and calls snd_pcm_period_elapsed, and the player keeps playing.

Usage: apply_pdma_sink.py QEMU_SRC     (idempotent; never run on a shared tree)
"""
import sys

path = sys.argv[1].rstrip("/") + "/hw/dma/ingenic-pdma.c"
s = open(path).read()
if "sink_bps" in s:
    print("already applied")
    sys.exit(0)


def rep(old, new, count=1):
    global s
    if s.count(old) != count:
        raise SystemExit(f"pattern found {s.count(old)} times, expected {count}: {old[:60]!r}")
    s = s.replace(old, new)


rep('#include "system/dma.h"\n',
    '#include "system/dma.h"\n#include "qemu/timer.h"\n#include "hw/qdev-properties.h"\n')
rep("    bool again;             /* a request changed meanwhile */\n};",
    "    bool again;             /* a request changed meanwhile */\n"
    "    /* S1 I2S sink: paced discard of one request type (unmodelled AIC) */\n"
    "    uint32_t sink_drq;      /* request type paced as a sink (0x3E: X1600 AIC TX) */\n"
    "    uint32_t sink_bps;      /* bytes per second; 0 = off */\n"
    "    int64_t sink_budget;    /* bytes the sink may still take */\n"
    "    int64_t sink_last;      /* last refill, QEMU_CLOCK_VIRTUAL ns */\n"
    "    uint64_t sink_bytes;    /* total bytes consumed (debug) */\n"
    "    QEMUTimer *sink_timer;\n"
    "};")
rep("        paced = (c->drt & 0x3f) != DRT_AUTO && !(sai && dai);\n"
    "        if (paced && !pdma_drq(s, c->drt)) {\n"
    "            break;\n"
    "        }\n",
    "        paced = (c->drt & 0x3f) != DRT_AUTO && !(sai && dai);\n"
    "        bool sink = paced && s->sink_bps &&\n"
    "                    (c->drt & 0x3f) == (s->sink_drq & 0x3f);\n"
    "        if (paced && !sink && !pdma_drq(s, c->drt)) {\n"
    "            break;\n"
    "        }\n")
rep("        w = MIN(w, left);\n"
    "        if (dma_memory_read(",
    "        w = MIN(w, left);\n"
    "        if (sink) {\n"
    "            if (s->sink_budget < (int64_t)w) {\n"
    "                break;\n"
    "            }\n"
    "            s->sink_budget -= w;\n"
    "            s->sink_bytes += w;\n"
    "        } else if (dma_memory_read(")
rep("static uint64_t ingenic_pdma_read(void *opaque, hwaddr off, unsigned size)\n",
    "static void pdma_sink_tick(void *opaque)\n"
    "{\n"
    "    IngenicPdmaState *s = opaque;\n"
    "    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);\n"
    "\n"
    "    if (s->sink_bps) {\n"
    "        int64_t cap = s->sink_bps / 25;         /* at most 40 ms of burst */\n"
    "        s->sink_budget += (now - s->sink_last) * (int64_t)s->sink_bps\n"
    "                          / NANOSECONDS_PER_SECOND;\n"
    "        if (s->sink_budget > cap) {\n"
    "            s->sink_budget = cap;\n"
    "        }\n"
    "        pdma_run(s);\n"
    "    }\n"
    "    s->sink_last = now;\n"
    "    timer_mod(s->sink_timer, now + 2 * SCALE_MS);\n"
    "}\n"
    "\n"
    "static uint64_t ingenic_pdma_read(void *opaque, hwaddr off, unsigned size)\n")
rep("    qdev_init_gpio_in_named(DEVICE(obj), pdma_set_drq, \"drq\", NREQ);\n}",
    "    qdev_init_gpio_in_named(DEVICE(obj), pdma_set_drq, \"drq\", NREQ);\n"
    "    s->sink_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, pdma_sink_tick, s);\n"
    "    s->sink_last = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);\n"
    "    timer_mod(s->sink_timer, s->sink_last + 2 * SCALE_MS);\n"
    "    object_property_add_uint64_ptr(obj, \"sink-bytes\", &s->sink_bytes,\n"
    "                                   OBJ_PROP_FLAG_READ);\n"
    "}")
rep("static void ingenic_pdma_class_init(ObjectClass *klass, const void *data)\n{\n"
    "    DeviceClass *dc = DEVICE_CLASS(klass);\n",
    "static const Property ingenic_pdma_props[] = {\n"
    "    DEFINE_PROP_UINT32(\"sink-drq\", IngenicPdmaState, sink_drq, 0x3e),\n"
    "    DEFINE_PROP_UINT32(\"sink-bps\", IngenicPdmaState, sink_bps, 0),\n"
    "};\n\n"
    "static void ingenic_pdma_class_init(ObjectClass *klass, const void *data)\n{\n"
    "    DeviceClass *dc = DEVICE_CLASS(klass);\n\n"
    "    device_class_set_props(dc, ingenic_pdma_props);\n")
open(path, "w").write(s)
print("applied")
