/* KBShaper on a kick + bass loop at 140 BPM: Mix 0 and the footswitch pass the input bit for bit,
 * each kick restarts the shape (once), the volume follows the shape (kick through, cut, swell back),
 * offbeat hits do not restart it, with no kicks it runs on the tempo, Depth 0 is unity, and
 * everything stays finite and bounded. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "stereo_entry.h"
unsigned char _Fx_DLY_KBShaper_Pic[4096];     /* the cover data (the cover stays off: ZM_FW_OK 0) */
#define ZM_FW_OK() 0u
#define ZM_POST() ((void)0)
#include "../src/custom/kbshaper/kbshaper.c"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); puts(""); fails++; } } while (0)
#define SET(n, v) params[KBSHAPER_##n##_SLOT] = (float)(v) / 100.0f
#define BEAT 18900                         /* samples per beat at 140 BPM */
#define NB   16                            /* beats per run */
static float outl[BEAT * NB], outr[BEAT * NB], inl[BEAT * NB];
static int kicks, frees;

static KsState *st(void) { return (KsState *)(uintptr_t)((se_desc[0] + 3u) & ~3u); }

static void setup(int att, int hold, int cut, int depth, int gap, int rise, int curve, int level, int mix)
{
    se_init(65536);
    zt_tempo_host = 140;
    SET(ATTACK, att); SET(HOLD, hold); SET(CUT, cut); SET(DEPTH, depth); SET(GAP, gap);
    SET(RISE, rise); SET(CURVE, curve); SET(LEVEL, level); SET(MIX, mix);
}

/* kick: a 150 -> 50 Hz sweep on each beat (kamp), bass: a steady 70 Hz sine (bamp), an offbeat hit
 * at half a beat (oamp); R = L x 0.5 */
static void run(double kamp, double bamp, double oamp)
{
    long k, n = (long)BEAT * NB;
    int j;
    kicks = 0; frees = 0;
    for (k = 0; k < n; k += 8) {
        float t0;
        for (j = 0; j < 8; j++) {
            long q = k + j;
            double t = (double)(q % BEAT) / 44100.0, to = (double)((q + BEAT / 2) % BEAT) / 44100.0, v;
            v = kamp * exp(-t / 0.12) * sin(6.283185307179586 * (50.0 * t + 3.0 * (1.0 - exp(-t / 0.03))));
            v += oamp * exp(-to / 0.05) * sin(6.283185307179586 * 180.0 * to);
            v += bamp * sin(6.283185307179586 * 70.0 * (double)q / 44100.0);
            inl[q] = (float)v; fx[j] = (float)v; fx[j + 8] = (float)(0.5 * v);
        }
        t0 = st()->t;
        Fx_DLY_KBShaper(ctx);
        /* restarts after the first half beat (the first sound starts the shape from rest) */
        if (k >= BEAT / 2 && st()->act && st()->t < t0) { if (st()->fr) frees++; else kicks++; }
        for (j = 0; j < 8; j++) { outl[k + j] = fx[j]; outr[k + j] = fx[j + 8]; }
    }
}

/* out / in gain (rms ratio) over [a, b) beats after each beat start, beats 2.. */
static double gain_win(double a, double b)
{
    double so = 0, si = 0; int bt; long i;
    for (bt = 2; bt < NB; bt++)
        for (i = (long)(a * BEAT); i < (long)(b * BEAT); i++) {
            const long q = (long)bt * BEAT + i;
            so += (double)outl[q] * outl[q]; si += (double)inl[q] * inl[q];
        }
    return sqrt(so / si);
}

int main(void)
{
    long k, n = (long)BEAT * NB;
    double a, b, c, peak;
    int bad;

    /* Mix 0: the dry passes bit for bit, both sides */
    setup(20, 16, 10, 100, 50, 30, 70, 80, 0); run(0.7, 0.2, 0);
    for (bad = 0, k = 0; k < n; k++) if (outl[k] != inl[k] || outr[k] != 0.5f * inl[k]) bad++;
    CHECK(bad == 0, "Mix 0 changed %d samples", bad);

    /* footswitch off: untouched after the 128-sample ramp, and nothing runs */
    setup(0, 16, 10, 100, 50, 30, 70, 50, 100); params[0] = 0.0f; run(0.7, 0.2, 0);
    for (bad = 0, k = 0; k < n; k++) if (outl[k] != inl[k]) bad++;
    CHECK(bad == 0, "footswitch off changed %d samples", bad);
    CHECK(st()->act == 0u, "footswitch off: it ran");

    /* defaults: one restart per kick, none from the tempo; the kick through, the cut, the swell back */
    setup(0, 16, 10, 100, 50, 30, 70, 50, 100); run(0.7, 0.2, 0);
    printf("defaults: %d kick restarts, %d tempo restarts\n", kicks, frees);
    CHECK(kicks == NB - 1 && frees == 0, "restarts: %d kicks, %d tempo, want %d, 0", kicks, frees, NB - 1);
    for (bad = 0, k = 0; k < n; k++) if (outr[k] != 0.5f * outl[k] || !(outl[k] == outl[k])) bad++;
    CHECK(bad == 0, "the two sides got different gains / not finite in %d samples", bad);
    a = gain_win(0.02, 0.15); b = gain_win(0.25, 0.45); c = gain_win(0.85, 0.99);
    printf("defaults gain: kick %.3f, gap %.4f, after the swell %.3f\n", a, b, c);
    CHECK(a > 0.95 && a < 1.05, "kick not through: %.3f", a);
    CHECK(b < 0.02, "gap not cut: %.4f", b);
    CHECK(c > 0.97 && c < 1.03, "not back to full: %.3f", c);

    /* Depth 50: the floor is half */
    setup(0, 16, 10, 50, 50, 30, 70, 50, 100); run(0.7, 0.2, 0);
    b = gain_win(0.25, 0.45);
    printf("Depth 50: gap gain %.3f\n", b);
    CHECK(b > 0.47 && b < 0.53, "Depth 50 floor %.3f", b);

    /* Curve: slow start (90) swells later than fast start (10) */
    setup(0, 16, 10, 100, 40, 50, 90, 50, 100); run(0.7, 0.2, 0); a = gain_win(0.5, 0.7);
    setup(0, 16, 10, 100, 40, 50, 10, 50, 100); run(0.7, 0.2, 0); b = gain_win(0.5, 0.7);
    printf("swell 0.5..0.7 beat: Curve 90 %.3f, Curve 10 %.3f\n", a, b);
    CHECK(a < 0.5 * b, "Curve 90 not slower than Curve 10 (%.3f vs %.3f)", a, b);

    /* offbeat hits (half a beat) do not restart the shape */
    setup(0, 16, 10, 100, 50, 30, 70, 50, 100); run(0.7, 0.05, 0.6);
    printf("offbeat hits: %d kick restarts, %d tempo restarts\n", kicks, frees);
    CHECK(kicks == NB - 1 && frees == 0, "offbeat: %d kicks, %d tempo", kicks, frees);

    /* no kicks: the tempo runs it, once a beat, and the bass still pumps */
    setup(0, 16, 10, 100, 50, 30, 70, 50, 100); run(0, 0.2, 0);
    printf("bass only: %d kick restarts, %d tempo restarts\n", kicks, frees);
    CHECK(kicks == 0 && frees >= NB - 2 && frees <= NB - 1, "tempo: %d kicks, %d tempo", kicks, frees);
    {
        double lo = 1e9, hi = 0; long w;
        for (w = 2L * BEAT; w + 2205 < n; w += 2205) {      /* 50 ms windows: some silent, some full */
            double so = 0, si = 0; long i;
            for (i = w; i < w + 2205; i++) { so += (double)outl[i] * outl[i]; si += (double)inl[i] * inl[i]; }
            so = sqrt(so / si); if (so < lo) lo = so; if (so > hi) hi = so;
        }
        printf("bass only: 50 ms gain from %.3f to %.3f\n", lo, hi);
        CHECK(lo < 0.02 && hi > 0.97, "bass not pumped (%.3f .. %.3f)", lo, hi);
    }

    /* Depth 0, Attack 0: unity */
    setup(0, 16, 10, 0, 50, 30, 70, 50, 100); run(0.7, 0.2, 0);
    for (bad = 0, k = 0; k < n; k++) if (fabs(outl[k] - inl[k]) > 1e-6) bad++;
    CHECK(bad == 0, "Depth 0 changed %d samples", bad);

    /* everything at 100 (Level 2x): finite, at most 2x */
    setup(100, 100, 100, 100, 100, 100, 100, 100, 100); run(1.0, 0.3, 0.5);
    for (peak = 0, bad = 0, k = 0; k < n; k++) {
        if (!(outl[k] == outl[k])) bad++;
        if (fabs(outl[k]) > 2.0 * fabs(inl[k]) + 1e-6) bad++;
        if (fabs(outl[k]) > peak) peak = fabs(outl[k]);
    }
    CHECK(bad == 0, "all at 100: %d samples NaN or over 2x", bad);
    printf("all at 100: peak %.2f\n", peak);

    printf(fails ? "kbshaper_sound: %d FAILED\n" : "kbshaper_sound: ok\n", fails);
    return fails != 0;
}
