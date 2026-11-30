/* TekKick on a synthetic tribe kick (182 BPM, 150 -> 50 Hz sweep): dry and footswitch pass-through,
 * mono wet, hit detection, Drive brightens, Decay shortens, Boom lifts the sub, every Type sounds
 * different at about the same level, everything stays finite and bounded. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "stereo_entry.h"
unsigned char _Fx_DLY_TekKick_Pic[4096];     /* the cover data (the meter stays off: ZM_FW_OK 0) */
#define ZM_FW_OK() 0u
#define ZM_POST() ((void)0)
#include "../src/custom/tekkick/tekkick.c"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); puts(""); fails++; } } while (0)
#define SET(n, v) params[TEKKICK_##n##_SLOT] = (float)(v) / 100.0f
#define BEAT 14538                         /* samples per beat at 182 BPM */
#define NB   20                            /* beats per run */
static float outl[BEAT * NB], outr[BEAT * NB], inl[BEAT * NB];
static int hits;

static TkState *st(void) { return (TkState *)(uintptr_t)((se_desc[0] + 3u) & ~3u); }

static void setup(int drive, int type, int punch, int boom, int tok, int click, int decay, int level, int mix)
{
    se_init(65536);
    SET(DRIVE, drive); SET(TYPE, type); SET(PUNCH, punch); SET(BOOM, boom); SET(TOK, tok); SET(CLICK, click);
    SET(DECAY, decay); SET(LEVEL, level); SET(MIX, mix);
}

/* kick (or a sine at hz > 0) through the effect; R is L x 0.5 so mono wet shows */
static void run(double amp, double hz)
{
    long k, n = (long)BEAT * NB;
    int j, armed = 1;
    hits = 0;
    for (k = 0; k < n; k += 8) {
        for (j = 0; j < 8; j++) {
            double t = (double)((k + j) % BEAT) / 44100.0, ph, v;
            if (hz > 0) v = amp * sin(6.283185307179586 * hz * (double)(k + j) / 44100.0);
            else {
                ph = 6.283185307179586 * (50.0 * t + 100.0 * 0.03 * (1.0 - exp(-t / 0.03)));
                v = amp * exp(-t / 0.25) * sin(ph);
            }
            inl[k + j] = (float)v; fx[j] = (float)v; fx[j + 8] = (float)(0.5 * v);
        }
        Fx_DLY_TekKick(ctx);
        if (st()->arm == 0u && armed) hits++;
        armed = (int)st()->arm;
        for (j = 0; j < 8; j++) { outl[k + j] = fx[j]; outr[k + j] = fx[j + 8]; }
    }
}

/* rms of outl over [a, b) samples after each beat start, beats 4.. (after the warm-up) */
static double rms_win(const float *o, int a, int b)
{
    double s = 0; long c = 0; int bt, i;
    for (bt = 4; bt < NB; bt++) for (i = a; i < b; i++) { double v = o[(long)bt * BEAT + i]; s += v * v; c++; }
    return sqrt(s / (double)c);
}
/* rms of the first difference (a rough "brightness" measure) over whole beats 4.. */
static double bright(void)
{
    double s = 0, e = 0; long k;
    for (k = 4L * BEAT + 1; k < (long)BEAT * NB; k++) { double d = outl[k] - outl[k - 1]; s += d * d; e += (double)outl[k] * outl[k]; }
    return sqrt(s / e);
}

int main(void)
{
    static float keep[BEAT * NB];
    long k, n = (long)BEAT * NB;
    double a, b, peak;
    int bad;

    /* Mix 0: the dry passes bit for bit, both sides */
    setup(80, 1, 50, 50, 50, 50, 20, 50, 0); run(0.5, 0);
    for (bad = 0, k = 0; k < n; k++) if (outl[k] != inl[k] || outr[k] != 0.5f * inl[k]) bad++;
    CHECK(bad == 0, "Mix 0 changed %d samples", bad);

    /* footswitch off: untouched after the 128-sample ramp, and nothing runs */
    setup(80, 1, 50, 50, 50, 50, 20, 50, 100); params[0] = 0.0f; run(0.5, 0);
    for (bad = 0, k = 0; k < n; k++) if (outl[k] != inl[k]) bad++;
    CHECK(bad == 0, "footswitch off changed %d samples", bad);
    CHECK(st()->act == 0u, "footswitch off: the wet path ran");

    /* defaults-ish: mono wet, one hit per kick, finite */
    setup(40, 1, 30, 30, 30, 20, 0, 50, 100); run(0.5, 0);
    for (bad = 0, k = 128; k < n; k++) if (outl[k] != outr[k] || !(outl[k] == outl[k])) bad++;
    CHECK(bad == 0, "wet not mono / not finite in %d samples", bad);
    CHECK(hits == NB, "hits %d, want %d", hits, NB);

    /* everything at 100 on a loud kick: finite and bounded */
    setup(100, 1, 100, 100, 100, 100, 100, 100, 100); run(1.0, 0);
    for (peak = 0, bad = 0, k = 0; k < n; k++) { if (!(outl[k] == outl[k])) bad++; if (fabs(outl[k]) > peak) peak = fabs(outl[k]); }
    CHECK(bad == 0 && peak <= 3.01, "all at 100: %d NaN, peak %.2f", bad, peak);
    printf("all at 100: peak %.2f\n", peak);

    /* Drive brightens (harmonics) */
    setup(0, 1, 0, 0, 0, 0, 0, 50, 100); run(0.5, 0); a = bright();
    setup(80, 1, 0, 0, 0, 0, 0, 50, 100); run(0.5, 0); b = bright();
    printf("brightness: Drive OFF %.4f, Drive 80 %.4f\n", a, b);
    CHECK(b > 2.0 * a, "Drive 80 not brighter (%.4f vs %.4f)", b, a);

    /* Decay 10 cuts the tail: last part of the beat (200..330 ms) */
    setup(40, 1, 0, 0, 0, 0, 0, 50, 100); run(0.5, 0); a = rms_win(outl, 8820, 14500);
    setup(40, 1, 0, 0, 0, 0, 10, 50, 100); run(0.5, 0); b = rms_win(outl, 8820, 14500);
    printf("tail rms: Decay OFF %.5f, Decay 10 %.5f\n", a, b);
    CHECK(b < 0.1 * a, "Decay 10 left the tail (%.5f vs %.5f)", b, a);
    CHECK(rms_win(outl, 0, 441) > 0.5 * a + 0.01, "Decay 10 cut the hit itself");

    /* Boom lifts a 45 Hz sine (Drive OFF, no gate) */
    setup(0, 1, 0, 0, 0, 0, 0, 50, 100); run(0.2, 45); a = rms_win(outl, 0, BEAT);
    setup(0, 1, 0, 100, 0, 0, 0, 50, 100); run(0.2, 45); b = rms_win(outl, 0, BEAT);
    printf("45 Hz: Boom 0 %.4f, Boom 100 %.4f\n", a, b);
    CHECK(b > 2.5 * a, "Boom 100 gain %.2f", b / a);

    /* every Type at Drive 70: finite, bounded, within 4 dB of TUBE, and not the same sound */
    {
        static const char *nm[6] = { "TAPE", "TUBE", "CLIP", "FOLD", "FUZZ", "BIT" };
        double r[6], br[6];
        int t, u;
        for (t = 0; t < 6; t++) {
            setup(70, t, 30, 30, 30, 20, 0, 50, 100); run(0.5, 0);
            for (peak = 0, bad = 0, k = 0; k < n; k++) { if (!(outl[k] == outl[k])) bad++; if (fabs(outl[k]) > peak) peak = fabs(outl[k]); }
            r[t] = rms_win(outl, 0, BEAT); br[t] = bright();
            printf("Type %-4s: rms %.4f, brightness %.4f, peak %.2f\n", nm[t], r[t], br[t], peak);
            CHECK(bad == 0 && peak <= 1.51, "Type %s: %d NaN, peak %.2f", nm[t], bad, peak);
        }
        for (t = 0; t < 6; t++) {
            CHECK(r[t] > 0.63 * r[1] && r[t] < 1.59 * r[1], "Type %s level %.4f vs TUBE %.4f", nm[t], r[t], r[1]);
            for (u = 0; u < t; u++)
                CHECK(fabs(br[t] - br[u]) > 0.01 * br[u] || fabs(r[t] - r[u]) > 0.01 * r[u], "Types %s and %s sound the same", nm[u], nm[t]);
        }
        for (t = 0; t < 6; t++) {        /* all at 100, loud */
            setup(100, t, 100, 100, 100, 100, 100, 100, 100); run(1.0, 0);
            for (peak = 0, bad = 0, k = 0; k < n; k++) { if (!(outl[k] == outl[k])) bad++; if (fabs(outl[k]) > peak) peak = fabs(outl[k]); }
            CHECK(bad == 0 && peak <= 3.01, "Type %s all at 100: %d NaN, peak %.2f", nm[t], bad, peak);
        }
    }

    printf(fails ? "tekkick_sound: %d FAILED\n" : "tekkick_sound: ok\n", fails);
    return fails != 0;
}
