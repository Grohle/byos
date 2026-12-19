/* buds_bose.inc.c - Bose headphones (BMAP over RFCOMM), brand module of hibybudsd.
 *
 * Written from protocol FACTS (docs/HEADPHONES.md §11 lists them with their sources):
 *   - bosectl (github.com/aaronsb/bosectl, MIT): product ID registry, per-model RFCOMM channel,
 *     function blocks and payload layouts, hardware reports (QC35, NC 700, QC45, QuietComfort
 *     Headphones, QC Earbuds, QC Ultra 2 headphones and earbuds, Ultra Open);
 *   - based-connect (github.com/Denton-L/based-connect, GPL-3.0): QC35 packets. Facts only,
 *     no code taken.
 *
 * BMAP packet: [function block, function, flags, payload length, payload...], flags low nibble =
 * operator: 1 GET, 2 SETGET, 3 STATUS, 4 ERROR, 5 START, 6 RESULT, 7 PROCESSING. No checksum,
 * no escaping; several packets may arrive back to back. One request in flight, the next after
 * its reply (STATUS / RESULT / ERROR / PROCESSING of the same block.function) or 1.5 s.
 * Plain SET (0) needs Bose's cloud authentication: never used. GET, SETGET on the Settings block
 * and START on AudioModes [31.3] are accepted without it (bosectl, on hardware).
 *
 * What is read: product id [0.3], firmware [0.5], serial [0.7], battery [2.2], noise control
 * (QC35 ANR [1.6]; NC 700 / QC Earbuds CNC [1.5]; listening modes [31.3] on the newer ones).
 * What is written, only where a hardware report confirms the payload: QC35 ANR, NC 700 CNC,
 * QC Earbuds CNC, mode switching (Quiet / Aware / Immersion). Models without a report are
 * read-only (BC_RO). */
#ifndef BUDS_BOSE_INC_C
#define BUDS_BOSE_INC_C
#include "buds_core.inc.c"

#define BOSE_UUID_BMAP "00000000-deca-fade-deca-deafdecacaff"
#define BOSE_VID_BT 0x009E                  /* Bluetooth SIG company id of Bose (Modalias "bluetooth:v009E...") */
#define BOSE_VID_USB 0x05A7                 /* USB vendor id (Modalias "usb:v05A7...") */
enum { BO_SET = 0, BO_GET = 1, BO_SETGET = 2, BO_STATUS = 3, BO_ERROR = 4, BO_START = 5, BO_RESULT = 6, BO_PROC = 7 };
/* how a model is driven (bo_model.how) */
#define BOH_INIT 0x01      /* GET [0.1] first (QC35, QC45: the QC35 answers nothing before it) */
#define BOH_ANR 0x02       /* noise = ANR [1.6]: 0 off, 1 high, 2 wind, 3 low (QC35) */
#define BOH_CNC 0x04       /* ANC level: GET / SETGET [1.5] [step, 1], step 0 = most cancelling */
#define BOH_MODES 0x08     /* listening modes: GET / START [31.3] [index, announce] */
#define BOH_IMM 0x10       /* mode 2 is Immersion (QC Ultra family) */
#define BOH_NOTIF 0x20     /* SETGET [9.2] 01 00 05 02 37 on connect: the NC 700 only answers writes after it */
struct bo_model { struct buds_model m; const char *alias[3]; uint8_t chan, how; };
#define BO_HEAD (BC_BATT_ONE | BC_FW)
#define BO_TWS (BC_BATT_LR | BC_BATT_CASE | BC_FW)
#define BO_QA (BUDS_MASK(BN_ANC) | BUDS_MASK(BN_AMBIENT))
#define BO_QAI (BO_QA | BUDS_MASK(BN_ADAPTIVE))
/* product id (Modalias) = model id. Order matters for name matching: the longer names first.
 * chan: RFCOMM channel confirmed on hardware; 0 = not confirmed, found with SDP (BMAP UUID). */
static const struct bo_model BOSE_MODELS[] = {
    { { BB_BOSE, 0x4082, "Bose QC Ultra Headphones 2", 0, BF_BOSE_HEAD, BO_HEAD | BC_NOISE, BO_QAI, 0, 0, 0, { 0 }, 0 },
      { "QC Ultra Headphones (2nd", "QuietComfort Ultra Headphones (2nd", 0 }, 2, BOH_MODES | BOH_IMM },
    { { BB_BOSE, 0x4083, "Bose QC Headphones 2", 0, BF_BOSE_HEAD, BO_HEAD | BC_NOISE, BO_QAI, 0, 0, 0, { 0 }, 0 },
      { "QC Headphones (2nd", "QuietComfort Headphones (2nd", 0 }, 2, BOH_MODES | BOH_IMM },
    { { BB_BOSE, 0x4066, "Bose QC Ultra Headphones", 0, BF_BOSE_HEAD, BO_HEAD | BC_NOISE | BC_RO, BO_QAI, 0, 0, 0, { 0 }, 0 },
      { "QC Ultra Headphones", "QuietComfort Ultra Headphones", 0 }, 0, BOH_MODES | BOH_IMM },
    { { BB_BOSE, 0x4075, "Bose QC Headphones", 0, BF_BOSE_HEAD, BO_HEAD | BC_NOISE, BO_QA, 0, 0, 0, { 0 }, 0 },
      { "QC Headphones", "QuietComfort Headphones", 0 }, 8, BOH_MODES },
    { { BB_BOSE, 0x4039, "Bose QuietComfort 45", 0, BF_BOSE_HEAD, BO_HEAD | BC_NOISE, BO_QA, 0, 0, 0, { 0 }, 0 },
      { "QC45", "QC 45", "QuietComfort 45" }, 8, BOH_INIT | BOH_MODES },
    { { BB_BOSE, 0x4024, "Bose NC Headphones 700", 0, BF_BOSE_HEAD, BO_HEAD | BC_NOISE | BC_ANC_LVL, BO_QA, 0, 10, 0, { 0 }, 0 },
      { "NC 700", "Headphones 700", "NCH700" }, 8, BOH_CNC | BOH_NOTIF },
    { { BB_BOSE, 0x4020, "Bose QuietComfort 35 II", 0, BF_BOSE_HEAD, BO_HEAD | BC_NOISE | BC_ANC_LVL, BUDS_MASK(BN_OFF) | BUDS_MASK(BN_ANC), 0, 1, 0, { 0 }, 0 },
      { "QC35 II", "QC 35 II", "QuietComfort 35 II" }, 8, BOH_INIT | BOH_ANR },
    { { BB_BOSE, 0x400C, "Bose QuietComfort 35", 0, BF_BOSE_HEAD, BO_HEAD | BC_NOISE | BC_ANC_LVL, BUDS_MASK(BN_OFF) | BUDS_MASK(BN_ANC), 0, 1, 0, { 0 }, 0 },
      { "QC35", "QC 35", "QuietComfort 35" }, 8, BOH_INIT | BOH_ANR },
    { { BB_BOSE, 0x4062, "Bose QC Ultra Earbuds 2", 0, BF_BOSE_BUDS, BO_TWS | BC_NOISE, BO_QAI, 0, 0, 0, { 0 }, 0 },
      { "QC Ultra Earbuds (2nd", "QuietComfort Ultra Earbuds (2nd", 0 }, 2, BOH_MODES | BOH_IMM },
    { { BB_BOSE, 0x4072, "Bose QC Ultra Earbuds", 0, BF_BOSE_BUDS, BO_TWS | BC_NOISE | BC_RO, BO_QAI, 0, 0, 0, { 0 }, 0 },
      { "QC Ultra Earbuds", "QuietComfort Ultra Earbuds", 0 }, 0, BOH_MODES | BOH_IMM },
    { { BB_BOSE, 0x4064, "Bose QC Earbuds II", 0, BF_BOSE_BUDS, BO_TWS | BC_NOISE | BC_RO, BO_QA, 0, 0, 0, { 0 }, 0 },
      { "QC Earbuds II", "QuietComfort Earbuds II", 0 }, 0, BOH_MODES },
    { { BB_BOSE, 0x402F, "Bose QuietComfort Earbuds", 0, BF_BOSE_BUDS, BO_TWS | BC_NOISE | BC_ANC_LVL, BO_QA, 0, 10, 0, { 0 }, 0 },
      { "QC Earbuds", "QuietComfort Earbuds", 0 }, 8, BOH_MODES | BOH_CNC },
    { { BB_BOSE, 0x4068, "Bose Ultra Open Earbuds", 0, BF_BOSE_BUDS, BO_TWS, 0, 0, 0, 0, { 0 }, 0 },
      { "Ultra Open Earbuds", 0, 0 }, 2, 0 },
};
#define BOSE_NMODELS ((int)(sizeof BOSE_MODELS / sizeof *BOSE_MODELS))
/* any other Bose headphones with the BMAP service: battery and firmware, read-only */
static const struct bo_model BOSE_GENERIC_HEAD = { { BB_BOSE, 0, "Bose", 0, BF_BOSE_HEAD, BO_HEAD | BC_RO, 0, 0, 0, 0, { 0 }, 0 }, { 0 }, 0, 0 };
static const struct bo_model BOSE_GENERIC_BUDS = { { BB_BOSE, 0, "Bose", 0, BF_BOSE_BUDS, BO_TWS | BC_RO, 0, 0, 0, 0, { 0 }, 0 }, { 0 }, 0, 0 };
/* Bose speakers share BMAP but are not headphones: never claimed */
static int bose_speaker(unsigned pid)
{
    static const uint16_t sp[] = { 0x400A, 0x400D, 0x4010, 0x4011, 0x4017, 0x4022, 0x4085, 0xA211, 0xBC58, 0xBC59, 0xBC60, 0xBC61, 0xBC63 };
    for (unsigned i = 0; i < sizeof sp / sizeof *sp; i++) if (sp[i] == pid) return 1;
    return 0;
}
static const struct bo_model *bose_by_id(unsigned pid)
{
    for (int i = 0; i < BOSE_NMODELS; i++) if (BOSE_MODELS[i].m.id == pid) return &BOSE_MODELS[i];
    return 0;
}
static const struct buds_model *bose_model_by_id(unsigned pid) { const struct bo_model *x = bose_by_id(pid); return x ? &x->m : 0; }
static const struct bo_model *bo_of(const struct bud *b)
{
    for (int i = 0; i < BOSE_NMODELS; i++) if (b->m == &BOSE_MODELS[i].m) return &BOSE_MODELS[i];
    return b->m == &BOSE_GENERIC_BUDS.m ? &BOSE_GENERIC_BUDS : &BOSE_GENERIC_HEAD;
}
static int bo_ci(const char *h, const char *n)       /* case-insensitive strstr */
{
    for (; *h; h++) { int i = 0; while (n[i] && h[i] && (h[i] | 32) == (n[i] | 32)) i++; if (!n[i]) return 1; }
    return 0;
}
static const struct buds_model *bose_identify(const struct bd_dev *d)
{
    const char *nm = d->name[0] ? d->name : d->alias;
    unsigned v = 0, p = 0;
    int vid = bd_modalias(d->modalias, &v, &p) && (v == BOSE_VID_BT || v == BOSE_VID_USB);
    int bmap = bd_has_uuid(d, BOSE_UUID_BMAP);
    if (vid && bose_speaker(p)) return 0;
    if (vid) { const struct bo_model *x = bose_by_id(p); if (x) return &x->m; }
    if (!vid && !bmap && !bo_ci(nm, "Bose")) return 0;
    for (int i = 0; i < BOSE_NMODELS; i++)
        for (int k = 0; k < 3 && BOSE_MODELS[i].alias[k]; k++) if (bo_ci(nm, BOSE_MODELS[i].alias[k])) return &BOSE_MODELS[i].m;
    if (!vid && !bmap) return 0;                     /* just "Bose" in the name: a speaker, or not ours */
    if (bo_ci(nm, "SoundLink") || bo_ci(nm, "Speaker") || bo_ci(nm, "S1 Pro")) return 0;
    int buds = bo_ci(nm, "Earbuds") || bo_ci(nm, "Sport") || !strncmp(d->icon, "audio-headset", 13) ? 1 : 0;
    if (strstr(d->icon, "headphones")) buds = 0;
    return buds ? &BOSE_GENERIC_BUDS.m : &BOSE_GENERIC_HEAD.m;
}

/* ---- packets */
static int bo_packet(int fb, int fn, int op, const uint8_t *pl, int n, uint8_t *o, int cap)
{
    if (n < 0 || n > 255 || cap < 4 + n) return -1;
    o[0] = (uint8_t)fb; o[1] = (uint8_t)fn; o[2] = (uint8_t)(op & 0x0F); o[3] = (uint8_t)n;
    if (n) memcpy(o + 4, pl, (size_t)n);
    return 4 + n;
}
struct bo_priv { int qn, qi, await, retries; uint8_t q[16][12]; uint8_t ql[16]; double t_sent, t_batt, t_noise; int steps, step; };
static struct bo_priv *bop(struct bud *b) { return (struct bo_priv *)b->priv.raw; }
static void bo_tx(struct bud *b, const uint8_t *p, int n) { if (b->tx) b->tx(b, p, n); }
static void bo_pump(struct bud *b)
{
    struct bo_priv *p = bop(b);
    if (p->await) return;
    if (p->qi >= p->qn) { p->qi = p->qn = 0; return; }
    bo_tx(b, p->q[p->qi], p->ql[p->qi]);
    p->await = 1; p->t_sent = b->now; p->retries = 0;
}
static void bo_queue(struct bud *b, int fb, int fn, int op, const uint8_t *pl, int n)
{
    struct bo_priv *p = bop(b);
    if (p->qn >= 16 || n > 8) return;
    int k = bo_packet(fb, fn, op, pl, n, p->q[p->qn], 12);
    if (k < 0) return;
    p->ql[p->qn++] = (uint8_t)k;
    bo_pump(b);
}
static void bo_get(struct bud *b, int fb, int fn) { bo_queue(b, fb, fn, BO_GET, 0, 0); }
/* the reads that refresh the noise state of a model */
static void bo_read_noise(struct bud *b, const struct bo_model *x)
{
    if (x->how & BOH_ANR) bo_get(b, 1, 6);
    if (x->how & BOH_CNC) bo_get(b, 1, 5);
    if (x->how & BOH_MODES) bo_get(b, 31, 3);
}
static void bose_start(struct bud *b)
{
    struct bo_priv *p = bop(b); memset(p, 0, sizeof *p);
    const struct bo_model *x = bo_of(b);
    p->steps = 11; p->step = -1; p->t_batt = p->t_noise = b->now;
    if (x->how & BOH_NOTIF) { static const uint8_t nb[5] = { 0x01, 0x00, 0x05, 0x02, 0x37 }; bo_queue(b, 9, 2, BO_SETGET, nb, 5); }
    if (x->how & BOH_INIT) bo_get(b, 0, 1);
    bo_get(b, 0, 3);                                  /* product id: refines a model found by name */
    bo_get(b, 0, 5);                                  /* firmware */
    bo_get(b, 2, 2);                                  /* battery */
    bo_read_noise(b, x);
    bo_get(b, 0, 7);                                  /* serial */
}

/* ---- replies */
static void bo_ascii(char *dst, int cap, const uint8_t *p, int n)
{
    int k = 0;
    for (int i = 0; i < n && k < cap - 1; i++) { if (!p[i]) break; if (p[i] >= 32 && p[i] < 127) dst[k++] = (char)p[i]; }
    dst[k] = 0;
}
/* battery [2.2]: one byte (or [level ff ff 00]) for headphones; earbuds send 4-byte records
 * [level ff ff id]: 1 right, 2 left, 3 case, 4 both buds; 0xFF = unknown */
static void bo_battery(struct bud *b, const uint8_t *d, int n)
{
    struct buds_st *s = &b->s;
    if (n < 1) return;
    int one = -1, both = -1, l = -1, r = -1, c = -1;
    if (n >= 4 && n % 4 == 0) {
        for (int i = 0; i + 3 < n; i += 4) {
            int v = d[i] <= 100 ? d[i] : -1;
            switch (d[i + 3]) { case 0: one = v; break; case 1: r = v; break; case 2: l = v; break; case 3: c = v; break; case 4: both = v; break; default: break; }
        }
    } else one = d[0] <= 100 ? d[0] : -1;
    if (s->caps & BC_BATT_ONE) { s->batt[0] = one >= 0 ? one : both >= 0 ? both : l >= 0 ? l : r; }
    else {
        int agg = both >= 0 ? both : one;
        s->batt[0] = l >= 0 ? l : agg; s->batt[1] = r >= 0 ? r : agg;
        if (c >= 0 || (s->caps & BC_BATT_CASE)) s->batt[2] = c;
    }
    b->changed = 1;
}
static void bo_noise_from_mode(struct bud *b, const struct bo_model *x, int idx)
{
    struct buds_st *s = &b->s;
    s->noise = idx == 0 ? BN_ANC : idx == 1 ? BN_AMBIENT : idx == 2 && (x->how & BOH_IMM) ? BN_ADAPTIVE : -1;   /* others: user modes */
    b->changed = 1;
}
static void bo_handle(struct bud *b, int fb, int fn, int op, const uint8_t *d, int n)
{
    struct buds_st *s = &b->s; struct bo_priv *p = bop(b); const struct bo_model *x = bo_of(b);
    if (op == BO_ERROR) { bud_log(b, "bose: error on [%d.%d]: %d", fb, fn, n ? d[0] : -1); return; }
    if (op != BO_STATUS && op != BO_RESULT) return;
    int id = fb << 8 | fn, known = 1;
    switch (id) {
    case 0x0001: break;                                                /* BMAP version: the link is up */
    case 0x0003:                                                       /* [pid hi, pid lo, variant] */
        if (n >= 2) {
            unsigned pid = (unsigned)(d[0] << 8 | d[1]);
            const struct bo_model *y = bose_by_id(pid);
            if (y && y != x) { bud_log(b, "bose: product 0x%04x = %s", pid, y->m.name); bud_set_model(b, &y->m); if (b->br && b->br->fill) b->br->fill(b); bo_read_noise(b, y); }
            else if (!y) bud_log(b, "bose: unknown product 0x%04x", pid);
        }
        break;
    case 0x0005: bo_ascii(s->fw, sizeof s->fw, d, n); b->changed = 1; break;
    case 0x0007: bo_ascii(s->serial, sizeof s->serial, d, n); b->changed = 1; break;
    case 0x0202: bo_battery(b, d, n); break;
    case 0x0106:                                                       /* QC35 ANR: 0 off, 1 high, 2 wind, 3 low */
        if (n >= 1) {
            if (d[0] == 0) s->noise = BN_OFF;
            else { s->noise = BN_ANC; s->anc_lvl = d[0] == 1 ? 1 : d[0] == 3 ? 0 : -1; }
            b->changed = 1;
        }
        break;
    case 0x0105:                                                       /* CNC [steps, step, flags], step 0 = most cancelling */
        if (n >= 3 && d[0] >= 2) {
            p->steps = d[0]; p->step = d[1] < d[0] ? d[1] : d[0] - 1;
            int top = p->steps - 1, lvl = top - p->step;
            s->anc_lvl = (lvl * (s->anc_max > 0 ? s->anc_max : 10) + top / 2) / top;
            if (!(x->how & BOH_MODES)) s->noise = !(d[2] & 1) ? BN_OFF : p->step >= top ? BN_AMBIENT : BN_ANC;
            b->changed = 1;
        }
        break;
    case 0x1F03: if (n >= 1) bo_noise_from_mode(b, x, d[0]); break;      /* AudioModes current mode */
    case 0x0902: break;                                                /* notifications enabled */
    default: known = 0; bud_unknown(b, (unsigned)id, d, n); break;
    }
    if (known && !b->ready) { b->ready = 1; s->conn = BS_READY; b->changed = 1; bud_log(b, "bose: %s ready", s->model); }
}
static void bose_rx(struct bud *b, const uint8_t *in, int n)
{
    struct bo_priv *p = bop(b);
    if (n > (int)sizeof b->rbuf - b->rn) { b->rn = 0; if (n > (int)sizeof b->rbuf) return; }
    memcpy(b->rbuf + b->rn, in, (size_t)n); b->rn += n;
    int i = 0;
    while (b->rn - i >= 4) {
        const uint8_t *q = b->rbuf + i;
        if (q[0] == 0xFF && q[1] == 0x55) { if (b->rn - i < 6) break; i += 6; continue; }   /* status beacon ff 55 02 00 ee 10 */
        int op = q[2] & 0x0F, len = q[3];
        if (op > BO_PROC) { i++; continue; }                          /* not a packet start: resync */
        if (b->rn - i < 4 + len) break;
        int fb = q[0], fn = q[1];
        bo_handle(b, fb, fn, op, q + 4, len);
        if (p->await && p->qi < p->qn && p->q[p->qi][0] == fb && p->q[p->qi][1] == fn && op != BO_SETGET && op != BO_GET) {
            p->await = 0; p->qi++; bo_pump(b);
        }
        i += 4 + len;
    }
    if (i > 0) { if (i > b->rn) i = b->rn; memmove(b->rbuf, b->rbuf + i, (size_t)(b->rn - i)); b->rn -= i; }
}
static void bose_tick(struct bud *b, double now)
{
    struct bo_priv *p = bop(b); const struct bo_model *x = bo_of(b);
    if (p->await && now - p->t_sent > 1500) {
        if (p->retries < 1) { p->retries++; p->t_sent = now; bo_tx(b, p->q[p->qi], p->ql[p->qi]); }
        else { bud_log(b, "bose: [%d.%d] unanswered, skipped", p->q[p->qi][0], p->q[p->qi][1]); p->await = 0; p->qi++; bo_pump(b); }
    }
    if (!b->ready || p->await || p->qi < p->qn) return;
    if (now - p->t_batt > 60000) { p->t_batt = now; bo_get(b, 2, 2); }
    else if (now - p->t_noise > 20000) { p->t_noise = now; bo_read_noise(b, x); }   /* changed with the buttons */
}

/* ---- commands (only the confirmed writes) */
static int bo_step_of(const struct bo_priv *p, int lvl, int max)
{
    int top = (p->steps >= 2 ? p->steps : 11) - 1;
    return top - (lvl * top + max / 2) / max;
}
static int bose_cmd(struct bud *b, const struct bcmd *c)
{
    struct buds_st *s = &b->s; struct bo_priv *p = bop(b); const struct bo_model *x = bo_of(b); uint8_t pl[2];
    if (s->caps & BC_RO) return BE_NOTSUP;
    int amax = s->anc_max > 0 ? s->anc_max : 10, top = (p->steps >= 2 ? p->steps : 11) - 1;
    switch (c->op) {
    case BCMD_NOISE: {
        int m = c->a;
        if (!(s->caps & BC_NOISE)) return BE_NOTSUP;
        if (m < 0 || m >= BN_N || !(s->noise_mask & BUDS_MASK(m))) return BE_RANGE;
        if (x->how & BOH_ANR) {
            pl[0] = m == BN_OFF ? 0 : s->anc_lvl == 0 ? 3 : 1;
            bo_queue(b, 1, 6, BO_SETGET, pl, 1);
            if (m == BN_ANC && s->anc_lvl < 0) s->anc_lvl = 1;
        } else if (x->how & BOH_MODES) {
            pl[0] = m == BN_ANC ? 0 : m == BN_AMBIENT ? 1 : 2; pl[1] = 0;      /* silent switch (no voice prompt) */
            bo_queue(b, 31, 3, BO_START, pl, 2);
        } else if (x->how & BOH_CNC) {
            int lvl = s->anc_lvl > 0 ? s->anc_lvl : amax;
            pl[0] = (uint8_t)(m == BN_AMBIENT ? top : bo_step_of(p, lvl, amax)); pl[1] = 1;
            if (m == BN_ANC && pl[0] >= top) pl[0] = 0;                        /* "ANC" at the Aware step: full ANC */
            bo_queue(b, 1, 5, BO_SETGET, pl, 2);
        } else return BE_NOTSUP;
        s->noise = m; b->changed = 1;
        return BE_OK;
    }
    case BCMD_ANCLVL:
        if (!(s->caps & BC_ANC_LVL)) return BE_NOTSUP;
        if (c->a < 0 || c->a > s->anc_max) return BE_RANGE;
        if (x->how & BOH_ANR) { pl[0] = c->a ? 1 : 3; bo_queue(b, 1, 6, BO_SETGET, pl, 1); s->noise = BN_ANC; }
        else if (x->how & BOH_CNC) {
            pl[0] = (uint8_t)bo_step_of(p, c->a, amax); pl[1] = 1;
            bo_queue(b, 1, 5, BO_SETGET, pl, 2);
            if (!(x->how & BOH_MODES)) s->noise = pl[0] >= top ? BN_AMBIENT : BN_ANC;
        } else return BE_NOTSUP;
        s->anc_lvl = c->a; b->changed = 1;
        return BE_OK;
    default: return BE_NOTSUP;
    }
}
static const char *bose_uuid(const struct bud *b) { (void)b; return BOSE_UUID_BMAP; }
static int bose_channel(const struct bud *b) { return bo_of(b)->chan; }   /* 0: SDP of the BMAP UUID */
static const struct buds_brand BRAND_BOSE = { BB_BOSE, "bose", bose_identify, BT_RFCOMM, 0, bose_uuid, bose_start, bose_rx, bose_cmd, bose_tick, 0, 0, bose_channel };
#endif
