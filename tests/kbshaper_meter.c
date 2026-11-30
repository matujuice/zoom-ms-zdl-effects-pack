/* KBShaper cover (src/custom/common/zdl_meter.h, shape mode): frame A is the reference picture,
 * nothing on stock firmware, off screen or with the footswitch off; on screen every frame equals the
 * reference (a line, a dotted cursor) and encoder, at most 15 posts a second, the drawn shape is the envelope (a
 * double-precision port of ks_g, within one row), the cursor runs through the beat, a knob change
 * redraws the shape; preview PNGs of kicks at 140 BPM. */
#include "stereo_entry.h"
#define ZM_EFFECT_C "../src/custom/kbshaper/kbshaper.c"
#define EFF_NK 9
#include "zm_test.h"

#ifndef KS_PREVIEW_DIR
#define KS_PREVIEW_DIR "C:/Users/lucam/OneDrive/Documenti/CLAUDE/kbshaper-preview"
#endif
static const char *EFF_NAME = "KBShaper";
static const char *EFF_PREVIEW_DIR = KS_PREVIEW_DIR;
static const int slot[EFF_NK] = { KBSHAPER_ATTACK_SLOT, KBSHAPER_HOLD_SLOT, KBSHAPER_CUT_SLOT, KBSHAPER_DEPTH_SLOT,
    KBSHAPER_GAP_SLOT, KBSHAPER_RISE_SLOT, KBSHAPER_CURVE_SLOT, KBSHAPER_LEVEL_SLOT, KBSHAPER_MIX_SLOT };

static KsState *st(void) { return (KsState *)(uintptr_t)((se_desc[0] + 3u) & ~3u); }
static void eff_init(void)
{
    static int mapped;
    if (!mapped) { se_init(sizeof(KsState) + 64); mapped = 1; }
    memset(st(), 0x5A, sizeof(KsState));            /* stale arena: the first block runs zm_init */
    params[0] = 1.0f;
}
static ZmState *eff_zm(void) { return &st()->zm; }

/* amp > 0: a 350 Hz sine; amp < 0: a kick (150 -> 50 Hz sweep, 120 ms decay) on every beat */
static void eff_block(const float *u, float amp, int b)
{
    int i;
    for (i = 0; i < EFF_NK; i++) params[slot[i]] = u[i] / 100.0f;
    for (i = 0; i < 8; i++) {
        double t = (double)(b * 8 + i), v;
        if (amp < 0.0f) {
            double beat = 44100.0 * 60.0 / (double)zt_tempo_host;
            t = fmod(t, beat) / 44100.0;
            v = -amp * exp(-t / 0.12) * sin(6.283185307179586 * (50.0 * t + 3.0 * (1.0 - exp(-t / 0.03))));
        } else v = amp * sin(0.05 * t);
        fx[i] = (float)v; fx[i + 8] = (float)v;
    }
    Fx_DLY_KBShaper(ctx);
}
static void eff_geom(const float *u, int *by, RefTag *tags, int *nt) { (void)u; (void)tags; *by = (int)ZM_TOP; *nt = 0; }
static void eff_randk(float *u) { int i; for (i = 0; i < EFF_NK; i++) u[i] = (float)(rand() % 101); }
static void eff_line(const float *u, double *line, double *rpd) { (void)u; *line = ZM_DB0 - (ZM_MID - ZM_TOP) / 16.0; *rpd = 16.0; }

/* make_cover.py env(): the gain t beats after the trigger, knobs as screen values */
static double env(const float *u, double t, double bpm)
{
    double b = bpm / 60000.0, a = u[0] * 0.5 * b, h = u[1] * 5.0 * b, c = (u[2] > 0.5f ? u[2] * 2.0 : 1.0) * b;
    double fl = 1.0 - u[3] / 100.0, gap = u[4] / 100.0, rise = u[5] / 100.0, s = pow(2.0, (u[6] - 50.0) * 0.08);
    double t2 = a + h, t3 = t2 + c, t4 = gap > t3 ? gap : t3, x;
    if (t < a) return t / a;
    if (t < t2) return 1.0;
    if (t < t3) return 1.0 - (1.0 - fl) * (t - t2) / c;
    if (t < t4) return fl;
    if (t < t4 + rise) { x = (t - t4) / rise; return fl + (1.0 - fl) * x / (x + s * (1.0 - x)); }
    return 1.0;
}

/* the engine's last frame vs the reference: the title, then per column a line from the last
 * column's row (TOP + level) to this one's, the cursor column dotted (even rows) */
static int ks_matches(int *len_out)
{
    static const char *digit[4][5] = { { ".#.", "##.", ".#.", ".#.", "###" }, { "##.", "..#", ".#.", "#..", "###" },
                                       { "##.", "..#", ".#.", "..#", "##." }, { "#.#", "#.#", "###", "..#", "..#" } };
    unsigned char raw[1024], want[1024], enc[1600];
    int rows[128], x, y, n;
    ZmState *z = &st()->zm;
    if (!fw_raw(raw)) return 0;
    for (x = 0; x < 128; x++) rows[x] = 64;
    ref_frame(want, zm_t_blob + 2u * ZM_CAP, (int)ZM_TOP, (int)ZM_TOP, rows, 0, 0);
    for (x = 0; x < 128; x++) {
        int r = (int)KS_Y0 + z->lv[128 + x], q = x ? (int)KS_Y0 + z->lv[127 + x] : r;
        for (y = (q < r ? q : r); y <= (q < r ? r : q); y++) ref_px[y][x] = 1;
        if ((unsigned int)x == st()->fc) for (y = (int)KS_Y0; y <= (int)KS_BOT; y += 2) ref_px[y][x] = 1;
        else if (x && !(x & 31)) for (y = (int)KS_Y0; y <= (int)KS_BOT; y++) if (!(y & 3)) ref_px[y][x] = 1;
        if ((x & 31) >= 15 && (x & 31) <= 17)       /* step numbers 1..4, rows 59..63 */
            for (y = 0; y < 5; y++) ref_px[59 + y][x] = digit[x >> 5][y][(x & 31) - 15] == '#';
    }
    for (x = 0; x < 1024; x++) {
        int b = 0, k;
        for (k = 0; k < 8; k++) b |= ref_px[(x >> 7) * 8 + k][x & 127] << k;
        want[x] = (unsigned char)b;
    }
    if (memcmp(raw, want, 1024) != 0) {
        for (x = 0; x < 1024 && raw[x] == want[x]; x++) ;
        printf("  first difference at raw byte %d (column %d): got %02X want %02X\n", x, x & 127, raw[x], want[x]);
        return 0;
    }
    n = rle_encode(want, enc);
    if (len_out) *len_out = (int)z->o;
    return n == (int)z->o && memcmp(enc, z->out, (size_t)n) == 0;
}

/* the shape in lv[0..127] vs the double envelope: columns off by more than one row */
static int shape_bad(const float *u, double bpm)
{
    int x, bad = 0;
    for (x = 0; x < 128; x++) {
        int want = (int)floor((1.0 - env(u, x / 128.0, bpm)) * (double)KS_ROWS + 0.5), got = (int)st()->zm.lv[x];
        if (got < want - 1 || got > want + 1 || (int)KS_Y0 + got > (int)KS_BOT) {
            if (!bad) printf("  column %d: level %d, want %d\n", x, got, want);
            bad++;
        }
    }
    return bad;
}

int main(void)
{
    static const float udef[EFF_NK] = { 0, 16, 10, 100, 50, 30, 70, 50, 100 };
    unsigned char raw[1024], want[1024], enc[1600];
    int rows[128], x, len, maxlen = 0, i, g, seen[128], nseen;
    float u[EFF_NK];
    unsigned int posts;

    /* frame A = the title over an empty meter */
    for (x = 0; x < 128; x++) rows[x] = 64;
    ref_frame(want, COVER_BLOB + 2u * ZM_CAP, (int)ZM_TOP, (int)ZM_TOP, rows, 0, 0);
    CHECK(rle_decode(COVER_BLOB, ZM_CAP, raw) == 1024 && memcmp(raw, want, 1024) == 0, "frame A is not the reference picture");
    len = rle_encode(want, enc);
    CHECK(memcmp(enc, COVER_BLOB, (size_t)len) == 0 && memcmp(COVER_BLOB, COVER_BLOB + ZM_CAP, ZM_CAP) == 0, "frame A/B bytes");
    printf("KBShaper: title %u rows, frame A %d RLE bytes\n", ZM_TOP, len);

    /* stock firmware, off screen: no posts, cover data untouched */
    zmt_reset(0u, 1u); run_blocks(udef, 5512 * 2, -0.7f);
    CHECK(zm_t_posts == 0u && memcmp(zm_t_blob, COVER_BLOB, COVER_BLOB_LEN) == 0, "stock firmware: %u posts or writes", zm_t_posts);
    zmt_reset(1u, 0u); run_blocks(udef, 5512 * 2, -0.7f);
    CHECK(zm_t_posts == 0u && memcmp(zm_t_blob, COVER_BLOB, COVER_BLOB_LEN) == 0, "off screen: %u posts or writes", zm_t_posts);

    /* on screen, kicks at 140 BPM: every frame matches, at most 15 posts a second, the shape, the cursor */
    zmt_reset(1u, 1u); zt_tempo_host = 140;
    run_blocks(udef, 400, -0.7f);
    posts = zm_t_posts; memset(seen, 0, sizeof seen);
    for (i = 0; i < 5512 * 4; i++) {
        uintptr_t before = zm_t_info[5];
        unsigned int p0 = zm_t_posts;
        run_blocks(udef, 1, -0.7f);
        seen[st()->cc & 127u] = 1;
        if (zm_t_posts != p0) {
            if (zm_t_info[5] == before) { CHECK(0, "post without a pointer swap"); break; }
            if (!ks_matches(&len)) { CHECK(0, "frame %u differs from the reference", zm_t_posts); break; }
            if (len > maxlen) maxlen = len;
        }
    }
    for (nseen = 0, x = 0; x < 128; x++) nseen += seen[x];
    printf("140 BPM: %u posts in 4 s, cursor on %d columns, largest frame %d RLE bytes of %u\n",
           zm_t_posts - posts, nseen, maxlen, ZM_CAP);
    CHECK(zm_t_posts - posts >= 30u && zm_t_posts - posts <= 60u, "posts in 4 s: %u, want 30..60", zm_t_posts - posts);
    CHECK(nseen >= 100, "cursor visited %d columns", nseen);
    CHECK(maxlen <= (int)ZM_CAP, "frame over the cap");
    CHECK(shape_bad(udef, 140.0) == 0, "default shape differs");

    /* knob changes redraw the shape; random knobs, frames match */
    srand(5);
    for (g = 0; g < 200; g++) {
        memcpy(u, udef, sizeof u);
        if (g) eff_randk(u); else u[3] = 50.0f;
        run_blocks(u, 300, -0.7f);
        posts = zm_t_posts;
        for (i = 0; i < 2000 && zm_t_posts == posts; i++) run_blocks(u, 1, -0.7f);   /* one frame: up to 15 a second */
        if (shape_bad(u, 140.0)) { CHECK(0, "shape %d differs (u %g %g %g %g %g %g %g)", g, u[0], u[1], u[2], u[3], u[4], u[5], u[6]); break; }
        if (!ks_matches(&len)) { CHECK(0, "frame after knob set %d differs", g); break; }
    }

    /* footswitch off: no posts */
    params[0] = 0.0f; run_blocks(udef, 200, -0.7f);
    posts = zm_t_posts; run_blocks(udef, 5512 * 2, -0.7f);
    CHECK(zm_t_posts == posts, "footswitch off: %u posts", zm_t_posts - posts);
    params[0] = 1.0f;

    for (g = 0; g < 4; g++) {
        static const char *nm[4] = { "kbshaper-0-defaults.png", "kbshaper-1-depth-60.png",
            "kbshaper-2-attack-hold-long-rise.png", "kbshaper-3-curve-20-gap-30.png" };
        zmt_reset(1u, 1u); zt_tempo_host = 140;
        memcpy(u, udef, sizeof u);
        if (g == 1) u[3] = 60.0f;
        if (g == 2) { u[0] = 30.0f; u[1] = 30.0f; u[2] = 40.0f; u[5] = 45.0f; }
        if (g == 3) { u[4] = 30.0f; u[5] = 60.0f; u[6] = 20.0f; }
        run_blocks(u, 5512 + 1100, -0.7f);
        posts = zm_t_posts;
        for (i = 0; i < 2000 && zm_t_posts == posts; i++) run_blocks(u, 1, -0.7f);   /* compare a frame just posted */
        CHECK(ks_matches(0), "preview %d frame differs", g);
        preview(nm[g]);
    }
    printf(fails ? "\n%d FAILED\n" : "\nall ok\n", fails);
    return fails != 0;
}
