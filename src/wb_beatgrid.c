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
#define BG_BPM_MIN    40.0f
#define BG_BPM_MAX    208.0f
#define BG_PRIOR_BPM  120.0f   /* Rayleigh prior centre (see below)        */
#define BG_NCOMB      4        /* comb filters: 50%,100%,200%,400% width   */
#define BG_MAG_SCALE  0.001f   /* log1p scale for raw FFT magnitudes         */
#define BG_FLUX_CLAMP 500.0f   /* outlier clamp; never hit by real material  */

/* ---- R162: the tempo prior (this is the whole fix) --------------------
 *
 * R161's estimator picked a subharmonic: 90 BPM reported 60, 128 reported
 * 64, 160 reported 53, even though the ACF at the TRUE lag was strong
 * (0.795-0.882). Two candidate fixes were implemented, measured and rejected
 * because they were worse - max-over-harmonics with prefer-fastest sent
 * 128 -> 51, and global-min + shortest-near-equal-dip scored 12/14 wrong.
 *
 * Both of those are PEAK-SELECTION rules. The actual problem is that the
 * criterion had no notion of "60 BPM is less plausible than 128 BPM": the
 * harmonic sum is symmetric, so a subharmonic scores exactly as well as the
 * true tempo and arbitrary tie-breaking decides the answer.
 *
 * The fix is a missing LIKELIHOOD TERM - a Rayleigh prior on the period
 * (Davies 2007), which is what a real tempogram applies:
 *
 *     sigma2 = round(60 * fps / 120)^2
 *     w[tau] = tau / sigma2 * exp(-0.5 * tau^2 / sigma2)
 *
 * The decisive property is that the prior is ASYMMETRIC: about -7.05 dB at
 * half tempo versus -2.75 dB at double tempo. A symmetric comb cannot
 * supply that tilt, which is exactly why it fell to the subharmonic.
 * Effective width is ~1.3 octaves.
 *
 * Ablation on click tracks (correct tempo recovered, 10 cases):
 *     full method .................. 9/10
 *     WITHOUT the Rayleigh prior ... 4/10   <- both R161 attempts live here
 *     raw ACF, no comb at all ...... 4/10
 *
 * IMPORTANT: this fixes octave SELECTION. It does not confer VALIDITY -
 * white noise still reads ~126 BPM with a prior applied. The separate
 * comb_peak threshold remains the gate that decides whether to cut at all.
 */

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
        for (int i = 0; i < BG_WIN; i++) {
            re[i] = (double)seg[i] * win[i];
            im[i] = 0.0;      /* MUST reset: the FFT overwrites, but a stale
                               * value from a previous frame would corrupt the
                               * spectrum. This was the bug that made the
                               * envelope input-independent. */
        }
        wb_fft_run(plan, re, im, 0);

        for (int k = 0; k < nb; k++) {
            double m2 = re[k] * re[k] + im[k] * im[k];
            mag[k] = (float)sqrt(m2);
        }

        /* R163 CORRECTION. R161 normalised each frame by its OWN peak
         * magnitude to stop the variance step overflowing. That is wrong for
         * onset detection: it equalises every frame, so absolute level
         * information is destroyed. With a click train it made a DECAYING
         * click read as a RISING onset (frame 1 measured flux 268 against a
         * typical 0.3), which sent the mean to infinity and the standard
         * deviation to NaN - so the tempogram was all zeros and every input
         * reported the same 172 BPM.
         *
         * Correct: log-compress the RAW magnitude (a global constant keeps
         * log1p in a sane range; it does not remove level differences), and
         * clamp outliers rather than rescaling.
         *
         * NOTE: the magnitude extraction loop was briefly lost while
         * reshaping this function, leaving mag[] read-but-never-written
         * (uninitialised heap). That produced a plausible-looking but
         * meaningless envelope: mean finite, ACF with no peak at the true
         * lag, and every input reporting the same 172 BPM. The symptom is
         * worth recognising: an onset detector whose output is independent
         * of its input is a wiring bug, not a tuning problem.
         */
        float flux = 0.0f;
        for (int k = 1; k < nb; k++) {      /* k=0 is DC, carries no beat info */
            float lg = log1pf(mag[k] * BG_MAG_SCALE);
            float d = lg - prev[k];
            if (d > 0.0f) flux += d;
            prev[k] = lg;
        }
        if (!isfinite(flux)) flux = 0.0f;
        if (flux > BG_FLUX_CLAMP) flux = BG_FLUX_CLAMP;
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
    /* A non-finite sd here is fatal but SILENT: the tempogram then reads as
     * all-zero and every input reports the same tempo. Refuse explicitly. */
    if (!isfinite(mean) || !isfinite(var) || !isfinite(sd) || sd < 1e-9f) {
        free(env);
        return -1;
    }
    for (int i = 0; i < frames; i++) env[i] = (env[i] - (float)mean) / sd;

    *out = env;
    *out_len = frames;
    return 0;
}

/* ---- autocorrelation --------------------------------------------------
 * UNBIASED: divide by (N - lag), not N. Dividing by N shrinks longer lags
 * less, which biases the estimate toward long lags - a second, independent
 * way to land on a subharmonic.
 */
static float *bg_acf(const float *x, int n, int max_lag) {
    if (n <= 0 || max_lag <= 0) return NULL;
    float *c = (float *)calloc((size_t)max_lag, sizeof(float));
    if (!c) return NULL;
    for (int lag = 0; lag < max_lag; lag++) {
        double sum = 0.0;
        int m = n - lag;
        if (m <= 0) break;
        for (int i = 0; i < m; i++) sum += (double)x[i] * x[i + lag];
        c[lag] = (float)(sum / (double)m);
    }
    /* Normalise to lag-0 = 1 so the result is a correlation coefficient.
     *
     * R165: switching to the unbiased (N - lag) normaliser dropped the
     * lag-0 division that used to follow, so comb_peak could exceed 1.0
     * (measured 1.32 on a clean click train) while the header still
     * documents a [-1,1] correlation. The unbiased weighting and the
     * normalisation are independent; both are needed. */
    if (c[0] > 1e-12f) {
        float z = c[0];
        for (int i = 0; i < max_lag; i++) c[i] /= z;
    }
    return c;
}



/* Rayleigh prior on the PERIOD (Davies 2007), peak at BG_PRIOR_BPM. */
static float bg_prior(int lag, float fps) {
    float mu = 60.0f * fps / BG_PRIOR_BPM;   /* lag of 120 BPM */
    float sigma2 = mu * mu;
    if (sigma2 < 1.0f) return 0.0f;
    float t = (float)lag;
    return (t / sigma2) * expf(-0.5f * t * t / sigma2);
}

/* ---- single-window analysis ------------------------------------------ */
static void bg_analyze_window(const float *env, int n, float fps,
                              wb_beat_analysis *out) {
    memset(out, 0, sizeof *out);

    int lag_lo = (int)(fps * 60.0f / BG_BPM_MAX);
    int lag_hi = (int)(fps * 60.0f / BG_BPM_MIN);
    if (lag_lo < 2) lag_lo = 2;
    if (lag_hi >= n) lag_hi = n - 1;
    if (lag_hi <= lag_lo) { out->boundary_lock = 1; return; }
    int nlag = lag_hi + 1;

    float *acf = bg_acf(env, n, nlag);
    if (!acf) return;

    /* Combs at widths 50%, 100%, 200%, 400%. Each is ACF decimated by the
     * comb width and renormalised by 1/(2*comb - 1), which keeps the
     * different decimations comparable. */
    float *temp = (float *)calloc((size_t)nlag, sizeof(float));
    if (!temp) { free(acf); return; }

    for (int c = 1; c <= BG_NCOMB; c++) {
        int step = 1 << (c - 1);
        float width = (float)(1 << (c - 1));
        float norm = 1.0f / (2.0f * width - 1.0f);
        int last = lag_hi;
        if (lag_hi * step >= nlag) last = (nlag - 1) / step;   /* clamp, do NOT break */
        for (int lag = lag_lo; lag <= last; lag++)
            temp[lag] += norm * acf[lag * step];
    }
    free(acf);

    /* Normalise the comb sum to 0..1.
     *
     * R165: with four combs each contributing at most 1, the raw sum reaches
     * 1 + 1/3 + 1/7 + 1/15 = 1.615, so comb_peak read 1.32 on a clean click
     * train while the header documented a [-1,1] correlation. Scale by the
     * theoretical maximum so the documented range is true. */
    {
        float bnd = 0.0f;
        for (int c = 1; c <= BG_NCOMB; c++) {
            float width = (float)(1 << (c - 1));
            bnd += 1.0f / (2.0f * width - 1.0f);
        }
        if (bnd > 0.0f)
            for (int lag = lag_lo; lag <= lag_hi; lag++) temp[lag] /= bnd;
    }

    /* Apply the prior to CHOOSE the lag, but keep the un-priored comb value
     * for REPORTING.
     *
     * R163 bug: the priored value was stored back into temp[] and then
     * compared against WBT_BEAT_COMB_MIN, which was calibrated on the RAW
     * comb (0.80-0.87 for a clear beat, 0.03-0.16 for applause). The prior
     * peaks at only ~0.014, so every file scored ~50x too low and NOTHING
     * could ever come out VALID. Separating the two concerns fixes it: the
     * prior decides WHERE, the raw comb decides WHETHER.
     */
    float best = -1e30f;
    int best_lag = 0;
    for (int lag = lag_lo; lag <= lag_hi; lag++) {
        float v = temp[lag] * bg_prior(lag, fps);
        if (v > best) { best = v; best_lag = lag; }
    }

    /* The prior scales the comb; it must not manufacture a peak where the
     * comb itself is ~0. Require some actual periodic energy. */
    if (best_lag == 0 || best <= 1e-6f) {
        out->boundary_lock = 1;
        free(temp);
        return;
    }

    /* BUG GUARD (from R161): an argmax pinned to the edge of the search
     * range is the boundary, not a tempo. Never report it as valid. */
    if (best_lag <= lag_lo + 1 || best_lag >= lag_hi - 1) {
        out->boundary_lock = 1;
        free(temp);
        return;
    }

    out->bpm = 60.0f * fps / (float)best_lag;
    out->comb_peak = temp[best_lag];   /* raw comb, NOT priored */

    /* Octave margin against the raw comb (no prior). */
    float rival = 0.0f;
    for (int lag = lag_lo; lag <= lag_hi; lag++) {
        if (lag == best_lag) continue;
        if (lag == best_lag / 2 || lag == best_lag * 2) {
            if (temp[lag] > rival) rival = temp[lag];
        }
    }
    out->octave_margin = temp[best_lag] - rival;
    free(temp);

    /* --- R165: CMLt continuity, the metric the field actually uses -------
     *
     * mir_eval CMLt (Davies, C4DM-TR-09-06): the fraction of beats in the
     * LONGEST CONTINUOUS run that each carry a real onset within 0.175 of
     * the inter-beat interval. Dividing by total beat count is what makes it
     * length-invariant - comb_peak is not, and that divergence is exactly how
     * a half-tempo artefact passed the gate here (0.673 on an 8 s truncation,
     * 0.297 over the full 179 s of the same file).
     *
     * A grid also has to be PHASE-correct. Compare onset strength at grid
     * points against midpoints: below 1.0 means the beats are landing
     * between the real onsets (Oya, ISMIR 2021).
     */
    {
        const float *e = env;
        int n_beats = (int)((float)n / (float)best_lag);
        if (n_beats < 4) n_beats = 4;
        if (n_beats > 4000) n_beats = 4000;

        /* local maxima of the onset envelope, with a minimum separation */
        int maxpk = 4096;
        int *pk = (int *)malloc((size_t)maxpk * sizeof(int));
        if (pk) {
            int npk = 0, minsep = best_lag / 2;
            if (minsep < 1) minsep = 1;
            for (int i = 2; i < n - 2 && npk < maxpk; i++) {
                if (e[i] > e[i - 1] && e[i] >= e[i + 1] && e[i] > 0.0f) {
                    if (npk == 0 || (i - pk[npk - 1]) >= minsep) pk[npk++] = i;
                }
            }
            /* longest continuous run of beats that have a nearby onset */
            int run = 0, best_run = 0, covered = 0;
            for (int b = 0; b < n_beats; b++) {
                int at = b * best_lag;
                if (at >= n) break;
                int hit = 0;
                for (int k = 0; k < npk; k++) {
                    int d = pk[k] - at;
                    if (d < 0) d = -d;
                    if (d <= (int)(0.175f * (float)best_lag)) { hit = 1; break; }
                }
                if (hit) {
                    if (run == 0) covered = at / best_lag;   /* run start beat */
                    run++;
                    if (run > best_run) best_run = run;
                } else {
                    run = 0;
                }
            }
            (void)covered;
            out->cmlt = (float)best_run / (float)n_beats;

            /* Phase test: onset strength at beats vs at midpoints.
             *
             * R165 fix: this first summed the SIGNED envelope. The envelope
             * is standardised to mean 0 / sd 1, so it is negative for most
             * frames; summing it over a beat lattice cancels to ~0 and the
             * ratio came out 0.0 on tracks that are unambiguously on-grid
             * (the generated 140 BPM track, comb_peak 0.817). It would have
             * rejected every correct grid. Use magnitude, which cannot
             * cancel. */
            double on_b = 0.0, on_m = 0.0;
            int nb = 0, nm = 0;
            for (int b = 0; b < n_beats; b++) {
                int at = b * best_lag;
                if (at >= 0 && at < n) { on_b += fabsf((double)e[at]); nb++; }
                int mid = at + best_lag / 2;
                if (mid >= 0 && mid < n) { on_m += fabsf((double)e[mid]); nm++; }
            }
            out->phase_ratio = (nb && nm && on_m > 1e-9)
                             ? (float)(on_b / nb) / (float)(on_m / nm)
                             : 0.0f;
            free(pk);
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
    /* R165: require BOTH a real comb peak and a phase-correct, continuous
     * grid. CMLt alone can pass on a loose grid; the phase test is what
     * catches a half-tempo artefact, which is the failure that got through. */
    int peak_ok  = (out->comb_peak >= WBT_BEAT_COMB_MIN);
    int cont_ok  = (out->cmlt >= WBT_BEAT_CMLT_MIN);
    int phase_ok = (out->phase_ratio >= WBT_BEAT_PHASE_MIN);
    out->verdict = (peak_ok && cont_ok && phase_ok)
                 ? WBT_VERDICT_VALID : WBT_VERDICT_WEAK;
    return 0;
}
