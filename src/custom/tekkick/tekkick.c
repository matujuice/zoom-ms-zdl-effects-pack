/*
 * tekkick.c - "TekKick": a tekno / tribe kick processor (mono wet, stereo dry)
 *
 * The tribe recipe in one box: a 909-style kick overdriven hard, as if into a hot mixer channel,
 * EQ between the stages ("distort, EQ, repeat"), the sub kept clean and mono, and a hit-triggered
 * gate so the tail ends before the next kick. Six drive circuits on the Type knob, after the
 * saturation menus of the usual plugins (Saturn / Decapitator / Trash style): tape, tube, clipper,
 * wavefolder, rectifier fuzz, bitcrusher.
 *
 * KNOBS (screen values)
 *   0 Drive   0..100  OFF (clean), then two soft-clip stages, input gain 1.5x .. 48x. Default 40
 *   1 Type    0..5    TAPE, TUBE, CLIP, FOLD, FUZZ, BIT: the drive circuit. Default TUBE
 *   2 Punch   0..100  OFF, then attack boost from a transient detector (up to +12 dB). Default 30
 *   3 Boom    0..100  clean sub below ~110 Hz, +0 .. +12 dB. Default 30
 *   4 Tok     0..100  350 Hz knock, boosted before the drive, +0 .. +12 dB. Default 30
 *   5 Click   0..100  beater click above ~2.5 kHz, after the drive. Default 20
 *   6 Decay   0..100  OFF, then a gate opened by each hit: 20 ms .. 800 ms. Default OFF
 *   7 Level   0..100  wet output, 0 .. 2x, 50 = 1x. Default 50
 *   8 Mix     0..100  DJ crossfade (dry min(1,2-2m), wet min(1,2m)), default 100
 *
 * HOW IT WORKS (one mono path on (L+R)/2, written to both sides)
 *   detector  peak follower (instant attack, 10 ms release) and a 30 ms follower of it; a hit is a
 *             jump to 1.6x the slow one (+ -34 dBFS), re-armed 60 ms later once the kick settles.
 *   Tok       state-variable band-pass, 350 Hz, Q 1.5, added before the drive (the drive bites there).
 *   Drive     a one-pole low-pass first (7 kHz, TAPE 3 kHz: less fizz and aliasing), then
 *             stage 1: gain and the Type's shaper; a 150 Hz low cut between (the mud out of stage 2);
 *             stage 2: gain, bias and a soft clip (hard for CLIP); a 90 Hz one-pole high-pass takes
 *             the distorted lows and DC out, and the clean sub (two one-pole low-passes at 110 Hz,
 *             12 dB an octave, so less knock leaks in) goes back in with Boom. Per Type:
 *               TAPE soft clip, gentle, dark, slight bias     TUBE soft clip, stage 2 biased (default)
 *               CLIP hard clip both stages, bright, square    FOLD triangle wavefolder, rounded tips
 *               FUZZ soft clip then rectified (octave-up)     BIT  9 levels, held 4 samples (11 kHz)
 *             and an output trim per Type, so switching keeps the level.
 *   Punch     gain 1 + Punch x (fast / slow - 1), capped at 4x, after the drive.
 *   Click     one-pole high-pass at 2.5 kHz added back.
 *   Decay     the gate starts at 1 on each hit and falls exponentially; gain min(1, 3 x gate).
 *   Clip      a last soft clip before Level (unity at low level, ceiling 1.5x), so the peaks stay bounded.
 *   Knob maths only when a knob moves; gains glide across each 8-sample block. Footswitch off:
 *   128-sample ramp, then the input passes untouched at zero cost.
 *   Pedal-safe rules (docs/SAFE-DSP-RULES.md): no libm, no division, no switch, no static arrays,
 *   no double.
 *
 * State: in the arena, header sealed (zarena.h).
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

#define TK_MAGIC  0x544B3034u               /* "TK04": change when TkState changes */
#define TK_FADE   0.0625f                   /* on/off ramp per block: 128 samples  */

typedef struct {
    unsigned int magic;
    unsigned int act;      /* 1: the wet path ran last block (its filters are live)  */
    unsigned int arm;      /* detector armed for the next hit                       */
    unsigned int tc;       /* cover: the next column (0..127) of the beat           */
    unsigned int cnt;      /* blocks since the last hit (stops at 100000)           */
    unsigned int ty;       /* Type 0..5                                             */
    float e;               /* on/off ramp 0 (off) .. 1 (on)                         */
    float rk[9];           /* the knobs' raw values u comes from                    */
    float u[9];            /* screen values                                         */
    float G, pu, bo, tk, ck, df, lv, dg, wg;       /* knob-derived                  */
    float lp, g2, b2, o2;                          /* Type: pre low-pass, stage 2 gain / bias, out */
    float sub, sb, pf, dl, dh, t1, t2, cl;         /* sub (2 poles), pre LP, stage EQ, out HP, Tok, Click */
    float ef, es, gp, ag, gt;                      /* detector, punch, gate         */
    ZmState zm;            /* the cover meter                                       */
    unsigned int seal[ZA_NSEAL(64 + sizeof(ZmState) / 4)]; /* bits 30, 29 of the words above, between blocks (zarena.h) */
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
#define TK_HARD(z) { if (z > 1.0f) z = 1.0f; if (z < -1.0f) z = -1.0f; }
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
/* Type names, letter by letter like the rest of the pack (no string tables in the ZDL) */
int ZDL_GetLabel_1(unsigned int value, char *out)                                   /* Type   */
{
    if (value == 0u) { out[0] = 'T'; out[1] = 'A'; out[2] = 'P'; out[3] = 'E'; out[4] = 0; return 4; }
    if (value == 2u) { out[0] = 'C'; out[1] = 'L'; out[2] = 'I'; out[3] = 'P'; out[4] = 0; return 4; }
    if (value == 3u) { out[0] = 'F'; out[1] = 'O'; out[2] = 'L'; out[3] = 'D'; out[4] = 0; return 4; }
    if (value == 4u) { out[0] = 'F'; out[1] = 'U'; out[2] = 'Z'; out[3] = 'Z'; out[4] = 0; return 4; }
    if (value >= 5u) { out[0] = 'B'; out[1] = 'I'; out[2] = 'T'; out[3] = 0; return 3; }
    out[0] = 'T'; out[1] = 'U'; out[2] = 'B'; out[3] = 'E'; out[4] = 0; return 4;
}
int ZDL_GetLabel_2(unsigned int value, char *out) { return tk_off(value, out); }   /* Punch  */
int ZDL_GetLabel_6(unsigned int value, char *out) { return tk_off(value, out); }   /* Decay  */

/* everything the knobs set; only when one moves */
TK_ALWAYS_INLINE(tk_knobs)
static inline void tk_knobs(TkState *s)
{
    const float *u = s->u;
    float m;
    s->G  = (u[0] > 0.5f) ? 1.5f * tk_exp2(u[0] * 0.05f) : 0.0f;        /* 1.5x .. 48x, 0 = clean */
    s->ty = (unsigned int)(int)u[1];
    /* per Type: pre low-pass (one-pole coefficient), stage-2 gain and bias, output trim (x 0.8) */
    s->lp = 0.631f; s->g2 = 2.5f; s->b2 = 0.25f; s->o2 = 0.8f;          /* TUBE: the old sound   */
    if (s->ty == 0u)      { s->lp = 0.348f; s->g2 = 1.8f; s->b2 = 0.1f; s->o2 = 0.9f; s->G *= 0.6f; }   /* TAPE */
    else if (s->ty == 2u) { s->b2 = 0.0f; s->o2 = 0.65f; }                                           /* CLIP */
    else if (s->ty == 3u) { s->g2 = 2.2f; s->b2 = 0.0f; s->o2 = 0.8f; s->G *= 0.3f; }               /* FOLD */
    else if (s->ty == 4u) { s->g2 = 2.0f; s->b2 = 0.0f; s->o2 = 0.7f; }                             /* FUZZ */
    else if (s->ty == 5u) { s->g2 = 1.8f; s->b2 = 0.0f; s->o2 = 0.8f; }                             /* BIT  */
    s->pu = u[2] * 0.01f;
    s->bo = u[3] * 0.03f;                                               /* sub +0 .. +3 (x4)     */
    s->tk = u[4] * 0.02f;                                               /* 3 x (1/Q 0.667) / 100 */
    s->ck = u[5] * 0.03f;
    if (u[6] > 0.5f) {                                                  /* tau 20 .. 800 ms      */
        const float tau = 0.02f * tk_exp2((u[6] - 1.0f) * 0.05375687f);
        const float k = 1.8140590e-4f * tk_recip(tau);                  /* 8 / 44100 / tau       */
        s->df = 1.0f - k + 0.5f * k * k;
    } else s->df = 0.0f;
    s->lv = u[7] * 0.02f;
    m = u[8] * 0.01f;
    s->dg = 2.0f - 2.0f * m; if (s->dg > 1.0f) s->dg = 1.0f;
    s->wg = 2.0f * m;        if (s->wg > 1.0f) s->wg = 1.0f;
}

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
        s->e = 0.0f; s->act = 0u;
        for (i = 0; i < 9; i++) s->rk[i] = -1.0f;   /* no knob is -1: the first block works everything out */
        zm_init(&s->zm); s->zm.by = ZM_TOP; s->tc = 0u;        /* no box: the whole meter is the history */
        ZA_ZERO_SEAL(s);
        s->magic = TK_MAGIC;
    }

    TK_KNOB(0, DRIVE, 100.0f) TK_KNOB(1, TYPE, 5.0f)    TK_KNOB(2, PUNCH, 100.0f)
    TK_KNOB(3, BOOM, 100.0f)  TK_KNOB(4, TOK, 100.0f)   TK_KNOB(5, CLICK, 100.0f)
    TK_KNOB(6, DECAY, 100.0f) TK_KNOB(7, LEVEL, 100.0f) TK_KNOB(8, MIX, 100.0f)
    if (ch) tk_knobs(s);

    on = (params[0] >= 0.5f);
    if (!on && s->e <= 0.0f) { s->act = 0u; goto done; }    /* footswitch off: input untouched, meter held */
    zon = zm_begin(&s->zm, params);
    e0 = s->e;
    if (on) { s->e += TK_FADE; if (s->e > 1.0f) s->e = 1.0f; }
    else    { s->e -= TK_FADE; if (s->e < 0.0f) s->e = 0.0f; }
    de = (s->e - e0) * 0.125f;

    if (!s->act) {                               /* back on: filters and detector start from silence */
        s->sub = 0.0f; s->sb = 0.0f; s->pf = 0.0f; s->dl = 0.0f; s->dh = 0.0f;
        s->t1 = 0.0f; s->t2 = 0.0f; s->cl = 0.0f;
        s->ef = 0.0f; s->es = 0.0f; s->gp = 1.0f; s->ag = 0.0f; s->gt = 0.0f; s->arm = 1u; s->cnt = 100000u;
    }

    {   /* detector (on the last block's peak envelope) -> this block's punch and gate targets */
        const float ef = s->ef, es = s->es;
        float r, gpn, gtn;
        if (s->cnt < 100000u) s->cnt++;
        if (s->arm && ef > 1.6f * es + 0.02f) { s->arm = 0u; s->cnt = 0u; s->ag = 1.0f; }
        else if (!s->arm && s->cnt > 330u && ef < 1.2f * es) s->arm = 1u;   /* 60 ms, kick settled */
        r = ef * tk_recip(es + 0.001f) - 1.0f;
        if (r < 0.0f) r = 0.0f;
        if (r > 3.0f) r = 3.0f;
        gpn = 1.0f + s->pu * r;
        s->es = es + 0.006029f * (ef - es);       /* 30 ms */
        if (s->df > 0.0f) { s->ag *= s->df; gtn = 3.0f * s->ag; if (gtn > 1.0f) gtn = 1.0f; }
        else gtn = 1.0f;
        TK_FLUSH(s->ag) TK_FLUSH(s->es)

        {
            const float G = s->G, bo = s->bo, tk = s->tk, ck = s->ck, lv = s->lv, dg = s->dg, wg = s->wg;
            const float lp = s->lp, g2 = s->g2, b2 = s->b2, o2 = s->o2;
            const unsigned int ty = s->ty;
            const float dgp = (gpn - s->gp) * 0.125f, dgt = (gtn - s->gt) * 0.125f;
            const int plain = (dg == 0.0f && wg == 1.0f && e0 >= 1.0f && de == 0.0f);   /* Mix 100, on: no dry pass */
            float gp = s->gp, gt = s->gt, ga = e0 * (dg - 1.0f), gb = e0 * wg, bh = 0.0f;
            float sub = s->sub, sb = s->sb, pf = s->pf, dl = s->dl, dh = s->dh, t1 = s->t1, t2 = s->t2, cl = s->cl;
            float efv = s->ef;
            const float dga = de * (dg - 1.0f), dgb = de * wg;
            TK_BLOCK_LOOP()
            for (i = 0; i < 8; i++) {
                const float xl = buf[i], xr = buf[i + 8], x = 0.5f * (xl + xr);
                const float a = (x < 0.0f) ? -x : x;
                float y, v1, v2, v3, z;
                efv = (a > efv) ? a : efv * 0.997735f;          /* 10 ms release */
                sb += 0.015552f * (x - sb); sub += 0.015552f * (sb - sub);   /* 110 Hz x2 */
                v3 = x - t2;                                     /* Tok: SVF band-pass, 350 Hz, Q 1.5 */
                v1 = 0.983046f * t1 + 0.024515f * v3;
                v2 = t2 + 0.024515f * t1 + 0.00061136f * v3;
                t1 = v1 + v1 - t1; t2 = v2 + v2 - t2;
                y = x + tk * v1;
                if (G > 0.0f) {
                    pf += lp * (y - pf);                         /* pre low-pass: 7 kHz (TAPE 3 kHz) */
                    z = G * pf;                                  /* stage 1: the Type's shaper */
                    if (ty == 2u) TK_HARD(z)                     /* CLIP */
                    else if (ty == 3u) {                         /* FOLD: triangle fold, slope 1 at 0 */
                        float f;
                        if (z > 8.0f) z = 8.0f;
                        if (z < -8.0f) z = -8.0f;
                        f = 0.25f * z + 8.25f; f -= (float)(int)f;   /* frac, f >= 0 */
                        f = (f < 0.5f) ? 4.0f * f - 1.0f : 3.0f - 4.0f * f;
                        z = 1.5f * f - 0.5f * f * f * f;          /* rounded tips */
                    } else {
                        TK_SOFT(z)
                        if (ty == 4u) z = z + 0.8f * ((z < 0.0f) ? -z : z) - 0.4f;   /* FUZZ: rectified */
                        else if (ty == 5u) {                     /* BIT: 9 levels, held 4 samples */
                            if (!(i & 3)) bh = 0.25f * (float)((int)(4.0f * z + 64.5f) - 64);
                            z = bh;
                        }
                    }
                    dl += 0.021144f * (z - dl);                  /* 150 Hz: the mud out before stage 2 */
                    z = g2 * (z - 0.4f * dl) + b2;               /* stage 2 */
                    if (ty == 2u) TK_HARD(z) else TK_SOFT(z)
                    dh += 0.01274f * (z - dh);                   /* 90 Hz high-pass, DC out */
                    y = o2 * (z - dh) + (1.0f + bo) * sub;       /* the clean sub back in */
                } else y += bo * sub;
                gp += dgp; y *= gp;                              /* Punch */
                cl += 0.29967f * (y - cl); y += ck * (y - cl);   /* Click: 2.5 kHz high-pass added */
                gt += dgt; y *= gt;                              /* Decay gate */
                z = 0.6666667f * y; TK_SOFT(z) y = 1.5f * lv * z;   /* output clip: 1x below ~0.5, ceiling 1.5 */
                if (plain) { buf[i] = y; buf[i + 8] = y; }
                else {
                    buf[i] = xl + (ga * xl + gb * y);
                    buf[i + 8] = xr + (ga * xr + gb * y);
                    ga += dga; gb += dgb;
                }
            }
            TK_FLUSH(sub) TK_FLUSH(sb) TK_FLUSH(pf) TK_FLUSH(dl) TK_FLUSH(dh) TK_FLUSH(t1) TK_FLUSH(t2)
            TK_FLUSH(cl) TK_FLUSH(efv)
            s->sub = sub; s->sb = sb; s->pf = pf; s->dl = dl; s->dh = dh; s->t1 = t1; s->t2 = t2; s->cl = cl;
            s->ef = efv; s->gp = gpn; s->gt = gtn;
        }
    }
    if (zon) tk_meter(s, buf);
    s->act = 1u;
done:
    za_seal(s, TK_HDR, s->seal);        /* leave the arena safe (MIDISTOMP #60) */
}

#endif /* TEKKICK_HOST_TEST */
