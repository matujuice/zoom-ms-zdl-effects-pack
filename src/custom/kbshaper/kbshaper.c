/*
 * kbshaper.c - "KBShaper": the kick-bass volume shape (Kickstart / LFOTool style), stereo
 *
 * Each kick starts one envelope: the kick passes (Attack, Hold), the volume cuts to a floor (Cut,
 * Depth), then swells back to full (Gap, Rise, Curve) before the next kick. The envelope sets the
 * volume of both sides. With no kick coming in it runs on the tempo (MIDI clock with MIDISTOMP,
 * else the patch TEMPO / tap), so a bass line still pumps through a breakdown.
 *
 * KNOBS (screen values)
 *   0 Attack  0..100  fade-in at each trigger, 0 .. 50 ms. Default 0
 *   1 Hold    0..100  full level after the attack, 0 .. 500 ms. Default 16 (80 ms)
 *   2 Cut     0..100  fall to the floor, 1 .. 200 ms. Default 10 (20 ms)
 *   3 Depth   0..100  how far it falls, % (100 = silence). Default 100
 *   4 Gap     0..100  where the swell starts, % of a beat (never before the cut ends). Default 50
 *   5 Rise    0..100  swell time, % of a beat. Default 30
 *   6 Curve   0..100  swell shape: 50 straight, above slow start (pumping), below fast start. Default 70
 *   7 Level   0..100  wet output, 0 .. 2x, 50 = 1x. Default 50
 *   8 Mix     0..100  DJ crossfade (dry min(1,2-2m), wet min(1,2m)), default 100
 *
 * HOW IT WORKS
 *   detector  TekKick's: a peak follower of (L+R)/2 (instant attack, 10 ms release) and a 30 ms
 *             follower of it; a hit is a jump to 1.6x the slow one (+ -34 dBFS), re-armed 60 ms
 *             later once the kick settles. After a detected kick the next one counts only from
 *             0.6 beat on (an offbeat bass note does not restart the shape).
 *   tempo     t = beats since the trigger. No kick by t = 1.1 beat: a tempo trigger (t -= 1, so it
 *             stays on the grid of the last kick), then one every beat until a kick comes back
 *             (any kick then restarts it at once).
 *   envelope  piecewise in beats (ms knobs times BPM / 60000), one point a block; the gain glides
 *             across the 8 samples. Mix, Level, the footswitch ramp and the envelope make one gain
 *             a sample: out = x (1 + e (dg - 1 + wg Level g)). Mix 0: exactly x.
 *   Segments and reciprocals only when a knob or the tempo moves. Footswitch off: 128-sample ramp,
 *   then the input passes untouched at zero cost.
 *   Pedal-safe rules (docs/SAFE-DSP-RULES.md): no libm, no division, no switch, no static arrays,
 *   no double.
 *
 * Cover: the envelope over one beat as a line (full = two rows under the title, silence = the
 * bottom row), with a dotted cursor at t and a 16th-note grid (ks_wave, the ZM_WAVE override). The shape is redrawn one column a block after a
 * change, and only while the cover is on screen; frames as zdl_meter.h (15 a second at most).
 *
 * State: in the arena, header sealed (zarena.h). Validated by a magic number (change it when
 * KsState changes).
 */

#include <stdint.h>
#include <stddef.h>
#include "../common/zarena.h"

/* ---- the cover: the envelope's shape and a cursor (zdl_meter.h, levels used as rows) ---------- */
#ifndef KBSHAPER_AUDIO_FUNC
#define KBSHAPER_AUDIO_FUNC Fx_DLY_KBShaper
#endif
#ifndef ZM_PIC
#define KS_PIC_X(f) _##f##_Pic
#define KS_PIC_(f) KS_PIC_X(f)
extern unsigned char KS_PIC_(KBSHAPER_AUDIO_FUNC)[];       /* the cover data; the linker resolves it */
#define ZM_PIC KS_PIC_(KBSHAPER_AUDIO_FUNC)
#endif
static inline void ks_snap(void *zp);   /* the cursor needs KsState: defined below */
static inline unsigned int ks_wave(const void *zp, unsigned int x, int p8);
#define ZM_WAVE(z, x, p8) ks_wave((const void *)(z), x, p8)
#define ZM_BASE(z) 128u                    /* the frame shows lv[128..255]: the shape and the cursor */
#define ZM_SNAP(z) ks_snap((void *)(z));
#include "kbshaper_layout.h"               /* ZM_TOP / ZM_CAP, from build.py */
#include "../common/zdl_meter.h"
#define KS_Y0     (ZM_TOP + 2u)            /* gain 1: two white rows under the title band */
#define KS_BOT    57u                      /* gain 0; rows 59..63 hold the step numbers 1..4 */
#define KS_ROWS   (KS_BOT - KS_Y0)         /* level = rows under KS_Y0 */
/* step numbers, 3 x 5, each starting one column after its 16th line (columns 1..3 of 32): column bits of rows 56..63 (row 59 = bit 3) */
static const unsigned char ks_num[4][3] = { { 0x90, 0xF8, 0x80 }, { 0xC8, 0xA8, 0x90 },
                                            { 0x88, 0xA8, 0x50 }, { 0x38, 0x20, 0xF8 } };

#ifdef __TI_COMPILER_VERSION__
#define KS_DO_PRAGMA(x) _Pragma(#x)
#define KS_EXPAND_PRAGMA(x) KS_DO_PRAGMA(x)
#define KS_ALWAYS_INLINE(fn) KS_EXPAND_PRAGMA(FUNC_ALWAYS_INLINE(fn))
#define KS_CODE_SECTION(fn) KS_EXPAND_PRAGMA(CODE_SECTION(fn, ".audio"))
#define KS_BLOCK_LOOP() KS_DO_PRAGMA(MUST_ITERATE(8, 8, 8)) KS_DO_PRAGMA(UNROLL(1))
#else
#define KS_ALWAYS_INLINE(fn)
#define KS_CODE_SECTION(fn)
#define KS_BLOCK_LOOP()
#endif

#define KS_MAGIC  0x4B533031u               /* "KS01": change when KsState changes */
#define KS_FADE   0.0625f                   /* on/off ramp per block: 128 samples  */
#define KS_DP     3.0234316e-6f             /* beats per block per BPM: 8 / 44100 / 60 */

typedef struct {
    unsigned int magic;
    unsigned int act;      /* 1: ran last block                                     */
    unsigned int arm;      /* detector armed for the next hit                       */
    unsigned int cnt;      /* blocks since the last detected jump (stops at 100000) */
    unsigned int fr;       /* 1: free running (the last trigger was the tempo's)    */
    unsigned int rd;       /* cover: next shape column to draw (128 = all drawn)    */
    unsigned int cc;       /* cover: the cursor column                              */
    unsigned int fc;       /* cover: the cursor column of the frame being drawn     */
    float e;               /* on/off ramp 0 (off) .. 1 (on)                         */
    float rk[9];           /* the knobs' raw values u comes from                    */
    float u[9];            /* screen values                                         */
    float fl, gap, rise, cs, lv, dg, wg;           /* knob-derived (gap, rise in beats) */
    float bpm, t1, t2, t3, t4, t5, ia, ic, ir;     /* segment ends in beats, 1 / their lengths */
    float t, g, ef, es;    /* beats since the trigger, last gain, detector          */
    ZmState zm;            /* the cover                                             */
    unsigned int seal[ZA_NSEAL(64 + sizeof(ZmState) / 4)]; /* bits 30, 29 of the words above, between blocks (zarena.h) */
} KsState;
ZA_CHECK(KsState);
/* sealed words: all before zm.lv[]; the shape levels are under 0x2000 (ZM_NOLV), so already safe */
#define KS_HDR ((int)(offsetof(KsState, zm.lv) >> 2))

/* knobs arrive as (screen value) / 100; convert back like the rest of the pack */
KS_ALWAYS_INLINE(ks_ui)
static inline float ks_ui(float raw, float def_ui, float max_ui)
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
KS_ALWAYS_INLINE(ks_recip)
static inline float ks_recip(float x)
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
KS_ALWAYS_INLINE(ks_exp2)
static inline float ks_exp2(float x)
{
    union { float f; unsigned int u; } c;
    int i = (int)(x + 64.0f) - 64;          /* floor */
    float f = x - (float)i;
    c.u = (unsigned int)(i + 127) << 23;
    return c.f * (1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * 0.0096181f))));
}

#define KS_FLUSH(v) if (v < 1e-15f && v > -1e-15f) v = 0.0f;

/* everything the knobs set; only when one moves */
KS_ALWAYS_INLINE(ks_knobs)
static inline void ks_knobs(KsState *s)
{
    const float *u = s->u;
    float m;
    s->fl = 1.0f - u[3] * 0.01f;
    s->gap = u[4] * 0.01f;
    s->rise = u[5] * 0.01f;
    s->cs = ks_exp2((u[6] - 50.0f) * 0.08f);                            /* 1/16 .. 16 */
    s->lv = u[7] * 0.02f;
    m = u[8] * 0.01f;
    s->dg = 2.0f - 2.0f * m; if (s->dg > 1.0f) s->dg = 1.0f;
    s->wg = 2.0f * m;        if (s->wg > 1.0f) s->wg = 1.0f;
}

/* segment ends in beats at this tempo; when a knob or the tempo moves */
KS_ALWAYS_INLINE(ks_segs)
static inline void ks_segs(KsState *s)
{
    const float b = s->bpm * 1.6666667e-5f;                             /* beats a ms */
    const float a = s->u[0] * 0.5f * b, h = s->u[1] * 5.0f * b;
    const float c = ((s->u[2] > 0.5f) ? s->u[2] * 2.0f : 1.0f) * b;
    s->t1 = a; s->t2 = a + h; s->t3 = s->t2 + c;
    s->t4 = (s->gap > s->t3) ? s->gap : s->t3;
    s->t5 = s->t4 + s->rise;
    s->ia = (a > 0.0f) ? ks_recip(a) : 0.0f;
    s->ic = ks_recip(c);
    s->ir = (s->rise > 0.0f) ? ks_recip(s->rise) : 0.0f;
}

/* the envelope at t beats after the trigger, 0..1 */
KS_ALWAYS_INLINE(ks_g)
static inline float ks_g(const KsState *s, float t)
{
    if (t < s->t1) return t * s->ia;
    if (t < s->t2) return 1.0f;
    if (t < s->t3) return 1.0f - (1.0f - s->fl) * (t - s->t2) * s->ic;
    if (t < s->t4) return s->fl;
    if (t < s->t5) {
        const float x = (t - s->t4) * s->ir;
        return s->fl + (1.0f - s->fl) * x * ks_recip(x + s->cs * (1.0f - x));
    }
    return 1.0f;
}

/* the cover level of a gain: rows under the top of the meter */
#define KS_LV(g) ((unsigned short)(int)((1.0f - (g)) * (float)KS_ROWS + 0.5f))

/* at each frame start (zm_frame): the shape lv[0..127] into the shown half, the cursor's column */
static inline void ks_snap(void *zp)
{
    ZmState *z = (ZmState *)zp;
    KsState *s = (KsState *)(void *)((char *)z - offsetof(KsState, zm));
    unsigned int i;
    for (i = 0u; i < 128u; i++) z->lv[128u + i] = z->lv[i];
    s->fc = s->cc;
}

/* column x of the frame: a line from the last column's row to this one's, the cursor dotted,
 * a sparser dotted line on each 16th note (columns 32, 64, 96), the step numbers 1..4 under it */
static inline unsigned int ks_wave(const void *zp, unsigned int x, int p8)
{
    const ZmState *z = (const ZmState *)zp;
    const KsState *s = (const KsState *)(const void *)((const char *)z - offsetof(KsState, zm));
    int r = (int)KS_Y0 + (int)z->lv[128u + x], q = x ? (int)KS_Y0 + (int)z->lv[127u + x] : r;
    unsigned int b = (q < r) ? zm_span(p8, q, r + 1) : zm_span(p8, r, q + 1);
    unsigned int c = (x & 31u) - 1u;
    if (x == s->fc) b |= 0x55u & zm_span(p8, (int)KS_Y0, (int)KS_BOT + 1);
    else if (x && !(x & 31u)) b |= 0x11u & zm_span(p8, (int)KS_Y0, (int)KS_BOT + 1);   /* 16th-note grid: every 4th row */
    if (p8 == 56 && c < 3u) b |= ks_num[x >> 5][c];
    return b;
}

/* once per on-screen block: the scale once per screen visit, one shape column while some are
 * stale, the cursor, the next slice of the frame */
KS_ALWAYS_INLINE(ks_meter)
static inline void ks_meter(KsState *s)
{
    ZmState *z = &s->zm;
    unsigned int c;
    if (z->key == ZM_NONE && z->pos >= ZM_RAW) {      /* rows = TOP + level: line at MID - TOP, 16 rows a dB */
        zm_scale(z, ZM_DB0 - (float)(ZM_MID - ZM_TOP) * 0.0625f, 16.0f);
        z->key = 0u; s->rd = 0u;
    }
    if (s->rd < 128u) {
        z->lv[s->rd] = KS_LV(ks_g(s, (float)(int)s->rd * 0.0078125f));
        s->rd++; z->dirty = 1u;
    }
    c = (unsigned int)(int)(s->t * 128.0f);
    if (c > 127u) c = 127u;
    if (c != s->cc) { s->cc = c; z->dirty = 1u; }
    zm_frame(z);
}

#ifndef KBSHAPER_HOST_TEST

#include "kbshaper_params.h"

#define ZDL_PTR(type, word) ((type)(uintptr_t)(word))
/* knob n (screen value in u[n]): reconverted only when its raw value moves */
#define KS_KNOB(n, NAME, max) { const float r = params[KBSHAPER_##NAME##_SLOT]; if (r != s->rk[n]) { \
    s->u[n] = ks_ui(r, (float)KBSHAPER_##NAME##_UI_DEFAULT, max); s->rk[n] = r; ch = 1; } }

KS_CODE_SECTION(KBSHAPER_AUDIO_FUNC)
void KBSHAPER_AUDIO_FUNC(unsigned int *ctx)
{
    float *params = ZDL_PTR(float *, ctx[1]);
    float *buf    = ZDL_PTR(float *, ctx[5]);
    unsigned int *magicSrc = ZDL_PTR(unsigned int *, ctx[12]);
    unsigned int *magicDst = ZDL_PTR(unsigned int *,
                                     *(unsigned int *)ZDL_PTR(unsigned int *, ctx[11]));
    volatile unsigned int *desc;
    uintptr_t base, end, stateBase;
    unsigned int span;
    KsState *s;
    float e0, bpm, g1, k0, k1, gn, dk, efv;
    int on, i, ch = 0, run, start;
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
    if ((end - base) < sizeof(KsState) || span < (end - base)) return;
    if (stateBase + sizeof(KsState) > end) return;

    s = (KsState *)stateBase;
    za_unseal(s, KS_HDR, s->seal);
    if (s->magic != KS_MAGIC) {
        s->e = 0.0f; s->act = 0u; s->bpm = 0.0f;
        for (i = 0; i < 9; i++) s->rk[i] = -1.0f;   /* no knob is -1: the first block works everything out */
        zm_init(&s->zm); s->zm.by = ZM_TOP; s->rd = 0u; s->cc = 0u; s->fc = 0u;   /* no box: the whole meter is the shape */
        ZA_ZERO_SEAL(s);
        s->magic = KS_MAGIC;
    }

    KS_KNOB(0, ATTACK, 100.0f) KS_KNOB(1, HOLD, 100.0f) KS_KNOB(2, CUT, 100.0f)
    KS_KNOB(3, DEPTH, 100.0f)  KS_KNOB(4, GAP, 100.0f)  KS_KNOB(5, RISE, 100.0f)
    KS_KNOB(6, CURVE, 100.0f)  KS_KNOB(7, LEVEL, 100.0f) KS_KNOB(8, MIX, 100.0f)
    if (ch) ks_knobs(s);

    on = (params[0] >= 0.5f);
    if (!on && s->e <= 0.0f) { s->act = 0u; goto done; }    /* footswitch off: input untouched, cover held */
    zon = zm_begin(&s->zm, params);
    bpm = zt_update(&s->zm.zt, &run, (float *)0, &start);
    if (ch || bpm != s->bpm) { s->bpm = bpm; ks_segs(s); s->rd = 0u; }   /* the cover redraws the shape */
    e0 = s->e;
    if (on) { s->e += KS_FADE; if (s->e > 1.0f) s->e = 1.0f; }
    else    { s->e -= KS_FADE; if (s->e < 0.0f) s->e = 0.0f; }

    if (!s->act) {                               /* back on: detector from silence, free running */
        s->ef = 0.0f; s->es = 0.0f; s->arm = 1u; s->cnt = 100000u;
        s->t = 0.0f; s->fr = 1u; s->g = ks_g(s, 0.0f);
    }

    {   /* detector (on the last block's peak envelope) -> trigger; then the envelope a block on */
        const float ef = s->ef, es = s->es;
        if (s->cnt < 100000u) s->cnt++;
        if (s->arm && ef > 1.6f * es + 0.02f) {
            s->arm = 0u; s->cnt = 0u;
            if (s->fr || s->t >= 0.6f) { s->t = 0.0f; s->fr = 0u; }      /* a kick: restart the shape */
        } else if (!s->arm && s->cnt > 330u && ef < 1.2f * es) s->arm = 1u;   /* 60 ms, kick settled */
        if (s->t >= (s->fr ? 1.0f : 1.1f)) { s->t -= 1.0f; s->fr = 1u; }   /* no kick: the tempo's */
        s->es = es + 0.006029f * (ef - es);       /* 30 ms */
        KS_FLUSH(s->es)
    }
    s->t += bpm * KS_DP;
    g1 = ks_g(s, s->t);
    k0 = 1.0f + e0 * (s->dg - 1.0f + s->wg * s->lv * s->g);              /* the block's start and end gains */
    k1 = 1.0f + s->e * (s->dg - 1.0f + s->wg * s->lv * g1);
    s->g = g1;
    dk = (k1 - k0) * 0.125f;
    gn = k0;
    efv = s->ef;
    KS_BLOCK_LOOP()
    for (i = 0; i < 8; i++) {
        const float xl = buf[i], xr = buf[i + 8], x = 0.5f * (xl + xr);
        const float a = (x < 0.0f) ? -x : x;
        efv = (a > efv) ? a : efv * 0.997735f;          /* 10 ms release */
        gn += dk;
        buf[i] = xl * gn; buf[i + 8] = xr * gn;
    }
    KS_FLUSH(efv)
    s->ef = efv;
    if (zon) ks_meter(s);
    s->act = 1u;
done:
    za_seal(s, KS_HDR, s->seal);        /* leave the arena safe (MIDISTOMP #60) */
}

#endif /* KBSHAPER_HOST_TEST */
