/*
 * tekkick.c - "TekKick": a tekno / tribe kick processor (mono wet, stereo dry)
 *
 * The tribe recipe in one box: a 909-style kick overdriven hard, as if into a hot mixer channel,
 * EQ between the stages ("distort, EQ, repeat"), the sub kept clean and mono, a hit-triggered
 * gate so the tail ends before the next kick, and the rumble (a dark reverb ducked under the kick).
 *
 * KNOBS (screen values)
 *   0 Drive   0..100  OFF (clean), then two soft-clip stages, input gain 1.5x .. 48x. Default 40
 *   1 Punch   0..100  OFF, then attack boost from a transient detector (up to +12 dB). Default 30
 *   2 Boom    0..100  clean sub below ~90 Hz, +0 .. +12 dB. Default 30
 *   3 Tok     0..100  350 Hz knock, boosted before the drive, +0 .. +12 dB. Default 30
 *   4 Click   0..100  beater click above ~2.5 kHz, after the drive. Default 20
 *   5 Decay   0..100  OFF, then a gate opened by each hit: 20 ms .. 800 ms. Default OFF
 *   6 Rumble  0..100  OFF, then the rumble level. Default OFF
 *   7 Level   0..100  wet output, 0 .. 2x, 50 = 1x. Default 50
 *   8 Mix     0..100  DJ crossfade (dry min(1,2-2m), wet min(1,2m)), default 100
 *
 * HOW IT WORKS (one mono path on (L+R)/2, written to both sides)
 *   detector  peak follower (instant attack, 10 ms release) and a 30 ms follower of it; a hit is a
 *             jump to 1.6x the slow one (+ -34 dBFS), re-armed 60 ms later once the kick settles.
 *   Tok       state-variable band-pass, 350 Hz, Q 1.5, added before the drive (the drive bites there).
 *   Drive     stage 1: gain, cubic soft clip; a 150 Hz low cut between (the mud out of stage 2);
 *             stage 2: 2.5x with a bias (asymmetric: even harmonics, like a driven mixer channel),
 *             soft clip; a 90 Hz one-pole high-pass takes the distorted lows and DC out, and the
 *             clean sub (90 Hz one-pole low-pass of the input) goes back in with Boom.
 *   Punch     gain 1 + Punch x (fast / slow - 1), capped at 4x, after the drive.
 *   Click     one-pole high-pass at 2.5 kHz added back.
 *   Decay     the gate starts at 1 on each hit and falls exponentially; gain min(1, 3 x gate).
 *   Rumble    runs once per block (5.5 kHz, all it needs below 250 Hz): 120 Hz high-pass, 4 damped
 *             combs + 2 all-passes (about 2 s), then back to 44.1 kHz through two 200 Hz low-passes,
 *             ducked under each hit (150 ms release), soft-clipped. The kick before the gate feeds it.
 *   Clip      a last soft clip before Level (unity at low level, ceiling 1.5x), so the peaks stay bounded.
 *   Knob maths only when a knob moves; gains glide across each 8-sample block. Footswitch off:
 *   128-sample ramp, then the input passes untouched at zero cost. Rumble OFF: no reverb work.
 *   Pedal-safe rules (docs/SAFE-DSP-RULES.md): no libm, no division, no switch, no static arrays,
 *   no double.
 *
 * State: in the arena, header sealed (zarena.h), the rumble's delay lines after it.
 * Validated by a magic number (change it when TkState changes).
 */

#include <stdint.h>
#include "../common/zarena.h"

/* ---- the cover: one beat of the output level, a scope that restarts on each hit (zdl_meter.h) ---- */
#ifndef TEKKICK_AUDIO_FUNC
#define TEKKICK_AUDIO_FUNC Fx_DLY_TekKick
#endif
#ifndef ZM_PIC
#define TK_PIC_X(f) _##f##_Pic
#define TK_PIC_(f) TK_PIC_X(f)
extern unsigned char TK_PIC_(TEKKICK_AUDIO_FUNC)[];       /* the cover data; the linker resolves it */
#define ZM_PIC TK_PIC_(TEKKICK_AUDIO_FUNC)
#endif
#define ZM_COL 3.86999243e-4f              /* 128 columns a beat: one beat across the screen */
#define ZM_BASE(z) 128u                    /* the frame shows lv[128..255]: a copy of lv[0..127] */
#define ZM_SNAP(z) { unsigned int i_; for (i_ = 0u; i_ < 128u; i_++) (z)->lv[128u + i_] = (z)->lv[i_]; }
#include "tekkick_layout.h"                /* ZM_TOP / ZM_CAP, from build.py */
#include "../common/zdl_meter.h"
/* fixed scale: the top row is +9.5 dB (the loudest output, 1.5 x Level 2x), 1.5 rows a dB (bottom ~-22 dB) */
#define TK_RPD    1.5f
#define TK_LINE   (9.5f - (float)(ZM_MID - ZM_TOP) / TK_RPD)

#ifdef __TI_COMPILER_VERSION__
#define TK_DO_PRAGMA(x) _Pragma(#x)
#define TK_EXPAND_PRAGMA(x) TK_DO_PRAGMA(x)
#define TK_ALWAYS_INLINE(fn) TK_EXPAND_PRAGMA(FUNC_ALWAYS_INLINE(fn))
#define TK_CODE_SECTION(fn) TK_EXPAND_PRAGMA(CODE_SECTION(fn, ".audio"))
#define TK_BLOCK_LOOP() TK_DO_PRAGMA(MUST_ITERATE(8, 8, 8)) TK_DO_PRAGMA(UNROLL(1))
#else
#define TK_ALWAYS_INLINE(fn)
#define TK_CODE_SECTION(fn)
#define TK_BLOCK_LOOP()
#endif

#define TK_MAGIC  0x544B3033u               /* "TK03": change when TkState changes */
#define TK_FADE   0.0625f                   /* on/off ramp per block: 128 samples  */
#define TK_NRV    892                       /* rumble delay lines: 167+193+211+239 combs, 53+29 all-passes */

typedef struct {
    unsigned int magic;
    unsigned int act;      /* 1: the wet path ran last block (its filters are live)  */
    unsigned int arm;      /* detector armed for the next hit                       */
    unsigned int tc;       /* cover: the next column (0..127) of the beat           */
    unsigned int cnt;      /* blocks since the last hit (stops at 100000)           */
    unsigned int ron;      /* 1: the rumble ran last block                          */
    unsigned int ci[6];    /* rumble delay positions                                */
    float e;               /* on/off ramp 0 (off) .. 1 (on)                         */
    float rk[9];           /* the knobs' raw values u comes from                    */
    float u[9];            /* screen values                                         */
    float G, pu, bo, tk, ck, df, ru, lv, dg, wg;   /* knob-derived                  */
    float sub, dl, dh, t1, t2, cl;                 /* sub, stage EQ, out HP, Tok, Click */
    float ef, es, gp, ag, gt, dk, rg;              /* detector, punch, gate, duck   */
    float rh, ra, rp, rc, r1, r2, cf[4];           /* rumble: HP, block sum, in/out, LPs, comb damping */
    ZmState zm;            /* the cover meter                                       */
    unsigned int seal[ZA_NSEAL(64 + sizeof(ZmState) / 4)]; /* bits 30, 29 of the words above, between blocks (zarena.h) */
    float rv[TK_NRV];      /* rumble delay lines: audio range, not sealed            */
} TkState;
ZA_CHECK(TkState);
/* sealed words: all before zm.lv[]; the meter history is under 0x2000 (ZM_NOLV), so already safe */
#define TK_HDR ((int)(offsetof(TkState, zm.lv) >> 2))

/* knobs arrive as (screen value) / 100; convert back like the rest of the pack */
TK_ALWAYS_INLINE(tk_ui)
static inline float tk_ui(float raw, float def_ui, float max_ui)
{
    float ui;
    if (!(raw >= 0.0f && raw <= 300.0f)) ui = def_ui;
    else if (raw <= 3.05f) ui = raw * 100.0f;
    else ui = raw;
    ui = (float)(int)(ui + 0.5f);
    if (ui > max_ui) ui = max_ui;
    if (ui < 0.0f) ui = 0.0f;
    return ui;
}

/* 1 / x for x > 0: a first guess from the float bits, then three Newton steps (no divide) */
TK_ALWAYS_INLINE(tk_recip)
static inline float tk_recip(float x)
{
    union { float f; unsigned int u; } c;
    float y;
    c.f = x;
    c.u = 0x7EF311C7u - c.u;
    y = c.f;
    y = y * (2.0f - x * y);
    y = y * (2.0f - x * y);
    y = y * (2.0f - x * y);
    return y;
}

/* 2^x for -60 < x < 60: integer part into the exponent bits, a polynomial for the rest */
TK_ALWAYS_INLINE(tk_exp2)
static inline float tk_exp2(float x)
{
    union { float f; unsigned int u; } c;
    int i = (int)(x + 64.0f) - 64;          /* floor */
    float f = x - (float)i;
    c.u = (unsigned int)(i + 127) << 23;
    return c.f * (1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * 0.0096181f))));
}

/* cubic soft clip: +-1.5 in -> +-1 out, smooth (odd harmonics) */
#define TK_SOFT(z) { if (z > 1.5f) z = 1.5f; if (z < -1.5f) z = -1.5f; z = z - z * z * z * 0.14814815f; }
#define TK_FLUSH(v) if (v < 1e-15f && v > -1e-15f) v = 0.0f;

/* ---- labels (the pedal screen) -------------------------------------------------------------- */
/* n in 0..999 as text, no leading zeros; returns the length */
static int tk_num(unsigned int n, char *out)
{
    int h = 0, t = 0, len = 0;
    while (n >= 100u) { n -= 100u; h++; }
    while (n >= 10u) { n -= 10u; t++; }
    if (h > 0) { out[len] = (char)('0' + h); len++; }
    if (h > 0 || t > 0) { out[len] = (char)('0' + t); len++; }
    out[len] = (char)('0' + (int)n); len++;
    out[len] = 0;
    return len;
}
static int tk_off(unsigned int value, char *out)
{
    if (value == 0u) { out[0] = 'O'; out[1] = 'F'; out[2] = 'F'; out[3] = 0; return 3; }
    if (value > 100u) value = 100u;
    return tk_num(value, out);
}
int ZDL_GetLabel_0(unsigned int value, char *out) { return tk_off(value, out); }   /* Drive  */
int ZDL_GetLabel_1(unsigned int value, char *out) { return tk_off(value, out); }   /* Punch  */
int ZDL_GetLabel_5(unsigned int value, char *out) { return tk_off(value, out); }   /* Decay  */
int ZDL_GetLabel_6(unsigned int value, char *out) { return tk_off(value, out); }   /* Rumble */

/* everything the knobs set; only when one moves */
TK_ALWAYS_INLINE(tk_knobs)
static inline void tk_knobs(TkState *s)
{
    const float *u = s->u;
    float m;
    s->G  = (u[0] > 0.5f) ? 1.5f * tk_exp2(u[0] * 0.05f) : 0.0f;        /* 1.5x .. 48x, 0 = clean */
    s->pu = u[1] * 0.01f;
    s->bo = u[2] * 0.03f;                                               /* sub +0 .. +3 (x4)     */
    s->tk = u[3] * 0.02f;                                               /* 3 x (1/Q 0.667) / 100 */
    s->ck = u[4] * 0.03f;
    if (u[5] > 0.5f) {                                                  /* tau 20 .. 800 ms      */
        const float tau = 0.02f * tk_exp2((u[5] - 1.0f) * 0.05375687f);
        const float k = 1.8140590e-4f * tk_recip(tau);                  /* 8 / 44100 / tau       */
        s->df = 1.0f - k + 0.5f * k * k;
    } else s->df = 0.0f;
    m = u[6] * 0.01f; s->ru = 1.5f * m * m;
    s->lv = u[7] * 0.02f;
    m = u[8] * 0.01f;
    s->dg = 2.0f - 2.0f * m; if (s->dg > 1.0f) s->dg = 1.0f;
    s->wg = 2.0f * m;        if (s->wg > 1.0f) s->wg = 1.0f;
}

/* rumble, one step per block: v (the block's mean) -> s->rc, the last one -> s->rp */
#define TK_COMB(off, len, g, n) { unsigned int j = s->ci[n]; float o; if (j >= (len)) j = 0u; \
    o = rv[(off) + j]; s->cf[n] = o * 0.65f + s->cf[n] * 0.35f; rv[(off) + j] = v + (g) * s->cf[n]; \
    j++; if (j >= (len)) j = 0u; s->ci[n] = j; sum += o; }
#define TK_AP(off, len, n) { unsigned int j = s->ci[n]; float b, o; if (j >= (len)) j = 0u; \
    b = rv[(off) + j]; o = b - sum; rv[(off) + j] = sum + 0.5f * b; \
    j++; if (j >= (len)) j = 0u; s->ci[n] = j; sum = o; }
TK_ALWAYS_INLINE(tk_rumble)
static inline void tk_rumble(TkState *s)
{
    float *rv = s->rv, v = s->ra * 0.125f, sum = 0.0f;
    if (v > 1.0f) v = 1.0f;
    if (v < -1.0f) v = -1.0f;
    s->rh += 0.12784f * (v - s->rh); v -= s->rh;       /* 120 Hz high-pass at 5.5 kHz */
    TK_COMB(0, 167, 0.9007f, 0) TK_COMB(167, 193, 0.8862f, 1)   /* feedback for about 2 s */
    TK_COMB(360, 211, 0.8762f, 2) TK_COMB(571, 239, 0.8610f, 3)
    TK_AP(810, 53, 4) TK_AP(863, 29, 5)
    TK_FLUSH(s->cf[0]) TK_FLUSH(s->cf[1]) TK_FLUSH(s->cf[2]) TK_FLUSH(s->cf[3]) TK_FLUSH(s->rh)
    TK_FLUSH(sum)
    s->rp = s->rc; s->rc = sum * 0.2f;
}
#undef TK_COMB
#undef TK_AP

/* once per on-screen block, after the audio: the loudest output sample into column tc (a hit
 * restarts at column 0, else it wraps once a beat, so the picture stands still), the fixed scale
 * once per screen visit, the next slice of the frame. head only counts columns. */
TK_ALWAYS_INLINE(tk_meter)
static inline void tk_meter(TkState *s, const float *buf)
{
    ZmState *z = &s->zm;
    float m = z->lvl;
    int i;
    for (i = 0; i < 16; i++) { const float a = (buf[i] < 0.0f) ? -buf[i] : buf[i]; m = (a > m) ? a : m; }
    z->lvl = m;
    if (s->cnt == 0u) { s->tc = 0u; z->phase = 0.0f; }
    if (zm_column(z)) {
        const unsigned int lv = zm_level(z->lvl);
        if (z->live || lv < ZM_NOLV) z->dirty = 1u;                /* as zm_push */
        z->lv[s->tc] = (unsigned short)lv;
        z->head++; s->tc = (s->tc + 1u) & 127u;
        z->live = (lv < ZM_NOLV) ? 128u : z->live - (z->live != 0u);
        z->lvl *= 0.9f;                    /* peak hold, -0.9 dB a column: a column is shorter than one sub cycle */
    }
    if (z->key == ZM_NONE && z->pos >= ZM_RAW) { zm_scale(z, TK_LINE, TK_RPD); z->key = 0u; z->dirty = 1u; }
    zm_frame(z);
}

#ifndef TEKKICK_HOST_TEST

#include "tekkick_params.h"

#define ZDL_PTR(type, word) ((type)(uintptr_t)(word))
/* knob n (screen value in u[n]): reconverted only when its raw value moves */
#define TK_KNOB(n, NAME, max) { const float r = params[TEKKICK_##NAME##_SLOT]; if (r != s->rk[n]) { \
    s->u[n] = tk_ui(r, (float)TEKKICK_##NAME##_UI_DEFAULT, max); s->rk[n] = r; ch = 1; } }

TK_CODE_SECTION(TEKKICK_AUDIO_FUNC)
void TEKKICK_AUDIO_FUNC(unsigned int *ctx)
{
    float *params = ZDL_PTR(float *, ctx[1]);
    float *buf    = ZDL_PTR(float *, ctx[5]);
    unsigned int *magicSrc = ZDL_PTR(unsigned int *, ctx[12]);
    unsigned int *magicDst = ZDL_PTR(unsigned int *,
                                     *(unsigned int *)ZDL_PTR(unsigned int *, ctx[11]));
    volatile unsigned int *desc;
    uintptr_t base, end, stateBase;
    unsigned int span;
    TkState *s;
    float e0, de;
    int on, i, ch = 0;
    unsigned int zon;

    *magicDst = *magicSrc;                       /* preserve the magic shuttle */

    desc = ZDL_PTR(volatile unsigned int *, ctx[3]);
    if (!desc) return;

    base = (uintptr_t)desc[0];
    end  = (uintptr_t)desc[1];
    span = desc[2];
    stateBase = (base + 3u) & ~(uintptr_t)3u;

    if (base == 0u || end <= base) return;
    if ((base & 3u) != 0u || (end & 3u) != 0u || (span & 3u) != 0u) return;
    if ((end - base) < sizeof(TkState) || span < (end - base)) return;
    if (stateBase + sizeof(TkState) > end) return;

    s = (TkState *)stateBase;
    za_unseal(s, TK_HDR, s->seal);
    if (s->magic != TK_MAGIC) {
        s->e = 0.0f; s->act = 0u; s->ron = 0u;
        for (i = 0; i < 9; i++) s->rk[i] = -1.0f;   /* no knob is -1: the first block works everything out */
        for (i = 0; i < TK_NRV; i++) s->rv[i] = 0.0f;   /* the last effect's leftovers out */
        zm_init(&s->zm); s->zm.by = ZM_TOP; s->tc = 0u;        /* no box: the whole meter is the history */
        ZA_ZERO_SEAL(s);
        s->magic = TK_MAGIC;
    }

    TK_KNOB(0, DRIVE, 100.0f) TK_KNOB(1, PUNCH, 100.0f) TK_KNOB(2, BOOM, 100.0f)
    TK_KNOB(3, TOK, 100.0f)   TK_KNOB(4, CLICK, 100.0f) TK_KNOB(5, DECAY, 100.0f)
    TK_KNOB(6, RUMBLE, 100.0f) TK_KNOB(7, LEVEL, 100.0f) TK_KNOB(8, MIX, 100.0f)
    if (ch) tk_knobs(s);

    on = (params[0] >= 0.5f);
    if (!on && s->e <= 0.0f) { s->act = 0u; goto done; }    /* footswitch off: input untouched, meter held */
    zon = zm_begin(&s->zm, params);
    e0 = s->e;
    if (on) { s->e += TK_FADE; if (s->e > 1.0f) s->e = 1.0f; }
    else    { s->e -= TK_FADE; if (s->e < 0.0f) s->e = 0.0f; }
    de = (s->e - e0) * 0.125f;

    if (!s->act) {                               /* back on: filters and detector start from silence */
        s->sub = 0.0f; s->dl = 0.0f; s->dh = 0.0f; s->t1 = 0.0f; s->t2 = 0.0f; s->cl = 0.0f;
        s->ef = 0.0f; s->es = 0.0f; s->gp = 1.0f; s->ag = 0.0f; s->gt = 0.0f; s->dk = 0.0f; s->rg = 0.0f;
        s->r1 = 0.0f; s->r2 = 0.0f; s->ra = 0.0f; s->arm = 1u; s->cnt = 100000u;
    }
    if (s->ru > 0.0f && !s->ron) {               /* rumble switched on: empty delay lines */
        for (i = 0; i < TK_NRV; i++) s->rv[i] = 0.0f;
        for (i = 0; i < 6; i++) s->ci[i] = 0u;
        for (i = 0; i < 4; i++) s->cf[i] = 0.0f;
        s->rh = 0.0f; s->rp = 0.0f; s->rc = 0.0f; s->r1 = 0.0f; s->r2 = 0.0f;
    }
    s->ron = (s->ru > 0.0f);

    {   /* detector (on the last block's peak envelope) -> this block's punch, gate and duck targets */
        const float ef = s->ef, es = s->es;
        float r, gpn, gtn, rgn;
        if (s->cnt < 100000u) s->cnt++;
        if (s->arm && ef > 1.6f * es + 0.02f) { s->arm = 0u; s->cnt = 0u; s->ag = 1.0f; s->dk = 1.0f; }
        else if (!s->arm && s->cnt > 330u && ef < 1.2f * es) s->arm = 1u;   /* 60 ms, kick settled */
        r = ef * tk_recip(es + 0.001f) - 1.0f;
        if (r < 0.0f) r = 0.0f;
        if (r > 3.0f) r = 3.0f;
        gpn = 1.0f + s->pu * r;
        s->es = es + 0.006029f * (ef - es);       /* 30 ms */
        if (s->df > 0.0f) { s->ag *= s->df; gtn = 3.0f * s->ag; if (gtn > 1.0f) gtn = 1.0f; }
        else gtn = 1.0f;
        s->dk *= 0.998791f;                       /* 150 ms */
        TK_FLUSH(s->ag) TK_FLUSH(s->dk) TK_FLUSH(s->es)
        rgn = s->ru * (1.0f - s->dk) * (1.0f - s->dk);
        if (s->ron) tk_rumble(s);

        {
            const float G = s->G, bo = s->bo, tk = s->tk, ck = s->ck, lv = s->lv, dg = s->dg, wg = s->wg;
            const float dgp = (gpn - s->gp) * 0.125f, dgt = (gtn - s->gt) * 0.125f, drg = (rgn - s->rg) * 0.125f;
            const float drr = (s->rc - s->rp) * 0.125f;
            const int plain = (dg == 0.0f && wg == 1.0f && e0 >= 1.0f && de == 0.0f);   /* Mix 100, on: no dry pass */
            float gp = s->gp, gt = s->gt, rg = s->rg, rr = s->rp, ga = e0 * (dg - 1.0f), gb = e0 * wg;
            float sub = s->sub, dl = s->dl, dh = s->dh, t1 = s->t1, t2 = s->t2, cl = s->cl;
            float efv = s->ef, ra = 0.0f, r1 = s->r1, r2 = s->r2;
            const float dga = de * (dg - 1.0f), dgb = de * wg;
            TK_BLOCK_LOOP()
            for (i = 0; i < 8; i++) {
                const float xl = buf[i], xr = buf[i + 8], x = 0.5f * (xl + xr);
                const float a = (x < 0.0f) ? -x : x;
                float y, v1, v2, v3, z;
                efv = (a > efv) ? a : efv * 0.997735f;          /* 10 ms release */
                sub += 0.01274f * (x - sub);                     /* 90 Hz */
                v3 = x - t2;                                     /* Tok: SVF band-pass, 350 Hz, Q 1.5 */
                v1 = 0.983046f * t1 + 0.024515f * v3;
                v2 = t2 + 0.024515f * t1 + 0.00061136f * v3;
                t1 = v1 + v1 - t1; t2 = v2 + v2 - t2;
                y = x + tk * v1;
                if (G > 0.0f) {
                    z = G * y; TK_SOFT(z)                        /* stage 1 */
                    dl += 0.021144f * (z - dl);                  /* 150 Hz: the mud out before stage 2 */
                    z = 2.5f * (z - 0.4f * dl) + 0.25f; TK_SOFT(z)   /* stage 2, biased */
                    dh += 0.01274f * (z - dh);                   /* 90 Hz high-pass, DC out */
                    y = 0.8f * (z - dh) + (1.0f + bo) * sub;     /* the clean sub back in */
                } else y += bo * sub;
                gp += dgp; y *= gp;                              /* Punch */
                cl += 0.29967f * (y - cl); y += ck * (y - cl);   /* Click: 2.5 kHz high-pass added */
                ra += y;                                         /* feeds the rumble */
                gt += dgt; y *= gt;                              /* Decay gate */
                rr += drr; r1 += 0.028093f * (rr - r1); r2 += 0.028093f * (r1 - r2);   /* 200 Hz x2 */
                rg += drg; z = 2.0f * r2; TK_SOFT(z) y += rg * 0.5f * z;   /* Rumble, ducked */
                z = 0.6666667f * y; TK_SOFT(z) y = 1.5f * lv * z;   /* output clip: 1x below ~0.5, ceiling 1.5 */
                if (plain) { buf[i] = y; buf[i + 8] = y; }
                else {
                    buf[i] = xl + (ga * xl + gb * y);
                    buf[i + 8] = xr + (ga * xr + gb * y);
                    ga += dga; gb += dgb;
                }
            }
            TK_FLUSH(sub) TK_FLUSH(dl) TK_FLUSH(dh) TK_FLUSH(t1) TK_FLUSH(t2) TK_FLUSH(cl)
            TK_FLUSH(efv) TK_FLUSH(r1) TK_FLUSH(r2)
            s->sub = sub; s->dl = dl; s->dh = dh; s->t1 = t1; s->t2 = t2; s->cl = cl;
            s->ef = efv; s->gp = gpn; s->gt = gtn; s->rg = rgn; s->r1 = r1; s->r2 = r2;
            s->ra = ra;
        }
    }
    if (zon) tk_meter(s, buf);
    s->act = 1u;
done:
    za_seal(s, TK_HDR, s->seal);        /* leave the arena safe (MIDISTOMP #60) */
}

#endif /* TEKKICK_HOST_TEST */
