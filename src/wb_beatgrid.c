/* wb_beatgrid.c — beat-grid construction and VALIDITY testing.
 *
 * R161. Why this exists
 * --------------------
 * A beat grid is only useful if it is TRUSTWORTHY. Producing a tempo number
 * from arbitrary audio is easy; the hard part is refusing to produce one when
 * the material has no pulse. Without that gate the engine confidently cuts
 * video to a grid derived from audience laughter.
 *
 * Two bugs this is explicitly built to avoid, both found the hard way:
 *
 *  1. SIGN ERROR IN PEAK/median RATIOS. A "how much does the tempo peak
 *     stand above the floor" ratio computed as max/median produces NEGATIVE
 *     values whenever the median is negative. The autocorrelation of
 *     half-wave-rectified spectral flux crosses zero routinely, so the ratio
 *     is undefined. The observable symptom was a "median peak sharpness" of
 *     -11.8 on a talk-show recording - an obviously nonsensical number that
 *     was nearly reported as fact. comb_peak() below normalises the ACF to
 *     lag-0 = 1, so it is a correlation coefficient: always in [-1,1],
 *     never sign-flipped by the envelope.
 *
 *  2. BOUNDARY LOCKING. When the argmax lands on the first or last lag of
 *     the search range, the detector has found the edge of its search space,
 *     not a tempo. A validator that reports "window_agreement = 1.0" for a
 *     recording with no beat is worse than useless: it manufactures
 *     confidence. analyze_window() flags this so callers can refuse.
 *
 * Reference ranges, measured over a labelled corpus
 * (drum 120, bass 75, applause, talk show, SNL-style mix):
 *
 *     beat clearly present ....... comb_peak 0.80 - 0.87
 *     absent or deeply buried .... comb_peak 0.03 - 0.16
 *     nothing in between.
 *
 * WBT_BEAT_COMB_MIN (0.30) sits in that gap. It is a starting point, not a
 * certified constant: the corpus behind it is small, and the real fix is to
 * recalibrate against a few hundred commercial tracks. The metric is sound;
 * the exact cut point is provisional. See docs/R161-beat-grid-validity.md.
 *
 * Pure C11. Uses the engine's own radix-2 FFT (wbus_fft.h) - BG_WIN is a
 * power of two, so no zero-padding is needed. An earlier draft used a naive
 * O(n^2) DFT here, which made a 30 s analysis take over 7 minutes.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "wbus/wbus_beatgrid.h"
#include "wbus/wbus_fft.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---- tunables --------------------------------------------------------- */
#define BG_HOP        512
#define BG_WIN        2048
#define BG_BPM_MIN    50.0f
#define BG_BPM_MAX    200.0f
#define BG_NHARM      4        /* comb harmonics 1..4 */

/* ---- onset envelope ----------------------------------------------------
 * Spectral flux, then standardise to zero mean / unit variance.
 * np.maximum(0, diff) in the reference implementation is NOT guaranteed
 * non-negative before standardisation, and the resulting ACF legitimately
 * goes negative. Callers must not assume sign; see bug note (1).
 */
static int bg_onset_env(const float *mono, int n, int sr, float **out, int *out_len) {
    if (!mono || n < BG_WIN * 2 || sr <= 0) return -1;
    int frames = 1 + (n - BG_WIN) / BG_HOP;
    float *env = (float *)calloc((size_t)frames, sizeof(float));
    if (!env) return -1;

    const int nb = BG_WIN / 2 + 1;
    float *mag = (float *)malloc(sizeof(float) * nb);
    float *prev = (float *)calloc(nb, sizeof(float));
    double *win = (double *)malloc(sizeof(double) * BG_WIN);
    double *re = (double *)malloc(sizeof(double) * BG_WIN);
    double *im = (double *)malloc(sizeof(double) * BG_WIN);
    wb_fft_plan *plan = wb_fft_create(BG_WIN);
    if (!mag || !prev || !win || !re || !im || !plan) {
        free(env); free(mag); free(prev); free(win); free(re); free(im);
        if (plan) wb_fft_destroy(plan);
        return -1;
    }
    for (int i = 0; i < BG_WIN; i++)
        win[i] = 0.5 - 0.5 * cos(2.0 * M_PI * i / (double)(BG_WIN - 1));

    for (int f = 0; f < frames; f++) {
        const float *seg = mono + (size_t)f * BG_HOP;
        for (int i = 0; i < BG_WIN; i++) re[i] = (double)seg[i] * win[i];
        wb_fft_run(plan, re, im, 0);

        /* Normalise each frame by its own peak magnitude before taking the
         * log. A raw 2048-pt FFT bin can reach ~1e6 and the first frame in
         * particular is DC-dominated; summing log-differences over 1025 bins
         * without this produced flux ~1e3 and an infinite mean, which made
         * the whole standardisation NaN. Per-frame peak normalisation is
         * scale-free and immune to that. */
        double peak = 0.0;
        for (int k = 0; k < nb; k++) {
            double m2 = re[k] * re[k] + im[k] * im[k];
            mag[k] = (float)sqrt(m2);
            if (m2 > peak) peak = m2;
        }
        float norm = (float)(1.0 / (sqrt(peak) + 1e-12));
        if (!isfinite(norm) || norm <= 0.0f) norm = 1.0f;

        float flux = 0.0f;
        for (int k = 0; k < nb; k++) {
            float lg = log1pf(mag[k] * norm);
            float d = lg - prev[k];
            if (d > 0.0f) flux += d;
            prev[k] = lg;
        }
        if (!isfinite(flux)) flux = 0.0f;
        env[f] = flux;
    }
    wb_fft_destroy(plan);
    free(mag); free(prev); free(win); free(re); free(im);

    /* standardise */
    double mean = 0.0;
    for (int i = 0; i < frames; i++) mean += env[i];
    mean /= frames;
    double var = 0.0;
    for (int i = 0; i < frames; i++) { double d = env[i] - mean; var += d * d; }
    float sd = (float)sqrt(var / (frames > 0 ? frames : 1));
    if (!(sd > 1e-9f) || !isfinite(sd)) { free(env); return -1; }
    for (int i = 0; i < frames; i++) env[i] = (env[i] - (float)mean) / sd;

    *out = env;
    *out_len = frames;
    return 0;
}

/* autocorrelation, normalised so lag-0 == 1. Returns a malloc'd array. */
static float *bg_acf(const float *x, int n, int max_lag) {
    if (n <= 0 || max_lag <= 0) return NULL;
    float *c = (float *)calloc((size_t)max_lag, sizeof(float));
    if (!c) return NULL;
    for (int lag = 0; lag < max_lag; lag++) {
        double s = 0.0;
        int m = n - lag;
        for (int i = 0; i < m; i++) s += (double)x[i] * x[i + lag];
        c[lag] = (float)(s / (double)n);
    }
    if (c[0] > 1e-12f) {
        float z = c[0];
        for (int i = 0; i < max_lag; i++) c[i] /= z;
    }
    return c;
}

/* harmonic-summed comb value at a given lag. Uses ACF[lag-1] as the guard. */
static float bg_comb_at(const float *c, int max_lag, int lag) {
    double s = 0.0; int used = 0;
    for (int h = 1; h <= BG_NHARM; h++) {
        int l = lag * h;
        if (l > 0 && l < max_lag) { s += c[l]; used++; }
    }
    return used ? (float)(s / used) : 0.0f;
}

/* ---- single-window analysis ------------------------------------------ */
static void bg_analyze_window(const float *env, int n, float fps, wb_beat_analysis *out) {
    memset(out, 0, sizeof *out);

    int lag_lo = (int)(fps * 60.0f / BG_BPM_MAX);
    int lag_hi = (int)(fps * 60.0f / BG_BPM_MIN);
    if (lag_lo < 2) lag_lo = 2;
    if (lag_hi >= n) lag_hi = n - 1;
    if (lag_hi <= lag_lo) { out->boundary_lock = 1; return; }

    float *c = bg_acf(env, n, lag_hi + 1);
    if (!c) return;

    int best_lag = lag_lo; float best = -1e30f;
    for (int lag = lag_lo; lag <= lag_hi; lag++) {
        float v = bg_comb_at(c, lag_hi + 1, lag);
        if (v > best) { best = v; best_lag = lag; }
    }
    free(c);

    out->comb_peak = best;
    out->bpm = 60.0f * fps / (float)best_lag;

    /* BUG GUARD (2): an argmax pinned to either end of the lag range is the
     * search boundary, not a tempo. Flag it; do NOT report high confidence. */
    if (best_lag <= lag_lo + 1 || best_lag >= lag_hi - 1) out->boundary_lock = 1;

    /* Octave margin: a real pulse should beat its own double and half. A
     * 4-on-the-floor kick has no unique pulse and scores poorly here, which
     * is correct behaviour rather than a defect - such a track still has a
     * usable grid, it just has a weak identity. */
    {
        float *c2 = bg_acf(env, n, lag_hi + 1);
        if (c2) {
            int dbl = best_lag * 2, half = best_lag / 2;
            float v_best = bg_comb_at(c2, lag_hi + 1, best_lag);
            float v_dbl  = (dbl > 0 && dbl < lag_hi + 1)
                         ? bg_comb_at(c2, lag_hi + 1, dbl) : 0.0f;
            float v_half = (half >= lag_lo) ? bg_comb_at(c2, lag_hi + 1, half) : 0.0f;
            float rival = v_dbl > v_half ? v_dbl : v_half;
            out->octave_margin = v_best - rival;
            free(c2);
        }
    }
}

int wb_beat_analyze(const float *mono, int n, int sr, wb_beat_analysis *out) {
    if (!mono || n <= 0 || sr <= 0 || !out) return -1;
    memset(out, 0, sizeof *out);

    float *env = NULL;
    int len = 0;
    if (bg_onset_env(mono, n, sr, &env, &len) != 0) return -1;

    float fps = (float)sr / (float)BG_HOP;
    bg_analyze_window(env, len, fps, out);
    free(env);

    if (out->boundary_lock || out->bpm <= 0.0f) {
        out->verdict = WBT_VERDICT_NONE;
        return 0;
    }
    out->verdict = (out->comb_peak >= WBT_BEAT_COMB_MIN)
                 ? WBT_VERDICT_VALID : WBT_VERDICT_WEAK;
    return 0;
}
