/* TekKick meter on the cover (src/custom/common/zdl_meter.h): the shared zm_test.h checks (every
 * frame equals the reference render and encoder, within ZM_CAP, A/B flips, 15 redraws a second,
 * 128 columns a beat (one beat across), nothing on stock firmware or off screen), then: the shown level is the output
 * peak on the fixed scale (top row +9.5 dB, 1.5 rows a dB), footswitch off holds the meter at no cost,
 * and preview PNGs of tribe kicks at 182 BPM (defaults, short Decay, FOLD, loud). */
#include "stereo_entry.h"
#define ZM_EFFECT_C "../src/custom/tekkick/tekkick.c"
#define EFF_NK 9
#define EFF_CPB 128u
#include "zm_test.h"

#ifndef TK_PREVIEW_DIR
#define TK_PREVIEW_DIR "C:/Users/lucam/OneDrive/Documenti/CLAUDE/tekkick-meter-preview"
#endif
static const char *EFF_NAME = "TekKick";
static const char *EFF_PREVIEW_DIR = TK_PREVIEW_DIR;
static const int slot[EFF_NK] = { TEKKICK_DRIVE_SLOT, TEKKICK_TYPE_SLOT, TEKKICK_PUNCH_SLOT, TEKKICK_BOOM_SLOT,
    TEKKICK_TOK_SLOT, TEKKICK_CLICK_SLOT, TEKKICK_DECAY_SLOT, TEKKICK_LEVEL_SLOT, TEKKICK_MIX_SLOT };

static TkState *st(void) { return (TkState *)(uintptr_t)((se_desc[0] + 3u) & ~3u); }
static void eff_init(void)
{
    static int mapped;
    if (!mapped) { se_init(sizeof(TkState) + 64); mapped = 1; }
    memset(st(), 0x5A, sizeof(TkState));            /* stale arena: the first block runs zm_init */
    params[0] = 1.0f;
}
static ZmState *eff_zm(void) { return &st()->zm; }

/* amp > 0: a 350 Hz sine; amp < 0: a tribe kick (150 -> 50 Hz sweep, 250 ms decay) on every beat */
static float last_out;
static void eff_block(const float *u, float amp, int b)
{
    int i;
    for (i = 0; i < EFF_NK; i++) params[slot[i]] = u[i] / 100.0f;
    for (i = 0; i < 8; i++) {
        double t = (double)(b * 8 + i), v;
        if (amp < 0.0f) {
            double beat = 44100.0 * 60.0 / (double)zt_tempo_host;
            t = fmod(t, beat) / 44100.0;
            v = -amp * exp(-t / 0.25) * sin(6.283185307179586 * (50.0 * t + 3.0 * (1.0 - exp(-t / 0.03))));
        } else v = amp * sin(0.05 * t);
        fx[i] = (float)v; fx[i + 8] = (float)v;
    }
    Fx_DLY_TekKick(ctx);
    last_out = 0.0f;
    for (i = 0; i < 16; i++) last_out = fabsf(fx[i]) > last_out ? fabsf(fx[i]) : last_out;
}

static void eff_geom(const float *u, int *by, RefTag *tags, int *nt) { (void)u; (void)tags; *by = (int)ZM_TOP; *nt = 0; }
static void eff_randk(float *u) { int i; for (i = 0; i < EFF_NK; i++) u[i] = (float)(rand() % 101); u[1] = (float)(rand() % 6); }
static void eff_line(const float *u, double *line, double *rpd) { (void)u; *line = 9.5 - (double)(ZM_MID - ZM_TOP) / 1.5; *rpd = 1.5; }

int main(void)
{
    static const float udef[EFF_NK] = { 40, 1, 30, 30, 30, 20, 0, 50, 100 };
    float u[EFF_NK], pk;
    unsigned int posts, head;
    int g, b, r, w;

    zmt_run(udef);

    /* the shown level is the output peak: a loud sine through Drive 100 at Level 100 near the top row */
    zmt_reset(1u, 1u);
    memcpy(u, udef, sizeof u); u[0] = 100.0f; u[7] = 100.0f;
    for (b = 0; b < 5512; b++) eff_block(u, 0.5f, b);
    pk = 0.0f;
    for (b = 5512; b < 5512 + 2000; b++) { eff_block(u, 0.5f, b); pk = last_out > pk ? last_out : pk; }
    r = (int)zm_row(&st()->zm, st()->zm.lv[(st()->tc - 1u) & 127u]);
    w = ref_row(u, 20.0 * log10(pk));
    printf("loud sine: output peak %.3f (%.1f dB), row %d (top %u)\n", pk, 20.0 * log10(pk), r, ZM_TOP);
    CHECK(r >= w - 1 && r <= w + 1 && r <= (int)ZM_TOP + 3, "loud sine: row %d, want %d", r, w);

    /* footswitch off: no columns, no posts, the picture stays */
    params[0] = 0.0f;
    for (b = 0; b < 200; b++) eff_block(u, 0.5f, b);
    head = st()->zm.head; posts = zm_t_posts;
    for (b = 0; b < 5512; b++) eff_block(u, 0.5f, b);
    CHECK(st()->zm.head == head && zm_t_posts == posts, "footswitch off: %u columns, %u posts",
          st()->zm.head - head, zm_t_posts - posts);
    params[0] = 1.0f;

    for (g = 0; g < 5; g++) {
        static const char *nm[5] = { "tekkick-meter-0-idle.png", "tekkick-meter-1-defaults.png",
            "tekkick-meter-2-decay-15.png", "tekkick-meter-3-fold-decay-15.png", "tekkick-meter-4-drive-100-level-80.png" };
        zmt_reset(1u, 1u);
        zt_tempo_host = 182;
        memcpy(u, udef, sizeof u);
        if (g == 2) u[6] = 15.0f;
        if (g == 3) { u[6] = 15.0f; u[1] = 3.0f; }
        if (g == 4) { u[0] = 100.0f; u[2] = 80.0f; u[7] = 80.0f; }
        run_blocks(u, 5512 * 6, g ? -0.7f : 0.0f);
        CHECK(frame_matches(u, 0), "preview %d frame differs", g);
        preview(nm[g]);
    }
    printf(fails ? "\n%d FAILED\n" : "\nall ok\n", fails);
    return fails != 0;
}
