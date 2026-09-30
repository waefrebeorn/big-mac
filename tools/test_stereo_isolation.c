/* R190 gate: the L and R crossovers must not share filter state.
 *
 * wb_mastering_pro (and wb_master_adv) hold one lr4_split per crossover
 * frequency, and lr4_biquad_tick() mutates x1,x2,y1,y2 in place. With a single
 * state, pushing L and then R through it makes the right channel's content
 * reach the left filter.
 *
 * The limiter and the loudness normaliser are SUPPOSED to see both channels,
 * so this gate cannot simply require the left output to be bit-identical with
 * the right silent. It measures waveform fidelity instead: how well the left
 * output still matches the 50 Hz sine that was fed in, with the right channel
 * silent versus carrying an unrelated 3 kHz tone.
 *
 *   shared state :  corr 0.919 (R silent)  vs 0.617 (R = 3 kHz)   -33%
 *   separate     :  corr 0.887 (R silent)  vs 0.894 (R = 3 kHz)   +1%
 *
 * A phase sweep is used because the chain adds delay, and delay is not the
 * defect being measured.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "wbus.h"

#define SR   44100
#define BLOCK 1024
#define REPS  60

static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

static double corr_at(const wb_sample *x, uint32_t n, float freq, double phase0) {
    double sx=0, sy=0, sxy=0, sx2=0, sy2=0;
    for (uint32_t i = 0; i < n; i++) {
        double a = x[i];
        double b = sin(2.0 * 3.14159265358979 * freq * ((double)i + phase0) / SR);
        sx += a; sy += b; sxy += a*b; sx2 += a*a; sy2 += b*b;
    }
    double num = sxy - sx*sy/n;
    double den = sqrt((sx2 - sx*sx/n) * (sy2 - sy*sy/n));
    return den > 1e-12 ? num/den : 0.0;
}

static double corr_to_sine(const wb_sample *x, uint32_t n, float freq) {
    double best = -2.0;
    for (int k = 0; k < 64; k++) {
        double ph = (double)k * SR / (64.0 * freq);
        double c = corr_at(x, n, freq, ph);
        if (c > best) best = c;
    }
    return best;
}

/* Run the chain with L = `lf` Hz and R = `rf` Hz (0 = silent), and return how
 * well the LEFT output still matches a `lf` Hz sine. */
static double left_fidelity(float lf, float rf) {
    void *m = wb_mastering_create(SR);
    if (!m) return -1.0;
    wb_mastering_set_loudness_target(m, -100.0f);
    wb_mastering_set_bass_mono(m, 0);
    wb_mastering_set_stereo_width(m, 1.0f);

    wb_sample *l = malloc(BLOCK * sizeof(wb_sample));
    wb_sample *r = malloc(BLOCK * sizeof(wb_sample));
    if (!l || !r) { free(l); free(r); wb_mastering_destroy(m); return -1.0; }

    for (int rep = 0; rep < REPS; rep++) {
        for (uint32_t i = 0; i < BLOCK; i++) {
            float t = (float)i / (float)SR;
            l[i] = 0.25f * sinf(2.0f * 3.14159265f * lf * t);
            r[i] = (rf > 0.0f) ? 0.25f * sinf(2.0f * 3.14159265f * rf * t) : 0.0f;
        }
        wb_mastering_process(m, l, r, BLOCK);
    }
    double c = corr_to_sine(l, BLOCK, lf);
    free(l); free(r);
    wb_mastering_destroy(m);
    return c;
}

int main(void) {
    printf("=== stereo crossover isolation gate (R190) ===\n");
    printf("  measures how well the LEFT output still matches the 50 Hz sine fed\n"
           "  in, with the right channel silent vs carrying an unrelated 3 kHz tone.\n"
           "  the limiter and loudness meter are stereo by design and are left in.\n\n");

    double a = left_fidelity(50.0f, 0.0f);    /* R silent */
    double b = left_fidelity(50.0f, 3000.0f); /* R = 3 kHz */
    printf("     R silent : corr(L, 50 Hz) = %.5f\n", a);
    printf("     R 3 kHz  : corr(L, 50 Hz) = %.5f\n", b);
    if (a < 0 || b < 0) { printf("  [FAIL] could not run the chain\n"); return 1; }

    CHECK(a > 0.80, "with R silent the left channel is a clean 50 Hz tone");
    /* The defect measured a 33% drop. A 5% tolerance is far above the +1%
     * that correct per-channel state produces, and far below 33%. */
    double drop = (a - b) / a;
    printf("     degradation caused by content on the right channel: %.1f%%\n",
           drop * 100.0);
    CHECK(drop < 0.05,
          "content on the RIGHT channel does not degrade the LEFT (separate filter state)");

    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
