/* buds_soundcore.inc.c - Anker Soundcore headphones over RFCOMM, brand module of hibybudsd.
 * Pure protocol code: bytes in, bytes out through struct bud (buds_core.inc.c).
 *
 * Facts from the public OpenSCQ30 project (github.com/Oppzippy/OpenSCQ30, GPL-3.0: facts only,
 * no code), written in our own words in docs/HEADPHONES.md section 10.1.
 *   Service: a vendor RFCOMM UUID of the family 0cf12d31-fac3-4553-bd80-d6832e7xxxxx (the last
 *   20 bits vary per model: we pick the one BlueZ lists).
 *   Host -> buds: 08 EE 00 00 00 | command (2 bytes) | total length LE16 | body | checksum
 *   Buds -> host: 09 FF 00 00 01 | command | total length LE16 | body | checksum
 *   total length counts the whole packet including the checksum; checksum = sum of all the
 *   previous bytes mod 256.
 *   01 01 state: battery, EQ, ... in a per-model layout (SC_LAYOUTS below); 01 03 battery level
 *   (single, or L R); 01 04 charging; 01 05 firmware + serial; 06 01 / 06 81 sound modes
 *   {ambient, ANC mode, transparency, custom}; 02 81 set EQ {preset id LE16, per channel the
 *   band gains as 120 + tenths of dB}.
 *   Battery levels are steps 0..max (5 on most models, 10 or 100 on some), shown as
 *   (level + add) * 100 / max.
 *   The serial number starts with the 4 model digits (A3951 -> "3951..."): a renamed device that
 *   BlueZ only shows with the Soundcore UUID still gets its model.
 * Writes: sound modes only on the models whose sound-mode block is the common one (layout bit 0);
 * EQ presets only on the over-ears with the common 1-channel 8-band EQ (SC_LAYOUTS eq_w). The
 * rest is read-only (BC_RO / BC_EQ_RO) until a capture confirms it. HearID, buttons: not
 * implemented. */
#ifndef BUDS_SOUNDCORE_INC_C
#define BUDS_SOUNDCORE_INC_C
#include "buds_core.inc.c"

#define SC_UUID_PREFIX "0cf12d31-fac3-4553-bd80-d6832e7"     /* + 5 hex digits */
enum { SC_AMB_ANC = 0, SC_AMB_TRANSP = 1, SC_AMB_NORMAL = 2 };   /* ambient sound mode byte */
enum { SC_NC_TRANSPORT = 0, SC_NC_OUTDOOR = 1, SC_NC_INDOOR = 2, SC_NC_CUSTOM = 3 };
#define SC_M3 (BUDS_MASK(BN_OFF) | BUDS_MASK(BN_ANC) | BUDS_MASK(BN_AMBIENT))
#define SC_M2 (BUDS_MASK(BN_OFF) | BUDS_MASK(BN_AMBIENT))
#define SC_HEAD (BC_BATT_ONE | BC_FW | BC_EQ)
#define SC_TWS (BC_BATT_LR | BC_FW | BC_EQ)
#define SC_NZ (BC_NOISE | BC_ANC_LVL)
#define SC_EQ_N 22                                           /* presets 0x00..0x15; 22 = custom */
/* id = model number (A3028 -> 0x3028); layout bit 0 = sound-mode writes verified (common block).
 * Order matters for the name match: longer names before their prefixes. */
static const struct buds_model SOUNDCORE_MODELS[] = {
    { BB_SOUNDCORE, 0x3954, "Soundcore Liberty 4 Pro", "Liberty 4 Pro", BF_BUDS, SC_TWS | SC_NZ | BC_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3947, "Soundcore Liberty 4 NC", "Liberty 4 NC", BF_BUDS, SC_TWS | SC_NZ | BC_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3953, "Soundcore Liberty 4", "Liberty 4", BF_BUDS, SC_TWS | SC_NZ | BC_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3957, "Soundcore Liberty 5", "Liberty 5", BF_BUDS, SC_TWS | BC_BATT_CASE | SC_NZ | BC_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3952, "Soundcore Liberty 3 Pro", "Liberty 3 Pro", BF_BUDS, SC_TWS | SC_NZ | BC_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3951, "Soundcore Liberty Air 2 Pro", "Liberty Air 2 Pro", BF_PODS, SC_TWS | SC_NZ | BC_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3930, "Soundcore Liberty 2 Pro+", "Liberty 2 Pro+", BF_BUDS, SC_TWS | BC_NOISE | BC_EQ_RO, SC_M2, 0, 0, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3909, "Soundcore Liberty 2 Pro", "Liberty 2 Pro", BF_BUDS, BC_BATT_LR | BC_FW, 0, 0, 0, 0, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3936, "Soundcore Space A40", "Space A40", BF_BUDS, SC_TWS | SC_NZ | BC_EQ_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3939, "Soundcore Life P3", "Life P3", BF_BUDS, SC_TWS | SC_NZ | BC_EQ_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3945, "Soundcore Life Note 3S", "Life Note 3S", BF_BUDS, SC_TWS, 0, 0, 0, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3933, "Soundcore Life Note 3", "Life Note 3", BF_BUDS, SC_TWS | SC_NZ | BC_EQ_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3935, "Soundcore Life A2 NC", "Life A2 NC", BF_BUDS, SC_TWS | SC_NZ | BC_EQ_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3931, "Soundcore Life Dot 2 NC", "Life Dot 2 NC", BF_BUDS, SC_TWS | SC_NZ | BC_EQ_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3926, "Soundcore Life Dot 2S", "Life Dot 2S", BF_BUDS, SC_TWS | SC_NZ | BC_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3944, "Soundcore Life P2 Mini", "Life P2 Mini", BF_BUDS, SC_TWS, 0, 0, 0, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3955, "Soundcore P40i", "P40i", BF_BUDS, SC_TWS | BC_BATT_CASE | SC_NZ | BC_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3959, "Soundcore P30i / R50i NC", "P30i", BF_BUDS, SC_TWS | SC_NZ | BC_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3949, "Soundcore P20i / P25i / R50i", "P20i", BF_BUDS, SC_TWS, 0, 0, 0, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3948, "Soundcore A20i", "A20i", BF_BUDS, SC_TWS, 0, 0, 0, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3968, "Soundcore Sport X20", "Sport X20", BF_BUDS, SC_TWS | BC_BATT_CASE | SC_NZ | BC_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3876, "Soundcore V20i", "V20i", BF_BUDS, SC_TWS, 0, 0, 0, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3330, "Soundcore C30i", "C30i", BF_BUDS, BC_BATT_LR | BC_BATT_CASE | BC_FW, 0, 0, 0, 0, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3388, "Soundcore AeroClip", "AeroClip", BF_BUDS, BC_BATT_LR | BC_BATT_CASE | BC_FW, 0, 0, 0, 0, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3031, "Soundcore Vortex", "Vortex", BF_BUDS, SC_TWS | SC_NZ | BC_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3040, "Soundcore Space Q45", "Space Q45", BF_HEAD, SC_HEAD | SC_NZ | BC_EQ_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3062, "Soundcore Space One Pro", "Space One Pro", BF_HEAD, SC_HEAD | SC_NZ | BC_EQ_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3035, "Soundcore Space One", "Space One", BF_HEAD, SC_HEAD | SC_NZ | BC_EQ_RO, SC_M3, 0, 2, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3027, "Soundcore Life Q35", "Life Q35", BF_HEAD, SC_HEAD | SC_NZ, SC_M3, 0, 2, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3030, "Soundcore Life Tune Pro", "Life Tune Pro", BF_HEAD, SC_HEAD | SC_NZ, SC_M3, 0, 2, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3029, "Soundcore Life Tune", "Life Tune", BF_HEAD, SC_HEAD | SC_NZ, SC_M3, 0, 2, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3028, "Soundcore Life Q30", "Q30", BF_HEAD, SC_HEAD | SC_NZ, SC_M3, 0, 2, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3033, "Soundcore Life 2 Neo", "Life 2 Neo", BF_HEAD, SC_HEAD, 0, 0, 0, SC_EQ_N, { 0 }, 0 },
    { BB_SOUNDCORE, 0x3004, "Soundcore Q20i", "Q20i", BF_HEAD, SC_HEAD | BC_NOISE | BC_EQ_RO, SC_M3, 0, 0, SC_EQ_N, { 0 }, 1 },
    { BB_SOUNDCORE, 0x3005, "Soundcore Q11i", "Q11i", BF_HEAD, SC_HEAD, 0, 0, 0, SC_EQ_N, { 0 }, 0 },
};
static const struct buds_model SOUNDCORE_GENERIC = { BB_SOUNDCORE, 0, "Soundcore", 0, BF_BUDS, BC_BATT_LR | BC_BATT_ONE | BC_FW, 0, 0, 0, 0, { 0 }, 0 };

/* Where things are in each model's 01 01 state packet (offsets in the body) and how its battery
 * levels count. bk: battery block = SCB_* at boff; case_off / eq_off < 0: not there (or behind
 * variable-length fields: left for captures). eq_ch channels of eq_bands gains follow the preset
 * id. eq_w: the 02 81 write is the documented common one (1 channel, 8 bands). */
enum { SCB_SINGLE, SCB_LEVEL, SCB_DUAL, SCB_DUAL_LEVEL };   /* {lvl, chg} {lvl} {L, R, chgL, chgR} {L, R} */
struct sc_layout { uint16_t id; uint8_t bk, boff, bmax, badd; int8_t case_off; uint8_t case_max, case_add; int8_t eq_off; uint8_t eq_ch, eq_bands, eq_w; };
static const struct sc_layout SC_LAYOUTS[] = {
    { 0x3004, SCB_SINGLE, 0, 5, 0, -1, 0, 0, 2, 1, 10, 0 },
    { 0x3005, SCB_SINGLE, 0, 10, 1, -1, 0, 0, 23, 1, 10, 0 },     /* battery, fw 5, serial 16, EQ */
    { 0x3027, SCB_SINGLE, 0, 5, 0, -1, 0, 0, 2, 1, 8, 1 },
    { 0x3028, SCB_SINGLE, 0, 5, 0, -1, 0, 0, 2, 1, 8, 1 },
    { 0x3029, SCB_SINGLE, 0, 5, 0, -1, 0, 0, 2, 1, 8, 1 },
    { 0x3030, SCB_SINGLE, 0, 5, 0, -1, 0, 0, 2, 1, 8, 1 },
    { 0x3033, SCB_SINGLE, 0, 5, 0, -1, 0, 0, 2, 1, 8, 1 },
    { 0x3035, SCB_LEVEL, 0, 5, 0, -1, 0, 0, 22, 1, 10, 0 },       /* level, fw 5, serial 16, EQ */
    { 0x3040, SCB_LEVEL, 0, 5, 0, -1, 0, 0, 22, 1, 10, 0 },
    { 0x3062, SCB_SINGLE, 0, 10, 1, -1, 0, 0, 23, 1, 10, 0 },
    { 0x3031, SCB_DUAL, 2, 5, 0, -1, 0, 0, 6, 2, 8, 0 },          /* TWS status 2, battery 4, EQ */
    { 0x3909, SCB_DUAL, 2, 5, 0, -1, 0, 0, -1, 0, 0, 0 },
    { 0x3926, SCB_DUAL, 2, 5, 0, -1, 0, 0, 6, 2, 8, 0 },
    { 0x3930, SCB_DUAL, 2, 5, 0, -1, 0, 0, 6, 2, 8, 0 },
    { 0x3931, SCB_DUAL, 2, 5, 0, -1, 0, 0, 6, 2, 8, 0 },
    { 0x3935, SCB_DUAL, 2, 5, 0, -1, 0, 0, 6, 2, 8, 0 },
    { 0x3951, SCB_DUAL, 2, 5, 0, -1, 0, 0, 6, 2, 8, 0 },
    { 0x3933, SCB_DUAL, 2, 5, 0, -1, 0, 0, 32, 2, 10, 0 },        /* + dual fw 10, serial 16 */
    { 0x3939, SCB_DUAL, 2, 5, 0, -1, 0, 0, 32, 2, 10, 0 },
    { 0x3936, SCB_DUAL, 2, 5, 0, -1, 0, 0, 32, 2, 10, 0 },
    { 0x3944, SCB_DUAL, 2, 5, 0, -1, 0, 0, 32, 1, 10, 0 },
    { 0x3945, SCB_DUAL, 2, 5, 0, -1, 0, 0, 32, 2, 10, 0 },
    { 0x3947, SCB_DUAL, 2, 5, 0, -1, 0, 0, 32, 2, 10, 0 },
    { 0x3948, SCB_DUAL, 2, 5, 0, -1, 0, 0, 32, 1, 10, 0 },
    { 0x3949, SCB_DUAL, 2, 5, 0, -1, 0, 0, 32, 1, 10, 0 },
    { 0x3952, SCB_DUAL, 2, 5, 0, -1, 0, 0, 32, 2, 10, 0 },
    { 0x3953, SCB_DUAL, 2, 5, 0, -1, 0, 0, 32, 2, 10, 0 },
    { 0x3959, SCB_DUAL, 2, 10, 0, -1, 0, 0, 32, 2, 10, 0 },
    { 0x3954, SCB_DUAL, 2, 100, 0, -1, 0, 0, -1, 0, 0, 0 },       /* case behind its own fw/serial */
    { 0x3955, SCB_DUAL, 2, 5, 0, 32, 5, 0, 33, 2, 10, 0 },        /* + case level, then EQ */
    { 0x3957, SCB_DUAL, 2, 10, 1, 32, 10, 1, 33, 2, 10, 0 },
    { 0x3968, SCB_DUAL, 2, 5, 0, 32, 5, 0, 33, 2, 10, 0 },
    { 0x3330, SCB_DUAL_LEVEL, 2, 5, 0, 30, 5, 0, -1, 0, 0, 0 },   /* TWS 2, levels 2, fw 10, serial 16, case */
    { 0x3388, SCB_DUAL_LEVEL, 2, 10, 1, 30, 10, 1, -1, 0, 0, 0 },
    { 0x3876, SCB_DUAL_LEVEL, 2, 10, 1, -1, 0, 0, 30, 2, 10, 0 },
};
static const struct sc_layout *sc_layout(int id)
{
    for (unsigned i = 0; i < sizeof SC_LAYOUTS / sizeof *SC_LAYOUTS; i++) if (SC_LAYOUTS[i].id == id) return &SC_LAYOUTS[i];
    return 0;
}
/* EQ presets: gains of the 8 bands (100 Hz .. 12.8 kHz) in tenths of dB, by preset id (names in
 * buds_core.inc.c BUDS_EQ_SOUNDCORE, same order) */
static const signed char SC_EQ_PRESETS[SC_EQ_N][8] = {
    { 0, 0, 0, 0, 0, 0, 0, 0 }, { 40, 10, 20, 20, 40, 40, 40, 20 }, { 40, 30, 10, 0, 0, 0, 0, 0 }, { -40, -30, -10, 0, 0, 0, 0, 0 },
    { 30, 30, -20, -20, 0, 20, 30, 40 }, { -30, 20, 40, 40, 30, 20, 0, -20 }, { 20, -30, -10, 10, 20, 20, 10, -30 }, { 20, 10, 30, 30, 20, -20, -40, -50 },
    { 30, 20, -20, 20, 10, 20, 30, 30 }, { -20, -20, -10, 0, 0, 0, -20, -20 }, { 20, 30, -10, -10, 20, -10, 20, 30 }, { 20, 20, -20, -20, 0, 20, 30, 40 },
    { 0, 0, -20, -20, -20, 0, 30, 50 }, { -10, 20, 40, 30, 0, -20, 20, 10 }, { 0, 30, 30, 20, 40, 50, 30, 40 }, { -10, 10, 30, 30, 10, -10, -20, -30 },
    { 60, 20, -20, -20, 20, 30, 30, 40 }, { 30, 20, -10, -10, 10, 30, 30, 30 }, { 40, 30, 10, 0, -20, -30, -40, -40 }, { -30, -20, 10, 20, 20, 10, 0, -30 },
    { -20, -20, -20, -10, 10, 20, 20, 40 }, { 0, 0, 0, -20, -30, -40, -40, -60 },
};
#define SC_EQ_CUSTOM_ID 0xFEFE

static const char *sc_pick_uuid(const struct bd_dev *d)
{
    for (int i = 0; i < d->nuuid; i++) {
        const char *u = d->uuid[i]; int ok = 1;
        for (int k = 0; SC_UUID_PREFIX[k]; k++) { int c = u[k] >= 'A' && u[k] <= 'Z' ? u[k] + 32 : u[k]; if (c != SC_UUID_PREFIX[k]) { ok = 0; break; } }
        if (ok && strlen(u) == 36) return u;
    }
    return 0;
}
static const struct buds_model *sc_model_by_id(int id)
{
    for (unsigned i = 0; i < sizeof SOUNDCORE_MODELS / sizeof *SOUNDCORE_MODELS; i++) if (SOUNDCORE_MODELS[i].id == id) return &SOUNDCORE_MODELS[i];
    return 0;
}
static const struct buds_model *sc_identify(const struct bd_dev *d)
{
    const char *nm = d->name[0] ? d->name : d->alias;
    int uuid = sc_pick_uuid(d) != 0, named = strstr(nm, "Soundcore") || strstr(nm, "soundcore") || !strncmp(nm, "Anker", 5);
    if (!uuid && !named) return 0;
    for (unsigned i = 0; i < sizeof SOUNDCORE_MODELS / sizeof *SOUNDCORE_MODELS; i++) if (strstr(nm, SOUNDCORE_MODELS[i].match)) return &SOUNDCORE_MODELS[i];
    /* the same hardware sold under other names */
    static const struct { const char *match; uint16_t id; } alias[] = { { "R50i NC", 0x3959 }, { "P25i", 0x3949 }, { "R50i", 0x3949 } };
    for (unsigned i = 0; i < sizeof alias / sizeof *alias; i++) if (strstr(nm, alias[i].match)) return sc_model_by_id(alias[i].id);
    return uuid ? &SOUNDCORE_GENERIC : 0;
}
static const char *sc_uuid(const struct bud *b) { return b->uuid[0] ? b->uuid : SC_UUID_PREFIX "00000"; }
struct sc_priv { int nc, transp, custom; };
static struct sc_priv *scp(struct bud *b) { return (struct sc_priv *)b->priv.raw; }

/* packet builder (direction 0 host -> buds, 1 buds -> host); returns length or -1 */
static int sc_packet(int inbound, int c0, int c1, const uint8_t *body, int n, uint8_t *o, int cap)
{
    int tot = 5 + 2 + 2 + n + 1;
    if (n < 0 || tot > cap || tot > 0xFFFF) return -1;
    static const uint8_t ho[5] = { 0x08, 0xEE, 0x00, 0x00, 0x00 }, hi[5] = { 0x09, 0xFF, 0x00, 0x00, 0x01 };
    memcpy(o, inbound ? hi : ho, 5);
    o[5] = (uint8_t)c0; o[6] = (uint8_t)c1; o[7] = (uint8_t)tot; o[8] = (uint8_t)(tot >> 8);
    if (n) memcpy(o + 9, body, (size_t)n);
    unsigned s = 0; for (int i = 0; i < tot - 1; i++) s += o[i];
    o[tot - 1] = (uint8_t)s;
    return tot;
}
static int sc_send(struct bud *b, int c0, int c1, const uint8_t *body, int n)
{
    uint8_t p[64]; int k = sc_packet(0, c0, c1, body, n, p, sizeof p);
    if (k < 0 || !b->tx) return BE_IO;
    return b->tx(b, p, k) == k ? BE_OK : BE_IO;
}
static void sc_start(struct bud *b)
{
    struct sc_priv *p = scp(b); p->nc = SC_NC_INDOOR; p->transp = 1; p->custom = 0;
    sc_send(b, 0x01, 0x01, 0, 0);                  /* state */
    sc_send(b, 0x01, 0x03, 0, 0);                  /* battery level */
    sc_send(b, 0x01, 0x04, 0, 0);                  /* charging */
    sc_send(b, 0x01, 0x05, 0, 0);                  /* firmware + serial */
}
/* level steps -> %: by the model's scale; without a layout, a guess (0..5 steps, newer 0..10) [I] */
static int sc_pct(int v, int max, int add)
{
    if (max) { int p = (v + add) * 100 / max; return p < 0 ? 0 : p > 100 ? 100 : p; }
    return v <= 5 ? v * 20 : v <= 10 ? v * 10 : v <= 100 ? v : -1;
}
static int sc_level(const struct bud *b, int v) { const struct sc_layout *L = sc_layout(b->s.model_id); return sc_pct(v, L ? L->bmax : 0, L ? L->badd : 0); }
/* our ANC level 0 light .. 2 strongest <-> Soundcore ANC mode (indoor, outdoor, transport) */
static int sc_lvl_from_nc(int nc) { return nc == SC_NC_INDOOR ? 0 : nc == SC_NC_OUTDOOR ? 1 : nc == SC_NC_TRANSPORT ? 2 : -1; }
static int sc_nc_from_lvl(int l) { return l <= 0 ? SC_NC_INDOOR : l == 1 ? SC_NC_OUTDOOR : SC_NC_TRANSPORT; }
static void sc_fill(struct bud *b);
/* "3951AB..." -> 0x3951 (the serial starts with the model digits) */
static void sc_serial_model(struct bud *b)
{
    const char *s = b->s.serial; int id = 0;
    for (int i = 0; i < 4; i++) { if (s[i] < '0' || s[i] > '9') return; id = id << 4 | (s[i] - '0'); }
    if (b->m != &SOUNDCORE_GENERIC) return;
    const struct buds_model *m = sc_model_by_id(id);
    if (!m) return;
    bud_set_model(b, m); sc_fill(b);
    bud_log(b, "soundcore: model %s from the serial number", m->name);
}
/* EQ block: preset id LE16, then channel 1 gains (120 + tenths of dB) */
static void sc_eq_parse(struct bud *b, const uint8_t *d, int n, int bands)
{
    struct buds_st *s = &b->s;
    if (n < 2) return;
    int id = d[0] | d[1] << 8;
    s->eq = id < SC_EQ_N ? id : id == SC_EQ_CUSTOM_ID ? SC_EQ_N : -1;
    if (n >= 2 + bands && bands >= 8) {
        s->nbands = 8;
        for (int i = 0; i < 8; i++) { int t = d[2 + i] - 120; s->bands[i] = (t >= 0 ? t + 5 : t - 5) / 10; }
    }
}
/* 01 01: the model's state layout (SC_LAYOUTS); anything else is logged once for captures */
static void sc_state(struct bud *b, const uint8_t *d, int n)
{
    struct buds_st *s = &b->s; const struct sc_layout *L = sc_layout(s->model_id);
    if (!L) { bud_unknown(b, 0x0101, d, n); return; }
    const uint8_t *q = d + L->boff; int left = n - L->boff;
    switch (L->bk) {
    case SCB_SINGLE: if (left >= 2) { s->batt[0] = sc_pct(q[0], L->bmax, L->badd); s->chg[0] = q[1] != 0; } break;
    case SCB_LEVEL: if (left >= 1) s->batt[0] = sc_pct(q[0], L->bmax, L->badd); break;
    case SCB_DUAL:
        if (left >= 4) { for (int i = 0; i < 2; i++) { s->batt[i] = sc_pct(q[i], L->bmax, L->badd); s->chg[i] = q[2 + i] != 0; } }
        break;
    case SCB_DUAL_LEVEL: if (left >= 2) for (int i = 0; i < 2; i++) s->batt[i] = sc_pct(q[i], L->bmax, L->badd); break;
    }
    if (L->case_off >= 0 && n > L->case_off) s->batt[2] = sc_pct(d[L->case_off], L->case_max, L->case_add);
    if (L->eq_off >= 0 && n >= L->eq_off + 2) sc_eq_parse(b, d + L->eq_off, n - L->eq_off, L->eq_bands);
    if (L->boff == 2 && n >= 2 && !d[1]) { bud_log(b, "soundcore: one bud only (TWS link down)"); }
    b->ready = 1; b->changed = 1;
}
static void sc_msg(struct bud *b, int c0, int c1, const uint8_t *d, int n)
{
    struct buds_st *s = &b->s; struct sc_priv *p = scp(b);
    int cmd = c0 << 8 | c1;
    switch (cmd) {
    case 0x0101: sc_state(b, d, n); break;
    case 0x0103:
        if (n == 1 || (s->caps & BC_BATT_ONE && !(s->caps & BC_BATT_LR))) { if (n >= 1) s->batt[0] = sc_level(b, d[0]); }
        else if (n >= 2) { s->batt[0] = sc_level(b, d[0]); s->batt[1] = sc_level(b, d[1]); }
        b->ready = 1; b->changed = 1;
        break;
    case 0x0104:
        if (n >= 1) s->chg[0] = d[0] != 0;
        if (n >= 2) s->chg[1] = d[1] != 0;
        b->changed = 1;
        break;
    case 0x0105: {                                 /* firmware version(s) and serial, ASCII */
        char run[40]; int k = 0, firstfw = 1;
        if (n >= 26 && d[2] == '.' && d[7] == '.') {   /* two "NN.NN" versions then the 16-byte serial */
            char v[17]; memcpy(v, d, 5); v[5] = 0; buds_cpy(s->fw, sizeof s->fw, v);
            memcpy(v, d + 10, 16); v[16] = 0; buds_cpy(s->serial, sizeof s->serial, v);
            n = 0;                                 /* nothing left to guess */
        }
        for (int i = 0; i <= n && n; i++) {
            int c = i < n ? d[i] : 0;
            if (c > 32 && c < 127 && k < 39) { run[k++] = (char)c; continue; }
            run[k] = 0;
            if (k >= 12 && !s->serial[0]) buds_cpy(s->serial, sizeof s->serial, run);
            else if (k >= 3 && strchr(run, '.') && firstfw) { buds_cpy(s->fw, sizeof s->fw, run); firstfw = 0; }
            k = 0;
        }
        /* fixed layout seen in practice: two 5-byte versions then a 16-byte serial [I] */
        if (!s->fw[0] && n >= 10) { char v[6]; memcpy(v, d, 5); v[5] = 0; buds_cpy(s->fw, sizeof s->fw, v); }
        if (!s->serial[0] && n >= 26) { char v[17]; memcpy(v, d + 10, 16); v[16] = 0; buds_cpy(s->serial, sizeof s->serial, v); }
        if (s->serial[0]) sc_serial_model(b);
        b->changed = 1;
        break;
    }
    case 0x0601:                                   /* sound modes */
        if (n >= 4) {
            s->noise = d[0] == SC_AMB_ANC ? BN_ANC : d[0] == SC_AMB_TRANSP ? BN_AMBIENT : d[0] == SC_AMB_NORMAL ? BN_OFF : -1;
            p->nc = d[1]; p->transp = d[2]; p->custom = d[3];
            if (sc_lvl_from_nc(d[1]) >= 0) s->anc_lvl = sc_lvl_from_nc(d[1]);
            b->changed = 1;
        }
        break;
    default: bud_unknown(b, (unsigned)cmd, d, n); break;   /* and the rest: logged once */
    }
    if (b->changed) s->conn = BS_READY;
}
static void sc_rx(struct bud *b, const uint8_t *p, int n)
{
    if (n > (int)sizeof b->rbuf - b->rn) { b->rn = 0; if (n > (int)sizeof b->rbuf) return; }
    memcpy(b->rbuf + b->rn, p, (size_t)n); b->rn += n;
    int i = 0;
    while (i < b->rn) {
        const uint8_t *f = b->rbuf + i; int left = b->rn - i;
        if (f[0] != 0x09) { i++; continue; }
        if (left < 10) break;
        if (f[1] != 0xFF || f[2] != 0x00 || f[3] != 0x00 || f[4] != 0x01) { i++; continue; }
        int tot = f[7] | f[8] << 8;
        if (tot < 10 || tot > (int)sizeof b->rbuf) { i++; continue; }
        if (left < tot) break;
        unsigned s = 0; for (int k = 0; k < tot - 1; k++) s += f[k];
        if ((uint8_t)s != f[tot - 1]) { bud_log(b, "soundcore: bad checksum"); i++; continue; }
        sc_msg(b, f[5], f[6], f + 9, tot - 10);
        i += tot;
    }
    if (i > 0) { memmove(b->rbuf, b->rbuf + i, (size_t)(b->rn - i)); b->rn -= i; }
}
/* 02 81 for the common 1-channel 8-band EQ: preset id + its gains */
static int sc_eq_body(int preset, uint8_t *o)
{
    if (preset < 0 || preset >= SC_EQ_N) return -1;
    o[0] = (uint8_t)preset; o[1] = 0;
    for (int i = 0; i < 8; i++) o[2 + i] = (uint8_t)(120 + SC_EQ_PRESETS[preset][i]);
    return 10;
}
static int sc_cmd(struct bud *b, const struct bcmd *c)
{
    struct buds_st *s = &b->s; struct sc_priv *p = scp(b);
    if (c->op == BCMD_EQ) {
        const struct sc_layout *L = sc_layout(s->model_id);
        if (!(s->caps & BC_EQ) || (s->caps & (BC_RO | BC_EQ_RO)) || !L || !L->eq_w) return BE_NOTSUP;
        uint8_t body[10]; if (sc_eq_body(c->a, body) < 0) return BE_RANGE;
        int r = sc_send(b, 0x02, 0x81, body, 10);
        if (r == BE_OK) {
            s->eq = c->a; s->nbands = 8;
            for (int i = 0; i < 8; i++) { int t = SC_EQ_PRESETS[c->a][i]; s->bands[i] = (t >= 0 ? t + 5 : t - 5) / 10; }
            b->changed = 1;
        }
        return r;
    }
    if (c->op != BCMD_NOISE && c->op != BCMD_ANCLVL) return BE_NOTSUP;
    if (!(s->caps & BC_NOISE) || (s->caps & BC_RO)) return BE_NOTSUP;
    int mode = c->op == BCMD_NOISE ? c->a : BN_ANC, nc = c->op == BCMD_ANCLVL ? sc_nc_from_lvl(c->a) : (p->nc <= 2 ? p->nc : SC_NC_INDOOR);
    if (mode < 0 || mode >= BN_N || !(s->noise_mask & BUDS_MASK(mode))) return BE_RANGE;
    if (c->op == BCMD_ANCLVL && (!(s->caps & BC_ANC_LVL) || c->a < 0 || c->a > 2)) return BE_RANGE;
    uint8_t body[4] = { (uint8_t)(mode == BN_ANC ? SC_AMB_ANC : mode == BN_AMBIENT ? SC_AMB_TRANSP : SC_AMB_NORMAL), (uint8_t)nc, (uint8_t)p->transp, (uint8_t)p->custom };
    int r = sc_send(b, 0x06, 0x81, body, 4);
    if (r == BE_OK) { s->noise = mode; if (c->op == BCMD_ANCLVL) s->anc_lvl = c->a; p->nc = nc; b->changed = 1; }
    return r;
}
/* models whose writes are not verified stay read-only even if BC_RO was cleared elsewhere; the
 * EQ is read-only where the 02 81 layout is not the documented common one */
static void sc_fill(struct bud *b)
{
    struct buds_st *s = &b->s;
    if (b->m && b->m->noise_mask && !(b->m->layout & 1)) s->caps |= BC_RO;
    if (s->caps & BC_EQ) {
        const struct sc_layout *L = sc_layout(s->model_id);
        s->eq_set = ES_SOUNDCORE;
        if (!L || L->eq_off < 0) s->caps &= ~BC_EQ;
        else if (!L->eq_w) s->caps |= BC_EQ_RO;
    }
}
static const struct buds_brand BRAND_SOUNDCORE = { BB_SOUNDCORE, "soundcore", sc_identify, BT_RFCOMM, 0, sc_uuid, sc_start, sc_rx, sc_cmd, 0, sc_fill, sc_pick_uuid, 0 };
#endif
