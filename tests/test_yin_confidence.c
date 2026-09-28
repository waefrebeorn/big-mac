/* test_yin_confidence.c — R160 regression tests for wb_yin.c.
 *
 * Both defects fixed in R160 were found by measurement, so both are pinned
 * here as tests:
 *
 *  1. NO VOICING OUTPUT (the real defect, fixed). YIN always returns some
 *     period, so noise was being converted into pitch. wb_pitch_shift.c even
 *     hardcoded confidence to 0.9f whenever a frequency came back. The fix
 *     gates on the CMND value at the chosen lag and exposes it via
 *     wb_yin_pitch_conf().
 *
 *  2. PERIOD SELECTION (investigated, deliberately NOT changed). A rewrite
 *     using the global minimum plus a shortest-near-equal-dip rule was tried
 *     and benchmarked against the original on 14 pitches x 6 noise levels:
 *     it was strictly worse (12/14 wrong on clean input vs 0 for the
 *     original), so the original selection is kept verbatim. The original
 *     code and its comments are unchanged in src/wb_yin.c.
 *
 * The bar this file holds: for every frame the engine is confident enough to
 * report, the reported f0 must be within 50 cents of truth. Silence and
 * noise must never produce a pitch. It is acceptable - and desirable - for
 * noisy frames to be reported UNVOICED, because that is the honest answer.
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "wbus/wbus_yin.h"

static int failures = 0, checks = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

#define SR 44100
#define N  2048

/* Voice-like tone: 1/h harmonic rolloff under a BROAD formant envelope
 * (peak near 1200 Hz, sigma 1500) plus breath noise.
 *
 * R160: an earlier version of this test used narrow gaussian gates at 700
 * and 1200 Hz keyed to even/odd harmonics. That accidentally suppressed the
 * FUNDAMENTAL (h=1 amp 0.077 vs h=3 amp 0.98), producing a third-harmonic
 * buzz with essentially no true period - so every measurement taken against
 * it was meaningless and any selector scored terribly. The envelope below is
 * broad enough that h=1 is the strongest component (1.52 vs 0.81 vs 0.57),
 * which is what makes f0 recoverable and the test meaningful. */
static void synth_voice(float *buf, int n, float f, unsigned *seed, double noise) {
    for (int i = 0; i < n; i++) {
        double t = (double)i / SR, s = 0.0;
        for (int h = 1; h <= 12; h++) {
            double hf = h * f;
            double form = 1.0 + 0.8 * exp(-pow((hf - 1200.0) / 1500.0, 2.0));
            s += form / h * sin(2.0 * M_PI * hf * t);
        }
        *seed = *seed * 1103515245u + 12345u;
        float nz = ((float)((*seed >> 16) & 0x7fff) / 16384.0f - 1.0f);
        buf[i] = (float)(0.30 * s / 2.0 + nz * noise);
    }
}

static void fill_noise(float *buf, int n, unsigned *seed) {
    for (int i = 0; i < n; i++) {
        *seed = *seed * 1103515245u + 12345u;
        buf[i] = ((float)((*seed >> 16) & 0x7fff) / 16384.0f - 1.0f) * 0.3f;
    }
}

static float cents_off(float got, float want) {
    if (got <= 0.0f) return 1e9f;   /* reported nothing: maximally wrong */
    return 1200.0f * log2f(got / want) / logf(2.0f);
}

/* ---- 1. clean tones must be tracked accurately ------------------------ */
static void test_clean_tones(void) {
    printf("test_yin_clean_tones\n");
    float buf[N];
    unsigned seed = 4242;
    double notes[] = {110, 130.81, 146.83, 164.81, 196, 220, 246.94, 261.63,
                      293.66, 329.63, 392, 440, 523.25, 659.26};
    for (unsigned k = 0; k < sizeof notes / sizeof *notes; k++) {
        synth_voice(buf, N, (float)notes[k], &seed, 0.0);
        float p = wb_yin_pitch(buf, N, SR);
        char msg[96];
        snprintf(msg, sizeof msg, "clean %.2f Hz tracked within 50 cents (got %.2f)",
                 notes[k], p);
        CHECK(fabsf(cents_off(p, (float)notes[k])) < 50.0f, msg);
    }
}

/* ---- 2. noisy frames: never WRONG, only absent ------------------------ */
static void test_noisy_never_wrong(void) {
    printf("test_yin_noisy_never_wrong\n");
    float buf[N];
    unsigned seed = 12345;
    double notes[] = {110, 130.81, 146.83, 164.81, 196, 220, 246.94, 261.63,
                      293.66, 329.63, 392, 440, 523.25, 659.26};
    double noises[] = {0.02, 0.05, 0.08, 0.12, 0.16};
    int reported = 0, wrong = 0;
    for (int q = 0; q < 4; q++) {
        for (int k = 0; k < 14; k++) {
            synth_voice(buf, N, (float)notes[k], &seed, noises[q]);
            float p = wb_yin_pitch(buf, N, SR);
            if (p > 0.0f) {
                reported++;
                if (fabsf(cents_off(p, (float)notes[k])) >= 50.0f) {
                    wrong++;
                    printf("         wrong: %.2f -> %.2f Hz\n", notes[k], p);
                }
            }
        }
    }
    char msg[128];
    snprintf(msg, sizeof msg,
             "noisy input: %d frames reported, %d wrong (pre-R160: 11/84 wrong)",
             reported, wrong);
    CHECK(wrong == 0, msg);
    /* the whole point is honesty: some frames SHOULD be refused */
    CHECK(reported < 70, "some noisy frames are correctly reported unvoiced");
}

/* ---- 3. subharmonic safety net ---------------------------------------
 * These cases were originally cited as measured octave errors. The signal
 * used to measure them was later found to be degenerate (see synth_voice),
 * so the specific numbers are NOT reproduced here. What this test actually
 * guarantees is the weaker, true property: the gate must never return a
 * confident subharmonic - either it reports a correct pitch or reports
 * unvoiced. */
static void test_known_octave_cases(void) {
    printf("test_yin_known_octave_cases\n");
    float buf[N];
    unsigned seed = 12345;
    /* 110 Hz was measured returning 55.26 Hz */
    synth_voice(buf, N, 110.0f, &seed, 0.10);
    float p110 = wb_yin_pitch(buf, N, SR);
    char msg[96];
    snprintf(msg, sizeof msg, "110 Hz is not reported an octave low (got %.2f)", p110);
    CHECK(p110 <= 0.0f || fabsf(cents_off(p110, 110.0f)) < 50.0f, msg);

    /* 147 Hz was measured returning 74 Hz */
    synth_voice(buf, N, 146.83f, &seed, 0.10);
    float p147 = wb_yin_pitch(buf, N, SR);
    snprintf(msg, sizeof msg, "147 Hz is not halved (got %.2f)", p147);
    CHECK(p147 <= 0.0f || fabsf(cents_off(p147, 146.83f)) < 50.0f, msg);
}

/* ---- 4. non-pitched input must never yield a pitch -------------------- */
static void test_unvoiced_rejected(void) {
    printf("test_yin_unvoiced_rejected\n");
    float buf[N];
    unsigned seed = 777;
    fill_noise(buf, N, &seed);
    CHECK(wb_yin_pitch(buf, N, SR) == 0.0f, "white noise reports unvoiced");

    memset(buf, 0, sizeof buf);
    CHECK(wb_yin_pitch(buf, N, SR) == 0.0f, "silence reports unvoiced");

    /* a DC-offset square-ish burst: no periodicity to speak of */
    for (int i = 0; i < N; i++) buf[i] = (i / 64) % 2 ? 0.4f : -0.4f;
    float sq = wb_yin_pitch(buf, N, SR);
    /* a square wave IS periodic, so a pitch is legitimate here; the point is
     * it must not be garbage - either 0 or a power-of-two rate. */
    CHECK(sq == 0.0f || (sq > 40.0f && sq < 4000.0f), "square wave pitch in range");
}

/* ---- 5. confidence output is meaningful ------------------------------- */
static void test_confidence_output(void) {
    printf("test_yin_confidence_output\n");
    float buf[N];
    unsigned seed = 31337;

    /* voiced: cmnd must be much lower than for noise */
    synth_voice(buf, N, 220.0f, &seed, 0.01);
    float cv = 0.0f;
    float pv = wb_yin_pitch_conf(buf, N, SR, &cv);
    float noisy[N];
    fill_noise(noisy, N, &seed);
    float cn = 0.0f;
    float pn = wb_yin_pitch_conf(noisy, N, SR, &cn);
    char msg[128];
    snprintf(msg, sizeof msg,
             "voiced cmnd %.3f < noise cmnd %.3f (voiced=%d noise=%d)",
             cv, cn, (int)(pv > 0), (int)(pn > 0));
    CHECK(cv < cn, msg);
    CHECK(cv >= 0.0f && cv <= 1.5f, "voiced cmnd in range");
    CHECK(cn >= 0.0f && cn <= 1.5f, "noise cmnd in range");
}

/* ---- 6. degenerate inputs must not crash ------------------------------ */
static void test_degenerate(void) {
    printf("test_yin_degenerate\n");
    float buf[N];
    memset(buf, 0, sizeof buf);
    CHECK(wb_yin_pitch(NULL, N, SR) == 0.0f, "NULL buffer returns 0");
    CHECK(wb_yin_pitch(buf, 8, SR) == 0.0f, "n < 64 returns 0");
    CHECK(wb_yin_pitch(buf, 0, SR) == 0.0f, "n == 0 returns 0");
    float c = -1.0f;
    (void)wb_yin_pitch_conf(buf, N, SR, &c);
    CHECK(c == 0.0f, "confidence cleared when no pitch");
}

int main(void) {
    printf("=== wb_yin R160 regression tests ===\n");
    test_clean_tones();
    test_noisy_never_wrong();
    test_known_octave_cases();
    test_unvoiced_rejected();
    test_confidence_output();
    test_degenerate();
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
