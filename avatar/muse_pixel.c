// Copyright (c) Meta Platforms, Inc. and affiliates.

#include "muse_pixel.h"
#include "muse_speaking.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define W MUSE_PX_W
#define H MUSE_PX_H
#define TAU 6.2831853f

/* ---------------------------------------------------------------------------
 * Palette
 * ------------------------------------------------------------------------- */

enum {
    C_BG = 0,
    C_OUT,       /* outline */
    C_OUT2,      /* soft outline where the hood tucks around the face */
    C_BD,        /* fur dark */
    C_BM,        /* fur mid */
    C_BL,        /* fur light */
    C_BH,        /* fur highlight */
    C_RIM,       /* state-tinted rim light */
    C_SKIND,     /* face panel shade */
    C_SKIN,
    C_SKINL,
    C_IRIS,      /* bead eyes */
    C_SHINE,
    C_BROW,
    C_BLUSH,
    C_BLUSHD,
    C_MOUTH,
    C_TONGUE,
    C_G0,        /* state glow ramp, bright ... */
    C_G1,
    C_G2,
    C_G3,        /* ... deep */
    C_AURA1,
    C_AURA2,
    C_SPK,
    C_ACC,
    C_SHADOW,
    C_HEART,
    C_WHITE,
    C_COUNT,
};

typedef struct {
    float r, g, b;
} rgb_t;

/* Per-mode glow ramp (bright -> deep) and accent. */
typedef struct {
    uint32_t f[4];
    uint32_t acc;
} scheme_t;

static const scheme_t SCHEMES[MUSE_MODE_COUNT] = {
    [MUSE_MODE_BOOT]      = { { 0xffffff, 0xcfe0ff, 0x8fa8ff, 0x5a5fe0 }, 0xa9c0ff },
    [MUSE_MODE_IDLE]      = { { 0xf4e8ff, 0xc7a4ff, 0x9a6bff, 0x5b3fd9 }, 0xa77dff },
    [MUSE_MODE_LISTENING] = { { 0xe8faff, 0x8fdcff, 0x3fa2ff, 0x2a5bd7 }, 0x5cb8ff },
    [MUSE_MODE_THINKING]  = { { 0xffe6ff, 0xff9cf0, 0xd35bff, 0x7a2bd9 }, 0xe07bff },
    [MUSE_MODE_SPEAKING]  = { { 0xeafff4, 0x9ff5cf, 0x3fd9a0, 0x1f9a7a }, 0x6ff0bf },
    [MUSE_MODE_ERROR]     = { { 0xffd6d6, 0xff6b6b, 0xc7304a, 0x6b1a3a }, 0xff5c5c },
    [MUSE_MODE_OFF]       = { { 0xd8d4ff, 0x8f86d9, 0x5a4fb0, 0x2e2870 }, 0x7c72d0 },
};

/* THINKING while Muse works on a call (pose->working): warm and busy. */
static const scheme_t WORKING_SCHEME = { { 0xfff4dc, 0xffcf7a, 0xffa23f, 0xc9651f }, 0xffb54d };

/* Cream fur and a peach face. */
static const uint32_t FIXED[C_COUNT] = {
    [C_BG] = 0x000000,
    [C_OUT] = 0x3a2b22,
    [C_OUT2] = 0x8c7560,
    [C_BD] = 0xae987e,
    [C_BM] = 0xcfbc9f,
    [C_BL] = 0xe6d7bd,
    [C_BH] = 0xf8eedc,
    [C_SKIND] = 0xe9cba4,
    [C_SKIN] = 0xf6dfbd,
    [C_SKINL] = 0xfdeed6,
    [C_IRIS] = 0x120d0b,
    [C_SHINE] = 0xffffff,
    [C_BROW] = 0x6b5444,
    [C_BLUSH] = 0xf4aaa0,
    [C_BLUSHD] = 0xea8f8e,
    [C_MOUTH] = 0x3a1f1a,
    [C_TONGUE] = 0xe86a7a,
    [C_SHADOW] = 0x16101f,
    [C_HEART] = 0xff4f8b,
    [C_WHITE] = 0xffffff,
};

static rgb_t s_scheme[5];      /* live, blended: f0..f3, acc */
static bool s_scheme_init;
static uint32_t s_background;
void muse_pixel_set_background(uint32_t rgb) {s_background=rgb&0xffffff;}
static uint16_t s_pal[C_COUNT];
static uint16_t s_pal_dim[C_COUNT];

static uint8_t s_fb[W * H];
static uint8_t s_mask[W * H];

static const uint8_t BAYER4[4][4] = {
    { 0, 8, 2, 10 },
    { 12, 4, 14, 6 },
    { 3, 11, 1, 9 },
    { 15, 7, 13, 5 },
};

/*
 * The per-pixel work is fixed point (Q12: ONE = 1.0), with tables for the
 * powers and roots: chips without an FPU (ESP32-C6) emulate float in
 * software, which made a frame take 250 ms. At 64 px the quantisation is
 * invisible.
 */
#define Q 12
#define ONE (1 << Q)
#define QF(v) ((int32_t)((v) * ONE))
#define POW_LUT_N 256
#define POW_LUT_MAX_Q QF(1.2f)          /* body_field() bails out beyond this */
#define SQRT_LUT_N 1024                 /* indexed by x >> 2 */
static int16_t s_pow_dome[POW_LUT_N + 1];   /* |u|^2.7 */
static int16_t s_pow_base[POW_LUT_N + 1];   /* |u|^3.6 */
static int16_t s_sqrt[SQRT_LUT_N + 1];

static void init_luts(void)
{
    for (int i = 0; i <= POW_LUT_N; i++) {
        float u = (float)i * POW_LUT_MAX_Q / POW_LUT_N / ONE;
        s_pow_dome[i] = (int16_t)(powf(u, 2.7f) * ONE);
        s_pow_base[i] = (int16_t)(powf(u, 3.6f) * ONE);
    }
    for (int i = 0; i <= SQRT_LUT_N; i++) {
        s_sqrt[i] = (int16_t)(sqrtf((float)i / SQRT_LUT_N) * ONE);
    }
}

/* a in [0, POW_LUT_MAX_Q] */
static inline int32_t pow_q(const int16_t *lut, int32_t a)
{
    return lut[(a * (POW_LUT_N * 65536 / POW_LUT_MAX_Q)) >> 16];
}

/* sqrt of x in [0, ONE] */
static inline int32_t sqrt_q(int32_t x)
{
    return s_sqrt[x >> 2];
}

static inline int32_t bayer_q(int x, int y)
{
    return BAYER4[y & 3][x & 3] * (ONE / 16) + ONE / 32;
}

static inline float bayer(int x, int y)
{
    /* Exact dyadic values of (BAYER4 + 0.5f) / 16. Avoid software int-to-float,
     * addition and multiplication on every ring/shadow/blush/wave sample. */
    static const float VALUES[4][4] = {
        { 0.03125f, 0.53125f, 0.15625f, 0.65625f },
        { 0.78125f, 0.28125f, 0.90625f, 0.40625f },
        { 0.21875f, 0.71875f, 0.09375f, 0.59375f },
        { 0.96875f, 0.46875f, 0.84375f, 0.34375f },
    };
    return VALUES[y & 3][x & 3];
}

static inline rgb_t hex_rgb(uint32_t c)
{
    return (rgb_t){ (float)((c >> 16) & 0xff), (float)((c >> 8) & 0xff), (float)(c & 0xff) };
}

static inline rgb_t mix(rgb_t a, rgb_t b, float t)
{
    return (rgb_t){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
}

static inline rgb_t scale_rgb(rgb_t a, float k)
{
    return (rgb_t){ a.r * k, a.g * k, a.b * k };
}

static inline uint16_t to565(rgb_t c)
{
    int r = (int)(c.r + 0.5f), g = (int)(c.g + 0.5f), b = (int)(c.b + 0.5f);
    r = r < 0 ? 0 : (r > 255 ? 255 : r);
    g = g < 0 ? 0 : (g > 255 ? 255 : g);
    b = b < 0 ? 0 : (b > 255 ? 255 : b);
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

uint32_t muse_pixel_accent(muse_mode_t mode)
{
    return SCHEMES[mode < MUSE_MODE_COUNT ? mode : MUSE_MODE_IDLE].acc;
}

uint32_t muse_pixel_working_accent(void)
{
    return WORKING_SCHEME.acc;
}

static void update_palette(const scheme_t *target, float dt)
{
    rgb_t tgt[5];
    for (int i = 0; i < 4; i++) {
        tgt[i] = hex_rgb(target->f[i]);
    }
    tgt[4] = hex_rgb(target->acc);

    float k = s_scheme_init ? 1.0f - expf(-dt * 7.0f) : 1.0f;
    for (int i = 0; i < 5; i++) {
        s_scheme[i] = mix(s_scheme[i], tgt[i], k);
    }
    rgb_t pal[C_COUNT];
    if (!s_scheme_init) {
        for (int i = 0; i < C_COUNT; i++) {
            pal[i] = hex_rgb(FIXED[i]);
        }
    } else {
        /* Only these fixed colours participate in the live palette blends. */
        pal[C_BL] = hex_rgb(FIXED[C_BL]);
        pal[C_WHITE] = hex_rgb(FIXED[C_WHITE]);
    }
    pal[C_BG] = hex_rgb(s_background);
    rgb_t acc = s_scheme[4];
    pal[C_G0] = s_scheme[0];
    pal[C_G1] = s_scheme[1];
    pal[C_G2] = s_scheme[2];
    pal[C_G3] = s_scheme[3];
    pal[C_ACC] = acc;
    pal[C_RIM] = mix(pal[C_BL], acc, 0.45f);
    pal[C_AURA1] = mix(pal[C_BG], acc, 0.16f);
    pal[C_AURA2] = mix(pal[C_BG], acc, 0.34f);
    pal[C_SPK] = mix(acc, pal[C_WHITE], 0.45f);

    /* Fixed colours (including their float-rounded dim variants) only need
     * conversion on the first frame. Keep the live blend arithmetic exact. */
    if (!s_scheme_init) {
        for (int i = 0; i < C_COUNT; i++) {
            s_pal[i] = to565(pal[i]);
            s_pal_dim[i] = to565(scale_rgb(pal[i], 0.72f));
        }
    }
    /* The background is live too: the appearance can change it. */
    static const uint8_t LIVE[] = {
        C_BG, C_G0, C_G1, C_G2, C_G3, C_ACC, C_RIM, C_AURA1, C_AURA2, C_SPK,
    };
    for (unsigned i = 0; i < sizeof(LIVE); i++) {
        uint8_t c = LIVE[i];
        s_pal[c] = to565(pal[c]);
        /* The block edge shade gives the enlarged pixels a faint grid texture. */
        s_pal_dim[c] = c == C_BG ? s_pal[c] : to565(scale_rgb(pal[c], 0.72f));
    }
    s_scheme_init = true;
}

/* ---------------------------------------------------------------------------
 * Primitive helpers
 * ------------------------------------------------------------------------- */

static inline void px(int x, int y, uint8_t c)
{
    if ((unsigned)x < W && (unsigned)y < H) {
        s_fb[y * W + x] = c;
    }
}

static inline uint8_t get_px(int x, int y)
{
    if ((unsigned)x < W && (unsigned)y < H) {
        return s_fb[y * W + x];
    }
    return C_BG;
}

uint16_t muse_pixel_cell_rgb565(int x, int y)
{
    return s_pal[get_px(x, y)];
}

static inline int iround(float v)
{
    return (int)floorf(v + 0.5f);
}

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline float fracf(float v)
{
    return v - floorf(v);
}

/* Cheap deterministic pseudo-random for idle behaviour. */
static uint32_t s_rng = 0x9e3779b9u;
static float frand(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (float)(s_rng & 0xffffff) / (float)0x1000000;
}

/* Draw a small bitmap given as rows of '.'/'#'/'o' characters. */
static void stamp(const char *const *rows, int nrows, int x0, int y0, uint8_t fill, uint8_t alt)
{
    for (int r = 0; r < nrows; r++) {
        for (int c = 0; rows[r][c]; c++) {
            char ch = rows[r][c];
            if (ch == '#') {
                px(x0 + c, y0 + r, fill);
            } else if (ch == 'o') {
                px(x0 + c, y0 + r, alt);
            }
        }
    }
}

/* ---------------------------------------------------------------------------
 * Idle behaviour: blinking and gaze
 * ------------------------------------------------------------------------- */

typedef struct {
    float next_blink;
    float blink_start;
    float next_gaze;
    float gx, gy;          /* current gaze, -1..1 */
    float tgx, tgy;        /* target gaze */
    float last_t;
} eyes_t;

static eyes_t s_eyes = { .next_blink = 1.5f, .blink_start = -10, .next_gaze = 1.0f };

static float eyes_update(const muse_pose_t *p, float dt)
{
    eyes_t *e = &s_eyes;

    if (p->t >= e->next_blink) {
        e->blink_start = p->t;
        /* Occasionally double-blink. */
        e->next_blink = p->t + (frand() < 0.2f ? 0.28f : 2.2f + frand() * 3.0f);
    }

    if (p->t >= e->next_gaze) {
        e->next_gaze = p->t + 1.2f + frand() * 2.4f;
        if (frand() < 0.35f) {
            e->tgx = 0;
            e->tgy = 0;
        } else {
            e->tgx = frand() * 2 - 1;
            e->tgy = (frand() * 2 - 1) * 0.6f;
        }
    }

    float tgx = e->tgx, tgy = e->tgy;
    if (p->mode == MUSE_MODE_THINKING && p->working > 0.5f) {
        /* Eyes down on the busy paws, scanning along. */
        tgx = 0.35f * sinf(p->mode_t * 2.1f);
        tgy = 0.45f;
    } else switch (p->mode) {
    case MUSE_MODE_LISTENING:
        tgx = 0;
        tgy = 0.1f;
        break;
    case MUSE_MODE_THINKING:
        tgx = 0.75f * sinf(p->mode_t * 1.3f) + 0.25f;
        tgy = -0.85f;
        break;
    case MUSE_MODE_SPEAKING:
        tgx *= 0.55f;
        tgy = 0;
        break;
    default:
        break;
    }
    float k = 1.0f - expf(-dt * 14.0f);
    e->gx += (tgx - e->gx) * k;
    e->gy += (tgy - e->gy) * k;

    /* Blink curve: 0 = open, 1 = shut. */
    float bt = (p->t - e->blink_start) / 0.16f;
    if (bt < 0 || bt > 1) {
        return 0;
    }
    return 1.0f - fabsf(bt * 2 - 1);
}

/* ---------------------------------------------------------------------------
 * Scene layers
 * ------------------------------------------------------------------------- */

static void draw_aura(float cx, float cy, float radius, float strength)
{
    int x0 = (int)(cx - radius - 1), x1 = (int)(cx + radius + 1);
    int y0 = (int)(cy - radius - 1), y1 = (int)(cy + radius + 1);
    /* Distances in 1/16 px; the root of d2 / r2 comes from the table. */
    int32_t cx16 = (int32_t)(cx * 16), r2 = (int32_t)(radius * radius * 256);
    int32_t to_idx = (int32_t)((float)SQRT_LUT_N * 65536 / r2);
    int32_t str = QF(strength);
    for (int y = y0; y <= y1; y++) {
        int32_t dy = (int32_t)((y + 0.5f - cy) * 1.1f * 16);
        int32_t dy2 = dy * dy;
        if (dy2 >= r2) {
            continue;
        }
        for (int x = x0; x <= x1; x++) {
            int32_t dx = x * 16 + 8 - cx16;
            int32_t d2 = dx * dx + dy2;
            if (d2 >= r2) {
                continue;
            }
            int32_t i = ((ONE - s_sqrt[(d2 * to_idx) >> 16]) * str) >> Q;
            int32_t b = bayer_q(x, y);
            if (i > QF(0.55f) + ((b * QF(0.35f)) >> Q)) {
                px(x, y, C_AURA2);
            } else if (i > (b * QF(0.9f)) >> Q) {
                px(x, y, C_AURA1);
            }
        }
    }
}

/* Expanding dotted rings (listening / speaking). The angles depend only on
 * the integer dot count, not time, radius or mode. Two bounded slots keep the
 * original sinf/cosf results without doing software trig for every dot on every
 * frame. A count change is a cold miss; no approximate trig/recurrence is used. */
#define RING_N_MAX 68                   /* (int)(31 * 2.2f), level in [0, 1] */
/* MUSE_PIXEL_RING_CACHE=0 (components/muse/CMakeLists.txt: builds without
 * BLE gadget audio) leaves the slots out, 1 KB of internal RAM, and computes
 * every dot as before them; the same pixels either way. */
#ifndef MUSE_PIXEL_RING_CACHE
#define MUSE_PIXEL_RING_CACHE 1
#endif
#if MUSE_PIXEL_RING_CACHE
typedef struct {
    int n;
    float c[RING_N_MAX], s[RING_N_MAX];
} ring_angles_t;
static ring_angles_t s_ring_angles[2];
#endif

static void draw_rings(float cx, float cy, float t, float level, float speed)
{
    for (int k = 0; k < 2; k++) {
        float ph = fracf(t * speed + k * 0.5f);
        float r = 20 + ph * 11;
        float fade = (1 - ph) * (0.35f + level);
        int n = (int)(r * 2.2f);
#if MUSE_PIXEL_RING_CACHE
        ring_angles_t *angles = n > 0 && n <= RING_N_MAX ? &s_ring_angles[k] : NULL;
        if (angles && angles->n != n) {
            for (int i = 0; i < n; i++) {
                float a = i * TAU / n;
                angles->c[i] = cosf(a);
                angles->s[i] = sinf(a);
            }
            angles->n = n;
        }
#endif
        for (int i = 0; i < n; i++) {
            float c, s;
#if MUSE_PIXEL_RING_CACHE
            if (angles) {
                c = angles->c[i];
                s = angles->s[i];
            } else
#endif
            {
                float a = i * TAU / n;
                c = cosf(a);
                s = sinf(a);
            }
            int x = iround(cx + c * r);
            int y = iround(cy + s * r * 0.92f);
            if (get_px(x, y) == C_BG || get_px(x, y) == C_AURA1) {
                if (bayer(x, y) < fade) {
                    px(x, y, fade > 0.6f ? C_ACC : C_AURA2);
                }
            }
        }
    }
}

static void draw_shadow(float cx, float y, float half_w)
{
    for (int row = 0; row < 3; row++) {
        float hw = half_w * (row == 1 ? 1.0f : 0.72f);
        for (int x = iround(cx - hw); x <= iround(cx + hw); x++) {
            float edge = fabsf(x + 0.5f - cx) / hw;
            if (bayer(x, (int)y + row) > edge * 0.8f) {
                px(x, (int)y + row, C_SHADOW);
            }
        }
    }
}

/* Stable per-position hash (0..65535) so fur tufts don't shimmer as the avatar moves. */
static inline int32_t hash16(int x, int y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (int32_t)((h ^ (h >> 16)) & 0xffff);
}

/*
 * The avatar: a tall furry hood shaped like a rounded bullet, with a smooth peach
 * face panel, bead eyes, rosy cheeks, stubby arms and two little feet.
 */
typedef struct {
    float cx, cy;   /* body centre */
    float a, b;     /* half width, half height */
    float fx, fy;   /* face panel centre */
    float fa, fb;   /* face panel half extents */
} avatar_t;

/* Per-row parts of the body and face fields, in Q12. */
typedef struct {
    int32_t v;          /* body: normalised y */
    int32_t inv_a;      /* 1 / half width at this row */
    const int16_t *lut;
    bool body;          /* |v| inside the table */
    int32_t v_pow;      /* |v|^n */
    int32_t fv, fv4;    /* face: normalised y, and its 4th power */
} row_t;

static inline void row_setup(const avatar_t *j, float y, row_t *r)
{
    float v = (y - j->cy) / j->b;
    float a = j->a * (1 + 0.07f * clampf(v, -1, 1));   /* widens a touch at the base */
    r->v = QF(v);
    r->inv_a = QF(1.0f / a);
    r->lut = v < 0 ? s_pow_dome : s_pow_base;
    r->body = abs(r->v) <= POW_LUT_MAX_Q;
    r->v_pow = r->body ? pow_q(r->lut, abs(r->v)) : 0;
    float fv = clampf((y - j->fy) / j->fb, -8, 8);
    r->fv = QF(fv);
    r->fv4 = QF(fminf(fv * fv * fv * fv, 16));
}

/* Superellipse field for the body: round dome on top, squarer bottom. */
static inline int32_t body_field(const row_t *r, int32_t dx, int32_t *ux)
{
    int32_t u = (dx * r->inv_a) >> Q;
    *ux = u;
    if (!r->body || abs(u) > POW_LUT_MAX_Q) {
        return 2 * ONE;
    }
    return pow_q(r->lut, abs(u)) + r->v_pow;
}

/* Fur tone from a surface normal, with vertical streaks for texture. */
static uint8_t fur(int32_t nx, int32_t ny, int x, int y, int ox, int oy)
{
    int32_t r2 = (nx * nx + ny * ny) >> Q;
    int32_t nz = r2 >= ONE ? 0 : sqrt_q(ONE - r2);
    int32_t l = (-QF(0.40f) * nx - QF(0.50f) * ny + QF(0.76f) * nz) >> Q;
    int32_t b = bayer_q(x, y);
    int rx = x - ox, ry = y - oy;
    int32_t streak = (hash16(rx, (ry + (rx & 1) * 2) / 3) >> 4) - ONE / 2;
    int32_t lv = l + (((b - ONE / 2) * QF(0.2f)) >> Q) + ((streak * QF(0.22f)) >> Q);
    if (r2 > QF(0.86f) && ((nx * QF(0.6f) + ny * QF(0.8f)) >> Q) > QF(0.72f) && b < QF(0.4f)) {
        return C_RIM;
    }
    return lv > QF(0.95f) ? C_BH : lv > QF(0.62f) ? C_BL : lv > QF(0.28f) ? C_BM : C_BD;
}

typedef struct {
    float x, y;
    float angle;    /* radians; positive tips the bottom outward to the right */
} limb_t;

/* A limb ellipse, set up for Q12 hit tests. */
typedef struct {
    int32_t x, y, c, s, inv_rx, inv_ry, r;
} limb_q_t;

static void limb_setup(const limb_t *l, float rx, float ry, limb_q_t *q)
{
    q->x = QF(l->x);
    q->y = QF(l->y);
    q->c = QF(cosf(l->angle));
    q->s = QF(sinf(l->angle));
    q->inv_rx = QF(1.0f / rx);
    q->inv_ry = QF(1.0f / ry);
    q->r = QF(rx > ry ? rx : ry);
}

static inline bool in_limb(const limb_q_t *l, int32_t x, int32_t y, int32_t *lx, int32_t *ly)
{
    int32_t dx = x - l->x, dy = y - l->y;
    if (abs(dx) > l->r || abs(dy) > l->r) {
        return false;
    }
    int32_t u = ((((dx * l->c) >> Q) + ((dy * l->s) >> Q)) * l->inv_rx) >> Q;
    int32_t v = ((((dy * l->c) >> Q) - ((dx * l->s) >> Q)) * l->inv_ry) >> Q;
    *lx = u;
    *ly = v;
    return u * u + v * v <= ONE * ONE;
}

enum { M_NONE, M_BODY, M_ARM, M_FOOT, M_FACE };

static void draw_avatar(const avatar_t *j, const limb_t arms[2], const limb_t feet[2])
{
    memset(s_mask, 0, sizeof(s_mask));
    limb_q_t arm_q[2], foot_q[2];
    for (int i = 0; i < 2; i++) {
        limb_setup(&arms[i], 2.9f, 5.2f, &arm_q[i]);
        limb_setup(&feet[i], 4.4f, 2.6f, &foot_q[i]);
    }
    /* Only rows/columns that can hold the avatar are shaded. */
    int x0 = (int)(j->cx - j->a * 1.1f - 8), x1 = (int)(j->cx + j->a * 1.1f + 8);
    int y0 = (int)(j->cy - j->b - 8), y1 = (int)(j->cy + j->b + 5);
    /* Raised/outstretched paws can reach beyond the body's old shading box. */
    for (int i = 0; i < 2; i++) {
        int lx = (int)(arms[i].x - 6), rx = (int)(arms[i].x + 6);
        int ty = (int)(arms[i].y - 6), by = (int)(arms[i].y + 6);
        if (lx < x0) x0 = lx;
        if (rx > x1) x1 = rx;
        if (ty < y0) y0 = ty;
        if (by > y1) y1 = by;
    }
    x0 = x0 < 0 ? 0 : x0;
    y0 = y0 < 0 ? 0 : y0;
    x1 = x1 >= W ? W - 1 : x1;
    y1 = y1 >= H ? H - 1 : y1;
    int ox = iround(j->cx), oy = iround(j->cy);
    int32_t cx = QF(j->cx), fcx = QF(j->fx), inv_fa = QF(1.0f / j->fa);
    /* The horizontal face field is invariant across rows. Keep the original
     * Q12 truncations and clamp, but compute them once per column. */
    int32_t face_u2[W], face_u4[W];
    for (int x = x0; x <= x1; x++) {
        int32_t fu = (((x * ONE + ONE / 2) - fcx) * inv_fa) >> Q;
        fu = fu > 3 * ONE ? 3 * ONE : fu < -3 * ONE ? -3 * ONE : fu;
        face_u2[x] = (fu * fu) >> Q;
        face_u4[x] = (face_u2[x] * face_u2[x]) >> Q;
    }

    for (int y = y0; y <= y1; y++) {
        row_t row;
        row_setup(j, y + 0.5f, &row);
        int32_t fy = y * ONE + ONE / 2;
        bool arm_row[2], foot_row[2];
        for (int i = 0; i < 2; i++) {
            arm_row[i] = abs(fy - arm_q[i].y) <= arm_q[i].r;
            foot_row[i] = abs(fy - foot_q[i].y) <= foot_q[i].r;
        }
        for (int x = x0; x <= x1; x++) {
            int32_t fx = x * ONE + ONE / 2;
            int32_t lx, ly;

            /* Arms sit in front of the body. */
            bool arm = false;
            for (int a = 0; a < 2 && !arm; a++) {
                if (arm_row[a] && in_limb(&arm_q[a], fx, fy, &lx, &ly)) {
                    s_mask[y * W + x] = M_ARM;
                    int32_t nx = ((lx * QF(0.85f)) >> Q) + (a ? QF(0.25f) : -QF(0.25f));
                    px(x, y, fur(nx, (ly * QF(0.8f)) >> Q, x, y, ox, oy));
                    arm = true;
                }
            }
            if (arm) {
                continue;
            }

            int32_t ux, uy = row.v;
            int32_t v = body_field(&row, fx - cx, &ux);
            /* Tufts span exactly [-328, 327] in Q12. Hash only the narrow
             * silhouette band: interior is always in, exterior always out. */
            int32_t tuft_amp = QF(0.16f);
            bool body = v <= ONE - (tuft_amp + 1) / 2;
            if (!body && v <= ONE + tuft_amp / 2) {
                int32_t tuft = ((hash16(x - ox, y - oy) - 32768) * tuft_amp) >> 16;
                body = v <= ONE + tuft;
            }
            if (body) {
                /* Beyond this vertical field the face/seam tests cannot pass. */
                int32_t fu2 = face_u2[x];
                int32_t ff = row.fv4 >= QF(1.75f) ? QF(1.75f) : face_u4[x] + row.fv4;
                int32_t b = bayer_q(x, y);
                if (ff <= ONE) {
                    s_mask[y * W + x] = M_FACE;
                    int32_t fv = row.fv, fv1 = fv + QF(0.15f);
                    uint8_t c = C_SKIN;
                    if (fv < -QF(0.55f) && b < ((-fv - QF(0.45f)) * QF(1.8f)) >> Q) {
                        c = C_SKIND;   /* the hood shades the top of the face */
                    } else if (((fu2 * QF(1.4f)) >> Q) + ((fv1 * fv1) >> Q) < QF(0.32f) && b < QF(0.55f)) {
                        c = C_SKINL;
                    } else if (fv > QF(0.75f) && b < QF(0.4f)) {
                        c = C_SKIND;
                    }
                    px(x, y, c);
                } else {
                    s_mask[y * W + x] = M_BODY;
                    /* Fur darkens where it tucks around the face. */
                    if (ff < QF(1.75f) && (ff < QF(1.3f) || b < ((QF(1.75f) - ff) * QF(1.4f)) >> Q)) {
                        px(x, y, ff < QF(1.3f) ? C_OUT2 : C_BD);
                    } else {
                        px(x, y, fur((ux * QF(0.95f)) >> Q, (uy * QF(0.95f)) >> Q, x, y, ox, oy));
                    }
                }
                continue;
            }

            for (int f = 0; f < 2; f++) {
                if (foot_row[f] && in_limb(&foot_q[f], fx, fy, &lx, &ly)) {
                    s_mask[y * W + x] = M_FOOT;
                    px(x, y, ly < -QF(0.2f) ? C_BM : C_BD);
                    break;
                }
            }
        }
    }

    /* Hard outline on the silhouette, and seams where parts overlap: a body,
     * arm or foot cell next to (4-neighbour) nothing, an arm next to the body
     * or face, the body next to a foot. Each part's neighbours that make an
     * edge, as bits by mask value; off the panel counts as nothing. */
    static const uint8_t EDGE[5] = {
        [M_BODY] = 1 << M_NONE | 1 << M_FOOT,
        [M_ARM] = 1 << M_NONE | 1 << M_BODY | 1 << M_FACE,
        [M_FOOT] = 1 << M_NONE,
    };
    /* Only the box the parts can reach (every cell outside it is M_NONE, which
     * the pass skips), a pixel past each part, inside the shading box: the
     * body (with its tufts and the LUT's step, |u| and |v| stay under 1.035;
     * the base widens 7 %) and each limb's |d| <= r square. */
    int bx0 = (int)(j->cx - j->a * 1.12f) - 1, bx1 = (int)(j->cx + j->a * 1.12f) + 1;
    int by0 = (int)(j->cy - j->b * 1.04f) - 1, by1 = (int)(j->cy + j->b * 1.04f) + 1;
    const limb_q_t *limbs[4] = { &arm_q[0], &arm_q[1], &foot_q[0], &foot_q[1] };
    for (int i = 0; i < 4; i++) {
        int lx0 = (limbs[i]->x - limbs[i]->r) / ONE - 1, lx1 = (limbs[i]->x + limbs[i]->r) / ONE + 1;
        int ly0 = (limbs[i]->y - limbs[i]->r) / ONE - 1, ly1 = (limbs[i]->y + limbs[i]->r) / ONE + 1;
        bx0 = lx0 < bx0 ? lx0 : bx0;
        bx1 = lx1 > bx1 ? lx1 : bx1;
        by0 = ly0 < by0 ? ly0 : by0;
        by1 = ly1 > by1 ? ly1 : by1;
    }
    bx0 = bx0 < x0 ? x0 : bx0;
    bx1 = bx1 > x1 ? x1 : bx1;
    by0 = by0 < y0 ? y0 : by0;
    by1 = by1 > y1 ? y1 : by1;
    for (int y = by0; y <= by1; y++) {
        const uint8_t *row = &s_mask[y * W];
        for (int x = bx0; x <= bx1; x++) {
            unsigned e = EDGE[row[x]];
            if (!e) {
                continue;   /* nothing, or the face */
            }
            unsigned nr = x + 1 < W ? row[x + 1] : M_NONE, nl = x > 0 ? row[x - 1] : M_NONE;
            unsigned nd = y + 1 < H ? row[x + W] : M_NONE, nu = y > 0 ? row[x - W] : M_NONE;
            if ((e >> nr | e >> nl | e >> nd | e >> nu) & 1) {
                px(x, y, C_OUT);
            }
        }
    }
}

typedef enum {
    EYES_NORMAL,
    EYES_WIDE,
    EYES_HAPPY,
    EYES_X,
    EYES_DIZZY,
} eye_style_t;

/* v61 dizzy eye (ning: clear rings, not a blob): a true
 * Archimedean spiral (r grows linearly with angle), both eyes
 * turning the same way, same phase. Fewer turns and a wider
 * pitch than v55 (1.34 turns, 2.10-cell turn spacing against the
 * 1-cell line: a full clear cell of face between rings, where
 * v55's 1.61-cell spacing left 0.6 and adjacent turns merged
 * after rounding), and bigger -- 6.8 cells across (~34 px on the
 * 466 panel) against 5.2 -- so the 1-cell stroke reads thick
 * with the gap intact. Host-rendered at four phases: rings stay
 * separate at every phase. Denser sampling (0.10 rad) keeps the
 * outer ring unbroken.
 * 1.29: the caller passes the phase, not the clock -- the 4 s
 * timeline spins the spirals up while the sway accelerates, then
 * lets them coast slow while sitting dazed. */
static void draw_dizzy_eye(float ex, float ey, float phase, float scale)
{
    for (float a = 0; a < 8.4f; a += 0.10f) {
        float r = (0.60f + a * 0.334f) * scale;
        px(iround(ex + cosf(phase + a) * r),
           iround(ey + sinf(phase + a) * r), C_IRIS);
    }
    px(iround(ex), iround(ey), C_IRIS);
}

/* The eyes are small glossy black beads. */
static void draw_eye(float ex, float ey, float openness, eye_style_t style, float gx, float gy)
{
    int cx = iround(ex + gx * 0.8f), cy = iround(ey + gy * 0.7f);

    if (style == EYES_HAPPY) {
        static const char *const HAPPY[] = { ".##.", "#..#" };
        stamp(HAPPY, 2, iround(ex) - 2, iround(ey), C_IRIS, C_IRIS);
        return;
    }
    if (style == EYES_X) {
        static const char *const XS[] = { "#..#", ".##.", ".##.", "#..#" };
        stamp(XS, 4, iround(ex) - 2, iround(ey) - 1, C_IRIS, C_IRIS);
        return;
    }
    if (openness < 0.3f) {
        static const char *const SHUT[] = { "#..#", ".##." };
        stamp(SHUT, 2, iround(ex) - 2, iround(ey) + 1, C_IRIS, C_IRIS);
        return;
    }

    static const char *const BEAD[] = { ".##.", "#o##", "####", ".##." };
    static const char *const BIG[] = { ".##.", "#o##", "#o##", "####", ".##." };
    const char *const *rows = style == EYES_WIDE ? BIG : BEAD;
    int n = style == EYES_WIDE ? 5 : 4;
    /* Lids close from the top: skip the upper rows as openness drops. */
    int skip = iround((1 - openness) * (n - 1));
    stamp(rows + skip, n - skip, cx - 2, cy - 2 + skip, C_IRIS, skip ? C_IRIS : C_SHINE);
}

static void draw_blush(int x, int y, float strength)
{
    static const char *const CHEEK[] = { ".##.", "####", ".##." };
    for (int j = 0; j < 3; j++) {
        for (int i = 0; i < 4; i++) {
            if (CHEEK[j][i] != '#') {
                continue;
            }
            float b = bayer(x + i, y + j);
            if (b < strength) {
                px(x - 2 + i, y + j, (j == 1 && b < strength * 0.5f) ? C_BLUSHD : C_BLUSH);
            }
        }
    }
}

typedef enum {
    MOUTH_SMILE,
    MOUTH_O,
    MOUTH_HMM,
    MOUTH_TALK,
    MOUTH_GRIN,
    MOUTH_FLAT,
    MOUTH_WAVY,   /* v42: dizzy, queasy */
    MOUTH_YAWN,   /* 1.29: sleepy / waking yawn, sized by open 0..1 */
    MOUTH_LAUGH,  /* 1.30: tickle laugh, wide open, sized by open 0..1 */
} mouth_t;

static void draw_mouth(int x, int y, mouth_t m, float open)
{
    switch (m) {
    case MOUTH_SMILE: {
        static const char *const S[] = { "#..#", ".##." };
        stamp(S, 2, x - 2, y, C_MOUTH, C_MOUTH);
        break;
    }
    case MOUTH_O: {
        static const char *const S[] = { ".##.", "#oo#", ".##." };
        stamp(S, 3, x - 2, y - 1, C_MOUTH, C_TONGUE);
        break;
    }
    case MOUTH_HMM: {
        static const char *const S[] = { "..#", "##." };
        stamp(S, 2, x - 1, y, C_MOUTH, C_MOUTH);
        break;
    }
    case MOUTH_TALK: {
        int h = 1 + iround(clampf(open, 0, .45f) * 4.0f);
        int w = h > 2 ? 5 : 4;
        for (int j = 0; j < h; j++) {
            int inset = (j == 0 || j == h - 1) && h > 2 ? 1 : 0;
            for (int i = inset; i < w - inset; i++) {
                bool tongue = h >= 3 && j == h - 2 && i > inset && i < w - inset - 1;
                px(x - w / 2 + i, y + j, tongue ? C_TONGUE : C_MOUTH);
            }
        }
        break;
    }
    case MOUTH_GRIN: {
        static const char *const S[] = { "#####", ".#o#.", "..#.." };
        stamp(S, 3, x - 2, y, C_MOUTH, C_TONGUE);
        break;
    }
    case MOUTH_FLAT: {
        static const char *const S[] = { "##" };
        stamp(S, 1, x - 1, y + 1, C_MOUTH, C_MOUTH);
        break;
    }
    case MOUTH_WAVY: {
        /* v55: a small still hollow "o" (dazed, not struggling);
         * the rippling wave read as a grimace at grid scale. */
        static const char *const S[] = { ".##.", "#..#", ".##." };
        stamp(S, 3, x - 2, y, C_MOUTH, C_MOUTH);
        break;
    }
    case MOUTH_LAUGH: {
        /* 1.30: a wide laughing mouth, self-drawn: corners up, the
         * tongue filling the base. open pulses with the laugh, so it
         * swaps between the big and small stamp rather than scaling. */
        if (open > 0.45f) {
            static const char *const S[] = { "#.....#", ".#####.", ".#ooo#.", "..###.." };
            stamp(S, 4, x - 3, y - 1, C_MOUTH, C_TONGUE);
        } else {
            static const char *const S[] = { "#...#", ".###.", ".#o#." };
            stamp(S, 3, x - 2, y, C_MOUTH, C_TONGUE);
        }
        break;
    }
    case MOUTH_YAWN: {
        /* 1.29: a round yawn that grows with open (0..1): a small
         * "o" swelling to a tall oval with the tongue at its base.
         * Grows up as well as down from the mouth line so the base
         * stays inside the face panel. */
        float o = clampf(open, 0, 1);
        int h = 2 + iround(o * 3.0f);          /* 2..5 cells tall */
        int w = o > 0.55f ? 5 : 4;
        int y0 = y - (h - 2);
        for (int j = 0; j < h; j++) {
            int inset = (j == 0 || j == h - 1) ? 1 : 0;
            for (int i = inset; i < w - inset; i++) {
                bool tongue = h >= 4 && j == h - 2 && i > inset && i < w - inset - 1;
                px(x - w / 2 + i, y0 + j, tongue ? C_TONGUE : C_MOUTH);
            }
        }
        break;
    }
    }
}

/* 1.29 sleepy: a "Z" drifting up from the head, growing as it rises.
 * size 0/1/2 = 3/4/5 cells; strength 0..1 fades it through the
 * dither so it dissolves instead of popping. Self-drawn pixels. */
static void draw_zzz(int x, int y, int size, float strength)
{
    static const char *const Z3[] = { "###", ".#.", "###" };
    static const char *const Z4[] = { "####", "..#.", ".#..", "####" };
    static const char *const Z5[] = { "#####", "...#.", "..#..", ".#...", "#####" };
    const char *const *rows = size <= 0 ? Z3 : size == 1 ? Z4 : Z5;
    int n = size <= 0 ? 3 : size == 1 ? 4 : 5;
    for (int r = 0; r < n; r++) {
        for (int c = 0; c < n; c++) {
            if (rows[r][c] == '#' && bayer(x + c, y + r) < strength) {
                px(x + c, y + r, C_G1);
            }
        }
    }
}

/* 1.29 timeline helpers: seg is a clamped ramp between two times on
 * a performance timeline, ss its smoothstep, bump a rise-and-fall. */
static float __attribute__((noinline, optimize("Os"))) seg(float t, float a, float b)
{
    return clampf((t - a) / (b - a), 0, 1);
}
static float __attribute__((noinline, optimize("Os"))) ss(float x)
{
    return x * x * (3.0f - 2.0f * x);
}
static float __attribute__((noinline, optimize("Os"))) bump(float t, float a, float b, float c, float d)
{
    return ss(seg(t, a, b)) * (1.0f - ss(seg(t, c, d)));
}

static void draw_sparkle(int x, int y, float twinkle, bool front)
{
    uint8_t arm = front ? C_ACC : C_AURA2;
    uint8_t core = front ? C_WHITE : C_SPK;
    if (twinkle > 0.8f) {
        px(x, y, core);
        for (int k = 1; k <= 2; k++) {
            uint8_t c = k == 1 ? (front ? C_SPK : arm) : arm;
            px(x + k, y, c);
            px(x - k, y, c);
            px(x, y + k, c);
            px(x, y - k, c);
        }
    } else if (twinkle > 0.45f) {
        px(x, y, front ? C_SPK : arm);
        px(x + 1, y, arm);
        px(x - 1, y, arm);
        px(x, y + 1, arm);
        px(x, y - 1, arm);
    } else if (twinkle > 0.15f) {
        px(x, y, arm);
    }
}

static void draw_sparkles(const muse_pose_t *p, float cx, float cy, bool front, float speed, int count)
{
    for (int i = 0; i < count; i++) {
        float a = p->t * speed + i * TAU / count;
        float s = sinf(a);
        if ((s > 0) != front) {
            continue;
        }
        float rr = 25.0f + 2.0f * sinf(i * 1.9f + p->t * 0.7f);
        int x = iround(cx + cosf(a) * rr);
        int y = iround(cy - 3 + s * rr * 0.42f);
        float tw = 0.5f + 0.5f * sinf(p->t * 5.0f + i * 1.7f);
        draw_sparkle(x, y, tw, front);
    }
}

/* Sound waves either side of the head. */
static void draw_waves(float cx, float cy, float body_rx, float level, float t)
{
    int n = 1 + (int)(clampf(level, 0, 1) * 3.2f);
    if (n > 3) {
        n = 3;
    }
    for (int k = 0; k < n; k++) {
        float r = body_rx + 5.0f + k * 3.0f;
        int span = 2 + k;
        float flick = 0.5f + 0.5f * sinf(t * 12.0f - k * 1.4f);
        for (int side = -1; side <= 1; side += 2) {
            for (int j = -span; j <= span; j++) {
                float xo = r - (float)(j * j) / (2.0f * r) * 3.0f;
                int x = iround(cx + side * xo);
                int y = iround(cy - 2 + j);
                if (k == 0 || bayer(x, y) < 0.35f + flick * 0.65f) {
                    px(x, y, k == 0 ? C_ACC : (k == 1 ? C_G1 : C_G2));
                }
            }
        }
    }
}

static void draw_thought_dots(float x, float y, float t)
{
    int active = (int)(fracf(t * 1.6f) * 3.0f);
    for (int i = 0; i < 3; i++) {
        int bx = iround(x + i * 4);
        int by = iround(y - i * 3) - (i == active ? 1 : 0);
        uint8_t c = i == active ? C_G0 : C_ACC;
        px(bx, by, c);
        px(bx + 1, by, c);
        px(bx, by + 1, c);
        px(bx + 1, by + 1, i == active ? C_G1 : C_G2);
    }
}

/* A loading spinner: eight dots round a centre, one bright with a short tail. */
static void draw_spinner(float x, float y, float t)
{
    static const int8_t RING[8][2] = { { 0, -3 }, { 2, -2 }, { 3, 0 }, { 2, 2 }, { 0, 3 }, { -2, 2 }, { -3, 0 }, { -2, -2 } };
    int head = (int)(fracf(t * 1.25f) * 8.0f);
    int cx = iround(x), cy = iround(y);
    for (int i = 0; i < 8; i++) {
        int behind = (head - i + 8) % 8;
        uint8_t c = behind == 0 ? C_G0 : behind == 1 ? C_G1 : behind == 2 ? C_G2 : C_G3;
        px(cx + RING[i][0], cy + RING[i][1], c);
    }
}

/* A little keyboard under the paws; the key under the tapping paw lights up. */
static void draw_keys(float cx, float y, float t)
{
    int x0 = iround(cx) - 7, y0 = iround(y);
    for (int c = 0; c < 15; c++) {
        px(x0 + c, y0, C_G1);
        px(x0 + c, y0 + 1, C_G3);
    }
    int lit = sinf(t * 11.0f) > 0 ? 4 : 10;
    lit += (int)(fracf(t * 0.9f) * 2.0f);
    px(x0 + lit, y0, C_WHITE);
}

static void draw_hearts(float cx, float top, float t, float amount)
{
    static const char *const HEART[] = { ".#.#.", "#o###", "#####", ".###.", "..#.." };
    for (int i = 0; i < 2; i++) {
        float ph = fracf(t * 0.9f + i * 0.5f);
        if (ph > amount) {
            continue;
        }
        int hx = iround(cx + (i ? 13 : -18) + sinf(ph * TAU + i) * 2);
        int hy = iround(top - ph * 10);
        stamp(HEART, 5, hx, hy, C_HEART, C_WHITE);
    }
}

static void draw_alert(int x, int y)
{
    static const char *const BANG[] = { ".##.", ".##.", ".##.", ".##.", "....", ".##." };
    stamp(BANG, 6, x - 2, y, C_ACC, C_ACC);
}

/* ---------------------------------------------------------------------------
 * Frame
 * ------------------------------------------------------------------------- */

/*
 * Screen pixel -> grid cell, with 0x80 set on a cell's last screen pixel. When
 * cells are 3+ pixels, that edge is drawn dimmer so the pixel grid shows.
 */
#define MAP_MAX 512
static uint8_t s_map[MAP_MAX];
static int s_size;

void muse_pixel_set_size(int px)
{
    s_size = px < MAP_MAX ? px : MAP_MAX;
    bool grid = s_size >= 3 * W;
    for (int i = 0; i < s_size; i++) {
        int cell = i * W / s_size;
        bool edge = grid && (i + 1) * W / s_size != cell;
        s_map[i] = (uint8_t)(cell | (edge ? 0x80 : 0));
    }
}

void muse_pixel_scale(uint16_t *dst, int stride_px, int x0, int x1, int y0, int y1)
{
    int n = x1 - x0 + 1;
    const uint8_t *xmap = &s_map[x0];
    const uint16_t *prev = NULL;
    uint8_t prev_m = 0;
    for (int y = y0; y <= y1; y++, dst += stride_px) {
        uint8_t m = s_map[y];
        if (prev && m == prev_m) {
            memcpy(dst, prev, n * sizeof(uint16_t));
            continue;
        }
        const uint8_t *row = &s_fb[(m & 0x7f) * W];
        if (m & 0x80) {
            for (int i = 0; i < n; i++) {
                dst[i] = s_pal_dim[row[xmap[i] & 0x7f]];
            }
        } else {
            for (int i = 0; i < n; i++) {
                uint8_t xm = xmap[i];
                uint8_t c = row[xm & 0x7f];
                dst[i] = xm & 0x80 ? s_pal_dim[c] : s_pal[c];
            }
        }
        prev = dst;
        prev_m = m;
    }
}


/* 1.29 performances (dizzy / sleepy / waking), each fed as progress
 * 0..1 (0 = not playing) and expanded to seconds on its own
 * timeline. All poses are drawn from the character's own primitives
 * -- no assets, nothing resident beyond this stack struct. The
 * timeline math lives in small Os helpers so the hot render path
 * stays O2 and the flash cost stays low (XIP headroom is tight). */
typedef struct {
    float dz_t, wk_t, sl_t;      /* seconds on each timeline, -1 = off */
    float dizzy, sit, pop, startle;
    float sway_ph, eye_ph, star_ph, eye_grow;
    float sl_yawn, sl_droop, sl_nod, sl_out, wk_yawn, wk_stretch;
    float tk, pant;      /* 1.30 tickle laugh / panting envelopes */
    float bob_mul, bob_add, lean_add, squash_mul;
    float width_k, height_k, sink, head_dx, head_dy;
    float step, splay_add, toe, foot_dy;
    float spk_mul, blush_mul, shadow_add;
} expr_t;

static void __attribute__((noinline, optimize("Os")))
expr_params(const muse_pose_t *p, expr_t *e)
{
    memset(e, 0, sizeof(*e));
    e->bob_mul = e->squash_mul = e->width_k = e->height_k = 1.0f;
    e->spk_mul = e->blush_mul = 1.0f;
    e->toe = 0.15f;
    /* Dizzy wins over waking, waking over sleepy: the UI already
     * keeps them apart, this only settles a same-frame overlap. */
    e->dz_t = p->dizzy > 0 ? clampf(p->dizzy, 0, 1) * 4.0f : -1.0f;
    e->wk_t = p->waking > 0 ? clampf(p->waking, 0, 1) * 1.5f : -1.0f;
    e->sl_t = p->sleepy > 0 ? clampf(p->sleepy, 0, 1) * 4.0f : -1.0f;
    if (e->dz_t >= 0) {
        e->wk_t = e->sl_t = -1.0f;
    } else if (e->wk_t >= 0) {
        e->sl_t = -1.0f;
    }
    /* 1.30 tickle: dizzy wins outright; a laugh also holds sleepy and
     * waking off (the hand is on the face, nobody is falling asleep). */
    e->tk = e->dz_t >= 0 ? 0.0f : clampf(p->tickle, 0, 1);
    e->pant = (e->dz_t >= 0 || e->tk > 0.0f) ? 0.0f : clampf(p->pant, 0, 1);
    if (e->tk > 0.0f || e->pant > 0.0f) {
        e->wk_t = e->sl_t = -1.0f;
    }
    if (e->dz_t >= 0) {
        /* 0.00-0.45 startled lean-back, 0.35-1.70 spiral eyes +
         * sway accelerating, 1.70-2.90 sitting down dazed,
         * 2.90-3.45 head shake, 3.30-4.00 pop up and stand steady. */
        float t = e->dz_t;
        e->dizzy = ss(seg(t, 0.0f, 0.18f)) * (1.0f - ss(seg(t, 3.55f, 4.0f)));
        e->startle = bump(t, 0.0f, 0.12f, 0.25f, 0.55f);
        e->sit = ss(seg(t, 1.70f, 2.15f)) * (1.0f - ss(seg(t, 2.95f, 3.35f)));
        e->pop = sinf(seg(t, 3.30f, 3.85f) * 3.1416f);
        /* Sway phase with a ramping rate: omega grows 1.6 -> ~4.6
         * rad/s across the spiral phase (the quadratic term), then
         * decays back as the character sits (the saturating tail),
         * so phase stays continuous. Eyes and stars share the shape
         * at their own rates. One phase for the whole body (parts
         * differ only in offset) -- mixed frequencies jitter (v55). */
        float u = 0.0f;
        if (t > 0.35f) {
            float x = t - 0.35f;
            u = x < 1.35f ? x : 1.35f + 0.35f * (1.0f - expf(-(x - 1.35f) / 0.35f));
        }
        e->sway_ph = 1.6f * t + 1.1f * u * u;
        e->eye_ph = 1.1f * t + 0.9f * u * u;
        e->star_ph = 1.4f * t + 0.7f * u * u;
        e->eye_grow = (0.6f + 0.4f * ss(seg(t, 0.30f, 0.80f)))
                    * (1.0f - 0.15f * e->sit)
                    * (1.0f - 0.25f * ss(seg(t, 3.25f, 3.55f)));
        float amp = (1.2f + 0.9f * ss(seg(t, 0.35f, 1.70f)))
                  * (1.0f - 0.8f * e->sit) * e->dizzy;
        e->bob_mul = 1.0f - 0.7f * e->dizzy;
        e->lean_add = sinf(e->sway_ph) * amp - e->startle * 0.8f;
        e->bob_add = cosf(e->sway_ph) * 0.25f * e->dizzy
                   - e->startle * 0.7f - e->pop * 2.2f;
        e->squash_mul = 1.0f + sinf(e->sway_ph + 0.9f) * 0.015f * e->dizzy;
        /* Startled tall, sitting sunk and wide, popping stretched. */
        e->width_k = (1.0f - 0.03f * e->startle) * (1.0f + 0.14f * e->sit)
                   * (1.0f - 0.04f * e->pop);
        e->height_k = (1.0f + 0.05f * e->startle) * (1.0f - 0.16f * e->sit)
                    * (1.0f + 0.07f * e->pop);
        e->sink = 2.6f * e->sit;
        /* Head lags the sway, droops sitting, shakes to clear. */
        e->head_dx = sinf(e->sway_ph - 0.7f) * 0.4f * e->dizzy * (1.0f - 0.7f * e->sit);
        e->head_dy = cosf(e->sway_ph - 0.4f) * 0.25f * e->dizzy
                   - e->startle * 1.6f + e->sit * 1.3f;
        if (t > 2.90f && t < 3.45f) {
            float env = bump(t, 2.90f, 3.02f, 3.25f, 3.45f);
            e->head_dx += sinf((t - 2.90f) * 30.0f) * 1.7f * env;
            e->head_dy += cosf((t - 2.90f) * 30.0f) * 0.3f * env;
        }
        e->step = sinf(e->sway_ph) * 0.3f * e->dizzy * (1.0f - e->sit);
        e->splay_add = e->dizzy + 3.5f * e->sit;
        e->toe = 0.15f + 0.25f * e->dizzy + 0.45f * e->sit;
        e->foot_dy = 0.4f * e->sit - 1.2f * e->pop;
        if (e->dizzy > 0.05f) e->spk_mul = 0.0f;   /* only the head stars */
        e->blush_mul = 1.0f - 0.2f * e->dizzy;
        e->shadow_add = 3.0f * e->sit - 2.0f * e->pop;
    } else if (e->sl_t >= 0) {
        /* 0.20-1.70 the big yawn, lids drooping from 0.80, nods at
         * ~1.95 and ~2.95, Zzz from 1.60, eyes shut and head down
         * into the dark at 3.60-4.00. */
        float t = e->sl_t;
        e->sl_yawn = bump(t, 0.20f, 0.85f, 1.10f, 1.70f);
        e->sl_droop = ss(seg(t, 0.80f, 3.60f));
        e->sl_nod = bump(t, 1.75f, 1.95f, 2.05f, 2.30f)
                  + bump(t, 2.75f, 2.95f, 3.05f, 3.35f);
        e->sl_out = ss(seg(t, 3.60f, 4.0f));
        e->bob_mul = 1.0f - 0.65f * e->sl_droop;
        e->lean_add = sinf(t * 1.1f) * 0.5f * e->sl_droop;
        e->bob_add = e->sl_nod * 0.9f + e->sl_out * 0.6f;
        e->width_k = 1.0f + 0.03f * e->sl_droop;
        e->height_k = 1.0f - 0.05f * e->sl_droop - 0.03f * e->sl_out;
        e->sink = 0.8f * e->sl_droop + 0.5f * e->sl_out;
        e->head_dx = 0.4f * e->sl_droop;
        e->head_dy = -e->sl_yawn + 1.5f * e->sl_nod + 1.2f * e->sl_out;
        e->spk_mul = 1.0f - e->sl_droop;
        e->blush_mul = 1.0f - 0.3f * e->sl_droop;
    } else if (e->wk_t >= 0) {
        /* 0.10-0.95 squinting yawn, 0.35-1.35 arms-up stretch,
         * 1.05-1.50 blink awake. */
        float t = e->wk_t;
        e->wk_yawn = bump(t, 0.10f, 0.45f, 0.60f, 0.95f);
        e->wk_stretch = ss(seg(t, 0.35f, 0.75f))
                      * (1.0f - ss(seg(t, 1.00f, 1.35f)));
        e->bob_mul = 1.0f - 0.5f * e->wk_stretch;
        e->bob_add = -0.8f * e->wk_stretch;   /* up on tiptoe */
        e->width_k = 1.0f - 0.05f * e->wk_stretch;
        e->height_k = 1.0f + 0.08f * e->wk_stretch;
        e->head_dy = -0.8f * e->wk_yawn - 1.2f * e->wk_stretch;
    }
    if (e->tk > 0.0f) {
        /* Laughing: a fast side-to-side shake with a bounce on the
         * same phase, squashing as it lands; the head lags the body.
         * One phase for everything (mixed frequencies jitter, v55). */
        float ph = p->t * 21.0f;
        e->sway_ph = ph;   /* the arms pat on the laugh's phase */
        e->bob_mul = 1.0f - 0.6f * e->tk;
        e->lean_add += sinf(ph) * 1.5f * e->tk;
        e->bob_add += -fabsf(sinf(ph * 0.5f)) * 1.4f * e->tk;
        e->squash_mul *= 1.0f + sinf(ph + 1.0f) * 0.035f * e->tk;
        e->width_k *= 1.0f + 0.03f * e->tk;
        e->head_dx += sinf(ph - 0.7f) * 0.9f * e->tk;
        e->head_dy += cosf(ph - 0.4f) * 0.4f * e->tk;
        e->step = sinf(ph) * 0.35f * e->tk;
        e->splay_add += 1.2f * e->tk;
        e->blush_mul = 1.0f + 0.6f * e->tk;
        e->spk_mul = 0.0f;   /* the tears are the foreground */
    } else if (e->pant > 0.0f) {
        /* Panting it out: slow heaves, head down a little, settling. */
        float ph = p->t * 7.0f;
        e->sway_ph = ph;   /* the panting mouth breathes on this phase */
        e->bob_mul = 1.0f - 0.5f * e->pant;
        e->bob_add += sinf(ph) * 0.55f * e->pant;
        e->squash_mul *= 1.0f + sinf(ph + 0.8f) * 0.025f * e->pant;
        e->sink += 0.5f * e->pant;
        e->head_dy += 0.9f * e->pant + sinf(ph) * 0.3f * e->pant;
        e->blush_mul = 1.0f + 0.3f * e->pant;
    }
}

static void __attribute__((noinline, optimize("Os")))
expr_arms(const expr_t *e, const avatar_t *j, float adx, float ay, float base,
          limb_t arms[2])
{
    if (e->dz_t >= 0) {
        /* Arm keyframes blended in sequence, finally by the
         * envelope so nothing pops: flung up at the startle,
         * drooped out for balance through the sway (v54: a
         * windmill read as struggling, ning), planted on the
         * ground either side while sitting, thrown up on the pop. */
        for (int i = 0; i < 2; i++) {
            float side = i ? 1.0f : -1.0f;
            limb_t tgt = { j->cx + side * (adx + 0.5f),
                           ay + 2.0f + cosf(e->sway_ph + side * 1.57f) * 0.7f,
                           side * (0.5f + sinf(e->sway_ph + side * 1.57f) * 0.12f) };
            limb_t up = { j->cx + side * (adx + 1.5f), j->cy - 6.0f, side * 2.2f };
            limb_t plant = { j->cx + side * (adx + 1.2f), base - 3.6f, side * 0.5f };
            float w_up = e->startle > e->pop ? e->startle : e->pop;
            tgt.x += (up.x - tgt.x) * w_up;
            tgt.y += (up.y - tgt.y) * w_up;
            tgt.angle += (up.angle - tgt.angle) * w_up;
            tgt.x += (plant.x - tgt.x) * e->sit;
            tgt.y += (plant.y - tgt.y) * e->sit;
            tgt.angle += (plant.angle - tgt.angle) * e->sit;
            arms[i].x += (tgt.x - arms[i].x) * e->dizzy;
            arms[i].y += (tgt.y - arms[i].y) * e->dizzy;
            arms[i].angle += (tgt.angle - arms[i].angle) * e->dizzy;
        }
    } else if (e->sl_t >= 0) {
        /* Arms droop heavier as the lids fall. */
        for (int i = 0; i < 2; i++) {
            float side = i ? 1.0f : -1.0f;
            limb_t tgt = { j->cx + side * (adx - 0.5f),
                           ay + 2.5f * e->sl_droop + e->sl_nod * 0.6f,
                           side * (0.3f - 0.14f * e->sl_droop) };
            arms[i].x += (tgt.x - arms[i].x) * e->sl_droop;
            arms[i].y += (tgt.y - arms[i].y) * e->sl_droop;
            arms[i].angle += (tgt.angle - arms[i].angle) * e->sl_droop;
        }
    } else if (e->tk > 0.0f) {
        /* Paws clutching the belly, patting in turn with the shake. */
        for (int i = 0; i < 2; i++) {
            float side = i ? 1.0f : -1.0f;
            limb_t tgt = { j->cx + side * 5.0f,
                           ay + 3.0f + sinf(e->sway_ph + side * 1.57f) * 0.9f,
                           -side * 1.25f };
            arms[i].x += (tgt.x - arms[i].x) * e->tk;
            arms[i].y += (tgt.y - arms[i].y) * e->tk;
            arms[i].angle += (tgt.angle - arms[i].angle) * e->tk;
        }
    } else if (e->pant > 0.0f) {
        /* Paws drooped, still heaving a little. */
        for (int i = 0; i < 2; i++) {
            float side = i ? 1.0f : -1.0f;
            limb_t tgt = { j->cx + side * (adx - 0.5f), ay + 2.2f * e->pant,
                           side * 0.2f };
            arms[i].x += (tgt.x - arms[i].x) * e->pant;
            arms[i].y += (tgt.y - arms[i].y) * e->pant;
            arms[i].angle += (tgt.angle - arms[i].angle) * e->pant;
        }
    } else if (e->wk_t >= 0) {
        /* Both arms straight up beside the head. */
        for (int i = 0; i < 2; i++) {
            float side = i ? 1.0f : -1.0f;
            limb_t up = { j->cx + side * (adx + 0.5f), j->cy - 11.0f, side * 2.5f };
            arms[i].x += (up.x - arms[i].x) * e->wk_stretch;
            arms[i].y += (up.y - arms[i].y) * e->wk_stretch;
            arms[i].angle += (up.angle - arms[i].angle) * e->wk_stretch;
        }
    }
}

/* Face for a performance; false when none is playing. */
static bool __attribute__((noinline, optimize("Os")))
expr_face(const expr_t *e, eye_style_t *style, mouth_t *mouth,
          float *open, float *mouth_open)
{
    if (e->dz_t >= 0) {
        /* Wide startled eyes, spirals from 0.30 s until the head
         * shake clears them at 3.55 s, then a relieved grin. */
        if (e->dz_t < 0.30f) {
            *style = EYES_WIDE;
            *mouth = MOUTH_O;
        } else if (e->dz_t < 3.55f) {
            *style = EYES_DIZZY;
            *mouth = e->dz_t > 2.90f ? MOUTH_FLAT : MOUTH_WAVY;
        } else {
            *style = EYES_NORMAL;
            *mouth = MOUTH_GRIN;
            *open = 1.0f;
        }
    } else if (e->sl_t >= 0) {
        /* Lids droop, squeeze over the yawn and each nod, close
         * fully into the dark. */
        *style = EYES_NORMAL;
        *open = (1.0f - 0.72f * e->sl_droop) * (1.0f - 0.85f * e->sl_yawn)
              * (1.0f - 0.6f * clampf(e->sl_nod, 0, 1)) * (1.0f - e->sl_out);
        if (e->sl_yawn > 0.08f) {
            *mouth = MOUTH_YAWN;
            *mouth_open = e->sl_yawn;
        } else {
            *mouth = e->sl_out > 0.5f ? MOUTH_SMILE : MOUTH_FLAT;
        }
    } else if (e->tk > 0.0f) {
        /* Squeezed-shut happy eyes and the wide laughing mouth,
         * pulsing open and shut on the shake's phase. */
        *style = EYES_HAPPY;
        *mouth = MOUTH_LAUGH;
        *mouth_open = 0.55f + 0.45f * sinf(e->sway_ph);
    } else if (e->pant > 0.0f) {
        /* Half-lidded, a small o mouth pulsing with each breath. */
        *style = EYES_NORMAL;
        *open = 1.0f - 0.55f * e->pant;
        *mouth = MOUTH_YAWN;
        *mouth_open = (0.22f + 0.18f * sinf(e->sway_ph)) * e->pant;
    } else if (e->wk_t >= 0) {
        /* Squint through the yawn and stretch, open with one blink
         * at ~1.25 s and a grin to finish. */
        *style = EYES_NORMAL;
        float awake = ss(seg(e->wk_t, 0.95f, 1.20f));
        *open = (0.18f + 0.82f * awake)
              * (1.0f - 0.9f * bump(e->wk_t, 1.18f, 1.26f, 1.30f, 1.42f))
              * (1.0f - 0.7f * e->wk_yawn);
        if (e->wk_yawn > 0.08f) {
            *mouth = MOUTH_YAWN;
            *mouth_open = e->wk_yawn * 0.85f;
        } else {
            *mouth = e->wk_t > 1.05f ? MOUTH_GRIN : MOUTH_SMILE;
        }
    } else {
        return false;
    }
    return true;
}

/* Head stars (dizzy) and rising Zzz (sleepy). */
static void __attribute__((noinline, optimize("Os")))
expr_fg(const expr_t *e, const avatar_t *j, float top)
{
    if (e->dizzy > 0.05f) {
        /* Three stars orbiting the head, in the grid so they turn
         * with the character; the orbit speeds up with the sway
         * and coasts while sitting. */
        for (int i = 0; i < 3; i++) {
            float a = e->star_ph + i * TAU / 3.0f;   /* same way as eyes */
            int sx = iround(j->cx + cosf(a) * 13.5f);
            int sy = iround(top + 1.5f + sinf(a) * 3.0f);
            float tw = 0.55f + 0.35f * sinf(e->dz_t * 3.0f + i * 2.1f);
            draw_sparkle(sx, sy, tw * e->dizzy + 0.15f, sinf(a) > 0);
        }
    }
    if (e->tk > 0.05f) {
        /* Tears of laughter flying from the eye corners, self-drawn:
         * each side cycles out and up, dissolving as it goes. */
        for (int i = 0; i < 2; i++) {
            float side = i ? 1.0f : -1.0f;
            float ph = fracf(e->sway_ph * 0.16f + i * 0.5f);
            int tx = iround(j->cx + side * (10.0f + ph * 6.0f));
            int ty = iround(top + 12.0f - ph * 5.0f);
            if (ph < 0.85f) {
                px(tx, ty, C_G1);
                px(tx, ty + 1, C_G1);
                px(tx + (int)side, ty + 1, C_G2);
                px(tx + (int)side, ty + 2, C_G2);
            }
        }
    }
    if (e->sl_t > 1.60f) {
        /* Zzz rising from the head's right, growing and dissolving
         * as they climb; the last is still rising into the dark. */
        for (int i = 0; i < 3; i++) {
            float ph = fracf((e->sl_t - 1.60f) / 1.7f + i / 3.0f);
            int zx = iround(j->cx + 13.0f + ph * 5.0f);
            int zy = iround(top + 4.0f - ph * 10.0f);
            float strength = 0.3f + 0.7f * ss(seg(ph, 0.0f, 0.15f))
                                 * (1.0f - ss(seg(ph, 0.75f, 1.0f)));
            draw_zzz(zx, zy, ph < 0.35f ? 0 : ph < 0.7f ? 1 : 2, strength);
        }
    }
}

void muse_pixel_render(const muse_pose_t *p)
{
    static muse_speaking_t speech;
    static bool s_luts;
    if (!s_luts) {
        init_luts();
        s_luts = true;
    }
    float dt = s_eyes.last_t > 0 ? clampf(p->t - s_eyes.last_t, 0, 0.2f) : 0.04f;
    s_eyes.last_t = p->t;

    muse_mode_t mode = p->mode;
    /* Powering down: the avatar waves, then nods off as the glow fades. */
    float fade = mode == MUSE_MODE_OFF ? clampf(1.0f - p->mode_t / 1.3f, 0, 1) : 1.0f;
    expr_t e;
    expr_params(p, &e);
    float wk_t = e.wk_t, sl_t = e.sl_t;
    float dizzy = e.dizzy;
    float happy = p->happy * (1.0f - dizzy)
                * (sl_t >= 0 || wk_t >= 0 || e.tk > 0.0f || e.pant > 0.0f ? 0.0f : 1.0f);
    float level = p->level;
    float t = p->t;
    bool working = mode == MUSE_MODE_THINKING && p->working > 0.5f;
    muse_speaking_update(&speech, mode == MUSE_MODE_SPEAKING, dt, p->mode_t, level);

    update_palette(working ? &WORKING_SCHEME : &SCHEMES[mode], dt);
    float blink = eyes_update(p, dt);

    memset(s_fb, C_BG, sizeof(s_fb));

    /* ---- body motion ---- */
    float bob, breathe_rate = 2.0f, lean = 0, hop = 0;
    switch (mode) {
    case MUSE_MODE_LISTENING:
        bob = sinf(t * 3.0f) * 0.6f;
        break;
    case MUSE_MODE_THINKING:
        if (working) {
            bob = sinf(t * 4.2f) * 0.5f;
        } else {
            bob = sinf(t * 2.4f) * 0.8f;
            lean = sinf(t * 1.3f) * 1.2f;
        }
        break;
    case MUSE_MODE_SPEAKING:
        bob = sinf(t * 2.5f) * 0.25f - speech.energy * 0.65f;
        lean = (speech.lift[1] - speech.lift[0]) * .65f;
        break;
    case MUSE_MODE_ERROR:
        bob = 1.0f;
        lean = sinf(t * 18.0f) * (p->mode_t < 0.6f ? 1.0f : 0.0f);
        break;
    default:
        bob = sinf(t * 1.8f) * 1.0f;
        break;
    }
    if (happy > 0) {
        hop = fabsf(sinf(t * 9.0f)) * 3.0f * happy;
    }
    bob = bob * e.bob_mul + e.bob_add;
    lean += e.lean_add;

    /* Boot: the avatar pops up from a squash, then opens their eyes. */
    float boot = mode == MUSE_MODE_BOOT ? clampf(p->mode_t / 1.4f, 0, 1) : 1.0f;
    float pop = mode == MUSE_MODE_BOOT ? clampf(p->mode_t / 0.6f, 0, 1) : 1.0f;
    float squash = 1.0f - (1.0f - pop) * 0.35f + sinf(pop * 3.1416f) * 0.06f;

    float breathe = sinf(t * breathe_rate + 1.0f) * 0.03f;
    squash *= e.squash_mul;
    avatar_t j;
    j.a = (16.0f * (1 + breathe) * (2.0f - squash) + level * 0.8f) * e.width_k;
    j.b = 23.0f * (1 - breathe) * squash * e.height_k;
    j.cx = 32.0f + lean;
    j.cy = 56.5f - j.b + bob * 0.5f - hop + e.sink;   /* feet stay near the ground */
    j.fa = j.a * 0.66f;
    j.fb = 7.4f * squash * e.height_k;
    j.fx = j.cx + lean * 0.3f;
    j.fy = j.cy - j.b * 0.30f + bob * 0.3f;
    j.fx += e.head_dx;
    j.fy += e.head_dy;
    if (mode == MUSE_MODE_SPEAKING) j.fy += speech.nod * .8f;

    /* ---- background layers ---- */
    float aura_r = 29.0f + level * 4.0f + sinf(t * 1.5f) * 1.0f
                   + sinf(t * 2.4f) * 0.5f * dizzy;
    float aura_s = (0.75f * boot + level * 0.4f) * fade;
    draw_aura(j.cx, j.cy - 3, aura_r, aura_s);
    if (mode == MUSE_MODE_LISTENING) {
        draw_rings(j.cx, j.fy + 2, t, level, 0.9f);
    } else if (mode == MUSE_MODE_SPEAKING) {
        draw_rings(j.cx, j.fy + 2, t, level, 0.6f);
    }
    draw_shadow(j.cx, 58.5f, 13.0f - hop * 0.8f + e.shadow_add);

    float spk_speed = working ? 1.8f : mode == MUSE_MODE_THINKING ? 2.8f : mode == MUSE_MODE_LISTENING ? 1.2f
                    : mode == MUSE_MODE_SPEAKING ? 1.5f : 0.6f;
    int spk_count = mode == MUSE_MODE_BOOT ? (int)(boot * 6) : working ? 3 : (int)(6 * fade);
    if (e.spk_mul < 1.0f) spk_count = (int)(spk_count * e.spk_mul);
    draw_sparkles(p, j.cx, j.cy, false, spk_speed, spk_count);

    /* ---- limbs ---- */
    float base = j.cy + j.b;
    limb_t feet[2];
    float splay = 7.0f + e.splay_add;
    float foot_y = base - 0.5f + e.foot_dy;
    feet[0] = (limb_t){ j.cx - splay, foot_y + (happy > 0 ? hop * 0.3f : e.step), -e.toe };
    feet[1] = (limb_t){ j.cx + splay, foot_y + (happy > 0 ? hop * 0.3f : -e.step), e.toe };

    limb_t arms[2];
    float adx = j.a + 0.3f;
    float ay = j.cy + 4.0f;
    switch (mode) {
    case MUSE_MODE_LISTENING:
        /* Hands raised beside the face, like cupping an ear. */
        arms[0] = (limb_t){ j.cx - adx + 1.0f, j.fy + 5.0f, 0.55f };
        arms[1] = (limb_t){ j.cx + adx - 1.0f, j.fy + 5.0f, -0.55f };
        break;
    case MUSE_MODE_THINKING:
        if (working) {
            /* Both paws in front, tapping away in turn. */
            float tap_l = fmaxf(0, sinf(t * 11.0f)) * 1.6f;
            float tap_r = fmaxf(0, -sinf(t * 11.0f)) * 1.6f;
            arms[0] = (limb_t){ j.cx - 6.0f, ay + 2.0f - tap_l, 1.15f };
            arms[1] = (limb_t){ j.cx + 6.0f, ay + 2.0f - tap_r, -1.15f };
        } else {
            /* One paw up to the chin. */
            arms[0] = (limb_t){ j.cx - adx, ay, -0.35f };
            arms[1] = (limb_t){ j.cx + 7.5f, j.fy + j.fb + 3.5f, -1.1f };
        }
        break;
    case MUSE_MODE_OFF: {
        float w = sinf(t * 12.0f) * 0.35f * fade;
        arms[0] = (limb_t){ j.cx - adx, ay, -0.3f };
        arms[1] = (limb_t){ j.cx + adx + 1.0f, j.cy - 4.0f, -2.3f - w };
        break;
    }
    case MUSE_MODE_SPEAKING: {
        for (int i = 0; i < 2; i++) {
            float side = i ? 1 : -1;
            arms[i] = (limb_t){j.cx + side * (adx + speech.extend[i] * 3.2f - speech.inward[i] * 8.5f),
                ay - speech.lift[i] * 10.0f - speech.extend[i] * 2.0f,
                side * (.30f + speech.lift[i] * 1.05f) + speech.wrist[i]};
        }
        break;
    }
    default: {
        float sway = sinf(t * 1.8f + 0.6f) * 0.08f;
        if (happy > 0) {
            /* Arms up and wiggling. */
            float wig = sinf(t * 14.0f) * 0.25f;
            arms[0] = (limb_t){ j.cx - adx - 1.0f, j.cy - 4.0f, 2.4f + wig };
            arms[1] = (limb_t){ j.cx + adx + 1.0f, j.cy - 4.0f, -2.4f - wig };
        } else {
            arms[0] = (limb_t){ j.cx - adx, ay, -0.3f + sway };
            arms[1] = (limb_t){ j.cx + adx, ay, 0.3f - sway };
        }
        break;
    }
    }
    expr_arms(&e, &j, adx, ay, base, arms);
    /* Blend from the last visible hand positions when entering or leaving
     * speaking, including a cut-off short reply. Other states retain their poses. */
    static limb_t previous_arms[2], from_arms[2];
    static muse_mode_t previous_mode;
    static float previous_t, arm_transition = 1;
    if (previous_t > 0 && p->t - previous_t < .25f && mode != previous_mode &&
        (mode == MUSE_MODE_SPEAKING || previous_mode == MUSE_MODE_SPEAKING)) {
        memcpy(from_arms, previous_arms, sizeof(from_arms));
        arm_transition = 0;
    }
    if (p->t - previous_t > .25f) arm_transition = 1;
    if (arm_transition < 1) {
        arm_transition = clampf(arm_transition + dt / .28f, 0, 1);
        float blend = muse_speak_ease(arm_transition);
        for (int i = 0; i < 2; i++) {
            arms[i].x = from_arms[i].x + (arms[i].x - from_arms[i].x) * blend;
            arms[i].y = from_arms[i].y + (arms[i].y - from_arms[i].y) * blend;
            arms[i].angle = from_arms[i].angle + (arms[i].angle - from_arms[i].angle) * blend;
        }
    }
    memcpy(previous_arms, arms, sizeof(arms));
    previous_mode = mode;
    previous_t = p->t;
    draw_avatar(&j, arms, feet);

    /* ---- face ---- */
    float eye_y = j.fy - 0.5f;
    float eye_dx = j.fa * 0.48f;
    eye_style_t style = EYES_NORMAL;
    float open = 1.0f - blink;
    mouth_t mouth = MOUTH_SMILE;
    float mouth_open = 0;

    switch (mode) {
    case MUSE_MODE_BOOT:
        open = p->mode_t < 0.9f ? 0.0f : clampf((p->mode_t - 0.9f) / 0.3f, 0, 1);
        break;
    case MUSE_MODE_LISTENING:
        style = EYES_WIDE;
        mouth = MOUTH_O;
        break;
    case MUSE_MODE_THINKING:
        open *= working ? 1.0f : 0.85f;
        mouth = working ? MOUTH_SMILE : MOUTH_HMM;
        break;
    case MUSE_MODE_SPEAKING:
        mouth = MOUTH_TALK;
        /* Real audio drives articulation; caption-only replies have a visual
         * speaking rhythm so their mouth no longer stays fixed shut. This
         * avatar keeps the mouth small: muse_speaking.h's 0..1 range is
         * shared with custom avatars, so the scaling stays here. */
        mouth_open = clampf(speech.mouth * (speech.heard_voice ? 2.0f / 3.0f : .5f), 0, .45f);
        if (speech.heard_voice && speech.quiet > .52f) {
            /* A small closed-eye smile softens a genuine pause in speech. */
            style = EYES_HAPPY;
            mouth = MOUTH_GRIN;
            mouth_open = 0;
        } else if (mouth_open > .16f &&
            (!speech.heard_voice || level < speech.energy * .8f)) mouth = MOUTH_O;
        if (speech.eye_wide > .4f) style = EYES_WIDE;
        break;
    case MUSE_MODE_ERROR:
        style = EYES_X;
        mouth = MOUTH_FLAT;
        break;
    case MUSE_MODE_OFF:
        open = clampf((1.0f - p->mode_t / 1.0f) * 1.5f, 0, 1);
        mouth = MOUTH_SMILE;
        break;
    default:
        break;
    }
    if (happy > 0.2f && mode != MUSE_MODE_ERROR) {
        style = EYES_HAPPY;
        mouth = MOUTH_GRIN;
    }
    expr_face(&e, &style, &mouth, &open, &mouth_open);

    float gaze_x = s_eyes.gx;
    if (mode == MUSE_MODE_SPEAKING) gaze_x = clampf(gaze_x + speech.gaze, -1, 1);
    if (sl_t >= 0 || wk_t >= 0 || e.tk > 0.0f || e.pant > 0.0f) gaze_x = 0.0f;
    if (style == EYES_DIZZY) {
        draw_dizzy_eye(j.fx - eye_dx, eye_y, e.eye_ph, e.eye_grow);
        draw_dizzy_eye(j.fx + eye_dx, eye_y, e.eye_ph, e.eye_grow);
    } else {
        draw_eye(j.fx - eye_dx, eye_y, open, style, gaze_x, s_eyes.gy);
        draw_eye(j.fx + eye_dx, eye_y, open, style, gaze_x, s_eyes.gy);
    }

    /* Tiny brows for the expressive states. */
    int bl = iround(j.fx - eye_dx), br = iround(j.fx + eye_dx), by = iround(eye_y) - 4;
    if (style == EYES_DIZZY) {
        /* Soft raised arcs, not a worried slant (v43). */
        px(bl - 1, by, C_BROW); px(bl, by - 1, C_BROW); px(bl + 1, by, C_BROW);
        px(br - 1, by, C_BROW); px(br, by - 1, C_BROW); px(br + 1, by, C_BROW);
    } else if (sl_t >= 0) {
        /* Heavy lids: brows sagging down toward the outside. */
        int sag = iround(e.sl_droop);
        px(bl - 1, by + sag, C_BROW); px(bl, by, C_BROW);
        px(br, by, C_BROW); px(br + 1, by + sag, C_BROW);
    } else if (e.tk > 0.3f) {
        /* Brows up with the laugh. */
        px(bl - 1, by - 1, C_BROW); px(bl, by - 1, C_BROW);
        px(br - 1, by - 1, C_BROW); px(br, by - 1, C_BROW);
    } else if (wk_t >= 0 && e.wk_stretch > 0.3f) {
        px(bl - 1, by - 1, C_BROW); px(bl, by - 1, C_BROW);
        px(br - 1, by - 1, C_BROW); px(br, by - 1, C_BROW);
    } else if (working) {
        /* Busy, not puzzled: brows up a touch. */
        px(bl - 1, by - 1, C_BROW); px(bl, by - 1, C_BROW);
        px(br - 1, by - 1, C_BROW); px(br, by - 1, C_BROW);
    } else if (mode == MUSE_MODE_THINKING) {
        px(bl - 1, by + 1, C_BROW); px(bl, by + 1, C_BROW);
        px(br - 1, by, C_BROW); px(br, by - 1, C_BROW);
    } else if (mode == MUSE_MODE_LISTENING) {
        px(bl - 1, by - 1, C_BROW); px(bl, by - 1, C_BROW);
        px(br - 1, by - 1, C_BROW); px(br, by - 1, C_BROW);
    } else if (mode == MUSE_MODE_SPEAKING) {
        int raise = iround(speech.brow * 2);
        px(bl - 1, by - raise, C_BROW); px(bl, by - raise, C_BROW);
        px(br - 1, by - raise, C_BROW); px(br, by - raise, C_BROW);
    }

    float blush = (0.55f + happy * 0.45f + (mode == MUSE_MODE_SPEAKING ? 0.15f : 0.0f))
                  * e.blush_mul;   /* a little pale, still cute */
    /* v61: the bigger dizzy spiral reaches the blush's old spot;
     * while dizzy the blush sits a cell lower and further out so
     * it never paints over the rings. */
    float blush_dx = j.fa * (style == EYES_DIZZY ? 0.80f : 0.72f);
    int blush_y = iround(eye_y + (style == EYES_DIZZY ? 3 : 2));
    draw_blush(iround(j.fx - blush_dx), blush_y, blush);
    draw_blush(iround(j.fx + blush_dx), blush_y, blush);

    draw_mouth(iround(j.fx), iround(eye_y + 3), mouth, mouth_open);

    /* ---- foreground ---- */
    draw_sparkles(p, j.cx, j.cy, true, spk_speed, spk_count);

    float top = j.cy - j.b;
    if (mode == MUSE_MODE_LISTENING || mode == MUSE_MODE_SPEAKING) {
        draw_waves(j.cx, j.fy + 2, j.a, level, t);
    }
    if (working) {
        draw_keys(j.cx, ay + 4.5f, t);
        draw_spinner(j.cx + 16, top + 3, t);
    } else if (mode == MUSE_MODE_THINKING) {
        draw_thought_dots(j.cx + 14, top + 2, t);
    }
    if (happy > 0) {
        draw_hearts(j.cx, top + 1, t, happy);
    }
    expr_fg(&e, &j, top);
    if (mode == MUSE_MODE_ERROR) {
        draw_alert(iround(j.cx + 18), iround(top - 1));
    }

}
