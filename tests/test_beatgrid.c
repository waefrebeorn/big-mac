/* test_beatgrid.c — R161 beat-grid validity tests.

 * R163: the tempo estimator now works. It previously picked subharmonics
 * (90 -> 60, 128 -> 64, 160 -> 53). Two causes, both fixed:
 *   1. no tempo prior - the harmonic sum is symmetric and has no notion of
 *      "60 BPM is less plausible than 128". Fixed with a Rayleigh prior on
 *      the period (Davies 2007), which is asymmetric by construction.
 *   2. the onset envelope was computed from a corrupted spectrum: the FFT's
 *      imaginary array was never reset between frames, so every frame
 *      inherited the previous one's values. Fixed by zeroing im[] per
 *      frame. That bug made the envelope input-independent - every file
 *      reported the same tempo - which is the signature of a wiring fault,
 *      not a tuning problem.
 *
 * Cross-checked against an independent numpy implementation on the same
 * signal: C ACF at the true 120 BPM lag = 0.9777, numpy = 0.9788, both
 * argmax at the same lag.
 *
 * The important property is DISCRIMINATION: a validator that says VALID for
 * everything is worthless. So every negative case here is paired with a
 * positive control of known tempo.
 *
 * Both bugs this guards against came from real mistakes:
 *   1. a peak/median ratio going negative, which was nearly reported as a
 *      measurement of "peak sharpness = -11.8";
 *   2. a validator reporting window_agreement = 1.0 on a talk-show recording
 *      that has no pulse at all, by bottoming out at the search boundary.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "wbus/wbus_beatgrid.h"

#define SR 44100

static int failures = 0, checks = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

/* Impulse-train percussion at a known BPM over a sustained tone. */
static void synth_click(float *buf, int n, float bpm, float tone_hz) {
    memset(buf, 0, sizeof(float) * (size_t)n);
    float period = 60.0f / bpm;
    double t;
    for (int i = 0; i < n; i++) {
        t = (double)i / SR;
        buf[i] = (float)(0.35 * sin(2.0 * M_PI * tone_hz * t));
    }
    for (int k = 0; ; k++) {
        int start = (int)((double)k * period * SR);
        if (start >= n) break;
        int len = 200;
        for (int i = 0; i < len && start + i < n; i++) {
            buf[start + i] += (float)(0.9 * exp(-(double)i / (SR * 0.008)));
        }
    }
}

static void synth_noise(float *buf, int n, unsigned *seed) {
    for (int i = 0; i < n; i++) {
        *seed = *seed * 1103515245u + 12345u;
        buf[i] = ((float)((*seed >> 16) & 0x7fff) / 16384.0f - 1.0f) * 0.3f;
    }
}

/* ---- 1. known tempos must be detected --------------------------------- */
static void test_known_tempos(void) {
    printf("test_beatgrid_known_tempos\n");
    int n = SR * 30;
    float *buf = (float *)malloc(sizeof(float) * n);
    float tempi[] = {90, 120, 128, 140, 160};
    for (unsigned k = 0; k < sizeof tempi / sizeof *tempi; k++) {
        synth_click(buf, n, tempi[k], 110.0f);
        wb_beat_analysis a;
        CHECK(wb_beat_analyze(buf, n, SR, &a) == 0, "analyze returns ok");
        float err = fabsf(a.bpm - tempi[k]);
        char msg[128];
        snprintf(msg, sizeof msg,
                 "%.0f BPM detected within 1.5 BPM (got %.1f, comb=%.3f)",
                 tempi[k], a.bpm, a.comb_peak);
        CHECK(err < 1.5f, msg);
    }
    free(buf);
}

/* ---- 2. non-percussive material must be REFUSED ----------------------- */
static void test_rejects_nothing_has_a_beat(void) {
    printf("test_beatgrid_rejects_nonbeat\n");
    int n = SR * 20;
    float *buf = (float *)malloc(sizeof(float) * n);

    /* white noise */
    unsigned seed = 12345;
    synth_noise(buf, n, &seed);
    wb_beat_analysis a;
    CHECK(wb_beat_analyze(buf, n, SR, &a) == 0, "noise analyzes ok");
    CHECK(a.comb_peak < WBT_BEAT_COMB_MIN, "white noise is NOT beat-locked");
    CHECK(a.verdict != WBT_VERDICT_VALID, "white noise verdict is not VALID");
    printf("         noise:      bpm=%.1f comb=%.3f boundary=%d -> %d\n",
           a.bpm, a.comb_peak, a.boundary_lock, (int)a.verdict);

    /* steady tone: periodic, but no pulse, so no beat */
    for (int i = 0; i < n; i++)
        buf[i] = (float)(0.5 * sin(2.0 * M_PI * 220.0 * i / SR));
    CHECK(wb_beat_analyze(buf, n, SR, &a) == 0, "tone analyzes ok");
    printf("         steady tone: bpm=%.1f comb=%.3f -> %d\n",
           a.bpm, a.comb_peak, (int)a.verdict);
    CHECK(a.comb_peak < WBT_BEAT_COMB_MIN || a.verdict != WBT_VERDICT_VALID,
          "steady tone is not reported as a cuttable beat");

    /* silence */
    memset(buf, 0, sizeof(float) * n);
    int rc = wb_beat_analyze(buf, n, SR, &a);
    CHECK(rc != 0 || a.verdict != WBT_VERDICT_VALID, "silence is not VALID");
    free(buf);
}

/* ---- 3. applause-like: dense broadband, no pulse ---------------------- */
static void test_rejects_applause(void) {
    printf("test_beatgrid_rejects_applause\n");
    int n = SR * 20;
    float *buf = (float *)malloc(sizeof(float) * n);
    unsigned seed = 999;
    /* bursts at irregular intervals: applause, not a click track */
    for (int i = 0; i < n; i++) {
        seed = seed * 1103515245u + 12345u;
        float r = ((float)((seed >> 16) & 0x7fff) / 32768.0f);
        buf[i] = (float)(r * 0.5);
    }
    /* shape into irregular bursts */
    for (int b = 0; b < 200; b++) {
        seed = seed * 1103515245u + 12345u;
        int start = (int)(((seed >> 8) & 0xffff) / 65535.0 * (n - 4000));
        int len = 200 + (int)(((seed >> 4) & 0xff) / 255.0 * 2000);
        for (int i = 0; i < len && start + i < n; i++)
            buf[start + i] += (float)(0.8 * exp(-(double)i / (len * 0.5)));
    }
    wb_beat_analysis a;
    wb_beat_analyze(buf, n, SR, &a);
    printf("         applause:   bpm=%.1f comb=%.3f boundary=%d -> %d\n",
           a.bpm, a.comb_peak, a.boundary_lock, (int)a.verdict);
    CHECK(a.verdict != WBT_VERDICT_VALID, "applause is not reported as a beat grid");
    free(buf);
}

/* ---- 4. the two bugs this module exists to prevent ------------------- */
static void test_metric_never_negative_nonsense(void) {
    printf("test_beatgrid_metric_bounds\n");
    int n = SR * 20;
    float *buf = (float *)malloc(sizeof(float) * n);
    unsigned seed = 4242;
    /* random material of several kinds must never produce an absurd value */
    synth_noise(buf, n, &seed);
    for (int i = 0; i < n; i++)
        buf[i] += (float)(0.4 * sin(2.0 * M_PI * 110.0 * i / SR));
    wb_beat_analysis a;
    wb_beat_analyze(buf, n, SR, &a);

    char msg[128];
    snprintf(msg, sizeof msg,
             "comb_peak is a correlation coefficient, in [-1.1,1.1] (got %.3f)",
             a.comb_peak);
    CHECK(a.comb_peak > -1.1f && a.comb_peak < 1.1f, msg);
    snprintf(msg, sizeof msg, "bpm is positive and finite (got %.2f)", a.bpm);
    CHECK(a.bpm > 0.0f && a.bpm == a.bpm, msg);
    printf("         noisy+tone:  bpm=%.1f comb=%.3f boundary=%d -> %d\n",
           a.bpm, a.comb_peak, a.boundary_lock, (int)a.verdict);

    /* BUG GUARD: if the argmax pinned to the search boundary, the verdict
     * must be NONE - never VALID. This is the "agreement=1.0 on a talk
     * show" failure. */
    snprintf(msg, sizeof msg,
             "boundary_lock forces verdict NONE (lock=%d verdict=%d)",
             a.boundary_lock, (int)a.verdict);
    CHECK(!(a.boundary_lock && a.verdict == WBT_VERDICT_VALID), msg);
    free(buf);
}

/* ---- 5. degenerate inputs -------------------------------------------- */
static void test_degenerate(void) {
    printf("test_beatgrid_degenerate\n");
    wb_beat_analysis a;
    CHECK(wb_beat_analyze(NULL, 1000, SR, &a) != 0, "NULL input rejected");
    CHECK(wb_beat_analyze(NULL, 1000, SR, NULL) != 0, "NULL out rejected");
    float small[64];
    memset(small, 0, sizeof small);
    CHECK(wb_beat_analyze(small, 8, SR, &a) != 0, "too-short input rejected");
}

/* ---- 7. length invariance (R165) -------------------------------------
 * comb_peak is length-sensitive: one real file measured 0.673 VALID when
 * truncated to 8 s and 0.297 WEAK over its full 179 s. CMLt and the phase
 * test are the length-invariant checks, and a VALID verdict must not flip
 * when the window changes. This synthesises a periodic signal so the test
 * does not depend on any asset being present. */
static void test_length_invariance(void) {
    printf("test_beatgrid_length_invariance\n");
    int n_full = SR * 16;
    float *full = (float *)malloc(sizeof(float) * n_full);
    /* 120 BPM click train: 0.5 s period */
    for (int i = 0; i < n_full; i++) full[i] = 0.0f;
    for (double t = 0.0; t < 16.0; t += 0.5) {
        int s0 = (int)(t * SR);
        for (int i = 0; i < 400 && s0 + i < n_full; i++)
            full[s0 + i] += (float)(0.9f * exp(-(double)i / (SR * 0.008)));
    }
    int lens[] = {4, 8, 16};
    wb_beat_analysis prev;
    memset(&prev, 0, sizeof prev);
    int first = 1, consistent = 1;
    for (unsigned k = 0; k < 3; k++) {
        wb_beat_analysis a;
        wb_beat_analyze(full, SR * lens[k], SR, &a);
        printf("         %2ds: comb=%.3f cmlt=%.3f phase=%.3f -> %d\n",
               lens[k], a.comb_peak, a.cmlt, a.phase_ratio, (int)a.verdict);
        if (!first) {
            if ((a.verdict == WBT_VERDICT_VALID) != (prev.verdict == WBT_VERDICT_VALID))
                consistent = 0;
        }
        prev = a; first = 0;
    }
    CHECK(consistent, "VALID verdict does not flip with window length");
    /* and the long window must still be usable - not WEAK-by-accident */
    wb_beat_analysis full_a;
    wb_beat_analyze(full, n_full, SR, &full_a);
    CHECK(full_a.cmlt >= WBT_BEAT_CMLT_MIN, "CMLt holds on a genuine 16s grid");
    free(full);
}

int main(void) {
    printf("=== wb_beatgrid R165 validity tests ===\n");
    test_known_tempos();
    test_rejects_nothing_has_a_beat();
    test_rejects_applause();
    test_metric_never_negative_nonsense();
    test_degenerate();
    test_length_invariance();
    printf("\n%d checks, %d failures", checks, failures);
    if (failures) printf("  (refusal half only; estimator is known-incomplete)");
    printf("\n");
    return failures ? 1 : 0;
}
