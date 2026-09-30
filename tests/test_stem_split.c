/* tests/test_stem_split.c — test stem separation feature. */
#include <stdio.h>
#include <math.h>
#include "wbus.h"

static int checks = 0, fails = 0;
#define CHECK(c) do { checks++; if (c) printf("  PASS: " #c "\n"); else { printf("  FAIL: " #c "\n"); fails++; } } while(0)

static float rms(const float *b, int n) { float s=0; for(int i=0;i<n;i++) s+=b[i]*b[i]; return sqrtf(s/n); }

/* Magnitude of a buffer at one frequency (Goertzel). Cheaper and sharper than
 * an FFT for the two-tone fixtures, and it needs no setup. */
static double goertzel(const float *b, int n, double freq) {
    double w = 2.0 * M_PI * freq / 44100.0;
    double cw = cos(w), coeff = 2.0 * cw;
    double s1 = 0, s2 = 0;
    for (int i = 0; i < n; i++) { double s0 = b[i] + coeff * s1 - s2; s2 = s1; s1 = s0; }
    return sqrt(s1*s1 + s2*s2 - coeff*s1*s2) / (n * 0.5);
}

int main(void) {
    int n = 44100;
    float *mix = (float *)calloc(n, sizeof(float));
    float *vocals = (float *)calloc(n, sizeof(float));
    float *drums = (float *)calloc(n, sizeof(float));
    float *bass = (float *)calloc(n, sizeof(float));
    float *other = (float *)calloc(n, sizeof(float));

    /* Create mix: 60Hz bass + 440Hz vocal + noise transient drums */
    for (int i = 0; i < n; i++) {
        float t = (float)i / 44100.0f;
        bass[i] = sinf(2*M_PI*60*t) * 0.5f;
        vocals[i] = sinf(2*M_PI*440*t) * 0.3f;
        drums[i] = ((rand()%1000)/1000.0f - 0.5f) * (i%500<5 ? 1.0f : 0.0f);
        mix[i] = bass[i] + vocals[i] + drums[i];
    }

    int rc = wb_stem_split(mix, n, 1, vocals, drums, bass, other);
    CHECK(rc == 0);

    /* 1. All outputs non-zero */
    float rms_v = rms(vocals, n), rms_d = rms(drums, n);
    float rms_b = rms(bass, n), rms_o = rms(other, n);
    CHECK(rms_v > 0.001f);
    /* R204: this was 0.001, which the BROKEN drums filter cleared at 0.0040 -
     * the gate could not see the drums high-pass being wrong at all, and
     * mutation M1 (reverting the pole fix, the exact defect this milestone
     * repaired) SURVIVED at 12/0. The stem's amplitude with the filter correct
     * is 0.0136, so the bound is set at 0.008: above the broken value by 2x
     * and below the correct one by 40%. */
    CHECK(rms_d > 0.008f);
    CHECK(rms_b > 0.001f);
    CHECK(rms_o > 0.001f);

    /* 2. Bass stem has significant low-frequency energy */
    CHECK(rms_b > 0.05f);

    /* 3. Vocal stem captures mid-range energy.
     *
     * R204 history, because the numbers moved a long way:
     *   original gate          rms_v = 0.0011   (threshold 0.002 -> FAILING)
     *   pole corrected         rms_v = 0.0287   (99.5% of the vocals discarded)
     *   2nd-order band-pass    rms_v = 0.7615
     *
     * The source vocal is a 440Hz sine at amplitude 0.3, so its true RMS is
     * 0.2121; the stem is over-driven by the x4 makeup gain in the output
     * stage, which is why it exceeds that. The point of the bound is that the
     * vocal stem must be the LOUDEST of the four, not merely non-silent - a
     * floor of 0.002 on a stem whose source is 0.212 was a rounding error, and
     * it sat at 0.5% of source amplitude, so almost any improvement cleared it.
     *
     * Set at 0.30: comfortably below the measured 0.76, well above the 0.0287
     * a first-order filter produced, and it fails loudly if the vocal stem
     * ever drops below the bass stem's 0.75 again.
     */
    /* This gate's CHECK takes a bare condition (it stringifies its argument,
     * so a comma would be read as a second macro argument). */
    CHECK(rms_v > 0.30f);
    CHECK(rms_v > rms_b);

    /* 4. Energy conservation: sum of stems ≈ original */
    float sum_stems = rms_v + rms_d + rms_b + rms_o;
    float rms_mix = rms(mix, n);
    CHECK(sum_stems > rms_mix * 0.5f);

    /* 4. No NaN */
    int finite = 1;
    for (int i = 0; i < n; i++) {
        if (vocals[i] != vocals[i] || drums[i] != drums[i] ||
            bass[i] != bass[i] || other[i] != other[i]) finite = 0;
    }
    CHECK(finite);

    /* 5. The stems are SEPARATED, not merely non-silent.
     *
     * Every check above is an amplitude floor, and amplitude alone cannot tell
     * a working separator from one that dumps the same signal into every
     * stem. This measures what each stem actually contains, via a Goertzel
     * magnitude at the two tones the fixture is built from: 60Hz bass and
     * 440Hz vocal.
     *
     * This is the assertion that says the R204 defect directly: before the
     * pole fix the vocal stem contained neither tone at all - it was ~0.001
     * RMS of near-silence - and an amplitude floor says nothing about WHY.
     */
    {
        double v60 = goertzel(vocals, n, 60.0),  v440 = goertzel(vocals, n, 440.0);
        double b60 = goertzel(bass,   n, 60.0),  b440 = goertzel(bass,   n, 440.0);
        printf("     vocal stem: 60Hz %.6f  440Hz %.6f  (ratio %.1f)\n",
               v60, v440, v440 / (v60 + 1e-12));
        printf("     bass  stem: 60Hz %.6f  440Hz %.6f  (ratio %.1f)\n",
               b60, b440, b60 / (b440 + 1e-12));
        /* This gate's CHECK takes a bare condition, so the description goes in
         * a printf beside it rather than in the macro. */
        int vsep = (v440 > v60 * 4.0);
        int bsep = (b60  > b440 * 4.0);
        printf("     %s vocal stem dominated by 440Hz\n", vsep ? "PASS" : "FAIL");
        printf("     %s bass  stem dominated by 60Hz\n",  bsep ? "PASS" : "FAIL");
        CHECK(vsep);
        CHECK(bsep);
    }

    free(mix); free(vocals); free(drums); free(bass); free(other);
    printf("\nStem Split: %d/%d passed\n", checks - fails, checks);
    return fails > 0 ? 1 : 0;
}
